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
 * The netcup_ccp package in the real runner of @basis-app/packages, against a made-up netcup-ccp panel with the
 * paths and answers of its API (github.com/motom001/netcup-ccp, src/shared/types.ts). Made-up data only: the
 * demo accounts' customer numbers, example.* domains and documentation addresses. Needs the module: run
 * code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const TOKEN = "made-up-read-token-0123456789";

const ACCOUNTS = [
  {
    id: "private",
    name: "Private",
    customerNumber: "10001",
    source: "env",
    restApiKey: "••••3f9a",
    apiKey: "••••a1b2",
    apiPassword: true,
    scp: true,
    fixedDomains: [],
    domains: [],
  },
  {
    id: "family",
    name: "Family",
    customerNumber: "",
    source: "stored",
    restApiKey: "••••77cd",
    apiKey: null,
    apiPassword: false,
    scp: false,
    fixedDomains: [],
    domains: ["example.com"],
  },
];
const DOMAINS: Record<string, string[]> = {
  private: ["example.net", "example.org"],
  family: ["example.com"],
};
const ZONE = {
  zone: {
    name: "example.org",
    ttl: "86400",
    serial: "2026121301",
    refresh: "28800",
    retry: "7200",
    expire: "1209600",
    dnssec: true,
    api: "ccp",
  },
  records: [
    { id: "1", hostname: "@", type: "A", priority: "0", destination: "192.0.2.10", state: "yes" },
    { id: "2", hostname: "www", type: "CNAME", priority: "0", destination: "@", state: "yes" },
    {
      id: "3",
      hostname: "@",
      type: "MX",
      priority: "10",
      destination: "mx.example.org",
      state: "yes",
    },
    {
      id: "4",
      hostname: "@",
      type: "AAAA",
      priority: "",
      destination: "2001:db8::10",
      state: "unknown",
    },
  ],
};
const at = "2026-12-13T09:15:00.000Z";
const answer = (name: string, match: boolean) => ({
  name,
  address: "198.51.100.53",
  match,
  values: [],
  error: null,
  ttl: 300,
});
const STATUS = {
  checkedAt: at,
  serial: "2026121301",
  nameservers: [
    { name: "root-dns.netcup.net", address: "198.51.100.1", serial: 2026121301 },
    { name: "second-dns.netcup.net", address: "198.51.100.2", serial: null },
  ],
  resolvers: [{ name: "Google", address: "8.8.8.8" }],
  changedAt: "2026-12-13T09:10:00.000Z",
  latestEverywhere: "2026-12-14T09:10:00.000Z",
  sets: [
    {
      hostname: "@",
      type: "A",
      expected: ["192.0.2.10"],
      changed: true,
      checked: true,
      stage: "nameservers",
      nameservers: [answer("root-dns.netcup.net", true)],
      resolvers: [answer("Google", false)],
    },
    {
      hostname: "www",
      type: "CNAME",
      expected: ["example.org."],
      changed: false,
      checked: true,
      stage: "global",
      nameservers: [],
      resolvers: [],
    },
    {
      hostname: "_sip._tcp",
      type: "NAPTR",
      expected: ["…"],
      changed: false,
      checked: false,
      stage: "saved",
      nameservers: [],
      resolvers: [],
    },
  ],
};
const MAIL = {
  checkedAt: at,
  resolver: "8.8.8.8",
  findings: [
    { check: "mx", tone: "good", key: "mail.mx.ok", values: ["10 mx.example.org"] },
    { check: "spf", tone: "warn", key: "mail.spf.soft", values: ["v=spf1 mx ~all"] },
    { check: "dkim", tone: "bad", key: "mail.dkim.none", values: ["default", "mail"] },
    { check: "dmarc", tone: "good", key: "mail.dmarc.ok", values: ["v=DMARC1; p=reject"] },
    { check: "dnssec", tone: "good", key: "mail.dnssec.on", values: [] },
  ],
};
const SERVERS = {
  connected: true,
  servers: [
    {
      id: "1",
      name: "v2202612000001",
      nickname: "web",
      hostname: "web.example.org",
      state: "running",
      stateRaw: "RUNNING",
      product: "VPS 1000 G12",
      location: "Nuremberg",
      ipv4: ["192.0.2.10"],
      ipv6: ["2001:db8::10"],
      cores: 4,
      memoryGiB: 8,
      diskGiB: 256,
      uptimeSeconds: 864000,
      rescue: false,
      disabled: false,
      throttled: false,
    },
    {
      id: "2",
      name: "v2202612000002",
      nickname: "",
      hostname: "",
      state: "stopped",
      stateRaw: "SHUTOFF",
      product: "RS 2000 G12",
      location: "Vienna",
      ipv4: ["192.0.2.20"],
      ipv6: [],
      cores: 8,
      memoryGiB: 16,
      diskGiB: 512,
      uptimeSeconds: null,
      rescue: true,
      disabled: false,
      throttled: false,
    },
  ],
};
const site = (url: string, tone: string, status: number | null, daysLeft: number | null) => ({
  url,
  checkedAt: at,
  tone,
  key: "x",
  values: {},
  status,
  ms: status ? 120 : null,
  redirect: null,
  error: status ? null : "ECONNREFUSED",
  tls:
    daysLeft === null
      ? null
      : { validTo: "2027-01-05T00:00:00.000Z", issuer: "R11", problem: null },
  daysLeft,
  since: at,
});
const SITES: Record<string, unknown> = {
  private: { fixed: [], sites: [], results: [], everyMinutes: 15 },
  family: {
    fixed: [],
    sites: ["https://example.com/", "https://shop.example.com/"],
    results: [
      site("https://example.com/", "warn", 200, 10),
      site("https://shop.example.com/", "bad", null, null),
    ],
    everyMinutes: 15,
  },
};
const CONTAINER = {
  version: "0.1.0",
  dataDir: "/data",
  dataDirProblem: null,
  loginRequired: true,
  demo: false,
  accountsFromEnv: 1,
  accountsStored: 1,
};

