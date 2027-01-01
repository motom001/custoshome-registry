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
import { type HomeTool, homeProblems } from "../../../scripts/home.ts";
import { afterAll, beforeAll, describe, expect, it } from "vitest";
import { previewText } from "../../../scripts/preview.ts";

/**
 * The homey package in the real runner of @basis-app/packages, against a made-up Homey with the paths of its local
 * Web API. Made-up data only. Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const KEY = "made-up-api-key-123";
/** Made-up keys of a radio network: 32 hex digits, built here so that none looks like a real one to a scanner. */
const radioKey = (n: number) => `0${n}`.repeat(16);
const ZWAVE = {
  zw_state: {
    inclusion: false,
    networkKeys: { S0: radioKey(1), S2_Authenticated: { key: radioKey(2) } },
    controllers: [{ name: "Stick", details: { expandedNetworkKeys: [radioKey(3), radioKey(4)] } }],
    homeId: "made-up-home",
  },
  networkKeys: radioKey(5),
  expandedNetworkKeys: [[radioKey(6)]],
};

// The made-up home: a house with two floors, four rooms and five devices.
const ZONES = {
  z0: { id: "z0", name: "Home", parent: null },
  z1: { id: "z1", name: "Ground floor", parent: "z0" },
  z2: { id: "z2", name: "Kitchen", parent: "z1" },
  z3: { id: "z3", name: "Living room", parent: "z1" },
  z4: { id: "z4", name: "Attic", parent: "z0" },
};
const at = "2026-12-13T09:15:00.000Z";
const DEVICES = {
  "d-lamp": {
    id: "d-lamp",
    name: "Ceiling lamp",
    zone: "z3",
    class: "light",
    available: true,
    capabilitiesObj: {
      onoff: { value: true, type: "boolean", setable: true, lastUpdated: at },
      dim: { value: 0.4, type: "number", min: 0, max: 1, setable: true, lastUpdated: at },
    },
  },
  "d-plug": {
    id: "d-plug",
    name: "Coffee machine",
    zone: "z2",
    class: "socket",
    available: true,
    capabilitiesObj: {
      onoff: { value: false, lastUpdated: at },
      measure_power: { value: 0.5, units: "W", lastUpdated: at },
      meter_power: { value: 12.25, units: "kWh", lastUpdated: at },
    },
  },
  "d-window": {
    id: "d-window",
    name: "Kitchen window",
    zone: "z2",
    class: "sensor",
    available: true,
    capabilitiesObj: {
      alarm_contact: { value: true, type: "boolean", setable: false, lastUpdated: at },
      measure_battery: { value: 80, units: "%", lastUpdated: at },
    },
  },
  "d-thermo": {
    id: "d-thermo",
    name: "Radiator attic",
    zone: "z4",
    class: "thermostat",
    available: false,
    capabilitiesObj: {
      target_temperature: {
        value: 19,
        units: "°C",
        type: "number",
        min: 5,
        max: 30,
        setable: true,
        lastUpdated: at,
      },
      measure_temperature: { value: 17.5, units: "°C", lastUpdated: at },
      valve_position: { value: 30, units: "%", lastUpdated: at },
    },
  },
  "d-climate": {
    id: "d-climate",
    name: "Climate sensor",
    zone: "z3",
    class: "sensor",
    available: true,
    capabilitiesObj: {
      measure_temperature: { value: 21.5, units: "°C", lastUpdated: at },
      measure_humidity: { value: 48, units: "%", lastUpdated: at },
    },
  },
};
const FLOWS = {
  f1: {
    id: "f1",
    name: "Lights off at night",
    enabled: true,
    folder: "fo1",
    trigger: { id: "homey:manager:cron:time", args: { time: "23:00" } },
    conditions: [
      { id: "homey:manager:logic:lt", args: { value: 3 }, inverted: true, group: "group1" },
    ],
    actions: [
      {
        id: "homey:device:d-lamp:off",
        args: {},
        group: "then",
        delay: { enabled: true, number: "25", multiplier: 60 },
      },
    ],
  },
  f2: { id: "f2", name: "Holiday mode", enabled: false, trigger: {}, conditions: [], actions: [] },
};
const ADVANCED = {
  a1: {
    id: "a1",
    name: "Morning routine",
    enabled: true,
    cards: {
      c1: {
        type: "trigger",
        id: "homey:manager:cron:time",
        args: { time: "07:00" },
        outputSuccess: ["c2"],
      },
      c2: { type: "action", id: "homey:device:d-lamp:off", args: {} },
    },
  },
};
const FOLDERS = { fo1: { id: "fo1", name: "Lights", parent: null } };
const CARDS = {
  trigger: {
    "homey:manager:cron:time": {
      id: "homey:manager:cron:time",
      uri: "homey:manager:cron",
      title: "The time is",
      ownerName: "Date & time",
      args: [{ name: "time", type: "time" }],
    },
  },
  condition: {
    "homey:manager:logic:lt": {
      id: "homey:manager:logic:lt",
      title: "Value is less than",
      ownerName: "Logic",
      args: [{ name: "value", type: "number" }],
    },
  },
  action: {
    "homey:device:d-lamp:off": {
      id: "homey:device:d-lamp:off",
      title: "Turn off",
      ownerName: "Ceiling lamp",
      args: [],
    },
  },
};
const VARIABLES = {
  v1: { id: "v1", name: "Guests", type: "boolean", value: false },
  v2: { id: "v2", name: "Heating offset", type: "number", value: 1.5 },
};
const USERS = {
  u1: {
    id: "u1",
    name: "Alex",
    role: "owner",
    present: true,
    asleep: false,
    enabled: true,
    email: "alex@example.org",
  },
};
const LOGS = {
  "homey:device:d-climate:measure_humidity": {
    id: "homey:device:d-climate:measure_humidity",
    title: "Humidity",
    units: "%",
  },
  "homey:manager:energy:power": {
    id: "homey:manager:energy:power",
    ownerUri: "homey:manager:energy",
    ownerId: "power",
    ownerName: "Energy",
    title: "Power usage",
    units: "W",
    lastValue: 420,
  },
};
const APPS = {
  "com.example.weather": {
    id: "com.example.weather",
    name: "Weather",
    version: "1.2.0",
    enabled: true,
    state: "running",
  },
};
const MOODS = { m1: { id: "m1", name: "Movie evening", zone: "z3" } };
const INSIGHTS = {
  values: [
    { t: "2026-12-13T06:00:00.000Z", v: 20 },
    { t: "2026-12-13T07:00:00.000Z", v: 21 },
    { t: "2026-12-13T08:00:00.000Z", v: null },
    { t: "2026-12-13T09:00:00.000Z", v: 22.5 },
  ],
};

