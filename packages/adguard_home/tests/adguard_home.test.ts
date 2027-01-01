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
import { serviceProblems } from "../../../scripts/service.ts";
import { afterAll, beforeAll, describe, expect, it } from "vitest";

/**
 * The adguard_home package in the real runner of @basis-app/packages, against a made-up AdGuard Home with the paths
 * of its HTTP API. Made-up data only. Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const USER = "custos";
const PASSWORD = "made-up-pässword:42";
const BASIC = `Basic ${Buffer.from(`${USER}:${PASSWORD}`).toString("base64")}`;

const STATUS = {
  version: "v0.107.99",
  running: true,
  protection_enabled: true,
  protection_disabled_duration: 0,
  dns_addresses: ["192.0.2.2", "127.0.0.1"],
  dns_port: 53,
  http_port: 3000,
  language: "en",
  start_time: Date.parse("2026-12-01T08:00:00Z"),
};
const FILTERING = {
  enabled: true,
  interval: 24,
  filters: [
    {
      id: 1,
      name: "AdGuard DNS filter",
      enabled: true,
      rules_count: 61234,
      url: "https://example.org/filter.txt",
      last_updated: "2026-12-13T06:00:00+01:00",
    },
    {
      id: 2,
      name: "Made-up tracker list",
      enabled: false,
      rules_count: 1000,
      url: "https://example.org/trackers.txt",
    },
  ],
  whitelist_filters: [],
  user_rules: ["! my own rules", "@@||shop.example^", "||ads.example.net^", ""],
};
const STATS = {
  time_units: "hours",
  num_dns_queries: 12345,
  num_blocked_filtering: 1234,
  num_replaced_safebrowsing: 2,
  num_replaced_parental: 0,
  num_replaced_safesearch: 0,
  avg_processing_time: 0.0123,
  dns_queries: Array(24).fill(1),
  top_queried_domains: [{ "cloud.example.com": 2000 }, { "time.example.org": 900 }],
  top_blocked_domains: [{ "ads.example.net": 700 }],
  top_clients: [{ "192.0.2.20": 5000 }, { "192.0.2.31": 10 }, { "198.51.100.7": 3 }],
  top_upstreams_responses: [{ "tls://dns.example": 9000 }],
  top_upstreams_avg_time: [{ "tls://dns.example": 0.021 }],
};
const CLIENTS = {
  clients: [
    {
      name: "Laptop",
      ids: ["192.0.2.20", "aa:bb:cc:00:11:22"],
      tags: ["device_laptop"],
      use_global_settings: true,
      use_global_blocked_services: true,
      blocked_services: [],
      upstreams: [],
    },
    {
      name: "Kids tablet",
      ids: ["192.0.2.40"],
      use_global_settings: false,
      filtering_enabled: true,
      safebrowsing_enabled: true,
      parental_enabled: true,
      use_global_blocked_services: false,
      blocked_services: ["tiktok", "youtube"],
      upstreams: [],
    },
    {
      name: "Guest network",
      ids: ["198.51.100.0/24"],
      use_global_settings: true,
      use_global_blocked_services: true,
      blocked_services: [],
      upstreams: ["https://dns.example/dns-query/secret-client-id"],
    },
  ],
  auto_clients: [{ ip: "192.0.2.31", name: "printer.lan", source: "rdns", whois_info: {} }],
};
const QUERYLOG = {
  oldest: "2026-12-13T09:00:00+01:00",
  data: [
    {
      time: "2026-12-13T10:15:02.123+01:00",
      client: "192.0.2.20",
      client_info: { name: "Laptop" },
      question: { name: "ads.example.net", type: "A", class: "IN" },
      reason: "FilteredBlackList",
      rules: [{ text: "||ads.example.net^", filter_list_id: 0 }],
      status: "NOERROR",
      answer: [{ type: "A", value: "0.0.0.0", ttl: 10 }],
      upstream: "",
      client_proto: "",
      elapsedMs: "0.4",
    },
    {
      time: "2026-12-13T10:14:00.000+01:00",
      client: "192.0.2.31",
      question: { name: "time.example.org", type: "AAAA", class: "IN" },
      reason: "NotFilteredNotFound",
      status: "NOERROR",
      answer: [{ type: "AAAA", value: "2001:db8::5", ttl: 300 }],
      upstream: "tls://dns.example",
      client_proto: "doh",
      client_id: "phone",
      cached: true,
      answer_dnssec: true,
      elapsedMs: "12.6",
    },
  ],
};

let server: Server;
let base: string;
const asked: string[] = [];
let tools: Map<string, PackageToolHandle>;
let password = PASSWORD;
let addressSetting = "";
/** Fields of the status that a test changes. */
let status: Record<string, unknown> = {};
const answers: string[] = [];