let server: Server;
let panel: string;
const asked: string[] = [];
let tools: Map<string, PackageToolHandle>;
let token = TOKEN;
let limited = false;
const answers: string[] = [];

beforeAll(async () => {
  server = createServer((req, res) => {
    asked.push(`${req.method} ${req.url}`);
    const json = (body: unknown, status = 200) => {
      res.writeHead(status, { "content-type": "application/json" });
      res.end(JSON.stringify(body));
    };
    if (req.headers.authorization !== `Bearer ${TOKEN}`) return json({ error: "error.token" }, 401);
    if (req.method !== "GET") return json({ error: "error.tokenReadOnly" }, 403);
    if (limited) return json({ error: "error.rateLimited", own: 0, seconds: 60 }, 429);
    const path = new URL(req.url ?? "/", "http://panel").pathname;
    const parts = path.split("/").slice(2).map(decodeURIComponent);
    if (path === "/api/netcup-accounts") return json(ACCOUNTS);
    if (path === "/api/container") return json(CONTAINER);
    if (parts[0] === "dns" && parts.length === 2 && DOMAINS[parts[1]!])
      return json({ domains: DOMAINS[parts[1]!] });
    if (parts[0] === "dns" && parts[1] === "private" && parts[2] === "example.org") {
      if (parts.length === 3) return json(ZONE);
      if (parts[3] === "status") return json(STATUS);
      if (parts[3] === "mail") return json(MAIL);
    }
    if (parts[0] === "dns" && parts[1] === "family" && parts[2] === "example.com")
      return json({ error: "error.keys" }, 400);
    if (parts[0] === "servers" && parts[1] === "private") return json(SERVERS);
    if (parts[0] === "sites" && parts.length === 2 && SITES[parts[1]!])
      return json(SITES[parts[1]!]);
    json({ error: "error.notFound" }, 404);
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  panel = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/netcup_ccp.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/netcup_ccp");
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
  runner.useSettings(async () => ({ address: `${panel}/`, read_token: token }));
  await runner.load([
    {
      id: "netcup_ccp",
      name: "netcup CCP",
      version: "0.1.0",
      module,
      code: code!,
      confirmed: [panel],
    },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(() => new Promise<void>((done) => server.close(() => done())));

const call = async (name: string, input: Record<string, unknown> = {}) => {
  const result = await tools.get(name)!.run(input);
  answers.push(JSON.stringify(result));
  return result as { text: string; data?: unknown };
};
const run = async (name: string, input: Record<string, unknown> = {}) =>
  (await call(name, input)).text;

describe("netcup_ccp package", () => {
  it("offers eight tools, all read-only", () => {
    expect([...tools.keys()].sort()).toEqual([
      "netcup_ccp.accounts.list",
      "netcup_ccp.dns.records",
      "netcup_ccp.dns.status",
      "netcup_ccp.domains.list",
      "netcup_ccp.mail.check",
      "netcup_ccp.servers.list",
      "netcup_ccp.sites.list",
      "netcup_ccp.system.info",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
  });

  it("lists the customer accounts", async () => {
    const { text, data } = await call("netcup_ccp.accounts.list");
    expect(text).toBe(
      "2 customer accounts:\n" +
        "- Private (id private, customer number 10001, from the environment): REST API and legacy API, servers connected\n" +
        "- Family (id family, set up in the panel): REST API, servers not connected, 1 domain named in the panel\n",
    );
    expect(data).toMatchObject({
      accounts: [
        { id: "private", customer_number: "10001", rest_api: true, legacy_api: true },
        { id: "family", customer_number: null, servers_connected: false },
      ],
    });
  });

  it("lists domains of all accounts or of one", async () => {
    const all = await call("netcup_ccp.domains.list");
    expect(all.text).toBe(
      "Private (private): 2 domains\n- example.net\n- example.org\nFamily (family): 1 domain\n- example.com\n",
    );
    expect(all.data).toMatchObject({ total: 3 });
    expect(await run("netcup_ccp.domains.list", { account: "family" })).toBe(
      "Family (family): 1 domain\n- example.com\n",
    );
    expect(await run("netcup_ccp.domains.list", { account: "work" })).toBe(
      "No customer account with that id or name. accounts.list shows them.",
    );
  });

  it("shows the DNS records of a domain, found in its account, and filters", async () => {
    const { text, data } = await call("netcup_ccp.dns.records", { domain: "Example.org." });
    expect(text).toContain(
      "example.org (account Private), from the legacy CCP API: TTL 86400 s, serial 2026121301, DNSSEC on.",
    );
    expect(text).toContain("- @ A 192.0.2.10\n");
    expect(text).toContain("- @ MX 10 mx.example.org\n");
    expect(text).toContain("- @ AAAA 2001:db8::10 [unknown]\n");
    expect(data).toMatchObject({
      domain: "example.org",
      account: "private",
      dnssec: true,
      records: expect.arrayContaining([
        { host: "@", type: "MX", priority: "10", value: "mx.example.org", ttl: null, state: "yes" },
      ]),
    });
    expect(await run("netcup_ccp.dns.records", { domain: "example.org", type: "cname" })).toContain(
      "- www CNAME @\n(1 of 4 records)",
    );
    expect(await run("netcup_ccp.dns.records", { domain: "example.org", host: "mail" })).toContain(
      "No record fits.",
    );
  });

  it("explains unknown domains, bad names and missing keys", async () => {
    expect(await run("netcup_ccp.dns.records", { domain: "example.info" })).toBe(
      "No customer account has that domain. domains.list shows the domains.",
    );
    expect(await run("netcup_ccp.dns.records", { domain: "example.org", account: "Family" })).toBe(
      "That customer account has no such domain. domains.list shows the domains.",
    );
    expect(await run("netcup_ccp.dns.records", { domain: "../../container" })).toBe(
      "That is not a domain name such as example.org.",
    );
    expect(await run("netcup_ccp.dns.records", { domain: "example.com" })).toBe(
      "The customer account has no API key that can read this domain's DNS.",
    );
  });

  it("tells where a DNS change has arrived", async () => {
    const { text, data } = await call("netcup_ccp.dns.status", { domain: "example.org" });
    expect(text).toBe(
      "Publication of example.org, checked 2026-12-13T09:15:00.000Z: 1 record set seen worldwide, 1 only on netcup's name servers, 1 of a type not checked.\n" +
        "Last change from the panel: 2026-12-13T09:10:00.000Z; in every cache at the latest 2026-12-14T09:10:00.000Z.\n" +
        "Name servers: root-dns.netcup.net (serial 2026121301) second-dns.netcup.net (serial no answer); netcup's serial 2026121301.\n" +
        "- @ A: on netcup's name servers, not seen worldwide yet (changed last)\n",
    );
    expect(data).toMatchObject({
      sets: [
        { host: "@", type: "A", stage: "nameservers", changed: true },
        { host: "www", stage: "global" },
        { host: "_sip._tcp", stage: null },
      ],
    });
  });

  it("checks the mail settings of a domain", async () => {
    const text = await run("netcup_ccp.mail.check", { domain: "example.org" });
    expect(text).toContain("- SPF: warning (mail.spf.soft): v=spf1 mx ~all\n");
    expect(text).toContain("- DKIM: problem (mail.dkim.none): default; mail\n");
    expect(text).toContain("- DNSSEC: fine (mail.dnssec.on)\n");
  });

  it("lists servers, and says which accounts are not connected", async () => {
    const { text, data } = await call("netcup_ccp.servers.list");
    expect(text).toBe(
      "2 servers, 1 running:\n" +
        "- web (v2202612000001) (VPS 1000 G12, Private): running for 10 days; 4 cores, 8 GiB memory, 256 GiB disk; 192.0.2.10\n" +
        "- v2202612000002 (RS 2000 G12, Private): stopped; 8 cores, 16 GiB memory, 512 GiB disk; 192.0.2.20; rescue system on\n" +
        "Family: not connected to netcup's Server Control Panel (connect it in the panel).\n",
    );
    expect(data).toMatchObject({
      running: 1,
      servers: [
        { nickname: "web", uptime_seconds: 864000 },
        { rescue: true, uptime_seconds: null },
      ],
    });
    expect(await run("netcup_ccp.servers.list", { query: "WEB" })).toContain(
      "1 server, 1 running:",
    );
    expect(asked.filter((a) => a.startsWith("GET /api/servers/"))).not.toContain(
      "GET /api/servers/family",
    );
  });

  it("checks the watched websites", async () => {
    expect(await run("netcup_ccp.sites.list")).toBe(
      "2 websites, 1 with a problem, 1 with a warning:\n" +
        "- https://example.com/ (Family): warning, HTTP 200 in 120 ms, certificate until 2027-01-05 (10 days left), since 2026-12-13T09:15:00.000Z\n" +
        "- https://shop.example.com/ (Family): problem, no answer (ECONNREFUSED), since 2026-12-13T09:15:00.000Z\n",
    );
    expect(await run("netcup_ccp.sites.list", { account: "private" })).toBe(
      "No website is watched. Add them in the panel under Checks.\n",
    );
  });

  it("gives an overview of the panel", async () => {
    expect(await run("netcup_ccp.system.info")).toBe(
      "netcup-ccp 0.1.0, reachable.\nCustomer accounts: 1 from the environment, 1 set up in the panel.\nSign-in: on.\nData: /data.\n",
    );
  });

  it("only reads the paths of the read token, and never shows the token", async () => {
    const allowed = [
      /^GET \/api\/(netcup-accounts|container)$/u,
      /^GET \/api\/(dns|servers|sites)\/[^/]+$/u,
      /^GET \/api\/dns\/[^/]+\/[^/]+(\/status|\/mail)?$/u,
    ];
    expect(asked.every((a) => allowed.some((p) => p.test(a)))).toBe(true);
    expect(answers.join("\n")).not.toContain(TOKEN);
  });

  it("explains a wrong token and netcup's request limit", async () => {
    token = "made-up-wrong-token-0123456789";
    expect(await run("netcup_ccp.system.info")).toBe(
      "The panel does not accept the read token (401). It must be the READ_TOKEN of netcup-ccp; check it under Settings of the package.",
    );
    token = TOKEN;
    limited = true;
    expect(await run("netcup_ccp.accounts.list")).toBe(
      "netcup's request limit is reached for this customer account; the panel waits a minute. Ask again later.",
    );
    limited = false;
  });
});
