// Checks that the published CustosHome image (ghcr.io/motom001/custoshome:next) can install every package of this
// registry: it knows every content kind of registry.yaml, and its @basis-app/packages offers every host function
// the built package code imports. A package that needs more goes out only once the matching image is out; before,
// CustosHome refuses it ("this app does not know the content kind", "the code module imports what the app does not
// offer").
//
// The commit behind `next` is found through the image tags (`sha-<commit>`, set by the shared image workflow).
// Of that commit: the kinds are the `export const …_KIND = "<kind>"` constants in gateway/src; the host functions
// come from the @basis-app/packages version in its package-lock.json, whose own `checkModule` checks each module.
// Run after `build:code`. Outside CI a network failure only warns, so the check also runs offline.
import { createHash } from "node:crypto";
import { execFileSync } from "node:child_process";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { pathToFileURL } from "node:url";

const OWNER = "motom001";
const APP = "custoshome";
const IMAGE = `ghcr.io/${OWNER}/${APP}:next`;
const PACKAGES = "@basis-app/packages";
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

/** Built code modules of this registry: [package, file]. */
function builtModules() {
  const out = [];
  for (const p of readdirSync("packages")) {
    const code = join("packages", p, "code");
    if (!existsSync(code)) continue;
    for (const f of readdirSync(code).filter((f) => f.endsWith(".wasm")))
      out.push([p, join(code, f)]);
  }
  return out;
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

/** Unpacks a .tar.gz from the network into `dir`, given on tar's standard input (no file in between). */
function untar(bytes, dir, ...patterns) {
  execFileSync("tar", ["-xz", "-C", dir, "--strip-components=1", "--wildcards", ...patterns], {
    input: bytes,
  });
}

/** The content kinds and the lock entry of @basis-app/packages of the app at `sha`. */
async function appAt(sha, dir) {
  const r = await fetch(`https://codeload.github.com/${OWNER}/${APP}/tar.gz/${sha}`);
  if (!r.ok) throw new Error(`source of ${APP} ${sha}: ${r.status}`);
  untar(Buffer.from(await r.arrayBuffer()), dir, "*/gateway/src/*.ts", "*/package-lock.json");
  const src = join(dir, "gateway", "src");
  const kinds = new Set();
  for (const f of readdirSync(src).filter((f) => f.endsWith(".ts") && !f.endsWith(".test.ts")))
    for (const m of readFileSync(join(src, f), "utf8").matchAll(
      /export const \w+_KIND = "([^"]+)"/g,
    ))
      kinds.add(m[1]);
  const lock = JSON.parse(readFileSync(join(dir, "package-lock.json"), "utf8"));
  // The gateway loads its own copy when the workspace pins another version than the root, else the hoisted one.
  const entry =
    lock.packages?.[`gateway/node_modules/${PACKAGES}`] ??
    lock.packages?.[`node_modules/${PACKAGES}`];
  if (!entry?.resolved || !entry.integrity)
    throw new Error(`${APP} ${sha}: no ${PACKAGES} in package-lock.json`);
  return { kinds, packages: entry };
}

/** `checkModule` of the app's @basis-app/packages, from npm, checked against the lock's integrity. */
async function checkModuleOf(entry, dir) {
  if (!entry.resolved.startsWith("https://registry.npmjs.org/"))
    throw new Error(`unexpected source ${entry.resolved}`);
  const r = await fetch(entry.resolved);
  if (!r.ok) throw new Error(`${PACKAGES} ${entry.version}: ${r.status}`);
  const bytes = Buffer.from(await r.arrayBuffer());
  const [algorithm, expected] = entry.integrity.split("-");
  if (createHash(algorithm).update(bytes).digest("base64") !== expected)
    throw new Error(`${PACKAGES} ${entry.version}: integrity does not match the lock`);
  untar(bytes, dir, "*/dist/*");
  const { checkModule } = await import(
    pathToFileURL(join(dir, "dist", "runner", "module.js")).href
  );
  return checkModule;
}

const fail = (text) => {
  console.error(text);
  process.exit(1);
};

const wanted = declaredKinds();
const modules = builtModules();
const dir = mkdtempSync(join(tmpdir(), "published-app-"));
let sha, app, checkModule;
try {
  sha = await publishedCommit();
  mkdirSync(join(dir, "app"));
  app = await appAt(sha, join(dir, "app"));
  if (modules.length) {
    mkdirSync(join(dir, "packages"));
    checkModule = await checkModuleOf(app.packages, join(dir, "packages"));
  }
} catch (e) {
  rmSync(dir, { recursive: true, force: true });
  const text = `Published app: cannot read what ${IMAGE} offers: ${e instanceof Error ? e.message : e}`;
  if (process.env.CI) fail(text);
  console.warn(`${text} (skipped outside CI)`);
  process.exit(0);
}

const at = `${IMAGE} (${sha.slice(0, 7)}, ${PACKAGES} ${app.packages.version})`;
const problems = [];
const missing = wanted.filter((k) => !app.kinds.has(k));
if (missing.length) problems.push(`does not know the content kind ${missing.join(", ")}`);
for (const [p, file] of modules) {
  const bytes = readFileSync(file);
  try {
    checkModule(new WebAssembly.Module(bytes), bytes);
  } catch (e) {
    const values = e?.values ? ` ${JSON.stringify(e.values)}` : "";
    problems.push(`cannot run ${p}: ${e?.key ?? e?.message ?? e}${values}`);
  }
}
rmSync(dir, { recursive: true, force: true });
if (problems.length)
  fail(
    `Published app: ${at}\n- ${problems.join("\n- ")}\n` +
      `Merge the CustosHome change first and wait until its image is published, then run this check again.`,
  );
if (!modules.length && process.env.CI) fail("Published app: no built code; run build:code first.");
console.log(
  `Published app: ${at} knows ${wanted.join(", ")}` +
    (modules.length ? ` and runs all ${modules.length} code modules.` : "."),
);
