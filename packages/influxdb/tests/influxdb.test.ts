import { readFileSync } from "node:fs";
import { createServer, type IncomingMessage, type Server } from "node:http";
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
 * The influxdb package in the real runner of @basis-app/packages, against a made-up InfluxDB that answers like
 * version 1 (InfluxQL), 2 (Flux, CSV) or 3 (InfluxQL through the 1.x API). Made-up data only. Needs the module:
 * run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const TOKEN = "made-up-read-token-0123456789";
const USER = "custos";
const PASSWORD = "made-up-pässword:42";
const BASIC = `Basic ${Buffer.from(`${USER}:${PASSWORD}`).toString("base64")}`;

let mode: 1 | 2 | 3 = 1;
let settings: Record<string, unknown> = {};
const asked: { method: string; url: string; body: string }[] = [];
const answers: string[] = [];

const json = (body: unknown) => JSON.stringify(body);
const result = (...statements: unknown[]) =>
  json({ results: statements.map((s, i) => ({ statement_id: i, ...(s as object) })) });
const series = (
  name: string | undefined,
  columns: string[],
  values: unknown[][],
  tags?: object,
) => ({
  ...(name ? { name } : {}),
  ...(tags ? { tags } : {}),
  columns,
  values,
});

/** Retention policies as InfluxDB 1.13 lists them. */
const POLICY_COLUMNS = [
  "name",
  "duration",
  "shardGroupDuration",
  "replicaN",
  "futureWriteLimit",
  "pastWriteLimit",
  "default",
];
const POLICIES: Record<string, unknown[][]> = {
  _internal: [["monitor", "168h0m0s", "24h0m0s", 1, "0s", "0s", true]],
  homeassistant: [
    ["autogen", "0s", "168h0m0s", 1, "0s", "0s", true],
    ["short", "720h0m0s", "24h0m0s", 1, "0s", "0s", false],
  ],
};

/** InfluxQL as InfluxDB 1 and 3 answer it on GET /query. */
function influxql(q: string, db: string | null): string | null {
  if (q === "SHOW DATABASES")
    return result({
      series: [series("databases", ["name"], [["_internal"], ["homeassistant"]])],
    });
  if (q.startsWith("SHOW RETENTION POLICIES ON "))
    return result(
      ...q.split("; ").map((one) => {
        const rows = POLICIES[one.slice(28, -1)];
        return rows
          ? { series: [series(undefined, POLICY_COLUMNS, rows)] }
          : { error: `database not found: ${one.slice(28, -1)}` };
      }),
    );
  if (q === "SHOW CONTINUOUS QUERIES")
    return result({
      series: [
        series("_internal", ["name", "query"], []),
        series(
          "homeassistant",
          ["name", "query"],
          [["hourly", "CREATE CONTINUOUS QUERY hourly ON homeassistant BEGIN … END"]],
        ),
      ],
    });
  if (db !== "homeassistant") return result({ error: `database not found: ${db}` });
  if (q === "SHOW MEASUREMENTS LIMIT 1001")
    return result({ series: [series("measurements", ["name"], [["%"], ["W"], ["°C"]])] });
  if (q === 'SHOW FIELD KEYS FROM "°C"; SHOW TAG KEYS FROM "°C"')
    return result(
      {
        series: [
          series(
            "°C",
            ["fieldKey", "fieldType"],
            [
              ["value", "float"],
              ["friendly_name_str", "string"],
            ],
          ),
        ],
      },
      { series: [series("°C", ["tagKey"], [["domain"], ["entity_id"]])] },
    );
  if (q === 'SHOW FIELD KEYS FROM "nothing"; SHOW TAG KEYS FROM "nothing"') return result({}, {});
  if (q === 'SHOW TAG VALUES FROM "°C" WITH KEY = "entity_id" LIMIT 3')
    return result({
      series: [
        series(
          "°C",
          ["key", "value"],
          [
            ["entity_id", "kitchen_temperature"],
            ["entity_id", "living_room_temperature"],
            ["entity_id", "outside_temperature"],
          ],
        ),
      ],
    });
  if (q.startsWith('SELECT "value" FROM "°C" WHERE'))
    return result({
      series: [
        series(
          "°C",
          ["time", "value"],
          [
            ["2026-12-13T10:10:00Z", 21.6],
            ["2026-12-13T10:05:00Z", 21.5],
          ],
        ),
      ],
    });
  if (q.startsWith('SELECT MEAN("value") AS "value" FROM "°C" WHERE'))
    return result({
      series: [
        series(
          "°C",
          ["time", "value"],
          [
            ["2026-12-13T09:00:00Z", 21.25],
            ["2026-12-13T08:00:00Z", 20.5],
          ],
          { entity_id: "kitchen_temperature" },
        ),
        series("°C", ["time", "value"], [["2026-12-13T09:00:00Z", 19]], {
          entity_id: "living_room_temperature",
        }),
      ],
    });
  if (q === 'SHOW TAG KEYS FROM "°C"')
    return result({ series: [series("°C", ["tagKey"], [["domain"], ["entity_id"]])] });
  if (/^SHOW FIELD KEYS FROM "(autogen|short)"\."counter"$/.test(q))
    return result({
      series: [
        series(
          "counter",
          ["fieldKey", "fieldType"],
          [
            ["n", "integer"],
            ["note", "string"],
          ],
        ),
      ],
    });
  if (q.startsWith("SHOW FIELD KEYS FROM ")) return result({});
  if (q.startsWith("SELECT COUNT(*) FROM "))
    return result(
      q.includes('"autogen"."°C"')
        ? {
            series: [
              series(
                "°C",
                ["time", "count_friendly_name_str", "count_value"],
                [["1970-01-01T00:00:00Z", 2, 12]],
              ),
            ],
          }
        : {},
    );
  if (q.includes("WHERE time = "))
    return result(
      ...q.split("; ").map((one) =>
        one.includes(`"entity_id" = 'kitchen'`)
          ? {
              series: [
                // The same tags and one more: another series, not the one that is overwritten.
                series("counter", ["time", "n"], [["2026-12-13T10:00:00.5Z", 1]], {
                  entity_id: "kitchen",
                  domain: "x",
                }),
                series("counter", ["time", "n", "note"], [["2026-12-13T10:00:00.5Z", 7, null]], {
                  entity_id: "kitchen",
                  domain: "",
                }),
              ],
            }
          : {},
      ),
    );
  if (q.endsWith("ORDER BY time DESC LIMIT 1"))
    return result(
      q.includes('"autogen"."°C"')
        ? { series: [series("°C", ["time", "value"], [["2026-12-13T10:10:00Z", 21.6]])] }
        : {},
    );
  if (q === "SHOW MEASUREMENTS")
    return result({ series: [series("measurements", ["name"], [["W"], ["°C"]])] });
  if (q.startsWith("SELECT"))
    return result({
      series: [
        series(
          "W",
          ["time", "value"],
          Array.from({ length: 4 }, (_, i) => [`2026-12-13T10:0${i}:00.500Z`, 100 + i]),
        ),
      ],
    });
  if (q.startsWith("SHOW TAG KEYS"))
    return result({ series: [series("W", ["tagKey"], [["entity_id"]])] });
  return result({ error: `error parsing query: ${q}` });
}

