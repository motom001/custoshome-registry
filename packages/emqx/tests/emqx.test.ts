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

/**
 * The emqx package in the real runner of @basis-app/packages, against a made-up EMQX with the paths and answers of its
 * API. Made-up data only. Needs the module: run npm run build:code first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const KEY = "made-up-key";
const SECRET = "made-up-secret-key-7";
const AT = "2026-12-29T19:36:14.726+00:00";

type Json = Record<string, unknown>;
const client = (clientid: string, username: string, ip: string, more: Json = {}) => ({
  clientid,
  username,
  ip_address: ip,
  connected: true,
  connected_at: AT,
  listener: "tcp:default",
  proto_name: "MQTT",
  proto_ver: 5,
  keepalive: 60,
  clean_start: true,
  subscriptions_cnt: 1,
  recv_msg: 4,
  send_msg: 9,
  "send_msg.dropped": 0,
  ...more,
});
const CLIENTS = [
  client("ha", "homeassistant", "192.0.2.10"),
  client("lamp/1", "undefined", "192.0.2.21", { "send_msg.dropped": 3 }),
  client("panel", "wall", "192.0.2.22", { connected: false, disconnected_at: AT }),
];
const SUBSCRIPTIONS = [
  { clientid: "ha", topic: "homeassistant/#", qos: 0 },
  { clientid: "ha", topic: "home/+/state", qos: 1 },
  { clientid: "ha", topic: "home/#", qos: 0 },
  { clientid: "lamp/1", topic: "home/lamp/set", qos: 1 },
  { clientid: "panel", topic: "$share/wall/home/lamp/state", qos: 0 },
  { clientid: "ha", topic: "#", qos: 0 },
];
const discovery = (o: Json) => JSON.stringify(o);
const START: Record<string, string> = {
  "$SYS/brokers": "emqx@node",
  "home/lamp/state": '{"state":"ON","brightness":120}',
  "home/lamp/available": "offline",
  "home/multi/available": '{"state":"offline"}',
  "bridge/info":
    '{"version":"2","mqtt":{"user":"z","password":"made-up-pw"},"network_key":[1,2,3],"code":"4711","error":{"code":7}}',
  "home/text": "token=made-up-pw",
  "zwave/state":
    '{"homeId":"made-up-home","networkKeys":{"S0":"made-up-pw","S2":{"key":"made-up-pw"}},"expandedNetworkKeys":[["made-up-pw"]],"publicKey":"open"}',
  "zwave/driver/networkKeys": '{"S0":"made-up-pw"}',
  "zwave/wifi/password": "made-up-pw",
  "home/bin": "\u0000\u0001",
  "homeassistant/light/lamp/config": discovery({
    "~": "home/lamp",
    name: "Lamp",
    uniq_id: "lamp1",
    dev: { name: "Hall" },
    cmd_t: "~/set",
    avty_t: "~/available",
  }),
  "homeassistant/switch/old/config": discovery({
    name: "Old",
    unique_id: "s1",
    command_topic: "gone/set",
  }),
  "homeassistant/switch/twin/config": discovery({ name: "Twin", unique_id: "s1" }),
  "homeassistant/sensor/bare/config": discovery({ name: "Bare" }),
  "homeassistant/sensor/broken/config": "{nope",
  "homeassistant/device/multi/config": discovery({
    device: { name: "Multi" },
    availability: [{ topic: "home/multi/available" }],
    components: {
      a: { platform: "sensor", name: "Temperature", unique_id: "m1" },
      b: { platform: "sensor", name: "Humidity", unique_id: "m2" },
    },
  }),
};

let kept = { ...START };
let bans: Json[] = [];
let traces: Json[] = [];
let traceLog = "";
let clients: unknown[] = CLIENTS;
let ruleOn = true;
let role = 200;
const changes: string[] = [];
const answers: string[] = [];
let server: Server;
let tools: Map<string, PackageToolHandle>;
let secret = SECRET;

/** Topic filters as EMQX applies them to retained messages. */
const fits = (filter: string, topic: string) =>
  new RegExp(
    `^${filter.replace(/[$.]/g, "\\$&").replace(/\+/g, "[^/]+").replace(/\/#$/, "(/.*)?").replace(/^#$/, ".*")}$`,
  ).test(topic);

