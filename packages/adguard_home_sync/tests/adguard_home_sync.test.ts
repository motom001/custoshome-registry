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
import { afterAll, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { previewText } from "../../../scripts/preview.ts";

/**
 * The adguard_home_sync package in the real runner of @basis-app/packages, against a made-up AdGuard Home Sync with
 * the paths and the log format of the real one. Made-up data only. Needs the module: run code/build.sh first.
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const USER = "custoshome";
const PASSWORD = "made-up-password-123";
const LOGIN = "made-up-login-456";
const basic = (u: string, p: string) => `Basic ${Buffer.from(`${u}:${p}`).toString("base64")}`;

const A = "192.0.2.11:80";
const B = "192.0.2.12:80";
const C = "192.0.2.13:80";
const line = (time: string, level: string, message: string, fields?: object, source = "sync") =>
  `2026-12-13T${time}.000Z\t${level}\t${source}\tsync/sync.go:229\t${message}${fields ? `\t${JSON.stringify(fields)}` : ""}\n`;
const STACK =
  "github.com/example/sync.(*worker).sync\n\t/go/src/internal/sync/sync.go:362\nnet/http.(*conn).serve\n";
const done = (time: string, to: string, ok = true) =>
  line(time, ok ? "INFO" : "ERROR", "Sync done", { from: A, to, duration: "9.050825952s" }) +
  (ok ? "" : STACK);
const start = (time: string, to: string) => line(time, "INFO", "Start sync", { from: A, to });
const failure = (time: string, to: string) =>
  line(time, "ERROR", "Error syncing DNS rewrite entries", {
    from: A,
    to,
    error: `Post "http://admin:${LOGIN}@${to}/control/rewrite/add": 500`,
  }) + STACK;

const LOG = [
  line("20:00:00", "DEBUG", "Using config", { config: `password=${LOGIN}` }),
  start("20:00:01", B),
  done("20:00:10", B, false),
  line("20:10:00", "INFO", "Connected to origin", { from: A, version: "v1.0.2" }),
  start("20:10:01", B),
  line("20:10:02", "WARN", "Versions do not match", {
    from: A,
    to: B,
    originVersion: "v1.0.2",
    replicaVersion: "v1.0.3",
  }),
  line(
    "20:10:03",
    "INFO",
    "Set dns config list",
    { host: B, "upstream-dns": ["192.0.2.53", "192.0.2.54"], enabled: true, count: 2 },
    "client",
  ),
  done("20:10:10", B),
];

type Instance = {
  host: string;
  url: string;
  status: string;
  error?: string;
  protection_enabled: boolean | null;
};
const up = (host: string): Instance => ({
  host,
  url: `http://${host}`,
  status: "success",
  protection_enabled: true,
});
const down = (host: string): Instance => ({
  ...up(host),
  status: "danger",
  error: `: Get "http://admin:${LOGIN}@${host}/control/status": connection refused`,
  protection_enabled: null,
});

const METRICS = `# HELP adguard_num_dns_queries Number of DNS queries
# TYPE adguard_num_dns_queries gauge
adguard_avg_processing_time{hostname="${A}"} 0.0123
adguard_home_sync_sync_count_total 7
adguard_home_sync_sync_duration_seconds{hostname="${B}"} 9.050825952
adguard_home_sync_sync_successful{hostname="${B}"} 0
adguard_num_blocked_filtering{hostname="${A}"} 250
adguard_num_dns_queries{hostname="${A}"} 1000
adguard_protection_enabled{hostname="${A}"} 1
adguard_running{hostname="${A}"} 1
adguard_running{hostname="${B}"} 0
adguard_top_clients{client="192.0.2.99",hostname="${A}"} 12
go_goroutines 12
`;

let server: Server;
let base: string;
let asked: string[] = [];
let tools: Map<string, PackageToolHandle>;
let password = PASSWORD;
let state: { syncRunning: boolean; origin: Instance; replicas: Instance[] | null };
let log: string[] = [];
let metrics: string | null = METRICS;
let mode: "normal" | "health-only" | "other-page" | "log-broken";
/** What a sync writes to the log; "drop" cuts the connection while it goes on. */
let onSync: (() => string[]) | "drop";
const answers: string[] = [];

beforeEach(() => {
  asked = [];
  password = PASSWORD;
  state = { syncRunning: false, origin: up(A), replicas: [up(B)] };
  log = [...LOG];
  metrics = METRICS;
  mode = "normal";
  onSync = () => [start("20:15:01", B), done("20:15:10", B)];
});

beforeAll(async () => {
  server = createServer((req, res) => {
    asked.push(`${req.method} ${req.url}`);
    if (mode === "health-only") return void res.writeHead(404).end("404 page not found");
    if (mode === "other-page") return void res.end("<html>Hello</html>");
    if (req.headers.authorization !== basic(USER, PASSWORD)) return void res.writeHead(401).end();
    switch (`${req.method} ${req.url}`) {
      case "GET /api/v1/status":
        res.setHeader("content-type", "application/json");
        return void res.end(JSON.stringify(state));
      case "GET /api/v1/logs":
        if (mode === "log-broken") return void res.writeHead(500).end();
        return void res.end(log.join(""));
      case "GET /metrics":
        return void (metrics === null ? res.writeHead(404).end() : res.end(metrics));
      case "POST /api/v1/clear-logs":
        log = [];
        return void res.end();
      case "POST /api/v1/sync":
        if (onSync === "drop") {
          state.syncRunning = true;
          return void req.socket.destroy();
        }
        log.push(
          line("20:15:00", "INFO", "Starting sync from API", { "remote-addr": "192.0.2.5:4711" }),
          ...onSync(),
        );
        return void res.end();
    }
    res.writeHead(404).end();
  });
  await new Promise<void>((ready) => server.listen(0, "127.0.0.1", ready));
  base = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/adguard_home_sync.wasm`);
  } catch {
    throw new Error("Build the module first: npm run build:code");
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
  runner.useSettings(async () => ({ address: `${base}/`, username: USER, password }));
  await runner.load([
    {
      id: "adguard_home_sync",
      name: "AdGuard Home Sync",
      version: "0.1.0",
      module,
      code: code!,
      confirmed: [base],
    },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name.replace("adguard_home_sync.", ""), t]));
});
afterAll(() => new Promise<void>((closed) => server.close(() => closed())));

type Answer = { text: string; data?: unknown; failed?: boolean };
const keep = (result: unknown) => {
  answers.push(JSON.stringify(result));
  return result as Answer;
};
const call = async (name: string, input: Record<string, unknown> = {}) =>
  keep(await tools.get(name)!.run(input));
const preview = async (name: string) => {
  const text = String(await previewText(tools.get(name)!, {}));
  answers.push(text);
  return text;
};
const posts = () => asked.filter((a) => !a.startsWith("GET "));

describe("adguard_home_sync package", () => {
  it("offers tools that read and two that change something, with a preview", () => {
    const kinds = Object.fromEntries([...tools].map(([name, t]) => [name, t.kind]));
    expect(kinds).toEqual({
      "status.get": "read",
      "stats.get": "read",
      "logs.list": "read",
      "top.list": "read",
      "service.items": "read",
      "service.sensors": "read",
      "sync.run": "write",
      "logs.clear": "write",
    });
    for (const t of tools.values()) expect(Boolean(t.preview)).toBe(t.kind === "write");
  });

  it("shows origin, replicas, the newest sync of each and differing versions", async () => {
    const { text, data, failed } = await call("status.get");
    expect(failed).toBeFalsy();
    expect(text).toBe(
      `Origin ${A}: reachable, protection on\nReplica ${B}: reachable, protection on\nNo sync is running now.\n` +
        `Last sync of each replica, from the log:\n- ${B}: worked, 2026-12-13T20:10:10.000Z, 9.1 s\n` +
        `The versions of AdGuard Home differ: origin v1.0.2, ${B} v1.0.3.\n`,
    );
    expect(data).toEqual({
      sync_running: false,
      origin: { host: A, url: `http://${A}`, state: "reachable", protection: true, error: null },
      replicas: [
        { host: B, url: `http://${B}`, state: "reachable", protection: true, error: null },
      ],
      last_syncs: [
        { replica: B, ok: true, finished: "2026-12-13T20:10:10.000Z", duration_ms: 9051 },
      ],
      versions_differ: { origin: "v1.0.2", replica: B, replica_version: "v1.0.3" },
    });
  });

  it("names what is unreachable, not set up or switched off, and why the last sync failed", async () => {
    state.replicas = [
      down(B),
      { ...up(C), status: "warning", error: "setup needed", protection_enabled: null },
      { ...up("192.0.2.14:80"), protection_enabled: false },
    ];
    log = [start("20:00:01", B), failure("20:00:02", B), done("20:00:10", B, false)];
    const { text, data } = await call("status.get");
    expect(text).toContain(
      `Replica ${B}: NOT reachable (Get "http://${B}/control/status": connection refused)`,
    );
    expect(text).toContain(`Replica ${C}: not set up yet (setup needed)`);
    expect(text).toContain("Replica 192.0.2.14:80: reachable, protection OFF");
    expect(text).toContain(`- ${B}: FAILED, 2026-12-13T20:00:10.000Z, 9.1 s (Error syncing DNS`);
    expect(data).toMatchObject({
      last_syncs: [{ ok: false, failed_at: "Error syncing DNS rewrite entries" }],
    });
  });

  it("still shows the state without log, replicas or a finished sync", async () => {
    mode = "log-broken";
    expect((await call("status.get")).text).toContain("The log cannot be read");
    mode = "normal";
    log = [];
    state.replicas = null;
    expect((await call("status.get")).text).toContain("shows no finished sync");
  });

  it("lists the log newest first, filtered, without debug entries and stack traces", async () => {
    const all = await call("logs.list");
    expect(all.text).toMatch(/^7 of 7 entries, newest first:\n- 2026-12-13T20:10:10/);
    expect(all.text).toContain(
      `info: Set dns config list | host: ${B}, upstream-dns: 192.0.2.53 192.0.2.54, enabled: yes, count: 2\n`,
    );
    expect(all.text).toContain("1 debug entry left out");
    expect(all.text).not.toMatch(/\.go/);
    expect(all.data).toMatchObject({ total: 7, truncated: false, debug_left_out: 1 });

    const warnings = await call("logs.list", { level: "warnings" });
    expect((warnings.data as { entries: { level: string }[] }).entries.map((e) => e.level)).toEqual(
      ["warning", "error"],
    );
    expect((await call("logs.list", { level: "errors" })).data).toMatchObject({ total: 1 });
    expect((await call("logs.list", { search: "DNS CONFIG" })).data).toMatchObject({ total: 1 });
    expect((await call("logs.list", { limit: 2 })).data).toMatchObject({
      total: 7,
      truncated: true,
    });
    expect((await call("logs.list", { search: "nothing" })).text).toContain("No entry");
  });

  it("cuts a long log by whole entries", async () => {
    log = Array.from({ length: 50 }, (_, i) =>
      line("20:00:00", "INFO", `Entry ${i}`, { value: "x".repeat(2000) }),
    );
    const { text, data } = await call("logs.list");
    const { entries, total, truncated } = data as {
      entries: unknown[];
      total: number;
      truncated: boolean;
    };
    expect({ total, truncated }).toEqual({ total: 50, truncated: true });
    expect(entries.length).toBeGreaterThan(5);
    expect(text).toMatch(new RegExp(`^${entries.length} of 50 entries`));
  });

  it("reads the numbers of the metrics, and says when they are off", async () => {
    const { text, data } = await call("stats.get");
    expect(text).toBe(
      "7 syncs since AdGuard Home Sync started.\n" +
        "All 2 together: unknown, because the numbers of one are missing\n" +
        `- ${A}: protection on, 1000 queries, 250 blocked (25.0%), 12.3 ms on average\n` +
        `- ${B}: no answer from AdGuard Home at the last look, last sync FAILED (9.1 s)\n`,
    );
    expect(data).toMatchObject({
      syncs_started: 7,
      instances: [
        { host: A, running: true, queries: 1000, blocked: 250, last_sync_ok: null },
        { host: B, running: false, queries: null, last_sync_ok: false, last_sync_ms: 9051 },
      ],
    });
    metrics = null;
    const off = await call("stats.get");
    expect(off.failed).toBe(true);
    expect(off.text).toContain("API_METRICS_ENABLED");
  });

  it("previews a sync without starting it, then starts it and says how it went", async () => {
    const before = await preview("sync.run");
    expect(before).toContain(
      `Would copy the settings of ${A} now to:\n- ${B}: reachable, protection on`,
    );
    expect(before).toContain("overwritten");
    expect(posts()).toEqual([]);

    const after = await call("sync.run");
    expect(posts()).toEqual(["POST /api/v1/sync"]);
    expect(after.failed).toBeFalsy();
    expect(after.text).toBe(`The sync worked:\n- ${B}: worked, 2026-12-13T20:15:10.000Z, 9.1 s\n`);
  });

  it("reports a failed sync as failed, though the server answers 200", async () => {
    onSync = () => [
      start("20:15:01", B),
      done("20:15:10", B),
      start("20:15:11", C),
      failure("20:15:12", C),
      done("20:15:20", C, false),
    ];
    const one = await call("sync.run");
    expect(one.failed).toBe(true);
    expect(one.text).toContain("1 of 2 replicas failed");
    expect(one.text).toContain(`- ${C}: FAILED`);

    onSync = () => [
      line("20:16:00", "ERROR", "Error getting origin clients", { from: A, error: "500" }) + STACK,
    ];
    const none = await call("sync.run");
    expect(none.failed).toBe(true);
    expect(none.text).toContain("before it reached a replica");
    expect(none.text).toContain("Error getting origin clients");
  });

  it("starts nothing while a sync runs or when the origin is down", async () => {
    state.syncRunning = true;
    expect(await preview("sync.run")).toContain("running already");
    expect(await call("sync.run")).toMatchObject({ failed: true });
    state.syncRunning = false;
    state.origin = down(A);
    expect(await preview("sync.run")).toContain("Nothing would be synced");
    expect((await call("sync.run")).text).toContain("The origin does not answer");
    expect(posts()).toEqual([]);

    state.origin = up(A);
    onSync = () => [line("20:15:00", "INFO", "Sync already running")];
    expect((await call("sync.run")).text).toContain("no second one was started");
  });

  it("says when a sync goes on after the connection ended, or the log is silent", async () => {
    onSync = "drop";
    expect((await call("sync.run")).text).toContain("still running");
    state.syncRunning = false;
    mode = "log-broken";
    onSync = () => [];
    const silent = await call("sync.run");
    expect(silent.failed).toBeFalsy();
    expect(silent.text).toContain("the log does not show how it went");
  });

  it("clears the log only after the preview", async () => {
    expect(await preview("logs.clear")).toContain("Would clear 8 entries");
    expect(posts()).toEqual([]);
    expect((await call("logs.clear")).text).toContain("Cleared 8 entries");
    expect(posts()).toEqual(["POST /api/v1/clear-logs"]);
    expect((await call("logs.clear")).text).toBe("The log is empty already.\n");
    expect(posts()).toHaveLength(1);
  });

  it("explains a refused sign-in, a missing API and a wrong address", async () => {
    password = "wrong";
    expect(await call("status.get")).toMatchObject({
      failed: true,
      text: expect.stringContaining("API_USERNAME"),
    });
    password = PASSWORD;
    mode = "health-only";
    for (const name of ["status.get", "stats.get", "logs.list", "sync.run"])
      expect((await call(name)).text).toContain("(404)");
    mode = "other-page";
    for (const name of ["status.get", "stats.get", "sync.run"])
      expect(await call(name)).toMatchObject({
        failed: true,
        text: expect.stringContaining("does not come from AdGuard Home Sync"),
      });
    expect(posts()).toEqual([]);
  });

  /** Both servers answer; the labels stand in the order of the real export, sorted by name. */
  const BOTH = `adguard_average_upstream_response_time{hostname="${A}",upstream="192.0.2.53:53"} 0.02
adguard_average_upstream_response_time{hostname="${A}",upstream="https://dns.example.org/dns-query"} 0.05
adguard_avg_processing_time{hostname="${A}"} 0.01
adguard_avg_processing_time{hostname="${B}"} 0.05
adguard_home_sync_sync_count_total 125
adguard_home_sync_sync_duration_seconds{hostname="${B}"} 9.5
adguard_home_sync_sync_successful{hostname="${B}"} 1
adguard_num_blocked_filtering{hostname="${A}"} 800000
adguard_num_blocked_filtering{hostname="${B}"} 100000
adguard_num_dns_queries{hostname="${A}"} 3e+06
adguard_num_dns_queries{hostname="${B}"} 1e+06
adguard_num_replaced_parental{hostname="${A}"} 0
adguard_num_replaced_parental{hostname="${B}"} 0
adguard_num_replaced_safebrowsing{hostname="${A}"} 3
adguard_num_replaced_safebrowsing{hostname="${B}"} 1
adguard_num_replaced_safesearch{hostname="${A}"} 20
adguard_num_replaced_safesearch{hostname="${B}"} 5
adguard_protection_enabled{hostname="${A}"} 1
adguard_protection_enabled{hostname="${B}"} 1
adguard_query_types{hostname="${A}",type="A"} 60
adguard_query_types{hostname="${A}",type="AAAA"} 30
adguard_query_types{hostname="${A}",type="NAPTR"} 4
adguard_query_types{hostname="${A}",type="SRV"} 6
adguard_running{hostname="${A}"} 1
adguard_running{hostname="${B}"} 1
adguard_top_blocked_domains{domain="ads.example.com",hostname="${A}"} 50
adguard_top_blocked_domains{domain="ads.example.com",hostname="${B}"} 30
adguard_top_blocked_domains{domain="odd\\"}name.example.com",hostname="${B}"} 70
adguard_top_clients{client="192.0.2.99",hostname="${A}"} 12
adguard_top_upstreams{hostname="${A}",upstream="192.0.2.53:53"} 75
adguard_top_upstreams{hostname="${A}",upstream="https://dns.example.org/dns-query"} 25
`;
  type Sensor = { id: string; value: unknown; name: string; name_de: string; affected?: object[] };
  const sensors = async () => {
    const { data, failed } = await call("service.sensors");
    expect(serviceProblems("sensors", data)).toEqual([]);
    const list = (data as { sensors: Sensor[] }).sensors;
    const values = Object.fromEntries(
      list.map((s) => [s.id.replace("adguard_home_sync:", ""), s.value]),
    );
    return { list, values, failed };
  };
  const items = async () => {
    const { data, failed } = await call("service.items");
    expect(serviceProblems("items", data, "adguard_home_sync")).toEqual([]);
    return { list: (data as { items: { id: string; reasons: unknown[] }[] }).items, failed };
  };

  it("gives every number of the metrics as a sensor, for each server and for all together", async () => {
    metrics = BOTH;
    const { list, values, failed } = await sensors();
    expect(failed).toBeFalsy();
    expect(values).toMatchObject({
      "app/sync_running": false,
      "app/servers_silent": 0,
      "app/servers_unprotected": 0,
      "app/syncs_failed": 0,
      "app/syncs": 125,
      "app/queries": 4_000_000,
      "app/blocked_queries": 900_000,
      "app/blocked": 22.5,
      // 3 of 4 queries at 10 ms, 1 of 4 at 50 ms
      "app/answer_time": 20,
      "app/safe_browsing": 4,
      "app/parental": 0,
      "app/safe_search": 25,
      [`server:${A}/queries`]: 3_000_000,
      [`server:${A}/answer_time`]: 10,
      [`server:${A}/reachable`]: true,
      [`server:${A}/type_a`]: 60,
      [`server:${A}/type_cname`]: 0,
      [`server:${A}/type_other`]: 10,
      [`server:${A}/upstream_time:192.0.2.53:53`]: 20,
      [`server:${A}/upstream_share:192.0.2.53:53`]: 75,
      [`server:${B}/blocked`]: 10,
      [`server:${B}/protection`]: true,
      [`server:${B}/last_sync_ok`]: true,
      [`server:${B}/last_sync_duration`]: 9.5,
      [`server:${B}/last_sync`]: "2026-12-13T20:10:10Z",
      [`server:${B}/type_a`]: null,
    });
    expect(values).not.toHaveProperty([`server:${A}/last_sync_ok`]);
    expect(list.find((s) => s.id === "adguard_home_sync:app/queries")).toMatchObject({
      name: expect.stringMatching(/^All servers: /),
      name_de: expect.stringMatching(/^Alle Server: /),
    });
    expect((await items()).list).toMatchObject([
      { id: "adguard_home_sync:app", status: "ok" },
      { id: `adguard_home_sync:server:${A}`, status: "ok" },
      { id: `adguard_home_sync:server:${B}`, status: "ok" },
    ]);
    // Domains and clients change all the time and are private: never a sensor.
    expect(JSON.stringify(list)).not.toMatch(/ads\.example|192\.0\.2\.99/);
  });

  it("takes no zeros of a silent server for numbers, and names what is wrong", async () => {
    state.replicas = [down(B), { ...up(C), protection_enabled: false }];
    metrics =
      BOTH.replace(`running{hostname="${B}"} 1`, `running{hostname="${B}"} 0`) +
      `adguard_running{hostname="${C}"} 1\nadguard_num_dns_queries{hostname="${C}"} 10\n`;
    log = [start("20:00:01", C), failure("20:00:02", C), done("20:00:10", C, false)];
    const { list, values } = await sensors();
    expect(values).toMatchObject({
      "app/servers_silent": 1,
      "app/servers_unprotected": 1,
      "app/syncs_failed": 1,
      "app/queries": null,
      "app/blocked": null,
      "app/answer_time": null,
      [`server:${B}/reachable`]: false,
      [`server:${B}/protection`]: null,
      [`server:${B}/queries`]: null,
      [`server:${C}/protection`]: false,
      [`server:${C}/last_sync_ok`]: false,
    });
    expect(list.find((s) => s.id.endsWith("servers_silent"))!.affected).toEqual([
      { id: B, name: B },
    ]);
    expect((await items()).list.slice(1)).toMatchObject([
      { status: "ok" },
      { status: "down", reasons: [{ id: "server_unreachable" }] },
      {
        status: "degraded",
        reasons: [
          { id: "protection_off" },
          { id: "sync_failed", detail: "Error syncing DNS rewrite entries" },
        ],
      },
    ]);
    state.replicas = [{ ...up(B), status: "warning", protection_enabled: null }];
    expect((await items()).list[2]!.reasons[0]).toEqual({ id: "not_set_up" });
  });

  it("offers state and syncs without the metrics, from status and log", async () => {
    metrics = null;
    log = [
      `2026-01-01T00:30:05.000+0100\tINFO\tsync\tsync/sync.go:1\tSync done\t{"from":"${A}","to":"${B}","duration":"2.5s"}\n`,
    ];
    const { values } = await sensors();
    expect(values).toEqual({
      "app/sync_running": false,
      "app/servers_silent": 0,
      "app/servers_unprotected": 0,
      "app/syncs_failed": 0,
      [`server:${A}/reachable`]: true,
      [`server:${A}/protection`]: true,
      [`server:${B}/reachable`]: true,
      [`server:${B}/protection`]: true,
      [`server:${B}/last_sync_ok`]: true,
      [`server:${B}/last_sync_duration`]: 2.5,
      [`server:${B}/last_sync`]: "2025-12-31T23:30:05Z",
    });
  });

  it("keeps the main numbers when many servers do not fit into one answer", async () => {
    const hosts = Array.from({ length: 12 }, (_, i) => `192.0.2.${100 + i}:80`);
    state.replicas = hosts.map(up);
    metrics = [A, ...hosts]
      .flatMap((h) => [
        `adguard_running{hostname="${h}"} 1`,
        `adguard_num_dns_queries{hostname="${h}"} 10`,
        ...Array.from(
          { length: 30 },
          (_, i) => `adguard_top_upstreams{hostname="${h}",upstream="192.0.2.53:${5000 + i}"} ${i}`,
        ),
      ])
      .join("\n");
    const { values, failed } = await sensors();
    expect(failed).toBeFalsy();
    expect(values["app/queries"]).toBe(130);
    expect(values[`server:${hosts[11]}/queries`]).toBe(10);
  });

  it("says in service 1 why nothing can be read", async () => {
    const reason = async () => {
      const { list, failed } = await items();
      expect(failed).toBe(true);
      expect((await call("service.sensors")).failed).toBe(true);
      return list[0]!.reasons[0];
    };
    password = "wrong";
    expect(await reason()).toEqual({ id: "access_denied" });
    password = PASSWORD;
    mode = "health-only";
    expect(await reason()).toEqual({ id: "answer_unusable", detail: "HTTP 404" });
    mode = "other-page";
    expect(await reason()).toEqual({ id: "answer_unusable" });
  });

  it("adds up the statistics and the rankings of all servers", async () => {
    metrics = BOTH;
    const stats = await call("stats.get");
    expect(stats.text).toContain(
      "All 2 together: 4000000 queries, 900000 blocked (22.5%), 20.0 ms on average\n",
    );
    expect(stats.text).toContain("upstream 192.0.2.53:53: 75 answers, 20.0 ms\n");
    expect(stats.data).toMatchObject({
      total: { instances: 2, queries: 4_000_000, blocked: 900_000, average_ms: 20 },
      instances: [{ query_types: { A: 60, other: 10 }, upstreams: [{ responses: 75 }, {}] }, {}],
    });

    const all = await call("top.list");
    expect(all.text).toContain(
      `Most blocked domains:\n- ads.example.com: 80 (${A} 50, ${B} 30)\n- odd"}name.example.com: 70`,
    );
    expect(all.data).toMatchObject({ lists: { queried: [], clients: [{ count: 12 }] } });
    const one = await call("top.list", { list: "blocked", host: B, limit: 1 });
    expect(one.data).toEqual({
      lists: {
        blocked: [
          { name: 'odd"}name.example.com', count: 70, instances: [{ host: B, count: 70 }] },
        ],
      },
    });
    expect((await call("top.list", { host: C })).failed).toBe(true);
    metrics = null;
    expect((await call("top.list")).text).toContain("api.metrics.enabled");
  });

  it("never shows a password or a login", () => {
    const all = answers.join("\n");
    for (const secret of [PASSWORD, LOGIN, basic(USER, PASSWORD).slice(6)])
      expect(all).not.toContain(secret);
  });
});
