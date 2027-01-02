import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import {
  PackageRunner,
  type PackageToolHandle,
  memoryLogger,
  memoryStore,
  parseManifestText,
  readCode,
} from "@basis-app/packages";
import { afterAll, afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { previewText } from "../../../scripts/preview.ts";
import { MadeUpBroker } from "./broker.ts";

/**
 * The MQTT package in the real runner of @basis-app/packages, over a real TCP connection to a made-up broker in the
 * test. Made-up data only. Needs the module: run npm run build:code first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const USER = { name: "reporter", password: "made-up-password-7" };

type Json = Record<string, unknown>;
type Answer = { text: string; failed?: boolean; data: Json };
type Sent = { topic: string; ok: boolean; status: string; error?: string }[];

let broker: MadeUpBroker;
let settings: Record<string, Json>;
let runner: PackageRunner;
let tools: Map<string, PackageToolHandle>;
const logger = memoryLogger();
const answers: string[] = [];

/** Two connections to the same broker, each with its own topics. */
beforeAll(async () => {
  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/mqtt.wasm`);
  } catch {
    throw new Error("Build the module first: npm run build:code in the registry root");
  }
  broker = new MadeUpBroker();
  const address = `http://127.0.0.1:${await broker.start()}`;
  settings = {
    reports: { address, username: USER.name, password: USER.password },
    home: { address, username: USER.name, password: USER.password },
  };
  runner = new PackageRunner({
    app,
    accounts: {
      ensure: async (p) => ({ id: `svc-${p.id}` }),
      remove: async () => {},
      paused: async () => false,
      call: async () => ({ status: 403, body: new Uint8Array() }),
    },
    store: memoryStore(),
    logger,
    limits: { seconds: 30 },
  });
  runner.useSettings(async (_id, instance) => settings[instance ?? ""] ?? {});
  await runner.load([
    {
      id: "mqtt",
      name: "MQTT",
      version: "0.0.1",
      module,
      code: code!,
      confirmed: [],
      instances: ["reports", "home"].map((id) => ({ id, name: id, confirmed: [address] })),
    },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(() => broker.stop());

beforeEach(() => {
  broker.options = { version: 5, user: USER, denied: [], unreadable: [] };
  broker.retained = new Map();
  broker.received = [];
  broker.clients = [];
  broker.types = [];
  broker.inFlight = 0;
  Object.assign(settings.reports!, {
    username: USER.name,
    password: USER.password,
    client_id: "",
    read_topics: "",
    write_topics: "reports/#\nhomeassistant/device/reports/config",
  });
  Object.assign(settings.home!, { read_topics: "home/#\n  sensors/+/state  \n", write_topics: "" });
});
afterEach(async () => {
  await expect.poll(() => broker.connected).toBe(0);
});

const tool = (name: string) => {
  const t = [...tools.values()].find((x) => x.name.endsWith(name));
  if (!t) throw new Error(`no tool ${name} in ${[...tools.keys()].join(", ")}`);
  return t;
};
const ask = async (instance: string, name: string, input: Json = {}) => {
  const a = (await tool(name).run({ ...input, instance })) as unknown as Answer;
  answers.push(JSON.stringify(a));
  return a;
};
const publish = (input: Json) => many([input]);
const many = (messages: Json[]) => ask("reports", "messages.publish", { messages });
const states = (a: Answer) => (a.data.results as Sent).map((m) => m.status);

describe("connection", () => {
  it("says with what it is connected and what it may do", async () => {
    const a = await ask("reports", "connection.status");
    expect(a.failed).toBeUndefined();
    expect(a.data).toMatchObject({ connected: true, tls: false, protocol: "5" });
    expect(a.text).toContain("May read: none");
    expect(a.text).toContain("May write: reports/#, homeassistant/device/reports/config");
  });

  it("falls back to MQTT 3.1.1 and says what that means", async () => {
    broker.options.version = 4;
    const a = await ask("reports", "connection.status");
    expect(a.data).toMatchObject({ connected: true, protocol: "3.1.1" });
    expect(a.text).toContain("does not say when its own rules drop it");
    expect(states(await publish({ topic: "reports/a", payload: "1" }))).toEqual(["confirmed"]);
    broker.retained.set("home/a", Buffer.from("5"));
    expect((await ask("home", "messages.read", { topic: "home/a" })).data).toMatchObject({
      messages: [{ payload: "5" }],
    });
  });

  it.each([4, 5] as const)(
    "tells a wrong password (version %i) and tries it once",
    async (version) => {
      broker.options.version = version;
      settings.reports!.password = "wrong";
      const a = await publish({ topic: "reports/a", payload: "1" });
      expect(a.failed).toBe(true);
      expect(a.text).toContain("user name or password is wrong");
      expect(states(a)).toEqual(["not_sent"]);
      expect(broker.clients).toHaveLength(1);
    },
  );

  it("gives every call its own client id, so that calls at once do not push each other out", async () => {
    settings.reports!.client_id = "watcher";
    await Promise.all([1, 2, 3].map(() => publish({ topic: "reports/a", payload: "1" })));
    await ask("home", "connection.status");
    expect(new Set(broker.clients).size).toBe(4);
    expect(broker.clients.filter((c) => /^watcher-[0-9a-f]{8}$/.test(c))).toHaveLength(3);
    expect(broker.clients[3]).toMatch(/^custoshome-home-[0-9a-f]{8}$/);
  });

  it("marks wrong entries of the lists", async () => {
    settings.reports!.write_topics = "reports/#/x\nreports#";
    const a = await ask("reports", "connection.status");
    expect(a.text.match(/not valid, allows nothing/g)).toHaveLength(2);
    expect((await publish({ topic: "reports/a", payload: "1" })).failed).toBe(true);
  });

  it("needs host and port", async () => {
    const before = settings.reports!.address;
    for (const address of [
      "http://192.0.2.1",
      "http://[2001:db8::1]",
      "http://192.0.2.1:1883/mqtt",
      "",
    ]) {
      settings.reports!.address = address;
      expect(await ask("reports", "connection.status"), address).toMatchObject({ failed: true });
    }
    settings.reports!.address = before;
  });
});

describe("what may be written", () => {
  it.each(["reports/test", "reports", "reports/a/b", "homeassistant/device/reports/config"])(
    "%s goes out",
    async (topic) => {
      const a = await publish({ topic, payload: "on", retain: true });
      expect(a.failed).toBeUndefined();
      expect(states(a)).toEqual(["confirmed"]);
      expect(broker.received).toEqual([{ topic, payload: "on", qos: 1, retain: true }]);
    },
  );

  it.each([
    "zigbee2mqtt/test",
    "zigbee2mqtt/lamp/set",
    "homeassistant/device/other/config",
    "homeassistant/device/reports/config/x",
    "homeassistant/device/reports",
    "reportsx/a",
    "Reports/a",
    "/reports/a",
    "reports/+",
    "reports/#",
    "#",
    "+",
    "$SYS/broker",
    "$share/g/reports/a",
    "$delayed/1/reports/a",
  ])("%s is refused, nothing is sent", async (topic) => {
    const input = { topic, payload: "on" };
    expect(await publish(input)).toMatchObject({
      failed: true,
      data: { results: [{ topic, ok: false }] },
    });
    expect(
      await previewText(tool("messages.publish"), { messages: [input], instance: "reports" }),
    ).toContain("Nothing was sent");
    expect(broker.clients).toEqual([]);
  });

  it("never reaches topics that begin with $ through a wildcard at the start", async () => {
    settings.reports!.write_topics = "#\n+/a";
    expect((await publish({ topic: "$delayed/a", payload: "1" })).failed).toBe(true);
    expect((await publish({ topic: "$delayed/5/zigbee2mqtt/a", payload: "1" })).failed).toBe(true);
    expect((await publish({ topic: "any/thing", payload: "1" })).failed).toBeUndefined();
  });

  it("allows nothing without an entry, and reading allows no writing", async () => {
    for (const topic of ["home/a", "reports/a"])
      expect(
        await ask("home", "messages.publish", { messages: [{ topic, payload: "1" }] }),
      ).toMatchObject({
        failed: true,
        text: expect.stringContaining("may write: none"),
      });
    expect(broker.clients).toEqual([]);
  });

  it("sends none of several when one topic is not allowed", async () => {
    const a = await many([
      { topic: "reports/a", payload: "1" },
      { topic: "zigbee2mqtt/lamp/set", payload: "ON" },
    ]);
    expect(a.failed).toBe(true);
    expect(states(a)).toEqual(["not_sent", "refused"]);
    expect(broker.clients).toEqual([]);
  });
});

describe("sending", () => {
  it("shows in the preview what goes out, and sends nothing", async () => {
    const text = await previewText(tool("messages.publish"), {
      instance: "reports",
      messages: [
        { topic: "reports/a", payload: '{"state":"on"}', retain: true },
        { topic: "reports/b", payload: "", retain: true },
      ],
    });
    expect(text).toContain('reports/a (QoS 1, retained): {"state":"on"}');
    expect(text).toContain("reports/b: deletes the retained message");
    expect(broker.clients).toEqual([]);
  });

  it("deletes a retained message with an empty one", async () => {
    broker.retained.set("reports/old", Buffer.from("x"));
    await publish({ topic: "reports/old", payload: "", retain: true });
    expect(broker.retained.size).toBe(0);
  });

  it("speaks every QoS and says what it knows of each message", async () => {
    const a = await many([0, 1, 2].map((qos) => ({ topic: `reports/${qos}`, payload: "ä", qos })));
    expect(a.failed).toBeUndefined();
    expect(states(a)).toEqual(["sent", "confirmed", "confirmed"]);
    expect(broker.received.map((m) => [m.topic, m.qos, m.payload]).sort()).toEqual([
      ["reports/0", 0, "ä"],
      ["reports/1", 1, "ä"],
      ["reports/2", 2, "ä"],
    ]);
  });

  it("names the message the broker itself refused", async () => {
    broker.options.denied = ["reports/1", "reports/2"];
    const a = await many(
      [0, 1, 2].map((i) => ({ topic: `reports/${i}`, payload: "1", qos: i === 2 ? 2 : 1 })),
    );
    expect(a.failed).toBe(true);
    expect(states(a)).toEqual(["confirmed", "refused", "refused"]);
    expect((a.data.results as Sent)[1]!.error).toContain("no right");
  });

  it("keeps to the number of messages and the size the broker takes", async () => {
    broker.options.receiveMax = 3;
    broker.options.maxPacket = 1000;
    const a = await many([
      ...Array.from({ length: 30 }, (_, i) => ({
        topic: `reports/${i}`,
        payload: "1",
        qos: 1 + (i % 2),
      })),
      { topic: "reports/big", payload: "x".repeat(1200) },
    ]);
    expect(states(a)).toEqual([...Array<string>(30).fill("confirmed"), "refused"]);
    expect(broker.inFlight).toBeLessThanOrEqual(3);
  });

  it("connects again when the connection breaks, and sends QoS 1 once more", async () => {
    broker.options.breakAfter = 2;
    const a = await many(
      Array.from({ length: 5 }, (_, i) => ({ topic: `reports/${i}`, payload: "1" })),
    );
    expect(a.failed).toBeUndefined();
    expect(states(a)).toEqual(Array(5).fill("confirmed"));
    expect(broker.clients).toHaveLength(2);
    expect(new Set(broker.received.map((m) => m.topic)).size).toBe(5);
  });

  it("does not send QoS 2 twice, but says that it does not know", async () => {
    broker.options.breakAfter = 0;
    const a = await publish({ topic: "reports/a", payload: "1", qos: 2 });
    expect(a.failed).toBe(true);
    expect(states(a)).toEqual(["unknown"]);
    expect(broker.received).toEqual([]);
  });

  it("sends large payloads whole, up to 1 MB in one call", async () => {
    const payload = "0123456789".repeat(15_000);
    expect((await publish({ topic: "reports/big", payload })).failed).toBeUndefined();
    expect(broker.received[0]!.payload).toBe(payload);
    const a = await many(Array.from({ length: 7 }, () => ({ topic: "reports/big", payload })));
    expect(a.failed).toBe(true);
    expect(a.text).toContain("larger than 1 MB");
    expect(broker.received).toHaveLength(1);
  });

  it("still answers as data for 100 messages with long topics", async () => {
    const a = await many(
      Array.from({ length: 100 }, (_, i) => ({
        topic: `reports/${"x".repeat(900)}${i}`,
        payload: "1",
      })),
    );
    expect(states(a)).toEqual(Array(100).fill("confirmed"));
  });
});

describe("reading", () => {
  const read = (input: Json) => ask("home", "messages.read", input);

  it("reads a retained message as it was sent", async () => {
    broker.retained.set("home/lamp", Buffer.from('{ "state": "ON", "n": 1.50 }'));
    const a = await read({ topic: "home/lamp" });
    expect(a.data).toMatchObject({
      messages: [{ topic: "home/lamp", retained: true, payload: '{ "state": "ON", "n": 1.50 }' }],
      more: false,
    });
  });

  it.each(["home/lamp", "home/+/x", "home/#", "home", "sensors/a/state", "sensors/+/state"])(
    "may read %s",
    async (topic) => {
      expect((await read({ topic })).failed).toBeUndefined();
    },
  );

  it.each([
    "#",
    "+/lamp",
    "sensors/#",
    "sensors/a/b/state",
    "other/a",
    "homes/a",
    "$SYS/#",
    "$share/g/home/a",
    "home/#/a",
  ])("may not read %s", async (topic) => {
    expect((await read({ topic })).failed).toBe(true);
    expect(broker.clients).toEqual([]);
  });

  it("takes retained messages that come before the broker's answer", async () => {
    broker.options.early = true;
    broker.retained.set("home/a", Buffer.from("1"));
    expect((await read({ topic: "home/a" })).data.messages).toHaveLength(1);
  });

  it("listens, and ends once enough came", async () => {
    const asked = read({ topic: "home/#", seconds: 20, limit: 2 });
    await expect.poll(() => broker.listening).toBe(true);
    for (const n of [1, 2, 3]) broker.emit("home/door", String(n));
    const a = await asked;
    expect(a.data).toMatchObject({
      messages: [{ payload: "1", retained: false }, { payload: "2" }],
      more: true,
    });
  });

  it("says when nothing came", async () => {
    expect((await read({ topic: "home/a", seconds: 1 })).text).toContain("Nothing came on home/a");
    expect((await read({ topic: "home/a" })).text).toContain("No message is retained");
  });

  it("hides passwords and keys, and names binary data", async () => {
    broker.retained.set(
      "home/bridge",
      Buffer.from('{"network_key":[1,2],"wifi":{"password":"hush-1"},"ok":true}'),
    );
    broker.retained.set("home/token", Buffer.from("hush-2"));
    broker.retained.set("home/image", Buffer.from([0xff, 0xd8, 0, 1]));
    const a = await read({ topic: "home/#" });
    expect(JSON.stringify(a)).not.toContain("hush");
    expect(a.data.messages).toMatchObject([
      {
        topic: "home/bridge",
        payload: '{"network_key":"(hidden)","wifi":{"password":"(hidden)"},"ok":true}',
      },
      { topic: "home/image", payload: null, left_out: "binary" },
      { topic: "home/token", payload: null, left_out: "hidden" },
    ]);
  });

  it("leaves out what does not fit, and says so", async () => {
    for (let i = 0; i < 60; i++)
      broker.retained.set(`home/${i}`, Buffer.from(`"${"x".repeat(2000)}`));
    const a = await read({ topic: "home/#", limit: 55 });
    const list = a.data.messages as Json[];
    expect(list).toHaveLength(55);
    expect(list.filter((m) => m.payload).length).toBeGreaterThan(5);
    expect(list.at(-1)).toMatchObject({ payload: null, left_out: "too long" });
    expect(a.data.more).toBe(true);
  });

  it("passes on that the broker does not let the user read", async () => {
    broker.options.unreadable = ["home/a"];
    const a = await read({ topic: "home/a" });
    expect(a.failed).toBe(true);
    expect(a.text).toContain("does not let this user read home/a");
  });

  it("lists the topics below a prefix, or all it may read", async () => {
    for (const t of ["home/b", "home/a/x", "sensors/1/state", "other/a"])
      broker.retained.set(t, Buffer.from("1"));
    const names = (a: Answer) => (a.data.topics as Json[]).map((t) => t.topic);
    expect(names(await ask("home", "topics.list", { prefix: "home" }))).toEqual([
      "home/a/x",
      "home/b",
    ]);
    expect(names(await ask("home", "topics.list", { prefix: "home/a/" }))).toEqual(["home/a/x"]);
    expect(names(await ask("home", "topics.list"))).toEqual([
      "home/a/x",
      "home/b",
      "sensors/1/state",
    ]);
    expect((await ask("home", "topics.list", { prefix: "sensors" })).failed).toBe(true);
    expect((await ask("reports", "topics.list")).failed).toBe(true);
  });

  it("lists topics that are only sent, when it listens", async () => {
    const asked = ask("home", "topics.list", { prefix: "home", seconds: 1 });
    await expect.poll(() => broker.listening).toBe(true);
    broker.emit("home/motion", "1");
    broker.emit("home/motion", "0");
    expect((await asked).data).toMatchObject({
      topics: [{ topic: "home/motion", retained: false }],
      found: 1,
    });
  });
});

it("never shows the password, in no answer and no log", () => {
  expect(answers.length).toBeGreaterThan(40);
  for (const text of [...answers, JSON.stringify(logger)])
    expect(text).not.toContain(USER.password);
});
