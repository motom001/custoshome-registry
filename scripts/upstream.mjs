// Watches the upstream of every package: the APIs and apps the packages talk to. upstream.yaml records, per
// package, the official docs and one or more sources with the state the package was last checked against
// (`known`). This script asks every source for its state now and compares.
//
//   node scripts/upstream.mjs            compare and write a report (to the job summary in GitHub Actions)
//   node scripts/upstream.mjs --issues   also open, update or close one issue per package (label `upstream`)
//
// Kinds of source:
//   release  newest GitHub release of `repo` (or newest tag, if the repository has no releases)
//   commits  newest commit of `repo` that touches `path` (for example the folder of the API)
//   file     a file such as an OpenAPI spec or an API changelog: its `pattern` (first group), else its hash
//   page     the text of a web page; `pattern` is required, since pages change for many other reasons
//   feed     newest entry of an RSS or Atom feed
//   npm      newest version of an npm package
// `compare: minor` or `compare: major` keeps only that part of a version, so patch releases stay quiet.
//
// Needs no secret: GITHUB_TOKEN (set in Actions) only raises the rate limit of the GitHub API and allows issues.
import { createHash } from "node:crypto";
import { appendFileSync, readFileSync, readdirSync } from "node:fs";
import { pathToFileURL } from "node:url";
import { parse } from "yaml";

export const KINDS = ["release", "commits", "file", "page", "feed", "npm"];
export const LABEL = "upstream";
const API = "https://api.github.com";
const AGENT = "custoshome-registry-upstream";
/** Words in release notes worth a second look. */
const HINT = /\b(breaking|deprecat\w*|removed?|no longer|incompatible|renamed)\b/i;

/** Reads upstream.yaml and checks its shape; returns the packages as { id: entry }. */
export function readConfig(text) {
  const doc = parse(text);
  const packages = doc?.packages;
  if (!packages || typeof packages !== "object") throw new Error("upstream.yaml: no `packages`");
  for (const [id, entry] of Object.entries(packages)) {
    if (!entry?.docs) throw new Error(`upstream.yaml: ${id} has no \`docs\``);
    const names = new Set();
    for (const s of entry.watch ?? []) {
      const where = `upstream.yaml: ${id}, source "${s.name}"`;
      if (!s.name) throw new Error(`upstream.yaml: ${id} has a source without \`name\``);
      if (names.has(s.name)) throw new Error(`${where} twice`);
      names.add(s.name);
      if (!KINDS.includes(s.kind))
        throw new Error(`${where}: kind must be one of ${KINDS.join(", ")}`);
      if (["release", "commits"].includes(s.kind) && !/^[\w.-]+\/[\w.-]+$/.test(s.repo ?? ""))
        throw new Error(`${where}: needs \`repo\` as owner/name`);
      if (s.kind === "commits" && !s.path) throw new Error(`${where}: needs \`path\``);
      if (["file", "page", "feed"].includes(s.kind) && !(s.url ?? "").startsWith("https://"))
        throw new Error(`${where}: needs an https \`url\``);
      if (s.kind === "page" && !s.pattern) throw new Error(`${where}: a page needs \`pattern\``);
      if (s.pattern) new RegExp(s.pattern);
      if (s.kind === "npm" && !s.package) throw new Error(`${where}: needs \`package\``);
      if (s.compare && !["minor", "major"].includes(s.compare))
        throw new Error(`${where}: compare is minor or major`);
      if (s.known !== undefined && typeof s.known !== "string")
        throw new Error(`${where}: write \`known\` in quotes`);
    }
  }
  return packages;
}

/** Keeps the part of a version that `compare` asks for: "v2026.12.3" → "2026.12" (minor). */
export function normalise(value, compare) {
  if (!compare) return value;
  const m = /(\d+)\.(\d+)/.exec(value) ?? /(\d+)/.exec(value);
  if (!m) return value;
  return compare === "major" ? m[1] : m[2] === undefined ? m[1] : `${m[1]}.${m[2]}`;
}