let server: Server;
let homey: string;
const asked: string[] = [];
let tools: Map<string, PackageToolHandle>;
let key = KEY;
const answers: string[] = [];
const changes: string[] = [];

beforeAll(async () => {
  server = createServer((req, res) => {
    asked.push(`${req.method} ${req.url}`);
    const json = (body: unknown) => {
      res.setHeader("content-type", "application/json");
      res.end(JSON.stringify(body));
    };
    if (req.headers.authorization !== `Bearer ${KEY}`) return void res.writeHead(401).end("{}");
    const url = new URL(req.url ?? "/", "http://homey");
    if (req.method !== "GET") {
      let body = "";
      req.on("data", (c) => (body += c));
      req.on("end", () => {
        changes.push(`${req.method} ${url.pathname} ${body}`);
        if (req.method === "POST" && url.pathname === "/api/manager/flow/flow")
          return json({ id: "f-new", ...JSON.parse(body) });
        if (url.pathname.startsWith("/api/manager/users/"))
          return void res.writeHead(403).end("{}");
        json({});
      });
      return;
    }
    if (url.pathname === "/api/manager/zones/zone") return json(ZONES);
    if (url.pathname === "/api/manager/devices/device") return json(DEVICES);
    if (url.pathname === "/api/manager/flow/flow") return json(FLOWS);
    if (url.pathname === "/api/manager/flow/advancedflow") return json(ADVANCED);
    if (url.pathname === "/api/manager/flow/flowfolder") return json(FOLDERS);
    if (url.pathname === "/api/manager/flow/flowcardtrigger") return json(CARDS.trigger);
    if (url.pathname === "/api/manager/flow/flowcardcondition") return json(CARDS.condition);
    if (url.pathname === "/api/manager/flow/flowcardaction") return json(CARDS.action);
    if (url.pathname === "/api/manager/logic/variable") return json(VARIABLES);
    if (url.pathname === "/api/manager/users/user") return json(USERS);
    if (url.pathname === "/api/manager/insights/log") return json(LOGS);
    if (url.pathname === "/api/manager/apps/app") return json(APPS);
    if (url.pathname === "/api/manager/apps/app/com.example.weather/setting")
      return json({ interval: 15, api_token: "made-up-weather-token" });
    if (url.pathname === "/api/manager/apps/app/com.example.weather/setting/api_token")
      return json("made-up-weather-token");
    if (url.pathname === "/api/manager/zwave/state") return json(ZWAVE);
    if (url.pathname === "/api/manager/zones/zone/z4") return json(ZONES.z4);
    if (url.pathname === "/api/manager/moods/mood") return json(MOODS);
    if (url.pathname === "/api/manager/system")
      return json({
        homeyModelName: "Homey Pro (Early 2023)",
        homeyVersion: "12.4.0",
        uptime: 864000,
      });
    if (url.pathname === "/api/manager/insights/log/homey%3Amanager%3Aenergy/power/entry")
      return json({ ...INSIGHTS, units: "W" });
    if (
      url.pathname ===
      "/api/manager/insights/log/homey%3Adevice%3Ad-climate/measure_temperature/entry"
    )
      return json(INSIGHTS);
    res.writeHead(404).end("{}");
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  homey = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/homey.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/homey");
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
  runner.useSettings(async () => ({ address: `${homey}/`, api_key: key }));
  await runner.load([
    { id: "homey", name: "Homey", version: "0.1.0", module, code: code!, confirmed: [homey] },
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

describe("homey package", () => {
  it("offers the seven tools of level 1, one more to read, and four write tools with a preview", () => {
    expect([...tools.keys()].sort()).toEqual([
      "homey.api.change",
      "homey.automations.list",
      "homey.devices.control",
      "homey.devices.get",
      "homey.devices.list",
      "homey.flows.change",
      "homey.history.get",
      "homey.home.change",
      "homey.home.read",
      "homey.rooms.list",
      "homey.scenes.list",
      "homey.system.info",
    ]);
    for (const [name, t] of tools) {
      const write = /\.(control|change)$/.test(name);
      expect(t.kind, name).toBe(write ? "write" : "read");
      expect(Boolean(t.preview), name).toBe(write);
    }
  });

  it("lists rooms with their floor and devices", async () => {
    const { text, data } = await call("homey.rooms.list");
    expect(text).toContain("5 rooms:");
    expect(text).toContain("- Kitchen, in Ground floor: 2 devices");
    expect(text).toContain("- Attic, in Home: 1 device");
    expect(data).toMatchObject({
      rooms: expect.arrayContaining([
        { id: "homey:z2", name: "Kitchen", in: "Ground floor", devices: 2 },
      ]),
    });
  });

  it("lists devices with kind and main value, and filters", async () => {
    const all = await run("homey.devices.list");
    expect(all).toContain("5 devices:");
    expect(all).toContain("- Ceiling lamp (Living room (Ground floor), dimmable_light): on");
    expect(all).toContain("- Kitchen window (Kitchen (Ground floor), contact_sensor): open");
    expect(all).toContain("- Radiator attic (Attic, thermostat): 19°C, not reachable");
    expect(await run("homey.devices.list", { room: "ground floor", kind: "plug" })).toBe(
      "1 device:\n- Coffee machine (Kitchen (Ground floor), plug): off\n",
    );
    expect(await run("homey.devices.list", { query: "nothing" })).toBe("No device fits.");
    const { data } = await call("homey.devices.list", { query: "lamp" });
    expect(data).toEqual({
      devices: [
        {
          id: "homey:d-lamp",
          name: "Ceiling lamp",
          room: "Living room",
          kind: "dimmable_light",
          reachable: true,
          values: { on_off: { value: true, changed: at } },
        },
      ],
    });
  });

  it("shows a device in standard values, by id or by name", async () => {
    const lamp = await call("homey.devices.get", { device: "homey:d-lamp" });
    expect(lamp.text).toContain("- level: 40%");
    expect(lamp.data).toMatchObject({ values: { level: { value: 40, unit: "%" } }, other: {} });
    const thermo = await run("homey.devices.get", { device: "radiator" });
    expect(thermo).toContain("Radiator attic (Attic, thermostat), not reachable");
    expect(thermo).toContain("- target_temperature: 19°C");
    expect(thermo).toContain("- valve_position (Homey): 30 %");
    expect(await run("homey.devices.get", { device: "garage" })).toBe(
      "No device with that id or name. homey.devices.list lists them.",
    );
  });

  it("lists flows and moods", async () => {
    const flows = await run("homey.automations.list");
    expect(flows).toContain("3 flows, 2 of them on:");
    expect(flows).toContain("- Lights off at night: on, folder Lights");
    expect(flows).toContain("- Holiday mode: off");
    expect(flows).toContain("- Morning routine: on (advanced flow)");
    expect(await run("homey.scenes.list")).toBe("1 mood:\n- Movie evening in Living room\n");
  });

  it("reads the history of a value", async () => {
    const { text, data } = await call("homey.history.get", {
      device: "Climate sensor",
      value: "temperature",
    });
    expect(text).toContain("3 values from 2026-12-13T06:00 to 2026-12-13T09:00");
    expect(text).toContain("lowest 20.0°C, highest 22.5°C, average 21.2°C, last 22.5°C");
    expect(data).toMatchObject({
      device: "homey:d-climate",
      value: "temperature",
      unit: "°C",
      span: "day",
    });
    expect(asked).toContain(
      "GET /api/manager/insights/log/homey%3Adevice%3Ad-climate/measure_temperature/entry?resolution=last24Hours",
    );
    expect(
      await run("homey.history.get", { device: "Climate sensor", value: "../../system" }),
    ).toBe("The device has no such value. devices.get shows its values.");
    expect(
      await run("homey.history.get", { device: "Coffee machine", value: "power", span: "week" }),
    ).toBe("Homey keeps no history of this value.");
  });

  it("gives an overview", async () => {
    expect(await run("homey.system.info")).toBe(
      "Homey Pro (Early 2023), version 12.4.0, reachable.\nDevices: 5, 1 of them not reachable.\nRunning for 10 days.\n",
    );
  });

  it("shows one flow with its cards", async () => {
    const flow = await run("homey.automations.list", { flow: "lights off" });
    expect(flow).toContain("Lights off at night: on, folder Lights (homey:f1)");
    expect(flow).toContain(
      'When:\n    - The time is (Date & time) [homey:manager:cron:time] {"time":"23:00"}',
    );
    expect(flow).toContain("And:\n    - not: Value is less than (Logic) [homey:manager:logic:lt]");
    expect(flow).toContain(
      "Then:\n    - Turn off (Ceiling lamp) [homey:device:d-lamp:off] after 1500 s group then",
    );
    const advanced = await run("homey.automations.list", { flow: "homey:a1" });
    expect(advanced).toContain("c1 trigger: The time is (Date & time)");
    expect(advanced).toContain("; then → c2");
    expect(await run("homey.automations.list", { flow: "o" })).toContain("3 flows fit");
  });

  it("reads variables, users, Insights logs, flow cards, apps and any GET path", async () => {
    const vars = await run("homey.home.read", { area: "variables" });
    expect(vars).toContain("- Guests (boolean): no (homey:v1)");
    expect(vars).toContain("- Heating offset (number): 1.50 (homey:v2)");
    const users = await run("homey.home.read", { area: "users" });
    expect(users).toBe("1 user:\n- Alex, owner: home\n");
    expect(answers.join("\n")).not.toContain("alex@example.org");
    const logs = await run("homey.home.read", { area: "insights", query: "power" });
    expect(logs).toContain("- Energy: Power usage (W), last 420 — log homey:manager:energy/power");
    expect(await run("homey.home.read", { area: "insights", query: "humid" })).toContain(
      "- Humidity (%) — log homey:device:d-climate/measure_humidity",
    );
    const history = await call("homey.history.get", { log: "homey:manager:energy/power" });
    expect(history.text).toContain("lowest 20.0W, highest 22.5W");
    expect(history.data).toMatchObject({ log: "homey:manager:energy/power", unit: "W" });
    const cards = await run("homey.home.read", { area: "flow_cards", kind: "condition" });
    expect(cards).toBe(
      "1 flow card:\n- condition: Value is less than (Logic) [homey:manager:logic:lt] args: value (number)\n",
    );
    expect(await run("homey.home.read", { area: "apps" })).toContain(
      "- Weather 1.2.0, running [com.example.weather]",
    );
    const settings = await run("homey.home.read", {
      path: "/api/manager/apps/app/com.example.weather/setting",
    });
    expect(settings).toContain("interval: 15");
    expect(settings).toContain("api_token: (hidden)");
    expect(
      await run("homey.home.read", {
        path: "/api/manager/apps/app/com.example.weather/setting/api_token",
      }),
    ).toContain(":\n(hidden)\n");
    expect(answers.join("\n")).not.toContain("made-up-weather-token");
    expect(await run("homey.home.read", { path: "/api/../secret" })).toContain(
      "path must start with /api/manager/",
    );
  });

  it("never shows the network keys of Z-Wave, however deep they are", async () => {
    const text = await run("homey.home.read", { path: "/api/manager/zwave/state" });
    expect(text).toContain("inclusion: no");
    expect(text).toContain("homeId: made-up-home");
    expect(text).toContain("networkKeys: (hidden)");
    expect(text).toContain("expandedNetworkKeys: (hidden)");
    for (let n = 1; n <= 6; n++) expect(answers.join("\n")).not.toContain(radioKey(n));
  });

  it("reads with GET only, and never shows the API key", async () => {
    expect(asked.every((a) => a.startsWith("GET /api/manager/"))).toBe(true);
    expect(changes).toEqual([]);
    expect(answers.join("\n")).not.toContain(KEY);
  });

  it("previews every change with before and after, without making it", async () => {
    const t = (name: string) => tools.get(name)!;
    expect(
      await t("homey.devices.control").preview!({
        action: "device_set",
        device: "ceiling lamp",
        value: "level",
        to: 70,
      }),
    ).toBe("Sets level of Ceiling lamp (Living room (Ground floor)): 40% -> 70%.");
    expect(
      await t("homey.devices.control").preview!({
        action: "device_set",
        device: "Radiator attic",
        value: "target_temperature",
        to: 21.5,
      }),
    ).toBe(
      "Sets target_temperature of Radiator attic (Attic): 19°C -> 21.5°C. The device is not reachable now; Homey may not get it there.",
    );
    expect(
      await t("homey.devices.control").preview!({
        action: "flow_start",
        flow: "Lights off at night",
      }),
    ).toContain('Starts the flow "Lights off at night" now');
    expect(await t("homey.devices.control").preview!({ action: "mood_set", mood: "movie" })).toBe(
      'Sets the mood "Movie evening" in Living room: its devices take the stored values.',
    );
    expect(
      await t("homey.home.change").preview!({
        action: "device_rename",
        device: "homey:d-plug",
        name: "Espresso machine",
      }),
    ).toBe(
      'Renames the device in Kitchen (Ground floor): "Coffee machine" -> "Espresso machine". Flows that use the device keep working.',
    );
    expect(
      await t("homey.home.change").preview!({
        action: "device_move",
        device: "Coffee machine",
        room: "Attic",
      }),
    ).toBe(
      'Moves "Coffee machine": room Kitchen (Ground floor) -> Attic. Flows that use the device keep working.',
    );
    expect(
      await t("homey.home.change").preview!({
        action: "variable_set",
        variable: "Guests",
        to: "on",
      }),
    ).toBe('Sets the variable "Guests" (boolean): no -> yes. Flows that react to it run.');
    expect(
      await t("homey.flows.change").preview!({ action: "flow_off", flow: "Lights off at night" }),
    ).toBe('Switches the flow "Lights off at night": on -> off.');
    const update = await t("homey.flows.change").preview!({
      action: "flow_update",
      flow: "Lights off at night",
      changes: { trigger: { id: "homey:manager:cron:time", args: { time: "22:30" } } },
    });
    expect(update).toContain(
      'trigger before: \n    - The time is (Date & time) [homey:manager:cron:time] {"time":"23:00"}',
    );
    expect(update).toContain(
      'trigger after: \n    - The time is (Date & time) [homey:manager:cron:time] {"time":"22:30"}',
    );
    const create = await t("homey.flows.change").preview!({
      action: "flow_create",
      new_flow: {
        name: "Lamp off at 22:00",
        folder: "fo1",
        trigger: { id: "homey:manager:cron:time", args: { time: "22:00" } },
        actions: [{ id: "homey:device:d-lamp:off", args: {} }],
      },
    });
    expect(create).toContain('Creates the flow "Lamp off at 22:00", on, in folder Lights:');
    expect(create).toContain("Then:\n    - Turn off (Ceiling lamp)");
    const zone = await t("homey.api.change").preview!({
      method: "PUT",
      path: "/api/manager/zones/zone/z4",
      body: { name: "Loft" },
    });
    expect(zone).toContain('Sends PUT /api/manager/zones/zone/z4 to Homey with:\n{"name":"Loft"}');
    expect(zone).toContain("Now:\n  id: z4\n  name: Attic");
    expect(changes).toEqual([]);
  });

  it("refuses what does not fit, before asking", async () => {
    const t = (name: string) => tools.get(name)!;
    expect(
      await previewText(t("homey.devices.control"), {
        action: "device_set",
        device: "Kitchen window",
        value: "contact_open",
        to: false,
      }),
    ).toBe("This value can only be read; Homey does not let it be set.");
    expect(
      await previewText(t("homey.devices.control"), {
        action: "device_set",
        device: "Radiator attic",
        value: "target_temperature",
        to: 40,
      }),
    ).toBe("The value is out of range: 5°C to 30°C.");
    expect(
      await previewText(t("homey.home.change"), {
        action: "variable_set",
        variable: "Heating offset",
        to: "much",
      }),
    ).toBe("This value is a number: give to as a number.");
    expect(
      await previewText(t("homey.flows.change"), {
        action: "flow_create",
        new_flow: { name: "Broken", trigger: { id: "homey:app:gone:trigger" } },
      }),
    ).toContain('Homey offers no trigger card "homey:app:gone:trigger"');
    expect(
      await previewText(t("homey.flows.change"), {
        action: "flow_update",
        flow: "Morning routine",
        changes: { actions: [] },
      }),
    ).toContain('An advanced flow has no field "actions"');
    expect(
      await previewText(t("homey.api.change"), {
        method: "POST",
        path: "/api/manager/users/user",
        body: {},
      }),
    ).toContain("never users, system, updates or apps");
    expect(changes).toEqual([]);
  });

  it("makes the change once confirmed", async () => {
    expect(
      await run("homey.devices.control", {
        action: "device_set",
        device: "Ceiling lamp",
        value: "level",
        to: 70,
      }),
    ).toBe("Done: level of Ceiling lamp (Living room (Ground floor)) is now 70% (was 40%).");
    expect(
      await run("homey.devices.control", {
        action: "device_set",
        device: "Coffee machine",
        to: true,
      }),
    ).toContain("is now on (was off)");
    expect(await run("homey.devices.control", { action: "flow_start", flow: "homey:a1" })).toBe(
      'Started the flow "Morning routine".',
    );
    expect(await run("homey.devices.control", { action: "mood_set", mood: "Movie evening" })).toBe(
      'Set the mood "Movie evening".',
    );
    expect(
      await run("homey.home.change", {
        action: "device_move",
        device: "Coffee machine",
        room: "Attic",
      }),
    ).toBe('Done: "Coffee machine" is now in Attic.');
    expect(await run("homey.home.change", { action: "variable_set", variable: "v2", to: 2 })).toBe(
      'Done: "Heating offset" is now 2 (was 1.50).',
    );
    expect(
      await run("homey.flows.change", { action: "flow_off", flow: "Lights off at night" }),
    ).toBe('Done: the flow "Lights off at night" is off now.');
    expect(
      await run("homey.flows.change", {
        action: "flow_create",
        new_flow: {
          name: "Lamp off",
          trigger: { id: "homey:manager:cron:time", args: { time: "22:00" } },
        },
      }),
    ).toBe('Done: created the flow "Lamp off" (homey:f-new).');
    expect(changes).toEqual([
      'PUT /api/manager/devices/device/d-lamp/capability/dim {"value":0.7}',
      'PUT /api/manager/devices/device/d-plug/capability/onoff {"value":true}',
      "POST /api/manager/flow/advancedflow/a1/trigger ",
      "POST /api/manager/moods/mood/m1/set ",
      'PUT /api/manager/devices/device/d-plug {"zone":"z4"}',
      'PUT /api/manager/logic/variable/v2 {"value":2}',
      'PUT /api/manager/flow/flow/f1 {"enabled":false}',
      'POST /api/manager/flow/flow {"name":"Lamp off","trigger":{"id":"homey:manager:cron:time","args":{"time":"22:00"}},"conditions":[],"actions":[]}',
    ]);
    expect(answers.join("\n")).not.toContain(KEY);
  });

  it("explains a wrong API key", async () => {
    key = "wrong-key";
    expect(await run("homey.system.info")).toBe(
      "Homey does not accept the API key (401). Check it under Settings of the package.",
    );
    key = KEY;
  });

  it("speaks the shared language home 1", async () => {
    const problems: string[] = [];
    const check = async (tool: HomeTool, input: Record<string, unknown> = {}) =>
      problems.push(
        ...homeProblems(tool, (await call(`homey.${tool}`, input)).data).map((p) => `${tool} ${p}`),
      );
    for (const tool of ["rooms.list", "devices.list", "scenes.list"] as const) await check(tool);
    const { devices } = (await call("homey.devices.list")).data as { devices: { id: string }[] };
    for (const d of devices) await check("devices.get", { device: d.id });
    expect(problems).toEqual([]);
  });
});