/** Flux as InfluxDB 2 answers it: CSV without annotations, tables apart by an empty line. */
function flux(query: string): string {
  if (query.includes("schema.measurements("))
    return ",result,table,_value\r\n,_result,0,%\r\n,_result,0,W\r\n,_result,0,°C\r\n";
  if (query.includes("schema.measurementFieldKeys("))
    return ",result,table,_value\r\n,_result,0,value\r\n,_result,0,friendly_name_str\r\n";
  if (query.includes("schema.measurementTagKeys("))
    return ",result,table,_value\r\n,_result,0,_field\r\n,_result,0,_measurement\r\n,_result,0,_start\r\n,_result,0,_stop\r\n,_result,0,domain\r\n,_result,0,entity_id\r\n";
  if (query.includes("schema.measurementTagValues("))
    return ',result,table,_value\r\n,_result,0,kitchen_temperature\r\n,_result,0,"living, room"\r\n';
  if (query.includes('r._field == "broken"'))
    return ",error,reference\r\n,unsupported input type for mean aggregate: string,\r\n";
  if (query.includes("aggregateWindow"))
    return [
      ",result,table,_time,_value,_field,_measurement,entity_id",
      ",_result,0,2026-12-13T08:00:00Z,20.5,value,°C,kitchen_temperature",
      ",_result,0,2026-12-13T09:00:00Z,21.25,value,°C,kitchen_temperature",
      ",_result,1,2026-12-13T09:00:00Z,19,value,°C,living_room_temperature",
      "",
    ].join("\r\n");
  return [
    ",result,table,_time,_value,_field,_measurement,domain,entity_id",
    ",_result,0,2026-12-13T10:05:00Z,21.5,value,°C,sensor,kitchen_temperature",
    ",_result,0,2026-12-13T10:10:00.250Z,21.6,value,°C,sensor,kitchen_temperature",
    "",
    ",result,table,_time,_value,_field,_measurement,domain,entity_id",
    ",_result,1,2026-12-13T10:05:00Z,Kitchen,friendly_name_str,°C,sensor,kitchen_temperature",
    "",
  ].join("\r\n");
}

const BUCKETS = {
  buckets: [
    {
      id: "b1",
      orgID: "org1",
      type: "user",
      name: "home",
      description: "Made-up readings",
      retentionRules: [{ type: "expire", everySeconds: 2592000 }],
    },
    { id: "b2", orgID: "org1", type: "user", name: "longterm", retentionRules: [] },
    {
      id: "b3",
      orgID: "org1",
      type: "system",
      name: "_monitoring",
      retentionRules: [{ type: "expire", everySeconds: 604800 }],
    },
  ],
};

function signedIn(req: IncomingMessage) {
  const a = req.headers.authorization;
  if (mode === 1) return a === BASIC;
  return a === `Token ${TOKEN}`;
}

let server: Server;
let base: string;
let tools: Map<string, PackageToolHandle>;