/** The state of a text: the first group of `pattern` (or its whole match), else a short hash. */
export function extract(text, pattern) {
  if (!pattern) return `sha256:${createHash("sha256").update(text).digest("hex").slice(0, 16)}`;
  const m = new RegExp(pattern).exec(text);
  if (!m) throw new Error(`pattern /${pattern}/ not found`);
  return (m[1] ?? m[0]).trim();
}

/** Text of an HTML page, without scripts, styles and tags. */
export function pageText(html) {
  return html
    .replace(/<(script|style|noscript)[\s\S]*?<\/\1>/gi, " ")
    .replace(/<[^>]+>/g, " ")
    .replace(/&nbsp;/g, " ")
    .replace(/&amp;/g, "&")
    .replace(/\s+/g, " ")
    .trim();
}

/** Title and link of the newest entry of an RSS or Atom feed. */
export function firstEntry(xml) {
  const item = /<(item|entry)\b[\s\S]*?<\/\1>/i.exec(xml)?.[0];
  if (!item) throw new Error("feed has no entry");
  const title = /<title[^>]*>([\s\S]*?)<\/title>/i.exec(item)?.[1] ?? "";
  const link =
    /<link[^>]*href="([^"]+)"/i.exec(item)?.[1] ?? /<link>([\s\S]*?)<\/link>/i.exec(item)?.[1];
  const clean = title
    .replace(/<!\[CDATA\[([\s\S]*?)\]\]>/, "$1")
    .replace(/\s+/g, " ")
    .trim();
  return { value: clean, link: link?.trim() };
}

