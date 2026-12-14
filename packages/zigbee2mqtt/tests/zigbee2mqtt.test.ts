import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { type IncomingMessage, type Server, createServer } from "node:http";
import type { AddressInfo, Socket } from "node:net";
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
 * The zigbee2mqtt package in the real runner of @basis-app/packages, against a made-up Zigbee2MQTT that sends what
 * the real one sends when the WebSocket of its frontend opens. Made-up data only. Needs the module: run
 * code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const TOKEN = "made-up-token-123";

// ---- The made-up home: six Zigbee devices, two groups ----

const numeric = (property: string, unit?: string, extra: object = {}) => ({
  type: "numeric",
  name: property,
  property,
  ...(unit ? { unit } : {}),
  ...extra,
});
const binary = (property: string) => ({ type: "binary", name: property, property });
const device = (
  ieee: string,
  name: string,
  model: string,
  exposes: object[],
  extra: object = {},
) => ({
  ieee_address: ieee,
  friendly_name: name,
  type: "EndDevice",
  supported: true,
  definition: { model, vendor: "Example", description: `Made-up ${model}`, exposes },
  ...extra,
});
const DEVICES = [
  { ieee_address: "0x00", friendly_name: "Coordinator", type: "Coordinator" },
  device("0x01", "Living room/Ceiling lamp", "LAMP-1", [
    {
      type: "light",
      features: [
        binary("state"),
        numeric("brightness", undefined, { value_max: 254 }),
        numeric("color_temp", "mired"),
      ],
    },
    numeric("linkquality", "lqi"),
  ]),
  device(
    "0x02",
    "Kitchen/Coffee machine",
    "PLUG-1",
    [
      { type: "switch", features: [binary("state")] },
      numeric("power", "W"),
      numeric("energy", "kWh"),
    ],
    { power_source: "Mains (single phase)", type: "Router" },
  ),
  device("0x03", "Kitchen/Window", "DOOR-1", [
    binary("contact"),
    numeric("battery", "%"),
    numeric("voltage", "mV"),
    numeric("linkquality", "lqi"),
  ]),
  device("0x04", "Attic/Radiator", "TRV-1", [
    {
      type: "climate",
      features: [
        numeric("local_temperature", "°C"),
        numeric("occupied_heating_setpoint", "°C"),
        { type: "enum", name: "system_mode", property: "system_mode" },
      ],
    },
    numeric("valve_position", "%"),
  ]),
  device("0x05", "Climate sensor", "TH-1", [
    numeric("temperature", "°C"),
    numeric("humidity", "%"),
  ]),
  device("0x06", "Hall/Remote", "REMOTE-1", [
    { type: "enum", name: "action", property: "action" },
    numeric("battery", "%"),
  ]),
];
const GROUPS = [
  {
    id: 1,
    friendly_name: "Living room lights",
    members: [{ ieee_address: "0x01", endpoint: 11 }],
    scenes: [{ id: 1, name: "Movie evening" }],
  },
  {
    id: 2,
    friendly_name: "Downstairs",
    members: [
      { ieee_address: "0x01", endpoint: 11 },
      { ieee_address: "0x02", endpoint: 1 },
    ],
    scenes: [],
  },
];
// last_seen in ISO 8601 with an offset, as Zigbee2MQTT writes with last_seen: ISO_8601_local.
const seen = "2026-12-13T10:15:00+01:00";
const at = "2026-12-13T09:15:00Z";
const SNAPSHOT: Array<{ topic: string; payload: unknown }> = [
  { topic: "bridge/state", payload: { state: "online" } },
  {
    topic: "bridge/info",
    payload: {
      version: "2.7.1",
      coordinator: { type: "EmberZNet", ieee_address: "0x00" },
      network: { channel: 15, pan_id: 1234 },
      permit_join: false,
      config: { mqtt: { server: "mqtt://broker", password: "made-up-mqtt-password" } },
    },
  },
  { topic: "bridge/devices", payload: DEVICES },
  { topic: "bridge/groups", payload: GROUPS },
  { topic: "bridge/extensions", payload: [] },
  { topic: "Living room/Ceiling lamp/availability", payload: { state: "online" } },
  { topic: "Kitchen/Coffee machine/availability", payload: { state: "online" } },
  { topic: "Kitchen/Window/availability", payload: { state: "online" } },
  { topic: "Attic/Radiator/availability", payload: { state: "offline" } },
  {
    topic: "Living room/Ceiling lamp",
    payload: { state: "ON", brightness: 102, color_temp: 370, linkquality: 150, last_seen: seen },
  },
  {
    topic: "Kitchen/Coffee machine",
    payload: { state: "OFF", power: 0.5, energy: 12.25, last_seen: seen },
  },
  {
    topic: "Kitchen/Window",
    payload: { contact: false, battery: 80, voltage: 3000, linkquality: 120, last_seen: seen },
  },
  {
    topic: "Attic/Radiator",
    payload: {
      local_temperature: 17.5,
      occupied_heating_setpoint: 19,
      system_mode: "heat",
      valve_position: 30,
    },
  },
  { topic: "Climate sensor", payload: { temperature: 21.5, humidity: 48, last_seen: seen } },
  { topic: "Hall/Remote", payload: { action: null, battery: 90 } },
];