beforeAll(async () => {
  server = createServer((req, res) => {
    let body = "";
    req.on("data", (c) => (body += c));
    req.on("end", () => {
      asked.push({ method: req.method ?? "", url: req.url ?? "", body });
      const url = new URL(req.url ?? "/", "http://influx");
      const p = url.pathname;
      const send = (status: number, text: string, type = "application/json") => {
        res.writeHead(status, { "content-type": type }).end(text);
      };
      if (p === "/health") {
        if (mode === 3) return send(401, "");
        return send(
          200,
          json({
            name: "influxdb",
            message: "ready for queries and writes",
            status: "pass",
            version: mode === 1 ? "1.8.10" : "v2.7.11",
          }),
        );
      }
      if (!signedIn(req)) return send(401, json({ error: "authorization failed" }));
      if (p === "/ping" && mode === 3)
        return send(200, json({ version: "3.2.0", revision: "abc", process_id: "x" }));
      if (p === "/query") {
        if (req.method === "POST") {
          if (mode !== 1) return send(405, json({ error: "only GET here" }));
          const q = new URLSearchParams(body).get("q") ?? "";
          if (q.includes("forbidden"))
            return send(403, json({ error: "error authorizing query: requires admin privilege" }));
          return send(200, result(q.includes("broken") ? { error: "it did not work" } : {}));
        }
        const q = url.searchParams.get("q") ?? "";
        if (/^\s*(DROP|CREATE|DELETE|ALTER|GRANT|REVOKE)/i.test(q) || /\bINTO\b/i.test(q))
          return send(
            400,
            json({ error: `retention policy not found: GET can only read (${q.slice(0, 20)})` }),
          );
        if (mode === 2 && url.searchParams.get("db") === "nodbrp")
          return send(404, json({ code: "not found", message: "no dbrp mapping found" }));
        return send(200, influxql(q, url.searchParams.get("db")) ?? result({}));
      }
      if (mode === 1 && p === "/write" && req.method === "POST") {
        if (body.startsWith("late "))
          return send(
            400,
            json({ error: "partial write: points beyond retention policy dropped=1" }),
          );
        return send(204, "");
      }
      if (mode === 2 && p === "/api/v2/buckets") {
        const name = url.searchParams.get("name");
        if (name)
          return send(200, json({ buckets: BUCKETS.buckets.filter((b) => b.name === name) }));
        return send(200, json(BUCKETS));
      }
      if (mode === 2 && p === "/api/v2/query" && req.method === "POST") {
        if (url.searchParams.get("orgID") !== "org1")
          return send(400, json({ code: "invalid", message: "no orgID" }));
        const { query } = JSON.parse(body) as { query: string };
        if (query.includes("nonsense"))
          return send(400, json({ code: "invalid", message: "compilation failed: nonsense" }));
        return send(200, flux(query), "text/csv");
      }
      if (mode === 3 && p === "/api/v3/configure/database")
        return send(200, json([{ "iox::database": "homeassistant" }]));
      send(404, json({ error: "not found" }));
    });
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  base = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/influxdb.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/influxdb");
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
  runner.useSettings(async () => ({ address: `${base}/`, ...settings }));
  await runner.load([
    { id: "influxdb", name: "InfluxDB", version: "0.1.0", module, code: code!, confirmed: [base] },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(() => new Promise<void>((done) => server.close(() => done())));

const run = async (name: string, input: Record<string, unknown> = {}) => {
  const r = await tools.get(name)!.run(input);
  answers.push(JSON.stringify(r));
  return (r as { text: string }).text;
};
const preview = async (name: string, input: Record<string, unknown>) =>
  String(await tools.get(name)!.preview!(input));
/** What was sent to change something: InfluxQL through POST /query, or line protocol. */
const changes = () =>
  asked
    .filter((a) => a.method === "POST" && !a.url.startsWith("/api/v2/query"))
    .map((a) => (a.url === "/query" ? new URLSearchParams(a.body).get("q")! : a.body));
const lastQuery = () => {
  const a = asked.filter((x) => x.url.startsWith("/query"));
  return new URL(a[a.length - 1]!.url, "http://influx").searchParams.get("q");
};
const lastFlux = () => {
  const a = asked.filter((x) => x.url.startsWith("/api/v2/query"));
  return (JSON.parse(a[a.length - 1]!.body) as { query: string }).query;
};

describe("influxdb package", () => {
  it("offers seven tools that read and three that change, with a preview", () => {
    expect([...tools.keys()].sort()).toEqual([
      "influxdb.buckets.list",
      "influxdb.data.delete",
      "influxdb.data.query",
      "influxdb.data.write",
      "influxdb.measurements.list",
      "influxdb.query.influxql",
      "influxdb.schema.get",
      "influxdb.server.info",
      "influxdb.setup.change",
      "influxdb.tags.values",
    ]);
    const write = [...tools.values()].filter((t) => t.kind === "write");
    expect(write.map((t) => t.name).sort()).toEqual([
      "influxdb.data.delete",
      "influxdb.data.write",
      "influxdb.setup.change",
    ]);
    for (const t of tools.values()) expect(Boolean(t.preview)).toBe(t.kind === "write");
  });

  describe("InfluxDB 1", () => {
    beforeAll(() => {
      mode = 1;
      settings = {
        version: "auto",
        username: USER,
        password: PASSWORD,
        max_rows: 500,
        max_days: 31,
      };
    });

    it("gives an overview", async () => {
      const text = await run("influxdb.server.info");
      expect(text).toContain(
        "InfluxDB 1.8.10 (asked in InfluxQL), healthy (ready for queries and writes).\n2 databases.\n",
      );
      expect(text).toContain("at most 500 rows per query, at most 31 days of single values");
    });

    it("lists databases with their retention", async () => {
      expect(await run("influxdb.buckets.list")).toBe(
        "2 databases:\n- _internal: keeps data 7 days (retention policy monitor)\n- homeassistant: keeps data forever (retention policy autogen)\n  - also retention policy short: keeps data 30 days\n  - continuous query hourly: CREATE CONTINUOUS QUERY hourly ON homeassistant BEGIN … END\n",
      );
      expect(lastQuery()).toBe(
        'SHOW RETENTION POLICIES ON "_internal"; SHOW RETENTION POLICIES ON "homeassistant"',
      );
    });

    it("lists measurements, fields, tags and tag values", async () => {
      expect(await run("influxdb.measurements.list", { bucket: "homeassistant" })).toBe(
        "3 measurements in homeassistant:\n- %\n- W\n- °C\n",
      );
      expect(await run("influxdb.schema.get", { bucket: "homeassistant", measurement: "°C" })).toBe(
        "°C in homeassistant.\nFields (2):\n- value (float)\n- friendly_name_str (string)\nTags (2):\n- domain\n- entity_id\n",
      );
      expect(
        await run("influxdb.schema.get", { bucket: "homeassistant", measurement: "nothing" }),
      ).toBe("There is no measurement named nothing in homeassistant.");
      expect(
        await run("influxdb.tags.values", {
          bucket: "homeassistant",
          measurement: "°C",
          tag: "entity_id",
          limit: 2,
        }),
      ).toBe(
        "The first 2 values of the tag entity_id in °C:\n- kitchen_temperature\n- living_room_temperature\n… and more; there are more than 2\n",
      );
      expect(await run("influxdb.measurements.list", { bucket: "elsewhere" })).toBe(
        "InfluxDB answered 400: database not found: elsewhere",
      );
    });

    it("queries single values, newest first from InfluxDB, shown in time order", async () => {
      const text = await run("influxdb.data.query", {
        bucket: "homeassistant",
        measurement: "°C",
        fields: ["value"],
        where: { entity_id: "kitchen_temperature" },
        start: "2026-12-13T10:00:00Z",
        stop: "2026-12-13T11:00:00Z",
        limit: 2,
      });
      expect(lastQuery()).toBe(
        `SELECT "value" FROM "°C" WHERE time >= '2026-12-13T10:00:00Z' AND time < '2026-12-13T11:00:00Z' AND "entity_id" = 'kitchen_temperature' ORDER BY time DESC LIMIT 2`,
      );
      expect(text).toBe(
        "°C in homeassistant, 2026-12-13 10:00 to 2026-12-13 11:00 UTC: 2 rows (the newest 2; more exist or may exist).\n°C: time | value\n- 2026-12-13 10:05:00 | 21.5\n- 2026-12-13 10:10:00 | 21.6\n",
      );
    });

    it("aggregates per window and splits by tag", async () => {
      const text = await run("influxdb.data.query", {
        bucket: "homeassistant",
        measurement: "°C",
        fields: ["value"],
        start: "2026-12-13",
        stop: "2026-12-13T10:00:00+01:00",
        every: "1h",
        by: ["entity_id"],
        pick: "oldest",
      });
      expect(lastQuery()).toBe(
        `SELECT MEAN("value") AS "value" FROM "°C" WHERE time >= '2026-12-13T00:00:00Z' AND time < '2026-12-13T09:00:00Z' GROUP BY time(1h), "entity_id" fill(none) ORDER BY time ASC LIMIT 100`,
      );
      expect(text).toContain("mean per 1h: 3 rows.\n");
      expect(text).toContain(
        "°C (entity_id=kitchen_temperature): time | value\n- 2026-12-13 09:00:00 | 21.25\n- 2026-12-13 08:00:00 | 20.5\n°C (entity_id=living_room_temperature): time | value\n- 2026-12-13 09:00:00 | 19\n",
      );
    });

    it("keeps names and values from breaking out of the query", async () => {
      await run("influxdb.data.query", {
        bucket: "homeassistant",
        measurement: 'W" ; DROP DATABASE "x',
        where: { "entity\\id": "a' OR 1=1 --" },
        start: "-1h",
      });
      const q = lastQuery()!;
      expect(q).toContain(`FROM "W\\" ; DROP DATABASE \\"x" WHERE`);
      expect(q).toContain(`AND "entity\\\\id" = 'a\\' OR 1=1 --'`);
    });

    it("refuses ranges beyond the limits", async () => {
      const before = asked.length;
      expect(
        await run("influxdb.data.query", {
          bucket: "homeassistant",
          measurement: "W",
          start: "-60d",
        }),
      ).toContain("The range spans 60.0 days; single values may span at most 31 days");
      expect(
        await run("influxdb.data.query", {
          bucket: "homeassistant",
          measurement: "W",
          start: "-60d",
          every: "1m",
        }),
      ).toContain("The range holds 86400 windows of 1m; at most 500 are allowed");
      expect(
        await run("influxdb.data.query", {
          bucket: "homeassistant",
          measurement: "W",
          start: "yesterday",
        }),
      ).toContain("start must be a time such as -1h");
      expect(
        await run("influxdb.data.query", {
          bucket: "homeassistant",
          measurement: "W",
          start: "-1h",
          stop: "-2h",
        }),
      ).toBe("start must lie before stop.");
      expect(asked.slice(before).every((a) => !a.url.includes("SELECT"))).toBe(true);
    });

    it("cuts rows at the limit of the settings, also when InfluxDB sends more", async () => {
      settings = { ...settings, max_rows: 3 };
      const text = await run("influxdb.data.query", {
        bucket: "homeassistant",
        measurement: "W",
        start: "-1h",
        limit: 50,
        pick: "oldest",
      });
      expect(lastQuery()).toMatch(/ORDER BY time ASC LIMIT 3$/);
      expect(text).toContain(": 3 rows (the oldest 3; more exist or may exist).\n");
      expect(text).toContain("- 2026-12-13 10:02:00.5 | 102\n");
      expect(text).not.toContain("| 103");
      settings = { ...settings, max_rows: 500 };
    });

    it("runs a raw InfluxQL statement that only reads, with the row limit added", async () => {
      const text = await run("influxdb.query.influxql", {
        bucket: "homeassistant",
        query: 'SELECT * FROM "W" WHERE time > now() - 1h;',
      });
      expect(lastQuery()).toBe('SELECT * FROM "W" WHERE time > now() - 1h LIMIT 500');
      expect(text).toContain(
        "4 rows (times in UTC):\nW: time | value\n- 2026-12-13 10:00:00.5 | 100\n",
      );
      await run("influxdb.query.influxql", {
        bucket: "homeassistant",
        query:
          "select mean(value) from W where time > now() - 1d group by time(1h) offset 2 tz('Europe/Berlin')",
      });
      expect(lastQuery()).toBe(
        "select mean(value) from W where time > now() - 1d group by time(1h) LIMIT 500 offset 2 tz('Europe/Berlin')",
      );
      await run("influxdb.query.influxql", {
        bucket: "homeassistant",
        query: "SHOW TAG KEYS FROM W",
      });
      expect(lastQuery()).toBe("SHOW TAG KEYS FROM W LIMIT 500");
      await run("influxdb.query.influxql", { query: "SHOW DATABASES" });
      expect(lastQuery()).toBe("SHOW DATABASES");
    });

    it("refuses raw statements that write, run on, or have no time range", async () => {
      const queries = () => asked.filter((a) => a.url.startsWith("/query")).length;
      const before = queries();
      const refuse = async (query: string, says: string) =>
        expect(await run("influxdb.query.influxql", { bucket: "homeassistant", query })).toContain(
          says,
        );
      await refuse("DROP DATABASE homeassistant", "Only statements that read are allowed");
      await refuse('SELECT * INTO "copy" FROM "W" WHERE time > now() - 1h', "INTO writes data");
      await refuse(
        'SELECT * FROM "W" WHERE time > now() - 1h; DROP DATABASE homeassistant',
        "exactly one InfluxQL statement",
      );
      await refuse(
        "SELECT * FROM W WHERE time > now() - 1h -- ; DROP",
        "exactly one InfluxQL statement",
      );
      await refuse("SELECT * FROM W", "needs a time range in WHERE");
      await refuse('SELECT * FROM "W" WHERE "x" = \'time', "exactly one InfluxQL statement");
      await refuse(
        "SELECT * FROM W WHERE time > now() - 1h LIMIT 100000",
        "LIMIT may be at most 500",
      );
      expect(queries()).toBe(before);
      // A word inside quotes is no keyword: it passes the check, and InfluxDB still only reads on GET.
      await run("influxdb.query.influxql", {
        bucket: "homeassistant",
        query: 'SELECT "into" FROM W WHERE time > now() - 1h',
      });
      expect(queries()).toBe(before + 1);
    });

    it("queries a retention policy by name", async () => {
      const text = await run("influxdb.data.query", {
        bucket: "homeassistant",
        measurement: "W",
        retention: "short",
        start: "-1h",
      });
      expect(lastQuery()).toContain('SELECT * FROM "short"."W" WHERE time');
      expect(text).toContain("W in homeassistant, retention policy short, ");
    });

    describe("changes", () => {
      const at = "2026-12-13T10:00:00.5Z";
      const point = {
        measurement: "counter",
        tags: { entity_id: "kitchen" },
        fields: { n: 8 },
        time: at,
      };
      const db = { bucket: "homeassistant" };

      it("shows what a write overwrites, and writes only when it is run", async () => {
        const before = changes().length;
        const input = {
          ...db,
          points: [
            point,
            {
              measurement: "a b,c",
              tags: { z: "1", "k=": "x, y" },
              fields: { v: 0.1, t: 'say "hi" \\o', on: true },
              time: at,
            },
          ],
        };
        expect(await preview("influxdb.data.write", input)).toBe(
          "This would write 2 points to homeassistant (retention policy autogen), times in UTC:\n" +
            "- counter (entity_id=kitchen) 2026-12-13 10:00:00.5: n=8 (overwrites n=7)\n" +
            '- a b,c (k==x, y, z=1) 2026-12-13 10:00:00.5: v=0.1, t=say "hi" \\o, on=true\n' +
            "New measurement: a b,c\n",
        );
        expect(changes().length).toBe(before);
        expect(await run("influxdb.data.write", input)).toContain(
          "Wrote 2 points to homeassistant (retention policy autogen).\n",
        );
        const sent = asked[asked.length - 1]!;
        expect(sent.url).toBe("/write?db=homeassistant&rp=autogen&precision=ns");
        expect(sent.body).toBe(
          "counter,entity_id=kitchen n=8i 1797156000500000000\n" +
            'a\\ b\\,c,k\\==x\\,\\ y,z=1 v=0.1,t="say \\"hi\\" \\\\o",on=true 1797156000500000000\n',
        );
      });

      it("writes nothing when one point does not fit", async () => {
        const before = changes().length;
        const refuse = async (bad: object, says: string, more: object = {}) =>
          expect(
            await run("influxdb.data.write", {
              ...db,
              ...more,
              points: [point, { ...point, time: "-1h", ...bad }],
            }),
          ).toContain(says);
        await refuse({ fields: { n: 1.5 } }, "Point 2: this field takes only whole numbers (n)");
        await refuse(
          { fields: { note: 5 } },
          "Point 2: the field note holds string values, this one is a float",
        );
        await refuse(
          { time: at },
          "Point 2: an earlier point has the same measurement, tags and time",
        );
        await refuse({ time: "soon" }, "Point 2: time must be a time");
        await refuse({ tags: { a: "x\\" } }, "does not end with a backslash (a)");
        await refuse({ tags: { a: "x\nW v=1" } }, "Point 2: a tag needs a text");
        await refuse({ tags: { n: "x" } }, "Point 2: this name is a tag and a field (n)");
        await refuse(
          {},
          "homeassistant has no retention policy named long. It has: autogen, short.",
          { retention: "long" },
        );
        expect(
          await run("influxdb.data.write", {
            ...db,
            retention: "short",
            points: [{ ...point, time: "-31d" }],
          }),
        ).toContain("Point 1: it is older than the retention policy short keeps data");
        expect(await run("influxdb.data.write", { bucket: "nope", points: [point] })).toContain(
          "database not found: nope",
        );
        expect(changes().length).toBe(before);
      });

      it("passes on what InfluxDB refuses", async () => {
        expect(
          await run("influxdb.data.write", {
            ...db,
            points: [{ measurement: "late", fields: { v: 1 } }],
          }),
        ).toBe("InfluxDB answered 400: partial write: points beyond retention policy dropped=1");
        expect(
          await run("influxdb.setup.change", { action: "database_create", bucket: "broken" }),
        ).toBe("InfluxDB answered 400: it did not work");
        expect(
          await run("influxdb.setup.change", { action: "database_create", bucket: "forbidden" }),
        ).toContain("The user of the package may not do this in InfluxDB (403)");
      });

      it("counts what a deletion takes before it deletes", async () => {
        const before = changes().length;
        const input = {
          ...db,
          measurement: "°C",
          where: { entity_id: "o'ne" },
          start: "2026-12-13T10:00:00Z",
          stop: "2026-12-13T11:00:00Z",
        };
        expect(await preview("influxdb.data.delete", input)).toBe(
          "This would delete from °C in homeassistant, 2026-12-13 10:00:00 to 2026-12-13 11:00:00 UTC, entity_id=o'ne:\n" +
            "- retention policy autogen, values per field: friendly_name_str (2), value (12)\n" +
            "Whole points go, with every field. This cannot be undone.\n",
        );
        expect(changes().length).toBe(before);
        expect(await run("influxdb.data.delete", input)).toContain(
          "Deleted from °C in homeassistant",
        );
        const range = `WHERE time >= '2026-12-13T10:00:00Z' AND time < '2026-12-13T11:00:00Z' AND "entity_id" = 'o\\'ne'`;
        expect(changes().slice(before)).toEqual([`DELETE FROM "°C" ${range}`]);
        await run("influxdb.data.delete", { ...input, retention: "autogen" });
        expect(changes().slice(before + 1)).toEqual([`DELETE FROM "autogen"."°C" ${range}`]);
      });

      it("deletes nothing by a field, an unknown tag or where there is nothing", async () => {
        const before = changes().length;
        const input = { ...db, measurement: "°C", start: "-1h" };
        expect(await run("influxdb.data.delete", { ...input, where: { value: "9" } })).toContain(
          "°C has no tag named value; only tags can choose what is deleted",
        );
        expect(await run("influxdb.data.delete", { ...input, retention: "short" })).toContain(
          "There is nothing to delete",
        );
        expect(await run("influxdb.data.delete", { ...input, stop: "-2h" })).toBe(
          "start must lie before stop.",
        );
        expect(changes().length).toBe(before);
      });

      it.each([
        [
          { action: "database_create", bucket: 'x"y', duration: "30d" },
          'CREATE DATABASE "x\\"y" WITH DURATION 30d',
          "keeps data 30 days",
        ],
        [
          { action: "database_delete", ...db },
          'DROP DATABASE "homeassistant"',
          "2 measurements (W, °C), 2 retention policies. This cannot be undone.",
        ],
        [
          {
            action: "retention_create",
            ...db,
            retention: "long",
            duration: "forever",
            default: true,
          },
          'CREATE RETENTION POLICY "long" ON "homeassistant" DURATION INF REPLICATION 1 DEFAULT',
          "It becomes the default",
        ],
        [
          { action: "retention_update", ...db, retention: "autogen", duration: "1d" },
          'ALTER RETENTION POLICY "autogen" ON "homeassistant" DURATION 1d SHARD DURATION 1h',
          "Now it keeps data forever; then it keeps data 1 day.\nInfluxDB deletes everything older by itself.",
        ],
        [
          { action: "retention_update", ...db, retention: "short", duration: "52w" },
          'ALTER RETENTION POLICY "short" ON "homeassistant" DURATION 52w',
          "Now it keeps data 30 days; then it keeps data 364 days.\nStatement",
        ],
        [
          { action: "retention_delete", ...db, retention: "short" },
          'DROP RETENTION POLICY "short" ON "homeassistant"',
          "with all data in it",
        ],
        [
          { action: "measurement_delete", ...db, measurement: "°C" },
          'DROP MEASUREMENT "°C"',
          "retention policy autogen: newest value 2026-12-13 10:10:00 UTC",
        ],
        [
          {
            action: "continuous_query_create",
            ...db,
            name: "day",
            fields: ["value"],
            every: "1d",
            fn: "max",
            to_retention: "short",
          },
          'CREATE CONTINUOUS QUERY "day" ON "homeassistant" BEGIN SELECT max("value") AS "value" INTO "homeassistant"."short".:MEASUREMENT FROM "homeassistant"."autogen"./.*/ GROUP BY time(1d), * END',
          "not what is already there",
        ],
        [
          { action: "continuous_query_delete", ...db, name: "hourly" },
          'DROP CONTINUOUS QUERY "hourly" ON "homeassistant"',
          "what it wrote stays",
        ],
      ])("sets up: %j", async (input, statement, says) => {
        const before = changes().length;
        const text = await preview("influxdb.setup.change", input);
        expect(text).toContain("This would happen:\n");
        expect(text).toContain(says);
        expect(text).toContain(`Statement: ${statement}\n`);
        expect(changes().length).toBe(before);
        expect(await run("influxdb.setup.change", input)).toMatch(/^Done\.\n/);
        expect(changes().slice(before)).toEqual([statement]);
      });

      it("refuses a setup that makes no sense", async () => {
        const before = changes().length;
        const refuse = async (input: Record<string, unknown>, says: string) =>
          expect(await run("influxdb.setup.change", { ...db, ...input })).toContain(says);
        await refuse({ action: "database_create" }, "There is already a database");
        await refuse(
          { action: "database_delete", bucket: "_internal" },
          "belongs to InfluxDB itself",
        );
        await refuse(
          { action: "retention_delete", retention: "autogen" },
          "This is the default retention policy",
        );
        await refuse(
          { action: "retention_create", retention: "short", duration: "1d" },
          "already has a retention policy",
        );
        await refuse({ action: "retention_update", retention: "short" }, "Give what should change");
        await refuse(
          { action: "measurement_delete", measurement: "nothing" },
          "There is no measurement named nothing",
        );
        await refuse(
          { action: "continuous_query_delete", name: "x" },
          "no continuous query named x",
        );
        await refuse(
          {
            action: "continuous_query_create",
            name: "x",
            fields: ["v"],
            every: "1h",
            to_retention: "autogen",
          },
          "must be another retention policy",
        );
        expect(changes().length).toBe(before);
      });
    });

    it("explains a wrong password", async () => {
      settings = { ...settings, password: "wrong" };
      expect(await run("influxdb.buckets.list")).toBe(
        "InfluxDB does not accept the user name or password (401): authorization failed. Check the settings of the package and the rights of the token.",
      );
      settings = { ...settings, password: PASSWORD };
    });
  });

  describe("InfluxDB 2", () => {
    beforeAll(() => {
      mode = 2;
      settings = { version: "auto", token: TOKEN, max_rows: 500, max_days: 31 };
    });

    it("gives an overview and lists buckets", async () => {
      expect(await run("influxdb.server.info")).toContain(
        "InfluxDB v2.7.11 (asked in Flux; raw queries in InfluxQL), healthy (ready for queries and writes).\n2 buckets the token may read, and 1 of InfluxDB itself.\n",
      );
      expect(await run("influxdb.buckets.list")).toBe(
        "3 buckets:\n- home: keeps data 30 days; Made-up readings\n- longterm: keeps data forever\n- _monitoring: keeps data 7 days (of InfluxDB itself)\n",
      );
    });

    it("lists measurements, fields, tags and tag values with Flux", async () => {
      expect(await run("influxdb.measurements.list", { bucket: "home", days: 7 })).toBe(
        "3 measurements in home with data in the last 7 days:\n- %\n- W\n- °C\n",
      );
      expect(lastFlux()).toBe(
        'import "influxdata/influxdb/schema"\nschema.measurements(bucket: "home", start: -7d)\n  |> limit(n: 1001)',
      );
      expect(await run("influxdb.schema.get", { bucket: "home", measurement: "°C" })).toBe(
        "°C in home, data of the last 30 days.\nFields (2):\n- value\n- friendly_name_str\nTags (2):\n- domain\n- entity_id\n",
      );
      expect(
        await run("influxdb.tags.values", { bucket: "home", measurement: "°C", tag: "entity_id" }),
      ).toBe("2 values of the tag entity_id in °C:\n- kitchen_temperature\n- living, room\n");
      expect(await run("influxdb.measurements.list", { bucket: "missing" })).toBe(
        'There is no bucket named "missing", or the token may not read it. buckets.list shows the buckets.',
      );
    });

    it("queries single values as series", async () => {
      const text = await run("influxdb.data.query", {
        bucket: "home",
        measurement: "°C",
        where: { entity_id: "kitchen_temperature" },
        start: "2026-12-13T10:00:00Z",
        stop: "2026-12-13T11:00:00Z",
        limit: 10,
      });
      expect(lastFlux()).toBe(
        [
          'from(bucket: "home")',
          "  |> range(start: 2026-12-13T10:00:00Z, stop: 2026-12-13T11:00:00Z)",
          '  |> filter(fn: (r) => r._measurement == "°C")',
          '  |> filter(fn: (r) => r["entity_id"] == "kitchen_temperature")',
          "  |> tail(n: 10)",
          '  |> drop(columns: ["_start", "_stop"])',
        ].join("\n"),
      );
      expect(text).toBe(
        "°C in home, 2026-12-13 10:00 to 2026-12-13 11:00 UTC: 3 rows.\nvalue (domain=sensor, entity_id=kitchen_temperature):\n- 2026-12-13 10:05:00 21.5\n- 2026-12-13 10:10:00.25 21.6\nfriendly_name_str (domain=sensor, entity_id=kitchen_temperature):\n- 2026-12-13 10:05:00 Kitchen\n",
      );
    });

    it("aggregates per window with Flux", async () => {
      const text = await run("influxdb.data.query", {
        bucket: "home",
        measurement: "°C",
        fields: ["value", "other"],
        start: "-1d",
        every: "1h",
        fn: "max",
        by: ["entity_id"],
        pick: "oldest",
      });
      expect(lastFlux()).toContain(
        [
          '  |> filter(fn: (r) => r._field == "value" or r._field == "other")',
          '  |> group(columns: ["_measurement", "_field", "entity_id"])',
          "  |> aggregateWindow(every: 1h, fn: max, createEmpty: false)",
          "  |> limit(n: 100)",
        ].join("\n"),
      );
      expect(text).toContain(", max per 1h: 3 rows.\n");
      expect(text).toContain(
        "value (entity_id=kitchen_temperature):\n- 2026-12-13 08:00:00 20.5\n- 2026-12-13 09:00:00 21.25\nvalue (entity_id=living_room_temperature):\n- 2026-12-13 09:00:00 19\n",
      );
    });

    it("escapes names in Flux strings", async () => {
      await run("influxdb.data.query", {
        bucket: "home",
        measurement: 'x") |> to(bucket: "y',
        where: { tag: "${secret}\\" },
        start: "-1h",
      });
      const f = lastFlux();
      expect(f).toContain('r._measurement == "x\\") |> to(bucket: \\"y")');
      expect(f).toContain('r["tag"] == "\\${secret}\\\\")');
    });

    it("passes Flux errors on", async () => {
      expect(
        await run("influxdb.data.query", {
          bucket: "home",
          measurement: "°C",
          fields: ["broken"],
          start: "-1h",
          every: "5m",
        }),
      ).toBe("InfluxDB answered 400: unsupported input type for mean aggregate: string");
      expect(
        await run("influxdb.data.query", { bucket: "home", measurement: "nonsense", start: "-1h" }),
      ).toBe("InfluxDB answered 400: compilation failed: nonsense");
    });

    it("runs raw InfluxQL through the 1.x API, never raw Flux", async () => {
      await run("influxdb.query.influxql", {
        bucket: "home",
        query: "SELECT * FROM W WHERE time > now() - 5m",
      });
      expect(lastQuery()).toBe("SELECT * FROM W WHERE time > now() - 5m LIMIT 500");
      expect(
        await run("influxdb.query.influxql", {
          bucket: "nodbrp",
          query: "SELECT * FROM W WHERE time > now() - 5m",
        }),
      ).toContain("The bucket needs a DBRP mapping");
    });

    it("changes nothing", async () => {
      expect(
        await run("influxdb.data.delete", { bucket: "home", measurement: "W", start: "-1h" }),
      ).toBe(
        "Changing something works only with InfluxDB 1 so far; InfluxDB 2 and 3 can only be read.",
      );
    });

    it("needs a token and explains a wrong one", async () => {
      settings = { ...settings, token: "" };
      expect(await run("influxdb.buckets.list")).toBe(
        "InfluxDB 2 needs a token. Set a read-only token in the settings of the package.",
      );
      settings = { ...settings, token: "wrong" };
      expect(await run("influxdb.buckets.list")).toContain(
        "InfluxDB does not accept the token (401)",
      );
      settings = { ...settings, token: TOKEN };
    });
  });

  describe("InfluxDB 3", () => {
    beforeAll(() => {
      mode = 3;
      settings = { version: "auto", token: TOKEN };
    });

    it("finds the version through /ping and asks in InfluxQL", async () => {
      expect(await run("influxdb.server.info")).toContain("InfluxDB 3.2.0 (asked in InfluxQL).\n");
      expect(await run("influxdb.measurements.list", { bucket: "homeassistant" })).toBe(
        "3 measurements in homeassistant:\n- %\n- W\n- °C\n",
      );
    });

    it("works with the version set by hand", async () => {
      settings = { version: "3", token: TOKEN };
      expect(await run("influxdb.buckets.list")).toBe(
        "2 databases:\n- _internal\n- homeassistant\n",
      );
    });
  });

  it("reads through GET, except Flux, which the package writes itself", () => {
    // POST /query and /write are the changes on InfluxDB 1; that previews send none is checked with each of them.
    for (const a of asked) {
      if (a.method === "POST") expect(a.url).toMatch(/^\/(api\/v2\/query\?orgID=|query$|write\?)/);
      else expect(a.method).toBe("GET");
    }
    expect(asked.some((a) => /^\s*\|> (to|http\.post|sql\.to)\(/m.test(a.body))).toBe(false);
  });

  it("never shows the token or the password", () => {
    const all = answers.join("\n");
    expect(all).not.toContain(TOKEN);
    expect(all).not.toContain(PASSWORD);
  });
});
