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
 * The homey package in the real runner of @basis-app/packages, against a made-up Homey with the paths of its local
 * Web API. Made-up data only. Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const KEY = "made-up-api-key-123";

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
      onoff: { value: true, lastUpdated: at },
      dim: { value: 0.4, lastUpdated: at },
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
      alarm_contact: { value: true, lastUpdated: at },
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
      target_temperature: { value: 19, units: "°C", lastUpdated: at },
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
  f1: { id: "f1", name: "Lights off at night", enabled: true },
  f2: { id: "f2", name: "Holiday mode", enabled: false },
};
const ADVANCED = { a1: { id: "a1", name: "Morning routine", enabled: true } };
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

beforeAll(async () => {
  server = createServer((req, res) => {
    asked.push(`${req.method} ${req.url}`);
    const json = (body: unknown) => {
      res.setHeader("content-type", "application/json");
      res.end(JSON.stringify(body));
    };
    if (req.headers.authorization !== `Bearer ${KEY}`) return void res.writeHead(401).end("{}");
    if (req.method !== "GET") return void res.writeHead(405).end();
    const url = new URL(req.url ?? "/", "http://homey");
    if (url.pathname === "/api/manager/zones/zone") return json(ZONES);
    if (url.pathname === "/api/manager/devices/device") return json(DEVICES);
    if (url.pathname === "/api/manager/flow/flow") return json(FLOWS);
    if (url.pathname === "/api/manager/flow/advancedflow") return json(ADVANCED);
    if (url.pathname === "/api/manager/moods/mood") return json(MOODS);
    if (url.pathname === "/api/manager/system")
      return json({
        homeyModelName: "Homey Pro (Early 2023)",
        homeyVersion: "12.4.0",
        uptime: 864000,
      });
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
  it("offers the seven tools of level 1, all read-only", () => {
    expect([...tools.keys()].sort()).toEqual([
      "homey.automations.list",
      "homey.devices.get",
      "homey.devices.list",
      "homey.history.get",
      "homey.rooms.list",
      "homey.scenes.list",
      "homey.system.info",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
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
      "No device with that id or name. devices.list shows them.",
    );
  });

  it("lists flows and moods", async () => {
    const flows = await run("homey.automations.list");
    expect(flows).toContain("3 flows, 2 of them on:");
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

  it("only reads, and never shows the API key", async () => {
    expect(asked.every((a) => a.startsWith("GET /api/manager/"))).toBe(true);
    expect(answers.join("\n")).not.toContain(KEY);
  });

  it("explains a wrong API key", async () => {
    key = "wrong-key";
    expect(await run("homey.system.info")).toBe(
      "Homey does not accept the API key (401). Check it under Settings of the package.",
    );
    key = KEY;
  });
});
