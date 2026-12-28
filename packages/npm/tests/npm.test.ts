import { readFileSync } from "node:fs";
import { createServer, type Server } from "node:http";
import type { AddressInfo } from "node:net";
import { fileURLToPath } from "node:url";
import {
  PackageRunner,
  type PackageToolHandle,
  memoryLogger,
  memoryStore,
  parseManifestText,
  readCode,
} from "@basis-app/packages";
import { afterAll, beforeAll, describe, expect, it } from "vitest";

/**
 * The npm package in the real runner of @basis-app/packages, against a made-up Nginx Proxy Manager with the paths of
 * its API. Made-up data only. Needs the module: run npm run build:code first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const EMAIL = "custos@home.example";
const PASSWORD = "made-up-password-7";
const TOKEN = "made-up-token-abc";
const SECRET_CONFIG = "proxy_set_header X-Api-Key made-up-config-secret;";

const DAY = 86_400_000;
// Times in the old format of Nginx Proxy Manager ("YYYY-MM-DD HH:MM:SS") and the new one (ISO).
const oldFormat = (ms: number) => new Date(ms).toISOString().slice(0, 19).replace("T", " ");
const soon = Date.now() + 10 * DAY + 3_600_000;
const later = Date.now() + 80 * DAY + 3_600_000;
const past = Date.now() - 5 * DAY;
const date = (ms: number) => new Date(ms).toISOString().slice(0, 10);

const CERTS = [
  {
    id: 1,
    provider: "letsencrypt",
    nice_name: "cloud.home.example",
    domain_names: ["cloud.home.example"],
    expires_on: oldFormat(later),
    meta: {},
  },
  {
    id: 2,
    provider: "letsencrypt",
    nice_name: "",
    domain_names: ["*.home.example", "home.example"],
    expires_on: new Date(soon).toISOString(),
    meta: {},
  },
  {
    id: 3,
    provider: "other",
    nice_name: "old lab",
    domain_names: ["lab.home.example"],
    expires_on: oldFormat(past),
    meta: {},
  },
];
const ACCESS = { id: 4, name: "Family", satisfy_any: true, pass_auth: false, proxy_host_count: 1 };
const PROXIES = [
  {
    id: 10,
    domain_names: ["cloud.home.example"],
    forward_scheme: "http",
    forward_host: "192.0.2.10",
    forward_port: 8080,
    certificate_id: 1,
    certificate: CERTS[0],
    access_list_id: 4,
    access_list: ACCESS,
    ssl_forced: true,
    http2_support: true,
    hsts_enabled: false,
    hsts_subdomains: false,
    allow_websocket_upgrade: true,
    block_exploits: true,
    caching_enabled: false,
    advanced_config: SECRET_CONFIG,
    enabled: true,
    meta: { nginx_online: true, nginx_err: null },
    locations: [
      { path: "/api", forward_scheme: "http", forward_host: "192.0.2.11", forward_port: 3000 },
    ],
  },
  {
    id: 11,
    domain_names: ["custos.home.example"],
    forward_scheme: "http",
    forward_host: "custoshome",
    forward_port: 3000,
    certificate_id: 2,
    certificate: CERTS[1],
    access_list_id: 0,
    access_list: null,
    ssl_forced: false,
    enabled: true,
    advanced_config: "",
    meta: { nginx_online: false, nginx_err: "made-up error: host not found in upstream" },
    locations: [],
  },
  {
    id: 12,
    domain_names: ["media.home.example"],
    forward_scheme: "https",
    forward_host: "192.0.2.12",
    forward_port: 8920,
    certificate_id: 0,
    access_list_id: 0,
    enabled: false,
    advanced_config: "",
    meta: {},
    locations: [],
  },
];
const REDIRECTIONS = [
  {
    id: 20,
    domain_names: ["www.home.example"],
    forward_http_code: 301,
    forward_scheme: "https",
    forward_domain_name: "home.example",
    preserve_path: true,
    certificate_id: 2,
    certificate: CERTS[1],
    ssl_forced: true,
    enabled: true,
    advanced_config: "",
    meta: { nginx_online: true },
  },
];
const DEADS = [
  { id: 30, domain_names: ["gone.home.example"], certificate_id: 0, enabled: true, meta: {} },
];
const STREAMS = [
  {
    id: 40,
    incoming_port: 2222,
    forwarding_host: "192.0.2.10",
    forwarding_port: 22,
    tcp_forwarding: true,
    udp_forwarding: false,
    enabled: true,
    meta: {},
  },
];
const ACCESS_FULL = [
  {
    ...ACCESS,
    items: [{ username: "made-up-user", password: "" }],
    clients: [
      { address: "192.0.2.0/24", directive: "allow" },
      { address: "all", directive: "deny" },
    ],
  },
];

let server: Server;
let base: string;
const asked: string[] = [];
const bodies: string[] = [];
let tools: Map<string, PackageToolHandle>;
let password = PASSWORD;
let proxies: unknown[] = PROXIES;
const answers: string[] = [];

beforeAll(async () => {
  server = createServer((req, res) => {
    asked.push(`${req.method} ${req.url}`);
    const json = (body: unknown, status = 200) => {
      res.writeHead(status, { "content-type": "application/json" });
      res.end(JSON.stringify(body));
    };
    const url = new URL(req.url ?? "/", "http://npm");
    if (req.method === "POST" && url.pathname === "/api/tokens") {
      let body = "";
      req.on("data", (c) => (body += c));
      req.on("end", () => {
        bodies.push(body);
        const { identity, secret } = JSON.parse(body);
        if (identity === EMAIL && secret === PASSWORD)
          return json({ token: TOKEN, expires: "2026-12-14T10:00:00.000Z" });
        json({ error: { code: 401, message: "Invalid email or password" } }, 401);
      });
      return;
    }
    if (req.method !== "GET") return void res.writeHead(405).end();
    if (url.pathname === "/api/")
      return json({ status: "OK", setup: true, version: { major: 2, minor: 12, revision: 6 } });
    if (req.headers.authorization !== `Bearer ${TOKEN}`) return json({ error: {} }, 401);
    const p = url.pathname;
    if (p === "/api/nginx/proxy-hosts") return json(proxies);
    if (p === "/api/nginx/redirection-hosts") return json(REDIRECTIONS);
    if (p === "/api/nginx/dead-hosts") return json(DEADS);
    if (p === "/api/nginx/streams") return json(STREAMS);
    if (p === "/api/nginx/certificates") return json(CERTS);
    if (p === "/api/nginx/access-lists") return json(ACCESS_FULL);
    json({ error: {} }, 404);
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  base = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/npm.wasm`);
  } catch {
    throw new Error("Build the module first: npm run build:code in the registry root");
  }
  const runner = new PackageRunner({
    app,
    accounts: {
      ensure: async (p) => ({ id: `svc-${p.id}` }),
      remove: async () => {},
      paused: async () => false,
      call: async () => ({ status: 403, body: new Uint8Array() }),
    },
    store: memoryStore(),
    logger: memoryLogger(),
    limits: { seconds: 10 },
  });
  runner.useSettings(async () => ({ address: `${base}/`, email: EMAIL, password }));
  await runner.load([
    {
      id: "npm",
      name: "Nginx Proxy Manager",
      version: "0.1.0",
      module,
      code: code!,
      confirmed: [base],
    },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(() => new Promise<void>((done) => server.close(() => done())));

const run = async (name: string, input: Record<string, unknown> = {}) => {
  const result = await tools.get(name)!.run(input);
  answers.push(JSON.stringify(result));
  return (result as { text: string }).text;
};

describe("npm package", () => {
  it("offers six tools, all read-only", () => {
    expect([...tools.keys()].sort()).toEqual([
      "npm.access_lists.list",
      "npm.certificates.list",
      "npm.hosts.get",
      "npm.hosts.list",
      "npm.streams.list",
      "npm.system.info",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
  });

  it("lists hosts of every kind and filters them", async () => {
    const text = await run("npm.hosts.list");
    expect(text).toContain("5 hosts:\n");
    expect(text).toContain(
      "- cloud.home.example: proxy to http://192.0.2.10:8080, https forced (certificate cloud.home.example), access list Family (id 10)\n",
    );
    expect(text).toContain(
      "- custos.home.example: proxy to http://custoshome:3000, https and http (certificate *.home.example), OFFLINE: Nginx refuses it (id 11)\n",
    );
    expect(text).toContain(
      "- media.home.example: proxy to https://192.0.2.12:8920, http only, off (id 12)\n",
    );
    expect(text).toContain(
      "- www.home.example: redirects (301) to https://home.example keeping the path, https forced (certificate *.home.example) (id 20)\n",
    );
    expect(text).toContain("- gone.home.example: answers 404, http only (id 30)\n");
    expect(await run("npm.hosts.list", { kind: "proxy", query: "192.0.2.1" })).toContain(
      "2 hosts:",
    );
    expect(await run("npm.hosts.list", { query: "Nothing" })).toBe("No host fits.");
  });

  it("shows a host without its custom configuration", async () => {
    const text = await run("npm.hosts.get", { host: "Cloud.home.example" });
    expect(text).toContain("Proxy host cloud.home.example (id 10)\nState: on, Nginx online\n");
    expect(text).toContain(
      `Certificate: cloud.home.example (Let's Encrypt), runs out ${date(later)}, in 80 days\n`,
    );
    expect(text).toContain("HTTPS forced: yes; HTTP/2: yes; HSTS: no\n");
    expect(text).toContain("Websockets: yes; block common exploits: yes; cache assets: no\n");
    expect(text).toContain("Access list: Family\n");
    expect(text).toContain("Custom locations (1):\n- /api → http://192.0.2.11:3000\n");
    expect(text).toContain("Custom Nginx configuration: yes (not shown)\n");
    const broken = await run("npm.hosts.get", { host: "11" });
    expect(broken).toContain("OFFLINE: Nginx refuses its configuration\n");
    expect(broken).toContain("Nginx error: made-up error: host not found in upstream\n");
    expect(broken).toContain(`runs out ${date(soon)}, in 10 days: SOON`);
    expect(broken).toContain("Access list: none, open to everyone who reaches it\n");
    expect(await run("npm.hosts.get", { host: "www.home" })).toContain(
      "Redirects with 301 to https://home.example, keeping the path\n",
    );
    expect(await run("npm.hosts.get", { host: "garage.example" })).toBe(
      "No host with that domain or id. hosts.list shows them.",
    );
  });

  it("lists streams, certificates and access lists", async () => {
    expect(await run("npm.streams.list")).toBe("1 stream:\n- port 2222 (TCP) → 192.0.2.10:22\n");
    const certs = await run("npm.certificates.list");
    expect(certs).toBe(
      "3 certificates, soonest to run out first:\n" +
        `- old lab (own certificate; lab.home.example): RAN OUT on ${date(past)}; not used (id 3)\n` +
        `- *.home.example (Let's Encrypt; *.home.example, home.example): runs out ${date(soon)}, in 10 days: SOON; used by 2 hosts (id 2)\n` +
        `- cloud.home.example (Let's Encrypt; cloud.home.example): runs out ${date(later)}, in 80 days; used by 1 host (id 1)\n`,
    );
    const access = await run("npm.access_lists.list");
    expect(access).toBe(
      "1 access list:\n- Family: 1 user with password, addresses allow 192.0.2.0/24, deny all; one of both must fit; used by 1 host\n",
    );
    expect(access).not.toContain("made-up-user");
  });

  it("gives an overview", async () => {
    expect(await run("npm.system.info")).toBe(
      "Nginx Proxy Manager 2.12.6, healthy.\n" +
        "Proxy hosts: 3, 1 off, 1 OFFLINE\nRedirections: 1\n404 hosts: 1\nStreams: 1\n" +
        "Certificates: 3, 1 RAN OUT, 1 run out within 30 days\n" +
        `Next to run out: *.home.example, runs out ${date(soon)}, in 10 days: SOON\n`,
    );
  });

  it("only reads after signing in, and never shows secrets", async () => {
    expect(asked.every((a) => a.startsWith("GET /api/") || a === "POST /api/tokens")).toBe(true);
    expect(bodies.every((b) => JSON.parse(b).identity === EMAIL)).toBe(true);
    const all = answers.join("\n");
    for (const secret of [PASSWORD, TOKEN, "made-up-config-secret"])
      expect(all).not.toContain(secret);
  });

  it("shortens a very long list, but never drops it", async () => {
    const many = (length: number) =>
      Array.from({ length: 1200 }, (_, i) => ({
        id: 1,
        domain_names: ["h".repeat(i === 0 ? length : 20)],
        forward_host: "a",
        forward_port: 1,
        enabled: true,
      }));
    for (const length of [20, 30, 40, 50, 60]) {
      proxies = many(length);
      const text = await run("npm.hosts.list", { kind: "proxy" });
      expect(text).toMatch(/^1200 hosts:\n- h/);
      expect(text).toMatch(/\n… \(shortened\)$/);
      expect(text.length).toBeGreaterThan(59_000);
    }
    proxies = PROXIES;
  });

  it("explains a wrong password", async () => {
    password = "wrong";
    expect(await run("npm.system.info")).toBe(
      "Nginx Proxy Manager does not accept the e-mail address or password (401). Check them under Settings of the package.",
    );
    password = PASSWORD;
  });
});