/** An AdGuard Home before 0.107.77: it leaves out the filter `reason`. */
let oldQuerylog = false;

beforeAll(async () => {
  server = createServer((req, res) => {
    asked.push(`${req.method} ${req.url}`);
    const json = (body: unknown) => {
      res.setHeader("content-type", "application/json");
      res.end(JSON.stringify(body));
    };
    if (req.headers.authorization !== BASIC) return void res.writeHead(401).end("Forbidden");
    if (req.method !== "GET") return void res.writeHead(405).end();
    const url = new URL(req.url ?? "/", "http://agh");
    const p = url.pathname;
    if (p === "/control/status") return json({ ...STATUS, ...status });
    if (p === "/control/filtering/status") return json(FILTERING);
    if (p === "/control/safebrowsing/status") return json({ enabled: true });
    if (p === "/control/parental/status") return json({ enabled: false });
    if (p === "/control/safesearch/status") return json({ enabled: false });
    if (p === "/control/stats") return json(STATS);
    if (p === "/control/clients") return json(CLIENTS);
    if (p === "/control/dhcp/status")
      return json({
        enabled: true,
        leases: [
          { mac: "00:17:88:00:00:01", ip: "192.0.2.50", hostname: "hue-bridge", expires: "" },
        ],
        static_leases: [{ mac: "not-a-mac", ip: "192.0.2.51", hostname: "odd" }],
      });
    if (p === "/control/blocked_services/get") return json({ ids: ["tiktok"], schedule: {} });
    if (p === "/control/rewrite/list")
      return json([
        { domain: "custos.home.example", answer: "192.0.2.5", enabled: true },
        { domain: "old.home.example", answer: "192.0.2.6", enabled: false },
      ]);
    if (p === "/control/querylog") {
      const search = url.searchParams.get("search");
      const reasons = url.searchParams.getAll("reason");
      const status = url.searchParams.get("response_status");
      if (search === "many")
        return json({
          oldest: QUERYLOG.oldest,
          data: Array.from({ length: 200 }, (_, i) => ({
            ...QUERYLOG.data[1],
            question: {
              name: `host-${i}.${"long-label.".repeat(12)}example.org`,
              type: "A",
              class: "IN",
            },
            rules: [
              { text: `||host-${i}.${"long-label.".repeat(12)}example.org^`, filter_list_id: 1 },
            ],
            reason: "FilteredBlackList",
          })),
        });
      let data: unknown[] = QUERYLOG.data;
      if (search) data = QUERYLOG.data.filter((q) => q.question.name.includes(search));
      if (reasons.length && !oldQuerylog)
        data = QUERYLOG.data.filter((q) => reasons.includes(q.reason));
      if (status === "blocked") data = QUERYLOG.data.filter((q) => q.reason.startsWith("Filtered"));
      return json({ ...QUERYLOG, data });
    }
    if (p === "/control/filtering/check_host") {
      const name = url.searchParams.get("name");
      if (name === "ads.example.net")
        return json({
          reason: "FilteredBlackList",
          rules: [{ text: "||ads.example.net^", filter_list_id: 1 }],
        });
      if (name === "custos.home.example")
        return json({ reason: "Rewrite", rules: [], ip_addrs: ["192.0.2.5"] });
      return json({ reason: "NotFilteredNotFound", rules: [] });
    }
    res.writeHead(404).end("Not found");
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  base = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/adguard_home.wasm`);
  } catch {
    throw new Error(
      "Build the module first: WASI_SDK=… bash code/build.sh in packages/adguard_home",
    );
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
  runner.useSettings(async () => ({
    address: addressSetting || `${base}/`,
    username: USER,
    password,
  }));
  await runner.load([
    {
      id: "adguard_home",
      name: "AdGuard Home",
      version: "0.1.0",
      module,
      code: code!,
      confirmed: [base],
    },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(() => new Promise<void>((done) => server.close(() => done())));

type Answer = { text: string; data: Record<string, unknown> };
const call = async (name: string, input: Record<string, unknown> = {}) => {
  const result = (await tools.get(name)!.run(input)) as Answer;
  answers.push(JSON.stringify(result));
  return result;
};
const run = async (name: string, input: Record<string, unknown> = {}) =>
  (await call(name, input)).text;

describe("adguard_home package", () => {
  it("offers ten tools, all read-only", () => {
    expect([...tools.keys()].sort()).toEqual([
      "adguard_home.clients.list",
      "adguard_home.discovery.findings",
      "adguard_home.domains.check",
      "adguard_home.filters.list",
      "adguard_home.querylog.list",
      "adguard_home.rewrites.list",
      "adguard_home.service.items",
      "adguard_home.service.sensors",
      "adguard_home.stats.get",
      "adguard_home.system.info",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
  });

  it("says how it is doing and what it measured, in service 1", async () => {
    const items = async () => {
      const r = await call("adguard_home.service.items");
      expect(serviceProblems("items", r.data, "adguard_home")).toEqual([]);
      return r.data.items;
    };
    const server = {
      id: "adguard_home:server",
      name: "AdGuard Home",
      kind: "app",
      version: "v0.107.99",
      lookup: { from: "github", repo: "AdguardTeam/AdGuardHome" },
    };
    expect(await items()).toEqual([{ ...server, status: "ok", reasons: [] }]);
    status = { protection_enabled: false, protection_disabled_duration: 600_000 };
    expect(await items()).toEqual([
      {
        ...server,
        status: "degraded",
        reasons: [{ id: "protection_off", detail: "for another 10 minutes" }],
      },
    ]);
    status = { running: false };
    expect(await items()).toEqual([
      { ...server, status: "down", reasons: [{ id: "not_running" }] },
    ]);
    status = {};

    const sensors = await call("adguard_home.service.sensors");
    expect(serviceProblems("sensors", sensors.data)).toEqual([]);
    const values = sensors.data.sensors as Array<{ id: string; value: number; unit: string }>;
    expect(values.map((s) => [s.id, Math.round(s.value * 10) / 10, s.unit])).toEqual([
      ["adguard_home:queries", 12345, null],
      ["adguard_home:blocked", 10, "%"],
      ["adguard_home:answer_time", 12.3, "ms"],
    ]);
  });

  it("says that the sign-in is refused, instead of guessing", async () => {
    password = "wrong";
    try {
      const r = await call("adguard_home.service.items");
      expect(serviceProblems("items", r.data, "adguard_home")).toEqual([]);
      expect(r).toMatchObject({
        failed: true,
        data: { items: [{ status: "unknown", reasons: [{ id: "access_denied" }] }] },
      });
      expect(await call("adguard_home.service.sensors")).toMatchObject({
        failed: true,
        data: { sensors: [] },
      });
    } finally {
      password = PASSWORD;
    }
  });

  it("names the address for the browser only when a person can surely open it", async () => {
    // CustosHome lets the package reach none of these, so each answer comes at once.
    const named = async (address: string) => {
      addressSetting = address;
      const answers = [];
      for (const question of ["items", "sensors"] as const) {
        const { data } = await call(`adguard_home.service.${question}`);
        expect(serviceProblems(question, data)).toEqual([]);
        answers.push(data.address);
      }
      expect(answers[0]).toBe(answers[1]);
      return answers[0];
    };
    try {
      for (const good of [
        "https://dns.example.org",
        "http://192.168.1.2:3000",
        "http://172.16.0.2",
        "http://adguard.local:3000",
      ])
        expect(await named(good)).toBe(good);
      expect(await named("https://dns.example.org/")).toBe("https://dns.example.org");
      for (const inside of [
        "http://adguard:3000",
        "http://localhost:3000",
        "http://127.0.0.1:3000",
        "http://172.18.0.5:3000",
        "http://host.docker.internal:3000",
        "http://HOST.docker.INTERNAL:3000",
        "http://me:secret@dns.example.org",
      ])
        expect(await named(inside), inside).toBeUndefined();
    } finally {
      addressSetting = "";
    }
  });

  it("gives MAC addresses of DHCP leases and clients set up as findings for the page Found", async () => {
    const r = (await tools.get("adguard_home.discovery.findings")!.run({})) as {
      text: string;
      data: { findings: unknown[] };
    };
    expect(r.text).toBe("2 MAC addresses: 1 from DHCP leases, 1 from clients set up.");
    expect(r.data.findings).toEqual([
      {
        type: "mac",
        value: "00:17:88:00:00:01",
        host: "192.0.2.50",
        source: "AdGuard Home DHCP hue-bridge",
      },
      {
        type: "mac",
        value: "aa:bb:cc:00:11:22",
        host: "192.0.2.20",
        source: "AdGuard Home client Laptop",
      },
    ]);
  });

  it("gives an overview", async () => {
    const text = await run("adguard_home.system.info");
    expect(text).toContain("AdGuard Home v0.107.99, running, protection on.\n");
    expect(text).toContain("DNS on 192.0.2.2, 127.0.0.1, port 53.\n");
    expect(text).toContain("Running since 2026-12-01");
    expect(text).toContain("Filtering on: 1 of 2 blocklists on, 61,234 rules, 2 own rules.\n");
    expect(text).toContain("Safe browsing on, parental control off, safe search off.\n");
  });

  it("reads the statistics with client names", async () => {
    const text = await run("adguard_home.stats.get");
    expect(text).toContain(
      "Last 24 hours: 12,345 queries, 1,234 blocked by filters (10.0%), 2 by safe browsing. Average answer time 12 ms.\n",
    );
    expect(text).toContain(
      "Most asked domains:\n- cloud.example.com: 2,000\n- time.example.org: 900\n",
    );
    expect(text).toContain("Most blocked domains:\n- ads.example.net: 700\n");
    expect(text).toContain(
      "Most active clients:\n- Laptop (192.0.2.20): 5,000\n- printer.lan (192.0.2.31): 10\n- Guest network (198.51.100.7): 3\n",
    );
    expect(text).toContain("Average time per upstream:\n- tls://dns.example: 21 ms\n");
  });

  it("reads the query log and filters it", async () => {
    const all = await run("adguard_home.querylog.list");
    expect(all).toContain("2 queries, newest first:\n");
    expect(all).toContain(
      '- 2026-12-13 10:15:02 Laptop (192.0.2.20) asked ads.example.net (A): blocked by rule "||ads.example.net^" (own rules), 0 ms\n',
    );
    expect(all).toContain(
      "- 2026-12-13 10:14:00 192.0.2.31 asked time.example.org (AAAA): answered, from cache, 13 ms\n",
    );
    expect(asked).toContain("GET /control/querylog?limit=30");
    const blocked = await run("adguard_home.querylog.list", { status: "blocked", limit: 5 });
    expect(blocked).toContain("1 query, newest first:");
    expect(asked).toContain(
      "GET /control/querylog?limit=5&reason=FilteredBlackList&reason=FilteredBlockedService",
    );
    expect(asked.some((a) => a.includes("response_status"))).toBe(false);
    expect(await run("adguard_home.querylog.list", { status: "rewritten" })).toBe("No query fits.");
    expect(await run("adguard_home.querylog.list", { search: "nothing here&x=1" })).toBe(
      "No query fits.",
    );
    expect(asked).toContain("GET /control/querylog?limit=30&search=nothing%20here%26x%3D1");
  });

  it("filters the query log of an AdGuard Home that does not know reasons yet", async () => {
    oldQuerylog = true;
    try {
      const blocked = await run("adguard_home.querylog.list", { status: "blocked", limit: 7 });
      expect(blocked).toContain("1 query, newest first:");
      expect(asked).toContain("GET /control/querylog?limit=7&response_status=blocked");
    } finally {
      oldQuerylog = false;
    }
  });

  it("checks a domain and names the rule and list", async () => {
    expect(await run("adguard_home.domains.check", { domain: "ads.example.net" })).toBe(
      'ads.example.net is blocked by rule "||ads.example.net^" (list AdGuard DNS filter).\n',
    );
    expect(await run("adguard_home.domains.check", { domain: "custos.home.example" })).toBe(
      "custos.home.example is rewritten, to 192.0.2.5.\n",
    );
    expect(
      await run("adguard_home.domains.check", { domain: "example.org", client: "192.0.2.40" }),
    ).toBe("example.org for 192.0.2.40 is not blocked: no rule applies.\n");
    expect(asked).toContain("GET /control/filtering/check_host?name=example.org&client=192.0.2.40");
  });

  it("lists filter lists, own rules and blocked services", async () => {
    const text = await run("adguard_home.filters.list");
    expect(text).toContain("Filtering on, lists updated every 24 hours.\n");
    expect(text).toContain(
      "- AdGuard DNS filter: on, 61,234 rules, updated 2026-12-13 (id 1)\n- Made-up tracker list: off, 1,000 rules (id 2)\n",
    );
    expect(text).toContain("Allowlists (0, 0 on):\n- none\n");
    expect(text).toContain("Own rules (2):\n- @@||shop.example^\n- ||ads.example.net^\n");
    expect(text).toContain("Blocked services: tiktok\n");
  });

  it("lists clients and rewrites", async () => {
    const clients = await run("adguard_home.clients.list");
    expect(clients).toContain(
      "3 clients set up:\n- Laptop: 192.0.2.20, aa:bb:cc:00:11:22; tags device_laptop; global settings\n",
    );
    expect(clients).toContain(
      "- Kids tablet: 192.0.2.40; own settings: filtering on, safe browsing on, parental control on; blocks tiktok, youtube\n",
    );
    expect(clients).toContain(
      "1 more seen by AdGuard Home:\n- 192.0.2.31 printer.lan (from rdns)\n",
    );
    expect(await run("adguard_home.rewrites.list")).toBe(
      "2 DNS rewrites:\n- custos.home.example → 192.0.2.5\n- old.home.example → 192.0.2.6 (off)\n",
    );
  });

  it("gives the overview as data", async () => {
    const { data } = await call("adguard_home.system.info");
    expect(data).toMatchObject({
      version: "v0.107.99",
      running: true,
      protection: { enabled: true },
      dns: { addresses: ["192.0.2.2", "127.0.0.1"], port: 53 },
      http_port: 3000,
      dhcp_available: null,
      started_at: "2026-12-01T08:00:00Z",
      filtering: {
        enabled: true,
        blocklists: 2,
        blocklists_on: 1,
        blocklist_rules: 61234,
        allowlists: 0,
        allowlists_on: 0,
        own_rules: 2,
        update_interval_hours: 24,
      },
      safe_browsing: true,
      parental_control: false,
      safe_search: false,
    });
    expect(typeof data.running_days).toBe("number");
  });

  it("gives the statistics as data, clients of a subnet with their name", async () => {
    const { data } = await call("adguard_home.stats.get");
    expect(data).toMatchObject({
      period: { unit: "hours", length: 24 },
      queries: 12345,
      blocked: { filters: 1234, safe_browsing: 2, parental_control: 0 },
      safe_search_changed: 0,
      blocked_percent: 10,
      avg_answer_ms: 12.3,
      top_queried_domains: [
        { domain: "cloud.example.com", queries: 2000 },
        { domain: "time.example.org", queries: 900 },
      ],
      top_blocked_domains: [{ domain: "ads.example.net", queries: 700 }],
      top_clients: [
        { client: "192.0.2.20", name: "Laptop", queries: 5000 },
        { client: "192.0.2.31", name: "printer.lan", queries: 10 },
        { client: "198.51.100.7", name: "Guest network", queries: 3 },
      ],
      upstreams: [{ upstream: "tls://dns.example", answers: 9000, avg_ms: 21 }],
    });
    expect((data.series as { queries: number[] }).queries).toHaveLength(24);
  });

  it("gives each query as data", async () => {
    const { data } = await call("adguard_home.querylog.list");
    expect(data).toEqual({
      oldest: "2026-12-13T09:00:00+01:00",
      queries: [
        {
          time: "2026-12-13T10:15:02.123+01:00",
          client: { ip: "192.0.2.20", name: "Laptop", client_id: null, protocol: "dns" },
          question: { name: "ads.example.net", type: "A", class: "IN" },
          action: "blocked",
          reason: "FilteredBlackList",
          reason_text: "blocked",
          service: null,
          rules: [{ text: "||ads.example.net^", list_id: 0, list: "own rules" }],
          status: "NOERROR",
          answer: [{ type: "A", value: "0.0.0.0", ttl: 10 }],
          upstream: null,
          cached: false,
          dnssec: false,
          ecs: null,
          elapsed_ms: 0.4,
        },
        {
          time: "2026-12-13T10:14:00.000+01:00",
          client: { ip: "192.0.2.31", name: null, client_id: "phone", protocol: "doh" },
          question: { name: "time.example.org", type: "AAAA", class: "IN" },
          action: "answered",
          reason: "NotFilteredNotFound",
          reason_text: "answered",
          service: null,
          rules: [],
          status: "NOERROR",
          answer: [{ type: "AAAA", value: "2001:db8::5", ttl: 300 }],
          upstream: "tls://dns.example",
          cached: true,
          dnssec: true,
          ecs: null,
          elapsed_ms: 12.6,
        },
      ],
      count: 2,
      filter: { search: null, status: "all", limit: 30 },
    });
  });

  it("cuts a long query log by whole entries and keeps the result below 64,000 characters", async () => {
    const r = await call("adguard_home.querylog.list", { search: "many", limit: 200 });
    expect(JSON.stringify(r).length).toBeLessThan(64000);
    expect(r.data.truncated).toBe(true);
    expect(r.data.total).toBe(200);
    const queries = r.data.queries as { question: { name: string } }[];
    expect(queries.length).toBe(r.data.count);
    expect(queries.length).toBeGreaterThan(20);
    expect(queries.at(-1)!.question.name).toMatch(/^host-\d+\./);
    expect(r.text).toContain("… (shortened, the data holds more)");
  });

  it("gives a check, filter lists, clients and rewrites as data", async () => {
    expect((await call("adguard_home.domains.check", { domain: "ads.example.net" })).data).toEqual({
      domain: "ads.example.net",
      client: null,
      blocked: true,
      action: "blocked",
      reason: "FilteredBlackList",
      reason_text: "blocked",
      service: null,
      rules: [{ text: "||ads.example.net^", list_id: 1, list: "AdGuard DNS filter" }],
      cname: null,
      ips: [],
    });
    expect(
      (await call("adguard_home.domains.check", { domain: "custos.home.example" })).data,
    ).toMatchObject({ blocked: false, action: "rewritten", ips: ["192.0.2.5"] });
    expect((await call("adguard_home.filters.list")).data).toEqual({
      enabled: true,
      update_interval_hours: 24,
      blocklists: [
        {
          id: 1,
          name: "AdGuard DNS filter",
          enabled: true,
          rules: 61234,
          updated_at: "2026-12-13T06:00:00+01:00",
          url: "https://example.org/filter.txt",
        },
        {
          id: 2,
          name: "Made-up tracker list",
          enabled: false,
          rules: 1000,
          updated_at: null,
          url: "https://example.org/trackers.txt",
        },
      ],
      allowlists: [],
      blocked_services: ["tiktok"],
      own_rules: ["@@||shop.example^", "||ads.example.net^"],
    });
    const clients = (await call("adguard_home.clients.list")).data;
    expect(clients.clients).toEqual([
      {
        name: "Laptop",
        ids: ["192.0.2.20", "aa:bb:cc:00:11:22"],
        tags: ["device_laptop"],
        use_global_settings: true,
        use_global_blocked_services: true,
        blocked_services: null,
        own_upstreams: 0,
        ignore_querylog: false,
        ignore_statistics: false,
      },
      {
        name: "Kids tablet",
        ids: ["192.0.2.40"],
        tags: [],
        use_global_settings: false,
        settings: {
          filtering: true,
          safe_browsing: true,
          parental_control: true,
          safe_search: false,
        },
        use_global_blocked_services: false,
        blocked_services: ["tiktok", "youtube"],
        own_upstreams: 0,
        ignore_querylog: false,
        ignore_statistics: false,
      },
      {
        name: "Guest network",
        ids: ["198.51.100.0/24"],
        tags: [],
        use_global_settings: true,
        use_global_blocked_services: true,
        blocked_services: null,
        own_upstreams: 1,
        ignore_querylog: false,
        ignore_statistics: false,
      },
    ]);
    expect(clients.seen).toEqual([{ ip: "192.0.2.31", name: "printer.lan", source: "rdns" }]);
    expect(JSON.stringify(clients)).not.toContain("secret-client-id");
    expect((await call("adguard_home.rewrites.list")).data).toEqual({
      rewrites: [
        { domain: "custos.home.example", answer: "192.0.2.5", type: "A", enabled: true },
        { domain: "old.home.example", answer: "192.0.2.6", type: "A", enabled: false },
      ],
    });
  });

  it("only reads, and never shows the password", async () => {
    expect(asked.every((a) => a.startsWith("GET /control/"))).toBe(true);
    expect(answers.join("\n")).not.toContain(PASSWORD);
  });

  it("explains a wrong password", async () => {
    password = "wrong";
    const message =
      "AdGuard Home does not accept the user name or password (401). Check them under Settings of the package.";
    expect(await call("adguard_home.system.info")).toEqual({
      text: message,
      data: { error: { code: "unauthorized", status: 401, message } },
      failed: true,
    });
    password = PASSWORD;
  });
});
