// Checks that the published CustosHome image (ghcr.io/motom001/custoshome:next) knows every content kind this
// registry declares in registry.yaml. A package with a new kind goes out only once the matching image is out;
// before, CustosHome refuses it with "this app does not know the content kind".
//
// The commit behind `next` is found through the image tags (`sha-<commit>`, set by the shared image workflow);
// the kinds of that commit are the `export const …_KIND = "<kind>"` constants in gateway/src.
// Outside CI a network failure only warns, so the check also runs offline.
import { execFileSync } from "node:child_process";
import { mkdtempSync, readFileSync, readdirSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const OWNER = "motom001";
const APP = "custoshome";
const IMAGE = `ghcr.io/${OWNER}/${APP}:next`;
const INDEX_TYPES = [
  "application/vnd.oci.image.index.v1+json",
  "application/vnd.docker.distribution.manifest.list.v2+json",
  "application/vnd.oci.image.manifest.v1+json",
  "application/vnd.docker.distribution.manifest.v2+json",
].join(",");

function declaredKinds() {
  const m = /^kinds:\s*\[([^\]]*)\]/m.exec(readFileSync("registry.yaml", "utf8"));
  if (!m) throw new Error("registry.yaml: no line `kinds: [...]`");
  return m[1]
    .split(",")
    .map((k) => k.trim())
    .filter(Boolean);
}

async function digest(token, tag) {
  const r = await fetch(`https://ghcr.io/v2/${OWNER}/${APP}/manifests/${tag}`, {
    method: "HEAD",
    headers: { Authorization: `Bearer ${token}`, Accept: INDEX_TYPES },
  });
  if (r.status === 404) return undefined;
  if (!r.ok) throw new Error(`${tag}: ghcr.io answered ${r.status}`);
  return r.headers.get("docker-content-digest") ?? undefined;
}

async function publishedCommit() {
  const t = await fetch(`https://ghcr.io/token?scope=repository:${OWNER}/${APP}:pull`);
  if (!t.ok) throw new Error(`ghcr.io token: ${t.status}`);
  const { token } = await t.json();
  const next = await digest(token, "next");
  if (!next) throw new Error(`${IMAGE} is not published`);
  const feed = await fetch(`https://github.com/${OWNER}/${APP}/commits/main.atom`);
  if (!feed.ok) throw new Error(`commits of ${APP}: ${feed.status}`);
  const commits = [...(await feed.text()).matchAll(/Grit::Commit\/([0-9a-f]{40})</g)].map(
    (m) => m[1],
  );
  for (const sha of commits) {
    const d = await digest(token, `sha-${sha}`);
    if (d === next) return sha;
  }
  throw new Error(`none of the last ${commits.length} commits of ${APP} matches ${IMAGE}`);
}

async function knownKinds(sha) {
  const r = await fetch(`https://codeload.github.com/${OWNER}/${APP}/tar.gz/${sha}`);
  if (!r.ok) throw new Error(`source of ${APP} ${sha}: ${r.status}`);
  const dir = mkdtempSync(join(tmpdir(), "kinds-"));
  try {
    // The archive goes to tar on its standard input; only the .ts files of gateway/src are unpacked.
    execFileSync(
      "tar",
      ["-xz", "-C", dir, "--strip-components=1", "--wildcards", "*/gateway/src/*.ts"],
      {
        input: Buffer.from(await r.arrayBuffer()),
      },
    );
    const src = join(dir, "gateway", "src");
    const kinds = new Set();
    for (const f of readdirSync(src).filter((f) => f.endsWith(".ts") && !f.endsWith(".test.ts")))
      for (const m of readFileSync(join(src, f), "utf8").matchAll(
        /export const \w+_KIND = "([^"]+)"/g,
      ))
        kinds.add(m[1]);
    return kinds;
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
}

const wanted = declaredKinds();
let sha, known;
try {
  sha = await publishedCommit();
  known = await knownKinds(sha);
} catch (e) {
  const text = `Content kinds: cannot read what ${IMAGE} knows: ${e instanceof Error ? e.message : e}`;
  if (process.env.CI) {
    console.error(text);
    process.exit(1);
  }
  console.warn(`${text} (skipped outside CI)`);
  process.exit(0);
}
const missing = wanted.filter((k) => !known.has(k));
if (missing.length) {
  console.error(
    `Content kinds: ${IMAGE} (${sha.slice(0, 7)}) does not know ${missing.join(", ")} yet. ` +
      `Merge the CustosHome change first and wait until its image is published, then run this check again.`,
  );
  process.exit(1);
}
console.log(`Content kinds: ${IMAGE} (${sha.slice(0, 7)}) knows ${wanted.join(", ")}.`);