// ---- Just enough WebSocket (RFC 6455) for the made-up frontend ----

const frame = (opcode: number, payload: Buffer) => {
  const len = payload.length;
  const head =
    len < 126
      ? Buffer.from([0x80 | opcode, len])
      : len < 65536
        ? Buffer.from([0x80 | opcode, 126, len >> 8, len & 0xff])
        : Buffer.concat([Buffer.from([0x80 | opcode, 127, 0, 0, 0, 0]), uint32(len)]);
  return Buffer.concat([head, payload]);
};
const uint32 = (n: number) => {
  const b = Buffer.alloc(4);
  b.writeUInt32BE(n);
  return b;
};

let server: Server;
let origin: string;
let tools: Map<string, PackageToolHandle>;
let token = TOKEN;
const upgrades: string[] = [];
const received: string[] = [];
const answers: string[] = [];
const sockets = new Set<Socket>();

beforeAll(async () => {
  server = createServer((_req, res) => res.writeHead(404).end());
  server.on("upgrade", (req: IncomingMessage, socket: Socket) => {
    sockets.add(socket);
    socket.on("error", () => {});
    socket.on("close", () => sockets.delete(socket));
    upgrades.push(req.url ?? "");
    const url = new URL(req.url ?? "/", "http://z2m");
    if (url.pathname !== "/api") return void socket.end("HTTP/1.1 404 Not Found\r\n\r\n");
    const accept = createHash("sha1")
      .update(`${req.headers["sec-websocket-key"]}258EAFA5-E914-47DA-95CA-C5AB0DC85B11`)
      .digest("base64");
    socket.write(
      `HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${accept}\r\n\r\n`,
    );
    socket.on("data", (d: Buffer) => {
      // Anything but the client's close frame would be a message to Zigbee2MQTT.
      if ((d[0]! & 0x0f) !== 8) received.push(d.toString("hex"));
      else socket.end();
    });
    if (url.searchParams.get("token") !== TOKEN) {
      socket.write(
        frame(8, Buffer.concat([Buffer.from([0x11, 0x31]), Buffer.from("Unauthorized")])),
      );
      return;
    }
    for (const m of SNAPSHOT) socket.write(frame(1, Buffer.from(JSON.stringify(m))));
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  origin = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/zigbee2mqtt.wasm`);
  } catch {
    throw new Error(
      "Build the module first: WASI_SDK=… bash code/build.sh in packages/zigbee2mqtt",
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
    limits: { seconds: 20 },
  });
  runner.useSettings(async () => ({ address: `${origin}/`, token }));
  await runner.load([
    {
      id: "zigbee2mqtt",
      name: "Zigbee2MQTT",
      version: "0.1.0",
      module,
      code: code!,
      confirmed: [origin],
    },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(async () => {
  for (const s of sockets) s.destroy();
  server.closeAllConnections();
  await new Promise<void>((done) => server.close(() => done()));
});

const call = async (name: string, input: Record<string, unknown> = {}) => {
  const result = await tools.get(name)!.run(input);
  answers.push(JSON.stringify(result));
  return result as { text: string; data?: unknown };
};
const run = async (name: string, input: Record<string, unknown> = {}) =>
  (await call(name, input)).text;

describe("zigbee2mqtt package", () => {
  it("offers five tools of level 1, all read-only", () => {
    expect([...tools.keys()].sort()).toEqual([
      "zigbee2mqtt.devices.get",
      "zigbee2mqtt.devices.list",
      "zigbee2mqtt.rooms.list",
      "zigbee2mqtt.scenes.list",
      "zigbee2mqtt.system.info",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
  });

  it("lists rooms from the friendly names, and the groups", async () => {
    const { text, data } = await call("zigbee2mqtt.rooms.list");
    expect(text).toBe(
      "4 rooms:\n- Living room: 1 device\n- Kitchen: 2 devices\n- Attic: 1 device\n- Hall: 1 device\n" +
        "1 device without a room.\n" +
        "Zigbee groups:\n- Living room lights: 1 member\n- Downstairs: 2 members\n",
    );
    expect(data).toMatchObject({
      rooms: expect.arrayContaining([
        { id: "zigbee2mqtt:room:Kitchen", name: "Kitchen", in: null, devices: 2 },
      ]),
      without_room: 1,
      groups: [
        { id: "zigbee2mqtt:group:1", name: "Living room lights", members: 1 },
        { id: "zigbee2mqtt:group:2", name: "Downstairs", members: 2 },
      ],
    });
  });

  it("lists devices with kind and main value after Matter, and filters", async () => {
    expect(await run("zigbee2mqtt.devices.list")).toBe(
      "6 devices:\n" +
        "- Ceiling lamp (Living room, dimmable_light): on\n" +
        "- Coffee machine (Kitchen, plug): off\n" +
        "- Window (Kitchen, contact_sensor): open\n" +
        "- Radiator (Attic, thermostat): 19°C, not reachable\n" +
        "- Climate sensor (no room, temperature_sensor): 21.5°C\n" +
        "- Remote (Hall, switch)\n",
    );
    expect(await run("zigbee2mqtt.devices.list", { room: "kitchen", kind: "plug" })).toBe(
      "1 device:\n- Coffee machine (Kitchen, plug): off\n",
    );
    // A Zigbee group works as a room filter too.
    expect(await run("zigbee2mqtt.devices.list", { room: "Downstairs" })).toContain(
      "2 devices:\n- Ceiling lamp",
    );
    expect(await run("zigbee2mqtt.devices.list", { query: "nothing" })).toBe("No device fits.");
    const { data } = await call("zigbee2mqtt.devices.list", { query: "lamp" });
    expect(data).toEqual({
      devices: [
        {
          id: "zigbee2mqtt:0x01",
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
    const lamp = await call("zigbee2mqtt.devices.get", { device: "zigbee2mqtt:0x01" });
    expect(lamp.text).toBe(
      "Ceiling lamp (Living room, dimmable_light)\n" +
        "Example LAMP-1: Made-up LAMP-1\n" +
        "- on_off: on\n- level: 40%\n- color_temperature: 2703 K\n" +
        "- linkquality (Zigbee2MQTT): 150 lqi\n" +
        "Last seen 2026-12-13T09:15.\n",
    );
    expect(lamp.data).toMatchObject({
      values: { level: { value: 40, unit: "%", changed: at }, color_temperature: { value: 2703 } },
      other: { linkquality: { value: 150, unit: "lqi" } },
      groups: ["Living room lights", "Downstairs"],
      friendly_name: "Living room/Ceiling lamp",
    });
    const window = await call("zigbee2mqtt.devices.get", { device: "Kitchen/Window" });
    expect(window.text).toContain("- contact_open: open\n- battery: 80%\n");
    expect(window.text).toContain("- voltage (Zigbee2MQTT): 3000 mV\n");
    const radiator = await run("zigbee2mqtt.devices.get", { device: "radiator" });
    expect(radiator).toContain("Radiator (Attic, thermostat), not reachable\n");
    expect(radiator).toContain(
      "- temperature: 17.5°C\n- target_temperature: 19°C\n- thermostat_mode: heat\n",
    );
    expect(radiator).toContain("- valve_position (Zigbee2MQTT): 30 %\n");
    expect(await run("zigbee2mqtt.devices.get", { device: "garage" })).toBe(
      "No device with that id or name. devices.list shows them.",
    );
  });

  it("lists the scenes of the groups", async () => {
    const { text, data } = await call("zigbee2mqtt.scenes.list");
    expect(text).toBe("1 scene:\n- Movie evening in Living room lights\n");
    expect(data).toEqual({
      scenes: [{ id: "zigbee2mqtt:scene:1:1", name: "Movie evening", room: "Living room lights" }],
    });
  });

  it("gives an overview", async () => {
    expect(await run("zigbee2mqtt.system.info")).toBe(
      "Zigbee2MQTT 2.7.1, online.\nCoordinator: EmberZNet, channel 15.\nDevices: 6, 1 of them not reachable.\n",
    );
  });

  it("sends nothing to Zigbee2MQTT, and never shows the token or other secrets", async () => {
    expect(received).toEqual([]);
    expect(upgrades.every((u) => u === `/api?token=${TOKEN}`)).toBe(true);
    const all = answers.join("\n");
    expect(all).not.toContain(TOKEN);
    expect(all).not.toContain("made-up-mqtt-password");
  });

  it("explains a wrong token", async () => {
    token = "wrong-token";
    expect(await run("zigbee2mqtt.system.info")).toBe(
      "Zigbee2MQTT does not accept the token (4401). Set the auth_token of its frontend under Settings of the package.",
    );
    token = TOKEN;
  });

  it("speaks the shared language home 1", async () => {
    const problems: string[] = [];
    const check = async (tool: HomeTool, input: Record<string, unknown> = {}) =>
      problems.push(
        ...homeProblems(tool, (await call(`zigbee2mqtt.${tool}`, input)).data).map(
          (p) => `${tool} ${p}`,
        ),
      );
    for (const tool of ["rooms.list", "devices.list", "scenes.list"] as const) await check(tool);
    const { devices } = (await call("zigbee2mqtt.devices.list")).data as {
      devices: { id: string }[];
    };
    for (const d of devices) await check("devices.get", { device: d.id });
    expect(problems).toEqual([]);
  });
});