beforeAll(async () => {
  server = createServer((req, res) => {
    let body = "";
    req.on("data", (c) => (body += c));
    req.on("end", () => {
      const json = (value: unknown, status = 200) => {
        res.writeHead(status, { "content-type": "application/json" });
        res.end(status === 204 ? undefined : JSON.stringify(value));
      };
      if (
        req.headers.authorization !== `Basic ${Buffer.from(`${KEY}:${SECRET}`).toString("base64")}`
      )
        return json({ code: "BAD_API_KEY_OR_SECRET", message: "Check api_key/api_secret" }, 401);
      const url = new URL(req.url ?? "/", "http://emqx");
      const path = url.pathname.replace("/api/v5", "");
      const q = url.searchParams;
      if (req.method !== "GET") {
        if (role !== 200) return json({ code: "UNAUTHORIZED_ROLE", message: "no" }, role);
        changes.push(`${req.method} ${path}${body ? ` ${body}` : ""}`);
      }
      const list = (all: unknown[]) => {
        const limit = Number(q.get("limit") ?? 100);
        const page = Number(q.get("page") ?? 1);
        const data = all.slice((page - 1) * limit, page * limit);
        return json({ data, meta: { limit, page, hasnext: page * limit < all.length } });
      };
      const one = (prefix: string) =>
        path.startsWith(prefix) ? decodeURIComponent(path.slice(prefix.length)) : null;
      const missing = () => json({ code: "NOT_FOUND", message: "not there" }, 404);

      if (path === "/nodes")
        return json([
          {
            node: "emqx@node",
            version: "6.3.4",
            edition: "Enterprise",
            node_status: "running",
            uptime: 3 * 86_400_000,
            memory_used: "700M",
            memory_total: "15G",
          },
        ]);
      if (path === "/monitor_current")
        return json({
          connections: 3,
          live_connections: 2,
          subscriptions: 6,
          retained_msg_count: 12,
          received_msg_rate: 5,
          sent_msg_rate: 7,
          dropped_msg_rate: 0,
        });
      if (path === "/listeners")
        return json([
          { type: "tcp", bind: ":1883", enable: true, status: { running: true } },
          { type: "ssl", bind: ":8883", enable: true, status: { running: false } },
        ]);
      if (path === "/license")
        return json({ type: "community", expiry: false, expiry_at: "2029-03-01" });
      if (path === "/alarms")
        return list([{ name: "high_cpu", message: "95% busy", activate_at: AT }]);
      if (path === "/clients") return list(clients);
      const id = one("/clients/");
      if (id !== null) {
        const [name, sub] = id.endsWith("/subscriptions") ? [id.slice(0, -14), true] : [id, false];
        if (sub) return json(SUBSCRIPTIONS.filter((s) => s.clientid === name));
        const found = CLIENTS.find((c) => c.clientid === name);
        if (!found) return json({ code: "CLIENTID_NOT_FOUND", message: "no" }, 404);
        return req.method === "DELETE" ? json(null, 204) : json(found);
      }
      if (path === "/subscriptions") return list(SUBSCRIPTIONS);
      if (path === "/mqtt/retainer/messages")
        return list(
          Object.keys(kept)
            .filter((t) => !q.get("topic") || fits(q.get("topic")!, t))
            .map((topic) => ({ topic, qos: 0, publish_at: AT, from_clientid: "lamp/1" })),
        );
      const topic = one("/mqtt/retainer/message/");
      if (topic !== null) {
        if (!(topic in kept)) return missing();
        if (req.method === "DELETE") {
          delete kept[topic];
          return json(null, 204);
        }
        return json({
          topic,
          qos: 1,
          publish_at: AT,
          from_clientid: "lamp/1",
          from_username: "undefined",
          payload: Buffer.from(kept[topic]!).toString("base64"),
        });
      }
      if (path === "/publish") {
        const m = JSON.parse(body);
        if (m.retain && m.payload) kept[m.topic] = m.payload;
        else if (m.retain) delete kept[m.topic];
        return m.topic.startsWith("home/")
          ? json({ id: "1" })
          : json({ message: "no_matching_subscribers", reason_code: 16 }, 202);
      }
      if (path === "/banned" && req.method === "GET") return list(bans);
      if (path === "/banned") {
        bans.push({ until: "infinity", ...JSON.parse(body) });
        return json(bans.at(-1));
      }
      if (path.startsWith("/banned/")) {
        bans = [];
        return json(null, 204);
      }
      if (path === "/authentication")
        return json([
          { id: "password_based:built_in_database", backend: "built_in_database", enable: true },
          { id: "password_based:mysql", backend: "mysql", enable: false, password: "made-up-pw" },
        ]);
      if (path === "/authentication/password_based%3Abuilt_in_database/users")
        return list([{ user_id: "wall", is_superuser: false }]);
      if (path === "/authorization/settings") return json({ no_match: "deny" });
      if (path === "/authorization/sources")
        return json({
          sources: [
            { type: "file", enable: true, rules: "%% a comment\n\n{allow, all}.\n" },
            { type: "built_in_database", enable: true },
          ],
        });
      if (path === "/authorization/sources/built_in_database/rules/users")
        return list([
          {
            username: "wall",
            rules: [{ permission: "allow", action: "subscribe", topic: "home/#" }],
          },
        ]);
      if (path === "/authorization/sources/built_in_database/rules/clients") return list([]);
      if (path === "/authorization/sources/built_in_database/rules/all")
        return json({ rules: [{ permission: "deny", action: "publish", topic: "locks/#" }] });
      const rule = { id: "r1", name: "to hook", sql: 'SELECT * FROM "home/#"', enable: ruleOn };
      if (path === "/rules") return list([{ ...rule, actions: ["http:act"] }]);
      if (path === "/rules/r1") {
        if (req.method === "PUT") ruleOn = JSON.parse(body).enable;
        return json(rule);
      }
      const hook = {
        type: "http",
        name: "hook",
        enable: true,
        status: "disconnected",
        status_reason: "Connection refused",
        headers: { authorization: "made-up-pw" },
      };
      if (path === "/connectors") return json([hook]);
      if (path === "/connectors/http%3Ahook") return json(hook);
      if (path === "/connectors/http%3Ahook/start") return json(null, 204);
      if (path === "/actions" || path === "/sources") return json([]);
      if (path === "/trace" && req.method === "GET") return json(traces);
      if (path === "/trace") {
        const t = JSON.parse(body);
        traces.push({ ...t, status: "running", log_size: { "emqx@node": 1 } });
        return json(traces.at(-1));
      }
      const log = /^\/trace\/([^/]+)\/log$/.exec(path);
      if (log) {
        // Small pieces that end in the middle of a line, as EMQX cuts them.
        const from = Number(q.get("position") ?? 0);
        const items = traceLog.slice(from, from + 90);
        return json({ items, meta: { bytes: 90, position: from + items.length } });
      }
      const trace = one("/trace/");
      if (trace !== null && req.method === "DELETE") {
        traces = traces.filter((t) => t.name !== trace);
        return json(null, 204);
      }
      missing();
    });
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  const base = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/emqx.wasm`);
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
  runner.useSettings(async () => ({ address: `${base}/`, api_key: KEY, secret_key: secret }));
  await runner.load([
    { id: "emqx", name: "EMQX", version: "0.1.0", module, code: code!, confirmed: [base] },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(() => new Promise<void>((done) => server.close(() => done())));
beforeEach(() => {
  kept = { ...START };
  bans = [];
  traces = [];
  traceLog = "";
  ruleOn = true;
  changes.length = 0;
});

const answer = (result: unknown) => {
  answers.push(JSON.stringify(result));
  return typeof result === "string" ? result : (result as { text: string }).text;
};
const run = async (name: string, input: Json = {}) =>
  answer(await tools.get(`emqx.${name}`)!.run(input));
/** What the person sees before they confirm; it must change nothing. */
const preview = async (name: string, input: Json) => {
  const before = changes.length;
  const text = answer(await tools.get(`emqx.${name}`)!.preview!(input));
  expect(changes.length).toBe(before);
  return text;
};

describe("emqx package", () => {
  it("offers ten tools that read and six that write with a preview", () => {
    const kinds = (kind: string) => [...tools.values()].filter((t) => t.kind === kind);
    expect(kinds("read")).toHaveLength(10);
    expect(
      kinds("write")
        .map((t) => t.name)
        .sort(),
    ).toEqual([
      "emqx.access.change",
      "emqx.clients.disconnect",
      "emqx.messages.publish",
      "emqx.retained.delete",
      "emqx.rules.change",
      "emqx.topics.listen",
    ]);
    expect(kinds("write").every((t) => t.preview)).toBe(true);
  });

  it("gives an overview", async () => {
    expect(await run("system.info")).toBe(
      "EMQX Enterprise 6.3.4 on emqx@node: running, up 3 days, memory of the machine 700M of 15G used\n" +
        "Clients: 2 connected, 1 with sessions kept while offline\n" +
        "Subscriptions: 6; retained messages: 12\n" +
        "Messages per second: 5 in, 7 out, 0 dropped (also those nobody listens to)\n" +
        "Listens on: tcp :1883, ssl :8883 (NOT RUNNING)\n" +
        "Licence: community, until 2029-03-01\n" +
        "ALARMS:\n- high_cpu: 95% busy, since 2026-12-29 19:36 UTC\n",
    );
  });

  it("lists clients, filters them and shows one", async () => {
    const all = await run("clients.list");
    expect(all).toContain("3 clients:\n- ha: user homeassistant, 192.0.2.10, connected since");
    expect(all).toContain("- lamp/1: 192.0.2.21, connected since 2026-12-29 19:36 UTC, 1 sub");
    expect(all).toContain("sent 4, got 9, 3 DROPPED\n");
    expect(await run("clients.list", { state: "offline" })).toContain("1 client:\n- panel:");
    expect(await run("clients.list", { query: "WALL" })).toContain("1 client:\n- panel:");
    expect(await run("clients.list", { query: "nobody" })).toBe("No client fits.");
    const one = await run("clients.get", { client: "lamp/1" });
    expect(one).toContain("User: none\nFrom: 192.0.2.21, over tcp:default, MQTT 5\n");
    expect(one).toContain("Listens to:\n- home/lamp/set (QoS 1)\n");
    expect(await run("clients.get", { client: "x" })).toContain("knows no client with this id");
  });

  it("reads every page of a long list", async () => {
    clients = Array.from({ length: 2300 }, (_, i) => client(`c${i}`, "u", "192.0.2.1"));
    const text = await run("clients.list", { limit: 2 });
    clients = CLIENTS;
    expect(text).toMatch(/^2300 clients \(the first ones\):\n- c0: .*\n- c1: .*\n$/);
  });

  it("knows who a topic reaches, by the rules of MQTT", async () => {
    const who = async (topic: string) =>
      (await run("subscriptions.list", { topic }))
        .split("\n")
        .slice(1, -1)
        .map((l) => l.slice(2).replace(/ \(QoS.*/, ""));
    expect(await who("home/lamp/state")).toEqual([
      "ha: home/+/state",
      "ha: home/#",
      "panel: $share/wall/home/lamp/state",
      "ha: #",
    ]);
    expect(await who("home")).toEqual(["ha: home/#", "ha: #"]);
    expect(await who("homes/x")).toEqual(["ha: #"]);
    expect(await who("home/a/b/state")).toEqual(["ha: home/#", "ha: #"]);
    expect(await run("subscriptions.list", { topic: "$SYS/brokers" })).toBe(
      "Nobody listens to this topic right now.",
    );
    expect(await run("subscriptions.list", { topic: "home/#" })).toContain("one exact topic");
    expect(await run("subscriptions.list", { client: "lamp" })).toContain("1 subscription,");
  });

  it("lists retained messages, with their content and without secrets", async () => {
    const list = await run("retained.list");
    expect(list).toContain("15 retained messages:\n- home/lamp/state (2026-12-29 19:36 UTC, from");
    expect(list).not.toContain("$SYS");
    const home = await run("retained.list", { filter: "home/#", payloads: true });
    expect(home).toContain(
      '- home/lamp/state (2026-12-29 19:36 UTC): {"state":"ON","brightness":120}\n',
    );
    expect(home).toContain("- home/bin (2026-12-29 19:36 UTC): (2 bytes of binary data)\n");
    expect(home).toContain("(16 bytes, not shown: it names a password or key)");
    expect(await run("retained.list", { filter: "home/#/x" })).toContain("# only at the very end");
    expect(await run("retained.get", { topic: "bridge/info" })).toBe(
      "bridge/info\nSent 2026-12-29 19:36 UTC by lamp/1, QoS 1\n" +
        '{"version":"2","mqtt":{"user":"z","password":"(hidden)"},"network_key":"(hidden)","code":"(hidden)","error":{"code":7}}',
    );
    expect(await run("retained.get", { topic: "zwave/state" })).toContain(
      '{"homeId":"made-up-home","networkKeys":"(hidden)","expandedNetworkKeys":"(hidden)","publicKey":"open"}',
    );
    for (const topic of ["zwave/driver/networkKeys", "zwave/wifi/password"])
      expect(await run("retained.get", { topic })).toMatch(/\n\(hidden\)$/);
    expect(await run("retained.get", { topic: "no/such" })).toBe(
      "There is no retained message on this topic.",
    );
  });

  it("checks what devices announce to Home Assistant", async () => {
    const text = await run("home_assistant.check");
    expect(text).toMatch(/^6 entities are announced to Home Assistant on 6 topics\.\n/);
    expect(text).not.toContain("NOBODY");
    expect(text).toContain("Broken or doubtful (3):\n");
    expect(text).toContain("twin/config: the unique_id s1 is also announced on homeassistant/");
    expect(text).toContain("bare/config: no unique_id");
    expect(text).toContain("broken/config: the message is not a JSON object");
    expect(text).toContain(
      "Offline by their own word (3):\n- light Hall / Lamp: home/lamp/available says so\n" +
        "- sensor Multi / Temperature: home/multi/available says so\n",
    );
    // "#" of ha would hear gone/set, too.
    expect(text).not.toContain("Commands nobody listens to");
    const all = SUBSCRIPTIONS.pop()!;
    expect(await run("home_assistant.check")).toContain(
      "Commands nobody listens to, so switching does nothing (1):\n- switch Old: gone/set\n",
    );
    SUBSCRIPTIONS.push(all);
    expect(await run("home_assistant.check", { prefix: "other" })).toContain("No device announces");
  });

  it("shows who may do what, and rules, without credentials", async () => {
    expect(await run("access.list")).toBe(
      "Sign-in, tried in this order:\n- password_based:built_in_database\n  - wall\n- password_based:mysql (off)\n" +
        "Who may send and read which topic, tried in this order:\n- file\n  {allow, all}.\n- built_in_database\n" +
        "  - user wall: allow subscribe home/#\n  - everyone: deny publish locks/#\n" +
        "When no rule fits: deny\nBanned: nobody\n",
    );
    expect(await run("rules.list")).toBe(
      'Rules:\n- to hook (id r1): on\n  SELECT * FROM "home/#"\n  then: http:act\n' +
        "Connectors:\n- http:hook: NOT CONNECTED, Connection refused\n",
    );
  });

  it("sends a message after naming who gets it", async () => {
    const input = { action: "send", topic: "home/lamp/set", payload: '{"state":"OFF"}', qos: 1 };
    const seen = await preview("messages.publish", input);
    expect(seen).toContain('Would send to home/lamp/set (QoS 1): {"state":"OFF"}\n');
    expect(seen).toContain("2 clients listen to this topic: ha (home/#), lamp/1 (home/lamp/set)\n");
    expect(await run("messages.publish", input)).toBe("Sent to home/lamp/set.");
    expect(changes).toEqual([
      'POST /publish {"topic":"home/lamp/set","payload":"{\\"state\\":\\"OFF\\"}","qos":1,"retain":false}',
    ]);
    const keep = { action: "retain", topic: "home/lamp/state", payload: "new" };
    expect(await preview("messages.publish", keep)).toContain(
      'It replaces the retained message from 2026-12-29 19:36 UTC: {"state":"ON","brightness":120}\n',
    );
    await run("messages.publish", keep);
    expect(kept["home/lamp/state"]).toBe("new");
    changes.length = 0;
    for (const [topic, payload, why] of [
      ["home/#", "x", "one exact topic"],
      ["$SYS/x", "x", "belong to EMQX"],
      ["home/lamp/state", "", "Use retained.delete"],
    ])
      expect(await run("messages.publish", { action: "retain", topic, payload })).toContain(why);
    expect(changes).toEqual([]);
  });

  it("deletes retained messages, all or none", async () => {
    const topics = ["home/lamp/state", "homeassistant/switch/old/config"];
    const quiet = await preview("retained.delete", { action: "delete", topics });
    expect(quiet).toContain('- home/lamp/state: {"state":"ON","brightness":120}\n');
    expect(quiet).toContain("with the action clear it removes them at once");
    expect(await run("retained.delete", { action: "delete", topics })).toBe(
      "Deleted 2 retained messages.",
    );
    expect(changes).toEqual([
      "DELETE /mqtt/retainer/message/home%2Flamp%2Fstate",
      "DELETE /mqtt/retainer/message/homeassistant%2Fswitch%2Fold%2Fconfig",
    ]);
    changes.length = 0;
    const twin = ["homeassistant/switch/twin/config"];
    expect(await preview("retained.delete", { action: "clear", topics: twin })).toContain(
      "Home Assistant removes the devices and entities announced there.",
    );
    await run("retained.delete", { action: "clear", topics: twin });
    expect(changes).toEqual([
      `POST /publish {"topic":"${twin[0]}","payload":"","qos":1,"retain":true}`,
    ]);
    changes.length = 0;
    expect(
      await run("retained.delete", { action: "delete", topics: ["bridge/info", "no/such"] }),
    ).toBe("Nothing was deleted. There is no retained message on:\n- no/such\n");
    expect(changes).toEqual([]);
  });

  it("disconnects and bans", async () => {
    expect(await preview("clients.disconnect", { client: "lamp/1" })).toContain(
      "Would disconnect lamp/1 (192.0.2.21, connected since 2026-12-29 19:36 UTC)",
    );
    await run("clients.disconnect", { client: "lamp/1" });
    expect(changes).toEqual(["DELETE /clients/lamp%2F1"]);
    changes.length = 0;

    const ban = { action: "ban", by: "address", who: "192.0.2.22", minutes: 10, reason: "test" };
    expect(await preview("access.change", ban)).toBe(
      "Would ban the address 192.0.2.22 for 10 minutes.\nThat puts out 1 connected or kept client: panel\n",
    );
    const before = Date.now();
    await run("access.change", ban);
    const sent = JSON.parse(changes[0]!.replace("POST /banned ", ""));
    expect(sent).toMatchObject({ as: "peerhost", who: "192.0.2.22", reason: "test" });
    expect(Math.abs(Date.parse(sent.until) - before - 600_000)).toBeLessThan(5000);
    expect(await run("access.change", ban)).toContain("banned already");
    expect(await run("access.list")).toContain("Banned:\n- peerhost 192.0.2.22, until ");
    changes.length = 0;
    await run("access.change", { action: "unban", by: "address", who: "192.0.2.22" });
    expect(changes).toEqual(["DELETE /banned/peerhost/192.0.2.22"]);
    expect(await run("access.change", { action: "unban", by: "user", who: "x" })).toBe(
      "This user is not banned.",
    );
  });

  it("switches a rule and connects a connector again", async () => {
    expect(await preview("rules.change", { action: "rule_off", id: "r1" })).toBe(
      'Would switch the rule to hook off:\nSELECT * FROM "home/#"',
    );
    await run("rules.change", { action: "rule_off", id: "r1" });
    expect(await run("rules.change", { action: "rule_off", id: "r1" })).toContain("off already");
    await run("rules.change", { action: "connector_start", id: "http:hook" });
    expect(changes).toEqual([
      'PUT /rules/r1 {"enable":false}',
      "POST /connectors/http%3Ahook/start",
    ]);
    expect(await run("rules.change", { action: "rule_on", id: "r2" })).toContain("no rule with");
  });

  it("listens to a topic and shows what came", async () => {
    traces = [{ name: "mine", topic: "x", status: "running" }]; // a trace somebody else made
    expect(await run("topics.heard")).toBe("There is no recording. topics.listen starts one.");
    const start = { action: "start", topic: "home/#", minutes: 3 };
    expect(await preview("topics.listen", start)).toContain("for 3 minutes what is sent to home/#");
    await run("topics.listen", start);
    const made = JSON.parse(changes[0]!.replace("POST /trace ", ""));
    expect(made).toMatchObject({ type: "topic", topic: "home/#", formatter: "json" });
    expect(made.name).toMatch(/^custoshome_\d+$/);

    const line = (msg: string, topic: string, payload: string, clientid?: string) =>
      `${JSON.stringify({ time: "2026-12-29T19:42:24.1+00:00", msg, meta: { topic, payload, clientid } })}\n`;
    traceLog =
      line("authorization_matched_allow", "home/a", "", "lamp/1") +
      line("publish_to", "home/a", '{"v":1,"password":"made-up-pw"}', "lamp/1") +
      line("publish_to", "home/ä", "zwei\nZeilen", "lamp/1") +
      line("publish_to", "home/a", '{"v":2,"token":"made-up-pw...(90 bytes)') +
      line("publish_to", "home/a", "last", "lamp/1");
    const text = await run("topics.heard", { limit: 3 });
    expect(text).toContain("heard 4 messages on home/#, still listening until ");
    expect(text).toContain("2 topics:\n- home/a: 3\n- home/ä: 1\nThe last messages, newest first");
    expect(text.split("\n").slice(5, 8)).toEqual([
      "- 19:42:24 home/a (lamp/1): last",
      "- 19:42:24 home/a (the HTTP API): (39 bytes, not shown: it names a password or key)",
      "- 19:42:24 home/ä (lamp/1): zwei Zeilen",
    ]);
    expect(await run("topics.heard", { recording: made.name })).toContain(
      'home/a (lamp/1): {"v":1,"password":"(hidden)"}',
    );
    await run("topics.listen", { action: "delete", recording: made.name });
    expect(changes.at(-1)).toBe(`DELETE /trace/${made.name}`);
    expect(traces).toHaveLength(1);
  });

  it("says what is wrong with the key, and never shows secrets", async () => {
    role = 403;
    expect(
      await run("messages.publish", { action: "send", topic: "home/x", payload: "x" }),
    ).toContain("The API key may not do this (403).");
    role = 200;
    secret = "wrong";
    expect(await run("system.info")).toContain("does not accept the API key or its secret (401)");
    secret = SECRET;
    for (const hidden of [SECRET, "made-up-pw", "4711"])
      expect(answers.join("\n")).not.toContain(hidden);
  });
});
