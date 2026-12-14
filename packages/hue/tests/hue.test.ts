import { execFileSync } from "node:child_process";
import { X509Certificate } from "node:crypto";
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import { createServer, type Server } from "node:https";
import type { AddressInfo } from "node:net";
import { tmpdir } from "node:os";
import { join } from "node:path";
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

/**
 * The hue package in the real runner of @basis-app/packages, against a made-up Hue Bridge with the paths of its
 * CLIP API v2, over HTTPS with a self-signed certificate made for the test (nothing is kept in the repository) and
 * pinned as an admin would in the Settings tab. Made-up data only. Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const KEY = "made-up-application-key-0123456789abcdef";

function selfSigned(where: string, name: string) {
  const key = join(where, `${name}.key`);
  const cert = join(where, `${name}.crt`);
  execFileSync(
    "openssl",
    ["req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes"].concat([
      "-keyout",
      key,
      "-out",
      cert,
      "-days",
      "2",
      "-subj",
      `/CN=${name}.home.example`,
    ]),
    { stdio: "ignore" },
  );
  const pem = readFileSync(cert);
  return {
    key: readFileSync(key),
    cert: pem,
    fingerprint: new X509Certificate(pem).fingerprint256,
  };
}

// The made-up home: two rooms, one zone, a bridge and six devices. Ids are made up, shaped like Hue's.
const id = (n: number) => `00000000-0000-4000-8000-${String(n).padStart(12, "0")}`;
const at = "2026-12-13T09:15:00.000Z";
const svc = (rtype: string, n: number) => ({ rid: id(n), rtype });
const device = (
  n: number,
  name: string,
  archetype: string,
  product: string,
  services: unknown[],
) => ({
  id: id(n),
  type: "device",
  metadata: { name, archetype },
  product_data: {
    model_id: `MODEL${n}`,
    manufacturer_name: "Signify Netherlands B.V.",
    product_name: product,
    product_archetype: archetype,
    software_version: "1.122.8",
  },
  services,
});
const zigbee = (n: number, owner: number, status = "connected") => ({
  id: id(n),
  type: "zigbee_connectivity",
  owner: svc("device", owner),
  status,
});
const RESOURCES = [
  // Bridge
  device(1, "Hue Bridge", "bridge_v2", "Hue Bridge", [
    svc("bridge", 2),
    svc("zigbee_connectivity", 3),
  ]),
  { id: id(2), type: "bridge", owner: svc("device", 1), time_zone: { time_zone: "Europe/Berlin" } },
  zigbee(3, 1),
  // Colour lamp in the living room
  device(10, "Sofa lamp", "sultan_bulb", "Hue color lamp", [
    svc("light", 11),
    svc("zigbee_connectivity", 12),
    svc("device_software_update", 13),
  ]),
  {
    id: id(11),
    type: "light",
    owner: svc("device", 10),
    metadata: { name: "Sofa lamp" },
    on: { on: true },
    dimming: { brightness: 40.5 },
    color_temperature: { mirek: null, mirek_valid: false },
    color: { xy: { x: 0.675, y: 0.322 }, gamut_type: "C" },
    mode: "normal",
  },
  zigbee(12, 10),
  {
    id: id(13),
    type: "device_software_update",
    owner: svc("device", 10),
    state: "ready_to_install",
  },
  // White ambiance spot in the kitchen, in colour temperature
  device(20, "Kitchen spot", "spot_bulb", "Hue white ambiance spot", [
    svc("light", 21),
    svc("zigbee_connectivity", 22),
  ]),
  {
    id: id(21),
    type: "light",
    owner: svc("device", 20),
    metadata: { name: "Kitchen spot" },
    on: { on: false },
    dimming: { brightness: 100 },
    color_temperature: { mirek: 250, mirek_valid: true },
    mode: "normal",
  },
  zigbee(22, 20),
  // Smart plug in the kitchen, not reachable
  device(30, "Coffee machine", "plug", "Hue smart plug", [
    svc("light", 31),
    svc("zigbee_connectivity", 32),
  ]),
  { id: id(31), type: "light", owner: svc("device", 30), on: { on: false }, mode: "normal" },
  zigbee(32, 30, "connectivity_issue"),
  // Motion sensor in the hallway (no room), with temperature and light level
  device(40, "Hallway sensor", "unknown_archetype", "Hue motion sensor", [
    svc("motion", 41),
    svc("temperature", 42),
    svc("light_level", 43),
    svc("device_power", 44),
    svc("zigbee_connectivity", 45),
  ]),
  {
    id: id(41),
    type: "motion",
    owner: svc("device", 40),
    enabled: true,
    motion: { motion: false, motion_valid: true, motion_report: { changed: at, motion: true } },
  },
  {
    id: id(42),
    type: "temperature",
    owner: svc("device", 40),
    enabled: true,
    temperature: { temperature: 19.6, temperature_report: { changed: at, temperature: 19.56 } },
  },
  {
    id: id(43),
    type: "light_level",
    owner: svc("device", 40),
    enabled: true,
    // 10000 * log10(120 lx) + 1
    light: { light_level: 20793, light_level_report: { changed: at, light_level: 20793 } },
  },
  {
    id: id(44),
    type: "device_power",
    owner: svc("device", 40),
    power_state: { battery_state: "normal", battery_level: 87 },
  },
  zigbee(45, 40),
  // Door contact in the kitchen
  device(50, "Back door", "unknown_archetype", "Hue secure contact sensor", [
    svc("contact", 51),
    svc("tamper", 52),
    svc("device_power", 53),
  ]),
  {
    id: id(51),
    type: "contact",
    owner: svc("device", 50),
    contact_report: { changed: at, state: "no_contact" },
  },
  {
    id: id(52),
    type: "tamper",
    owner: svc("device", 50),
    tamper_reports: [{ changed: at, source: "battery_door", state: "not_tampered" }],
  },
  {
    id: id(53),
    type: "device_power",
    owner: svc("device", 50),
    power_state: { battery_state: "low", battery_level: 9 },
  },
  // Dimmer switch in the living room
  device(60, "Dimmer switch", "unknown_archetype", "Hue dimmer switch", [
    svc("button", 61),
    svc("button", 62),
    svc("device_power", 63),
  ]),
  {
    id: id(61),
    type: "button",
    owner: svc("device", 60),
    metadata: { control_id: 1 },
    button: { button_report: { updated: at, event: "short_release" } },
  },
  { id: id(62), type: "button", owner: svc("device", 60), metadata: { control_id: 4 }, button: {} },
  {
    id: id(63),
    type: "device_power",
    owner: svc("device", 60),
    power_state: { battery_level: 100 },
  },
  // Rooms and zone
  {
    id: id(100),
    type: "room",
    metadata: { name: "Living room", archetype: "living_room" },
    children: [svc("device", 10), svc("device", 60)],
    services: [svc("grouped_light", 110)],
  },
  {
    id: id(101),
    type: "room",
    metadata: { name: "Kitchen", archetype: "kitchen" },
    children: [svc("device", 20), svc("device", 30), svc("device", 50)],
    services: [],
  },
  {
    id: id(102),
    type: "zone",
    metadata: { name: "Ground floor", archetype: "home" },
    children: [svc("light", 11), svc("light", 21)],
    services: [],
  },
  // Scenes
  {
    id: id(200),
    type: "scene",
    metadata: { name: "Relax" },
    group: svc("room", 100),
    status: { active: "static" },
  },
  {
    id: id(201),
    type: "scene",
    metadata: { name: "Cooking" },
    group: svc("room", 101),
    status: { active: "inactive" },
  },
  {
    id: id(202),
    type: "smart_scene",
    metadata: { name: "Natural light" },
    group: svc("zone", 102),
    state: "inactive",
  },
  // Automations
  { id: id(300), type: "behavior_script", metadata: { name: "Wake up", category: "automation" } },
  { id: id(301), type: "behavior_script", metadata: { name: "Timers", category: "automation" } },
  {
    id: id(310),
    type: "behavior_instance",
    script_id: id(300),
    enabled: true,
    status: "running",
    metadata: { name: "Weekday mornings" },
  },
  {
    id: id(311),
    type: "behavior_instance",
    script_id: id(301),
    enabled: false,
    status: "disabled",
    metadata: { name: "Tea timer" },
  },
  {
    id: id(312),
    type: "behavior_instance",
    script_id: id(300),
    enabled: true,
    status: "errored",
    metadata: { name: "Weekend" },
  },
];

let where: string;
let bridgeCert: ReturnType<typeof selfSigned>;
let otherCert: ReturnType<typeof selfSigned>;
let server: Server;
let bridge: string;
const asked: string[] = [];
let runner: PackageRunner;
let tools: Map<string, PackageToolHandle>;
let key = KEY;
const answers: string[] = [];
let module: Uint8Array;
let code: unknown;

const load = async (pinned?: Record<string, string>) => {
  await runner.load([
    {
      id: "hue",
      name: "Philips Hue",
      version: "0.1.0",
      module,
      code: code as never,
      confirmed: [bridge],
      ...(pinned ? { pinned } : {}),
    },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
};

beforeAll(async () => {
  where = mkdtempSync(join(tmpdir(), "hue-test-"));
  bridgeCert = selfSigned(where, "bridge");
  otherCert = selfSigned(where, "other");
  server = createServer({ key: bridgeCert.key, cert: bridgeCert.cert }, (req, res) => {
    asked.push(`${req.method} ${req.url}`);
    res.setHeader("content-type", "application/json");
    if (req.headers["hue-application-key"] !== KEY)
      return void res
        .writeHead(403)
        .end(JSON.stringify({ errors: [{ description: "unauthorized user" }], data: [] }));
    if (req.method !== "GET") return void res.writeHead(405).end();
    if (req.url === "/clip/v2/resource")
      return void res.end(JSON.stringify({ errors: [], data: RESOURCES }));
    res.writeHead(404).end(JSON.stringify({ errors: [{ description: "not found" }], data: [] }));
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  bridge = `https://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const read = readCode((manifest as { code: unknown }).code, app);
  expect(read.code).not.toBeNull();
  expect(read.problems).toEqual([]);
  code = read.code;
  try {
    module = readFileSync(`${dir}/code/hue.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/hue");
  }
  runner = new PackageRunner({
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
  runner.useSettings(async () => ({ address: `${bridge}/`, application_key: key }));
  await load({ [bridge]: bridgeCert.fingerprint });
});
afterAll(async () => {
  await new Promise<void>((done) => server.close(() => done()));
  rmSync(where, { recursive: true, force: true });
});

const call = async (name: string, input: Record<string, unknown> = {}) => {
  const result = await tools.get(name)!.run(input);
  answers.push(JSON.stringify(result));
  return result as { text: string; data?: unknown };
};
const run = async (name: string, input: Record<string, unknown> = {}) =>
  (await call(name, input)).text;

describe("hue package", () => {
  it("offers the six tools of level 1, all read-only", () => {
    expect([...tools.keys()].sort()).toEqual([
      "hue.automations.list",
      "hue.devices.get",
      "hue.devices.list",
      "hue.rooms.list",
      "hue.scenes.list",
      "hue.system.info",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
  });

  it("lists rooms and zones with devices and lights on", async () => {
    const { text, data } = await call("hue.rooms.list");
    expect(text).toBe(
      "2 rooms and 1 zone:\n" +
        "- Living room: 2 devices, 1 of 1 light on\n" +
        "- Kitchen: 3 devices, 0 of 2 lights on\n" +
        "- Ground floor (zone): 2 devices, 1 of 2 lights on\n",
    );
    expect(data).toMatchObject({
      rooms: expect.arrayContaining([
        {
          id: `hue:${id(101)}`,
          name: "Kitchen",
          in: null,
          kind: "room",
          devices: 3,
          lights: 2,
          lights_on: 0,
        },
      ]),
    });
  });

  it("lists devices with kind after Matter and main value, without the bridge, and filters", async () => {
    const all = await run("hue.devices.list");
    expect(all).toBe(
      "6 devices:\n" +
        "- Sofa lamp (Living room, color_light): on\n" +
        "- Kitchen spot (Kitchen, dimmable_light): off\n" +
        "- Coffee machine (Kitchen, plug): off, not reachable\n" +
        "- Hallway sensor (no room, occupancy_sensor): motion\n" +
        "- Back door (Kitchen, contact_sensor): open\n" +
        "- Dimmer switch (Living room, switch): 100%\n",
    );
    expect(await run("hue.devices.list", { room: "ground", kind: "dimmable_light" })).toBe(
      "1 device:\n- Kitchen spot (Kitchen, dimmable_light): off\n",
    );
    expect(await run("hue.devices.list", { query: "nothing" })).toBe("No device fits.");
    const { data } = await call("hue.devices.list", { query: "door" });
    expect(data).toEqual({
      devices: [
        {
          id: `hue:${id(50)}`,
          name: "Back door",
          room: "Kitchen",
          kind: "contact_sensor",
          reachable: true,
          values: { contact_open: { value: true, changed: at } },
        },
      ],
    });
  });

  it("shows a light in standard values: per cent, kelvin, hue and saturation", async () => {
    const lamp = await call("hue.devices.get", { device: `hue:${id(10)}` });
    expect(lamp.text).toContain("Sofa lamp (Living room, color_light)\n");
    expect(lamp.text).toContain("- level: 40.5%");
    expect(lamp.text).toContain("- software_update (Hue): ready_to_install");
    expect(lamp.data).toMatchObject({
      values: {
        on_off: { value: true },
        level: { value: 40.5, unit: "%" },
        hue: { unit: "°" },
        saturation: { unit: "%" },
      },
      other: { product: { value: "Hue color lamp" } },
    });
    const v = (lamp.data as { values: Record<string, { value: number }> }).values;
    // The red corner of Hue's colour gamut C: a deep red, fully saturated.
    expect(v.hue!.value).toBe(16);
    expect(v.saturation!.value).toBe(100);
    const spot = await call("hue.devices.get", { device: "Kitchen spot" });
    expect(spot.data).toMatchObject({ values: { color_temperature: { value: 4000, unit: "K" } } });
    expect(spot.data).not.toMatchObject({ values: { hue: expect.anything() } });
    // A service id finds its device too.
    expect(await run("hue.devices.get", { device: id(31) })).toContain(
      "Coffee machine (Kitchen, plug), not reachable\n",
    );
  });

  it("shows sensors with lux, °C, battery and when each last changed", async () => {
    const sensor = await call("hue.devices.get", { device: "hallway" });
    expect(sensor.text).toContain("- occupancy: motion (since 2026-12-13T09:15)");
    expect(sensor.text).toContain("- temperature: 19.6°C (since 2026-12-13T09:15)");
    expect(sensor.text).toContain("- illuminance: 120 lx");
    expect(sensor.text).toContain("- battery: 87%");
    expect(sensor.data).toMatchObject({
      values: {
        occupancy: { value: true, changed: at },
        temperature: { value: 19.56, unit: "°C" },
        illuminance: { value: 120, unit: "lx" },
        battery: { value: 87, unit: "%" },
      },
      other: { battery_state: { value: "normal" } },
    });
    const door = await run("hue.devices.get", { device: "Back door" });
    expect(door).toContain("- contact_open: open");
    expect(door).toContain("- tampered (Hue): no");
    expect(door).toContain("- battery_state (Hue): low");
    const dimmer = await run("hue.devices.get", { device: "Dimmer switch" });
    expect(dimmer).toContain("- button_1 (Hue): short_release (since 2026-12-13T09:15)");
    expect(await run("hue.devices.get", { device: "garage" })).toBe(
      "No device with that id or name. devices.list shows them.",
    );
    expect(await run("hue.devices.get", { device: "Hue Bridge" })).toContain("(no room, other)");
  });

  it("lists automations and scenes", async () => {
    expect(await run("hue.automations.list")).toBe(
      "3 automations, 2 of them on:\n" +
        "- Weekday mornings (Wake up): on\n" +
        "- Tea timer (Timers): off\n" +
        "- Weekend (Wake up): on, errored\n",
    );
    const scenes = await call("hue.scenes.list");
    expect(scenes.text).toBe(
      "3 scenes:\n" +
        "- Relax in Living room, active\n" +
        "- Cooking in Kitchen\n" +
        "- Natural light in Ground floor (smart scene)\n",
    );
    expect(scenes.data).toMatchObject({
      scenes: expect.arrayContaining([
        { id: `hue:${id(200)}`, name: "Relax", room: "Living room", active: true, smart: false },
      ]),
    });
  });

  it("gives an overview", async () => {
    const { text, data } = await call("hue.system.info");
    expect(text).toBe(
      "Hue Bridge (MODEL1), software 1.122.8, reachable.\n" +
        "Devices: 6, 1 of them not reachable.\n" +
        "Software updates waiting: 1 device.\n",
    );
    expect(data).toEqual({
      system: "Philips Hue",
      model: "MODEL1",
      version: "1.122.8",
      reachable: true,
      devices: 6,
      unreachable: 1,
      updates: 1,
    });
  });

  it("only reads, and never shows the application key", async () => {
    expect(asked.length).toBeGreaterThan(0);
    expect(asked.every((a) => a === "GET /clip/v2/resource")).toBe(true);
    expect(answers.join("\n")).not.toContain(KEY);
  });

  it("explains a wrong application key", async () => {
    key = "wrong-application-key-0000000000";
    expect(await run("hue.system.info")).toMatch(
      /^The Hue Bridge does not accept the application key/,
    );
    key = KEY;
  });

  it("refuses a certificate that is not trusted or not the pinned one", async () => {
    try {
      await load();
      expect(await run("hue.system.info")).toBe(
        "The Hue Bridge cannot be reached at the address in the settings, or its certificate is not trusted " +
          "yet: check its fingerprint in the Settings tab of the package and trust it.",
      );
      await load({ [bridge]: otherCert.fingerprint });
      expect(await run("hue.system.info")).toMatch(
        /^The Hue Bridge shows a different certificate than the one trusted/,
      );
    } finally {
      await load({ [bridge]: bridgeCert.fingerprint });
    }
    expect(await run("hue.system.info")).toContain("reachable.");
  });

  it("speaks the shared language home 1", async () => {
    const problems: string[] = [];
    const check = async (tool: HomeTool, input: Record<string, unknown> = {}) =>
      problems.push(
        ...homeProblems(tool, (await call(`hue.${tool}`, input)).data).map((p) => `${tool} ${p}`),
      );
    for (const tool of ["rooms.list", "devices.list", "scenes.list"] as const) await check(tool);
    const { devices } = (await call("hue.devices.list")).data as { devices: { id: string }[] };
    for (const d of devices) await check("devices.get", { device: d.id });
    expect(problems).toEqual([]);
  });
});
