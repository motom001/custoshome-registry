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
  it("offers three tools that read and two that change something, with a preview", () => {
    const kinds = Object.fromEntries([...tools].map(([name, t]) => [name, t.kind]));
    expect(kinds).toEqual({
      "status.get": "read",
      "stats.get": "read",
      "logs.list": "read",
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

  it("never shows a password or a login", () => {
    const all = answers.join("\n");
    for (const secret of [PASSWORD, LOGIN, basic(USER, PASSWORD).slice(6)])
      expect(all).not.toContain(secret);
  });
});