/** Lines of release notes that hint at a change of the API, at most `max`. */
export function hints(text, max = 8) {
  return (text ?? "")
    .split("\n")
    .map((l) => l.replace(/^\s*(?:[#>]+\s*|[*-]\s+)?/, "").trim())
    .filter((l) => l && l.length < 300 && HINT.test(l))
    .slice(0, max);
}

function headers(token, accept = "application/vnd.github+json") {
  const h = { "User-Agent": AGENT, Accept: accept };
  if (token) h.Authorization = `Bearer ${token}`;
  return h;
}

async function get(url, init = {}) {
  const res = await fetch(url, { ...init, signal: AbortSignal.timeout(30_000) });
  if (!res.ok) {
    const err = new Error(`${url}: HTTP ${res.status}`);
    err.status = res.status;
    throw err;
  }
  return res;
}

const github = (path, token) =>
  get(`${API}${path}`, { headers: headers(token) }).then((r) => r.json());

/**
 * Asks one source for its state now: { value, link, notes }. `notes` are hint lines from the release notes
 * between the recorded and the newest release.
 */
export async function check(source, token) {
  const { kind, compare } = source;
  if (kind === "release") {
    let tag, link;
    try {
      const r = await github(`/repos/${source.repo}/releases/latest`, token);
      tag = r.tag_name;
      link = r.html_url;
    } catch (e) {
      if (e.status !== 404) throw e;
      const [t] = await github(`/repos/${source.repo}/tags?per_page=1`, token);
      if (!t) throw new Error(`${source.repo} has neither releases nor tags`);
      tag = t.name;
      link = `https://github.com/${source.repo}/tree/${encodeURIComponent(tag)}`;
    }
    const value = normalise(tag, compare);
    let notes = [];
    if (source.known !== undefined && value !== source.known) {
      const list = await github(`/repos/${source.repo}/releases?per_page=30`, token).catch(
        () => [],
      );
      for (const r of list) {
        if (r.draft || r.prerelease) continue;
        if (normalise(r.tag_name, compare) === source.known) break;
        for (const h of hints(r.body)) notes.push(`${r.tag_name}: ${h}`);
      }
      notes = notes.slice(0, 12);
    }
    return { value, link, notes };
  }
  if (kind === "commits") {
    const q = new URLSearchParams({ path: source.path, per_page: "1" });
    const [c] = await github(`/repos/${source.repo}/commits?${q}`, token);
    if (!c) throw new Error(`no commit in ${source.repo} touches ${source.path}`);
    const value = c.sha.slice(0, 12);
    const link =
      source.known && source.known !== value
        ? `https://github.com/${source.repo}/compare/${source.known}...${value}`
        : c.html_url;
    return { value, link, notes: [c.commit.message.split("\n")[0]] };
  }
  if (kind === "npm") {
    const r = await get(`https://registry.npmjs.org/${source.package}/latest`, {
      headers: { "User-Agent": AGENT },
    }).then((x) => x.json());
    return {
      value: normalise(r.version, compare),
      link: `https://www.npmjs.com/package/${source.package}`,
    };
  }
  const text = await get(source.url, {
    headers: { "User-Agent": AGENT, Accept: "text/html,application/xml,text/plain,*/*" },
  }).then((r) => r.text());
  if (kind === "feed") {
    const e = firstEntry(text);
    return { value: e.value, link: e.link ?? source.url };
  }
  const body = kind === "page" ? pageText(text) : text;
  return {
    value: normalise(extract(body, source.pattern), compare),
    link: source.notes ?? source.url,
  };
}

/** Compares every source of every package: [{ id, entry, results: [{ source, value?, link?, notes?, error? }] }]. */
export async function compareAll(packages, token) {
  const out = [];
  for (const [id, entry] of Object.entries(packages)) {
    const results = [];
    for (const source of entry.watch ?? []) {
      try {
        results.push({ source, ...(await check(source, token)) });
      } catch (e) {
        results.push({ source, error: e.message });
      }
    }
    out.push({ id, entry, results });
  }
  return out;
}

export const changed = (r) =>
  !r.error && r.source.known !== undefined && r.value !== r.source.known;
/** A value inside a Markdown table cell: backslashes and pipes escaped, on one line. */
export const cell = (s) =>
  String(s ?? "")
    .replace(/\\/g, "\\\\")
    .replace(/\|/g, "\\|")
    .replace(/\s+/g, " ");

/** The report of a whole run, in Markdown. */
export function report(all) {
  const lines = [
    "## Upstream of the packages",
    "",
    "| Package | Source | Recorded | Now | |",
    "| --- | --- | --- | --- | --- |",
  ];
  for (const { id, entry, results } of all) {
    if (!results.length) {
      lines.push(`| ${id} | (no source: ${cell(entry.note ?? "nothing to watch")}) | | | |`);
      continue;
    }
    for (const r of results) {
      const state = r.error
        ? `⚠ ${cell(r.error)}`
        : r.source.known === undefined
          ? "no baseline yet"
          : changed(r)
            ? "**changed**"
            : "same";
      lines.push(
        `| ${id} | ${cell(r.source.name)} | ${cell(r.source.known ?? "")} | ${r.link ? `[${cell(r.value ?? "")}](${r.link})` : cell(r.value ?? "")} | ${state} |`,
      );
    }
  }
  return lines.join("\n") + "\n";
}

const marker = (id) => `<!-- upstream:${id} -->`;

/** Body of the issue for one package with changes. Ends with the state it reports, to see a new change. */
export function issueBody(id, entry, results, name) {
  const moved = results.filter(changed);
  const state = Object.fromEntries(moved.map((r) => [r.source.name, r.value]));
  const lines = [
    marker(id),
    `The upstream of **${name}** changed since the state recorded in [\`upstream.yaml\`](../blob/main/upstream.yaml). Check the package (\`packages/${id}\`) against it: does it still work, does it need a fix, can it use something new? Then set \`known\` in \`upstream.yaml\` to the new state; the next weekly run closes this issue.`,
    "",
    "| Source | Recorded | Now |",
    "| --- | --- | --- |",
    ...moved.map(
      (r) =>
        `| ${cell(r.source.name)} | ${cell(r.source.known)} | ${r.link ? `[${cell(r.value)}](${r.link})` : cell(r.value)} |`,
    ),
    "",
  ];
  const notes = moved.flatMap((r) => (r.notes ?? []).map((n) => `- ${r.source.name}: ${n}`));
  if (notes.length) lines.push("Worth a look in the notes:", "", ...notes, "");
  lines.push(`Docs: ${entry.docs}`, "", `<!-- state:${JSON.stringify(state)} -->`);
  return lines.join("\n");
}

function packageName(id) {
  try {
    const m = /^name:\s*(.+)$/m.exec(readFileSync(`packages/${id}/manifest.yaml`, "utf8"));
    return m ? m[1].trim() : id;
  } catch {
    return id;
  }
}

async function gh(method, path, token, body) {
  const res = await fetch(`${API}${path}`, {
    method,
    headers: { ...headers(token), "Content-Type": "application/json" },
    body: body ? JSON.stringify(body) : undefined,
    signal: AbortSignal.timeout(30_000),
  });
  if (!res.ok && !(method === "POST" && path.endsWith("/labels") && res.status === 422))
    throw new Error(`${method} ${path}: HTTP ${res.status} ${await res.text()}`);
  return res.status === 204 ? null : res.json();
}

/** Opens, updates or closes one issue per package. */
export async function syncIssues(all, repo, token) {
  await gh("POST", `/repos/${repo}/labels`, token, {
    name: LABEL,
    color: "c5def5",
    description: "An API or app a package talks to has changed",
  });
  const open = [];
  for (let page = 1; ; page++) {
    const batch = await gh(
      "GET",
      `/repos/${repo}/issues?labels=${LABEL}&state=open&per_page=100&page=${page}`,
      token,
    );
    open.push(...batch.filter((i) => !i.pull_request));
    if (batch.length < 100) break;
  }
  for (const { id, entry, results } of all) {
    const issue = open.find((i) => (i.body ?? "").includes(marker(id)));
    const moved = results.filter(changed);
    if (!moved.length) {
      // Close only once every source answered and matches what is recorded.
      if (issue && results.every((r) => !r.error)) {
        await gh("POST", `/repos/${repo}/issues/${issue.number}/comments`, token, {
          body: "`upstream.yaml` matches the upstream again. Closing.",
        });
        await gh("PATCH", `/repos/${repo}/issues/${issue.number}`, token, {
          state: "closed",
          state_reason: "completed",
        });
        console.log(`${id}: closed #${issue.number}`);
      }
      continue;
    }
    const name = packageName(id);
    const body = issueBody(id, entry, results, name);
    if (!issue) {
      const created = await gh("POST", `/repos/${repo}/issues`, token, {
        title: `Upstream changed: ${name}`,
        body,
        labels: [LABEL],
      });
      console.log(`${id}: opened #${created.number}`);
    } else if (issue.body.split("<!-- state:")[1] !== body.split("<!-- state:")[1]) {
      await gh("PATCH", `/repos/${repo}/issues/${issue.number}`, token, { body });
      const what = moved.map((r) => `${r.source.name} → ${r.value}`).join(", ");
      await gh("POST", `/repos/${repo}/issues/${issue.number}/comments`, token, {
        body: `Changed again: ${what}.`,
      });
      console.log(`${id}: updated #${issue.number}`);
    }
  }
}

async function main() {
  const packages = readConfig(readFileSync("upstream.yaml", "utf8"));
  const missing = readdirSync("packages").filter((id) => !(id in packages));
  if (missing.length) throw new Error(`upstream.yaml: no entry for ${missing.join(", ")}`);
  const token = process.env.GITHUB_TOKEN;
  const all = await compareAll(packages, token);
  const text = report(all);
  if (process.env.GITHUB_STEP_SUMMARY) appendFileSync(process.env.GITHUB_STEP_SUMMARY, text);
  console.log(text);
  for (const { id, results } of all)
    for (const r of results)
      if (r.error) console.log(`::warning title=upstream ${id}::${r.source.name}: ${r.error}`);
  if (process.argv.includes("--issues")) {
    const repo = process.env.GITHUB_REPOSITORY;
    if (!repo || !token) throw new Error("--issues needs GITHUB_REPOSITORY and GITHUB_TOKEN");
    await syncIssues(all, repo, token);
  }
}

if (import.meta.url === pathToFileURL(process.argv[1] ?? "").href) {
  main().catch((e) => {
    console.error(e.message);
    process.exit(1);
  });
}
