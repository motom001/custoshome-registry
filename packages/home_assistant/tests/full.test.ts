import { createHash } from "node:crypto";
import { readFileSync } from "node:fs";
import { createServer, type IncomingMessage, type Server } from "node:http";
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
import { afterAll, beforeAll, beforeEach, describe, expect, it } from "vitest";

/**
 * The tools beyond level 1 (configuration, automations, data, any command, changes) in the real runner of
 * @basis-app/packages, against a made-up Home Assistant that speaks its REST API and, by hand, just enough of its
 * WebSocket API (RFC 6455 frames, the auth step, results by id). Made-up data only. Needs the module: run
 * code/build.sh first.
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const TOKEN = "made-up-token-987";
const WEBHOOK = "made-up-webhook-secret";
const at = "2026-12-13T09:15:00+00:00";

const STATES = [
  {
    entity_id: "light.ceiling",
    state: "on",
    attributes: {
      friendly_name: "Ceiling lamp",
      brightness: 128,
      supported_color_modes: ["brightness"],
    },
    last_changed: at,
    last_updated: at,
  },
  {
    entity_id: "sensor.outside",
    state: "4.5",
    attributes: {
      friendly_name: "Outside",
      unit_of_measurement: "°C",
      device_class: "temperature",
    },
    last_changed: at,
    last_updated: at,
  },
  {
    entity_id: "camera.door",
    state: "idle",
    attributes: {
      friendly_name: "Door camera",
      access_token: "made-up-camera-token",
      entity_picture: "/api/camera_proxy/camera.door?token=made-up-camera-token",
    },
    last_changed: at,
    last_updated: at,
  },
  {
    entity_id: "automation.lights_off",
    state: "on",
    attributes: {
      friendly_name: "Lights off at night",
      id: "1700000000001",
      mode: "single",
      last_triggered: at,
    },
    last_changed: at,
    last_updated: at,
  },
  {
    entity_id: "automation.from_yaml",
    state: "off",
    attributes: { friendly_name: "From YAML", id: "yaml_one" },
    last_changed: at,
    last_updated: at,
  },
  {
    entity_id: "script.good_night",
    state: "off",
    attributes: { friendly_name: "Good night", mode: "single" },
    last_changed: at,
    last_updated: at,
  },
  {
    entity_id: "update.home_assistant_core_update",
    state: "on",
    attributes: {
      friendly_name: "Core update",
      installed_version: "2026.12.1",
      latest_version: "2026.12.2",
    },
    last_changed: at,
    last_updated: at,
  },
];

const AUTOMATIONS: Record<string, unknown> = {
  "1700000000001": {
    id: "1700000000001",
    alias: "Lights off at night",
    triggers: [
      { trigger: "webhook", webhook_id: WEBHOOK },
      { trigger: "time", at: "23:00:00" },
    ],
    actions: [{ action: "light.turn_off", target: { entity_id: "light.ceiling" } }],
    mode: "single",
  },
};
const ENTITIES = [
  {
    entity_id: "light.ceiling",
    name: null,
    original_name: "Ceiling lamp",
    area_id: "living_room",
    device_id: "dev1",
    labels: ["evening"],
    platform: "hue",
    disabled_by: null,
    hidden_by: null,
  },
  {
    entity_id: "sensor.outside",
    name: "Outside",
    original_name: "Temperature",
    area_id: null,
    device_id: "dev2",
    labels: [],
    platform: "zha",
    disabled_by: null,
    hidden_by: null,
  },
];
const DEVICES = [
  {
    id: "dev1",
    name: "Hue lamp",
    name_by_user: "Ceiling lamp",
    manufacturer: "Signify",
    model: "LCA001",
    area_id: "living_room",
    labels: [],
    sw_version: "1.104.2",
    disabled_by: null,
  },
  {
    id: "dev2",
    name: "Weather sensor",
    name_by_user: null,
    manufacturer: "Aqara",
    model: "WSDCGQ11LM",
    area_id: "garden",
    labels: [],
    disabled_by: null,
  },
];
const AREAS = [
  {
    area_id: "living_room",
    name: "Living room",
    floor_id: "ground",
    labels: [],
    aliases: ["Lounge"],
  },
  { area_id: "garden", name: "Garden", floor_id: null, labels: [], aliases: [] },
];
const FLOORS = [{ floor_id: "ground", name: "Ground floor", level: 0 }];
const LABELS = [
  { label_id: "evening", name: "Evening", description: "Lights for the evening" },
  { label_id: "battery", name: "Battery", description: null },
];
const ENERGY = {
  energy_sources: [
    { type: "grid", flow_from: [{ stat_energy_from: "sensor.grid_in" }], flow_to: [] },
  ],
  device_consumption: [{ stat_consumption: "sensor.washer_energy" }],
};

let server: Server;
let ha: string;
let tools: Map<string, PackageToolHandle>;
const answers: string[] = [];
const commands: Array<Record<string, unknown>> = [];
const posted: Array<{ method: string; path: string; body: unknown }> = [];
const sockets = new Set<Socket>();

const frame = (s: string) => {
  const payload = Buffer.from(s);
  const n = payload.length;
  const head =
    n < 126
      ? Buffer.from([0x81, n])
      : n < 65536
        ? Buffer.from([0x81, 126, n >> 8, n & 0xff])
        : Buffer.concat([
            Buffer.from([0x81, 127, 0, 0, 0, 0]),
            Buffer.from([n >>> 24, (n >> 16) & 0xff, (n >> 8) & 0xff, n & 0xff]),
          ]);
  return Buffer.concat([head, payload]);
};

/** Text frames the client sent (masked), possibly several in one chunk; the rest waits for more data. */
function readFrames(buffer: Buffer): { texts: string[]; rest: Buffer } {
  const texts: string[] = [];
  let at = 0;
  for (;;) {
    if (buffer.length - at < 2) break;
    const opcode = buffer[at]! & 0x0f;
    let len = buffer[at + 1]! & 0x7f;
    let head = at + 2;
    if (len === 126) {
      if (buffer.length - at < 4) break;
      len = buffer.readUInt16BE(at + 2);
      head = at + 4;
    } else if (len === 127) {
      if (buffer.length - at < 10) break;
      len = Number(buffer.readBigUInt64BE(at + 2));
      head = at + 10;
    }
    if (buffer.length < head + 4 + len) break;
    const mask = buffer.subarray(head, head + 4);
    const payload = Buffer.from(buffer.subarray(head + 4, head + 4 + len));
    for (let i = 0; i < payload.length; i++) payload[i]! ^= mask[i % 4]!;
    if (opcode === 1) texts.push(payload.toString());
    at = head + 4 + len;
  }
  return { texts, rest: buffer.subarray(at) };
}

function answer(m: Record<string, unknown>): unknown {
  commands.push(m);
  const ok = (result: unknown) => ({ id: m.id, type: "result", success: true, result });
  const err = (message: string) => ({
    id: m.id,
    type: "result",
    success: false,
    error: { code: "x", message },
  });
  switch (m.type) {
    case "config/entity_registry/list":
      return ok(ENTITIES);
    case "config/entity_registry/get": {
      const e = ENTITIES.find((x) => x.entity_id === m.entity_id);
      return e ? ok({ ...e, aliases: [], icon: null }) : err("Entity not found");
    }
    case "config/entity_registry/update":
      return ok({ entity_entry: { ...ENTITIES[0], ...m } });
    case "config/device_registry/list":
      return ok(DEVICES);
    case "config/device_registry/update":
      return ok({ ...DEVICES[0], ...m });
    case "config/area_registry/list":
      return ok(AREAS);
    case "config/area_registry/create":
      return ok({ area_id: "office", name: m.name });
    case "config/floor_registry/list":
      return ok(FLOORS);
    case "config/label_registry/list":
      return ok(LABELS);
    case "config_entries/get":
      return ok([
        { entry_id: "e1", domain: "hue", title: "Hue Bridge", state: "loaded", disabled_by: null },
        {
          entry_id: "e2",
          domain: "zha",
          title: "Zigbee",
          state: "setup_retry",
          reason: "Cannot reach the stick",
          disabled_by: null,
        },
      ]);
    case "repairs/list_issues":
      return ok({
        issues: [
          {
            domain: "homeassistant",
            issue_id: "deprecated_yaml",
            severity: "warning",
            is_fixable: false,
            translation_key: "deprecated_yaml",
            translation_placeholders: { integration: "sun" },
          },
        ],
      });
    case "system_log/list":
      return ok([
        {
          name: "homeassistant.components.zha",
          message: ["Cannot reach the stick at /dev/ttyUSB0"],
          level: "ERROR",
          source: ["components/zha/core.py", 12],
          timestamp: 1765617300,
          count: 3,
        },
        {
          name: "custom",
          message: ["Bearer made-up-in-log"],
          level: "WARNING",
          source: ["x.py", 1],
          timestamp: 1765617000,
          count: 1,
        },
      ]);
    case "energy/get_prefs":
      return ok(ENERGY);
    case "energy/save_prefs":
      return ok({ ...ENERGY, ...m });
    case "get_config":
      return ok({
        location_name: "Made-up home",
        version: "2026.12.1",
        unit_system: { temperature: "°C" },
      });
    case "automation/config":
      return ok({ config: { id: "yaml_one", alias: "From YAML", triggers: [], actions: [] } });
    case "trace/list":
      return ok([
        {
          run_id: "r1",
          state: "stopped",
          script_execution: "finished",
          timestamp: { start: "2026-12-12T23:00:00+00:00" },
          trigger: "time",
        },
      ]);
    case "trace/get":
      return ok({
        run_id: m.run_id,
        state: "stopped",
        script_execution: "error",
        error: "Light not found",
        timestamp: { start: "2026-12-12T23:00:00+00:00", finish: "2026-12-12T23:00:01+00:00" },
        trace: {
          "trigger/1": [{ timestamp: "2026-12-12T23:00:00+00:00", changed_variables: {} }],
          "action/0": [
            {
              timestamp: "2026-12-12T23:00:01+00:00",
              error: "Light not found",
              result: { params: { domain: "light" } },
            },
          ],
        },
      });
    case "recorder/list_statistic_ids":
      return ok([
        {
          statistic_id: "sensor.outside",
          name: "Outside",
          statistics_unit_of_measurement: "°C",
          source: "recorder",
          has_mean: true,
          has_sum: false,
        },
        {
          statistic_id: "sensor.grid_in",
          name: "Grid in",
          statistics_unit_of_measurement: "kWh",
          source: "recorder",
          has_mean: false,
          has_sum: true,
        },
      ]);
    case "recorder/statistics_during_period":
      return ok({
        "sensor.outside": [
          { start: 1797120000000, mean: 3.25, min: 1.5, max: 5 },
          { start: 1797123600000, mean: 4, min: 3, max: 4.5 },
        ],
      });
    case "supervisor/api":
      return ok({
        addons: [
          {
            name: "Mosquitto broker",
            slug: "core_mosquitto",
            version: "6.5.1",
            state: "started",
            update_available: true,
            version_latest: "6.5.2",
          },
        ],
      });
    default:
      return err(`Unknown command ${String(m.type)}`);
  }
}

beforeAll(async () => {
  server = createServer((req, res) => {
    let body = "";
    req.on("data", (c) => (body += c));
    req.on("end", () => {
      const json = (b: unknown, status = 200) => {
        res.writeHead(status, { "content-type": "application/json" });
        res.end(JSON.stringify(b));
      };
      if (req.headers.authorization !== `Bearer ${TOKEN}`) return void res.writeHead(401).end("{}");
      const url = new URL(req.url ?? "/", "http://ha");
      const path = url.pathname;
      if (req.method !== "GET" && path !== "/api/template")
        posted.push({ method: req.method ?? "", path, body: body ? JSON.parse(body) : null });
      if (req.method === "GET" && path === "/api/states") return json(STATES);
      if (req.method === "POST" && path === "/api/template") {
        if (JSON.parse(body).template.includes("areas()")) return void res.end("[]");
        return void res.end("4.5 °C");
      }
      const m = /^\/api\/config\/(automation|script|scene)\/config\/(.+)$/u.exec(path);
      if (m) {
        const id = decodeURIComponent(m[2]!);
        if (req.method === "GET")
          return AUTOMATIONS[id] && m[1] === "automation"
            ? json(AUTOMATIONS[id])
            : json({ message: "Resource not found" }, 404);
        if (req.method === "POST") {
          const c = JSON.parse(body) as { triggers?: unknown };
          if (!c.triggers && m[1] === "automation")
            return json(
              { message: "Message malformed: required key not provided @ data['triggers']" },
              400,
            );
          return json({ result: "ok" });
        }
        if (req.method === "DELETE") return json({ result: "ok" });
      }
      if (req.method === "POST" && path.startsWith("/api/services/"))
        return json([{ entity_id: "light.ceiling", state: "off", attributes: {} }]);
      if (req.method === "POST" && path === "/api/config/config_entries/entry/e2/reload")
        return json({ require_restart: false });
      if (req.method === "GET" && path === "/api/services")
        return json([
          {
            domain: "light",
            services: {
              turn_on: {
                name: "Turn on",
                description: "Turns on lights.",
                fields: {
                  brightness_pct: {
                    name: "Brightness",
                    selector: { number: { min: 0, max: 100 } },
                  },
                },
                target: { entity: [{ domain: ["light"] }] },
              },
              turn_off: { name: "Turn off", description: "Turns off lights.", fields: {} },
            },
          },
        ]);
      if (req.method === "GET" && path.startsWith("/api/history/period/"))
        return json([
          [
            { state: "3.5", last_changed: "2026-12-13T07:00:00+00:00" },
            { state: "4.5", last_changed: "2026-12-13T09:00:00+00:00" },
          ],
        ]);
      if (req.method === "GET" && path.startsWith("/api/logbook/"))
        return json([
          {
            when: "2026-12-13T08:00:00+00:00",
            name: "Ceiling lamp",
            entity_id: "light.ceiling",
            state: "on",
            context_name: "Kim",
          },
        ]);
      if (req.method === "GET" && path === "/api/calendars")
        return json([{ entity_id: "calendar.waste", name: "Waste" }]);
      res.writeHead(404).end("{}");
    });
  });
  server.on("upgrade", (req: IncomingMessage, socket: Socket) => {
    sockets.add(socket);
    socket.on("error", () => {});
    socket.on("close", () => sockets.delete(socket));
    const accept = createHash("sha1")
      .update(`${req.headers["sec-websocket-key"]}258EAFA5-E914-47DA-95CA-C5AB0DC85B11`)
      .digest("base64");
    socket.write(
      `HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${accept}\r\n\r\n`,
    );
    socket.write(frame('{"type":"auth_required","ha_version":"2026.12.1"}'));
    let signedIn = false;
    let pending = Buffer.alloc(0);
    socket.on("data", (d: Buffer) => {
      const { texts, rest } = readFrames(Buffer.concat([pending, d]));
      pending = Buffer.from(rest);
      for (const t of texts) {
        const m = JSON.parse(t) as Record<string, unknown>;
        if (!signedIn) {
          signedIn = m.type === "auth" && m.access_token === TOKEN;
          socket.write(frame(JSON.stringify({ type: signedIn ? "auth_ok" : "auth_invalid" })));
        } else socket.write(frame(JSON.stringify(answer(m))));
      }
    });
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  ha = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/home_assistant.wasm`);
  } catch {
    throw new Error(
      "Build the module first: WASI_SDK=… bash code/build.sh in packages/home_assistant",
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
  runner.useSettings(async () => ({ url: ha, token: TOKEN }));
  await runner.load([
    {
      id: "home_assistant",
      name: "Home Assistant",
      version: "0.4.0",
      module,
      code: code!,
      confirmed: [ha],
    },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(async () => {
  for (const s of sockets) s.destroy();
  server.closeAllConnections();
  await new Promise<void>((done) => server.close(() => done()));
});
beforeEach(() => {
  commands.length = 0;
  posted.length = 0;
});

const text = (r: unknown) => (typeof r === "string" ? r : (r as { text: string }).text);
const run = async (name: string, input: Record<string, unknown> = {}) => {
  const r = text(await tools.get(`home_assistant.${name}`)!.run(input));
  answers.push(r);
  return r;
};
const preview = async (name: string, input: Record<string, unknown>) => {
  const r = await tools.get(`home_assistant.${name}`)!.preview!(input);
  answers.push(r);
  return r;
};

describe("home_assistant beyond level 1", () => {
  it("bundles everything into few tools: four that read, three that change with a preview", () => {
    const more = [...tools.keys()].filter((n) => /\.(read|change)$/u.test(n)).sort();
    expect(more).toEqual([
      "home_assistant.api.change",
      "home_assistant.api.read",
      "home_assistant.automations.change",
      "home_assistant.automations.read",
      "home_assistant.config.read",
      "home_assistant.data.read",
      "home_assistant.home.change",
    ]);
    expect(tools.size).toBe(14);
    for (const n of more) {
      const write = n.endsWith(".change");
      expect(tools.get(n)!.kind, n).toBe(write ? "write" : "read");
      expect(Boolean(tools.get(n)!.preview), n).toBe(write);
    }
  });

  it("reads the entity and device registries with area, label and platform names", async () => {
    const entities = await run("config.read", { area: "entities" });
    expect(entities).toContain(
      "2 entities in the registry:\n- light.ceiling (Ceiling lamp), area Living room, labels Evening, hue\n",
    );
    expect(entities).toContain('- sensor.outside "Outside", area Garden (of the device), zha\n');
    expect(commands.map((c) => c.type)).toContain("config/entity_registry/list");
    const one = await run("config.read", { area: "entities", id: "light.ceiling" });
    expect(one).toContain("device: Ceiling lamp (dev1)");
    expect(one).toContain("label names: Evening");
    const devices = await run("config.read", { area: "devices", query: "aqara" });
    expect(devices).toBe("1 device fit:\n- Weather sensor [dev2], Aqara WSDCGQ11LM, area Garden\n");
    const device = await run("config.read", { area: "devices", id: "Ceiling lamp" });
    expect(device).toContain("entities:\n- light.ceiling: on\n");
  });

  it("reads areas, integrations, repairs, the system log, energy, add-ons and the core", async () => {
    expect(await run("config.read", { area: "areas" })).toBe(
      "Floors (1):\n- Ground floor [ground], level 0\nAreas (2):\n- Living room [living_room], floor Ground floor, also called Lounge\n- Garden [garden]\nLabels (2):\n- Evening [evening]: Lights for the evening\n- Battery [battery]\n",
    );
    expect(await run("config.read", { area: "integrations" })).toBe(
      "2 integration entries, 1 not loaded:\n- hue: Hue Bridge [e1], loaded\n- zha: Zigbee [e2], setup_retry (Cannot reach the stick)\n",
    );
    const repairs = await run("config.read", { area: "repairs" });
    expect(repairs).toContain(
      "- homeassistant / deprecated_yaml, severity warning, deprecated_yaml (integration: sun)",
    );
    expect(repairs).toContain("- Core update: 2026.12.1 → 2026.12.2");
    const log = await run("config.read", { area: "system_log" });
    expect(log).toContain(
      "ERROR homeassistant.components.zha (3x, components/zha/core.py): Cannot reach the stick",
    );
    expect(log).toContain("(hidden)");
    expect(await run("config.read", { area: "system_log", level: "ERROR" })).toContain(
      "1 entry in the system log fit",
    );
    expect(await run("config.read", { area: "energy" })).toContain(
      "stat_energy_from: sensor.grid_in",
    );
    expect(await run("config.read", { area: "addons" })).toContain(
      "- Mosquitto broker [core_mosquitto] 6.5.1, started, update to 6.5.2",
    );
    expect(await run("config.read", { area: "core" })).toContain("location_name: Made-up home");
  });

  it("lists automations and shows one with its configuration and runs, secrets hidden", async () => {
    expect(await run("automations.read")).toContain(
      '2 automations:\n- automation.lights_off "Lights off at night", id 1700000000001, on, mode single, last run 2026-12-13T09:15:00\n',
    );
    const one = await run("automations.read", { id: "Lights off at night" });
    expect(one).toContain("id 1700000000001, editable with automations.change");
    expect(one).toContain('"webhook_id":"(hidden)"');
    expect(one).toContain('"at":"23:00:00"');
    expect(one).toContain("- run r1, 2026-12-12T23:00:00, stopped, finished, trigger: time");
    const yaml = await run("automations.read", { id: "automation.from_yaml" });
    expect(yaml).toContain("Defined in YAML outside the editor");
    const trace = await run("automations.read", { id: "automation.lights_off", run: "r1" });
    expect(trace).toContain("Error: Light not found");
    expect(trace).toContain("- action/0 2026-12-12T23:00:01 ERROR Light not found");
    expect(await run("automations.read", { kind: "script" })).toContain(
      '- script.good_night "Good night", off',
    );
  });

  it("reads states, history, statistics, the logbook, templates and actions", async () => {
    const camera = await run("data.read", { what: "states", entity: "camera.door" });
    expect(camera).toContain("access_token: (hidden)");
    expect(camera).toContain("entity_picture: (hidden)");
    expect(camera).not.toContain("made-up-camera-token");
    expect(await run("data.read", { what: "states", query: "outside" })).toBe(
      "1 entity fit:\n- sensor.outside: 4.5 °C (Outside)\n",
    );
    expect(await run("data.read", { what: "history", entity: "Outside" })).toContain(
      "2 changes:\n- 2026-12-13T07:00:00 3.5\n- 2026-12-13T09:00:00 4.5\n",
    );
    expect(await run("data.read", { what: "statistics", query: "grid" })).toBe(
      '1 long-term statistics fit:\n- sensor.grid_in "Grid in", kWh, recorder, sum\n',
    );
    const stats = await run("data.read", {
      what: "statistics",
      statistic: "sensor.outside",
      start: "2026-12-13T00:00:00Z",
      end: "2026-12-13T02:00:00Z",
    });
    expect(stats).toContain(
      "Statistics per hour from 2026-12-13T00:00:00Z to 2026-12-13T02:00:00Z:",
    );
    expect(stats).toContain("- 2026-12-13T00:00:00Z mean 3.25 min 1.5 max 5\n");
    expect(commands.at(-1)).toMatchObject({ statistic_ids: ["sensor.outside"], period: "hour" });
    expect(await run("data.read", { what: "logbook" })).toContain(
      "- 2026-12-13T08:00:00 Ceiling lamp → on (by Kim)",
    );
    expect(
      await run("data.read", { what: "template", template: "{{ states('sensor.outside') }} °C" }),
    ).toBe("4.5 °C");
    expect(await run("data.read", { what: "actions", query: "light" })).toContain(
      "- light.turn_on: Turn on\n",
    );
    expect(await run("data.read", { what: "actions", query: "light.turn_on" })).toContain(
      "brightness_pct:",
    );
    expect(
      await run("data.read", { what: "history", start: "yesterday", entity: "Outside" }),
    ).toContain("start and end are times");
  });

  it("sends any reading command or GET, and refuses changes there", async () => {
    expect(await run("api.read", { type: "config/label_registry/list" })).toContain(
      "name: Evening",
    );
    expect(
      await run("api.read", { type: "config/area_registry/create", fields: { name: "x" } }),
    ).toContain("Use api.change");
    expect(commands.map((c) => c.type)).not.toContain("config/area_registry/create");
    expect(await run("api.read", { path: "/api/calendars" })).toContain(
      "entity_id: calendar.waste",
    );
    expect(await run("api.read", { path: "/api/camera_proxy/camera.door" })).toBe(
      "Pictures of cameras are not read here.",
    );
    expect(await run("api.read", { path: "/etc/passwd" })).toContain("path must start with /api/");
  });

  it("previews every change with before and after, and changes nothing", async () => {
    expect(
      await preview("home.change", {
        action: "call_action",
        call: "light.turn_on",
        target: { entity_id: "light.ceiling" },
        data: { brightness_pct: 40 },
      }),
    ).toBe(
      'Would call light.turn_on on {"entity_id":"light.ceiling"} with {"brightness_pct":40}.\n  light.ceiling (Ceiling lamp): now on, level 50.2%\n',
    );
    expect(
      await preview("home.change", {
        action: "entity_update",
        entity: "Ceiling lamp",
        name: "Ceiling",
        area: "garden",
        labels: ["Battery"],
      }),
    ).toBe(
      "Would change light.ceiling (Ceiling lamp):\n  name: Ceiling lamp → Ceiling\n  area: Living room → Garden\n  labels: Evening → Battery\n",
    );
    expect(
      await preview("home.change", {
        action: "device_update",
        device: "dev2",
        name: "Garden sensor",
        area: "Living room",
      }),
    ).toBe(
      "Would change the device Weather sensor [dev2]:\n  name: Weather sensor → Garden sensor\n  area: Garden → Living room\n  Its entities without an area of their own move with it.\n",
    );
    expect(
      await preview("home.change", {
        action: "entity_update",
        entity: "light.ceiling",
        area: "Attic",
      }),
    ).toContain('No area named "Attic"');
    expect(await preview("home.change", { action: "integration_reload", integration: "zha" })).toBe(
      'Would reload the integration zha "Zigbee" [e2], now setup_retry. Its entities are unavailable for a moment.\n',
    );
    const energy = await preview("home.change", {
      action: "energy_update",
      prefs: { device_consumption: [] },
    });
    expect(energy).toBe(
      'Would change the energy settings:\ndevice_consumption before:\n[{"stat_consumption":"sensor.washer_energy"}]\ndevice_consumption after:\n[]\n',
    );
    expect(
      await preview("home.change", {
        action: "area_create",
        name: "Office",
        floor: "Ground floor",
      }),
    ).toBe(
      'Would create the area "Office" on the floor Ground floor. Before: there is none of that name.\n',
    );
    expect(posted).toEqual([]);
    expect(
      commands.map((c) => c.type).filter((t) => /update|create|save/u.test(String(t))),
    ).toEqual([]);
  });

  it("makes the changes once confirmed", async () => {
    expect(
      await run("home.change", {
        action: "call_action",
        call: "light.turn_off",
        target: { entity_id: "light.ceiling" },
      }),
    ).toBe("Called light.turn_off.\nChanged now:\n  light.ceiling: off\n");
    expect(posted).toEqual([
      {
        method: "POST",
        path: "/api/services/light/turn_off",
        body: { entity_id: "light.ceiling" },
      },
    ]);
    expect(
      await run("home.change", {
        action: "entity_update",
        entity: "light.ceiling",
        name: "",
        labels: [],
      }),
    ).toContain("Changed light.ceiling");
    expect(commands.find((c) => c.type === "config/entity_registry/update")).toEqual({
      id: 1,
      type: "config/entity_registry/update",
      entity_id: "light.ceiling",
      name: null,
      labels: [],
    });
    await run("home.change", {
      action: "device_update",
      device: "Weather sensor",
      area: "",
      disabled: true,
    });
    expect(commands.find((c) => c.type === "config/device_registry/update")).toMatchObject({
      device_id: "dev2",
      area_id: null,
      disabled_by: "user",
    });
    expect(await run("home.change", { action: "integration_reload", integration: "e2" })).toBe(
      'Reloaded zha "Zigbee".\n',
    );
    expect(await run("home.change", { action: "area_create", name: "Office" })).toBe(
      'Created the area "Office" [office].\n',
    );
  });

  it("creates and edits automations with the old configuration next to the new one", async () => {
    const changed = {
      id: "1700000000001",
      alias: "Lights off at night",
      triggers: [
        { trigger: "webhook", webhook_id: "(hidden)" },
        { trigger: "time", at: "23:30:00" },
      ],
      actions: [{ action: "light.turn_off", target: { entity_id: "light.ceiling" } }],
      mode: "single",
    };
    const p = await preview("automations.change", {
      action: "save",
      id: "automation.lights_off",
      config: changed,
    });
    expect(p).toContain(
      'Would change automation "Lights off at night" (automation.lights_off, id 1700000000001). Changes: triggers\nBefore:\n',
    );
    expect(p).toContain('"at":"23:00:00"');
    expect(p).toContain('"at":"23:30:00"');
    expect(p).not.toContain(WEBHOOK);
    expect(posted).toEqual([]);

    expect(
      await run("automations.change", {
        action: "save",
        id: "automation.lights_off",
        config: changed,
      }),
    ).toBe(
      'Saved the automation "Lights off at night" (id 1700000000001). Home Assistant reloads it at once; automations.read shows it.\n',
    );
    expect(posted).toHaveLength(1);
    expect(posted[0]!.path).toBe("/api/config/automation/config/1700000000001");
    // The secret the assistant saw as (hidden) is put back.
    expect(JSON.stringify(posted[0]!.body)).toContain(WEBHOOK);

    const fresh = {
      alias: "Garden light",
      triggers: [{ trigger: "sun", event: "sunset" }],
      actions: [],
    };
    expect(await preview("automations.change", { action: "save", config: fresh })).toMatch(
      /^Would create the automation "Garden light" \(id \d{13}\)\. Before: new\.\nAfter:\n/u,
    );
    expect(await run("automations.change", { action: "save", config: { alias: "Broken" } })).toBe(
      "Home Assistant refused it: Message malformed: required key not provided @ data['triggers']",
    );
    expect(
      await run("automations.change", {
        action: "save",
        kind: "script",
        config: { alias: "Wake up!", sequence: [] },
      }),
    ).toContain('Created the script "Wake up!" (id wake_up)');
    expect(
      await run("automations.change", {
        action: "save",
        kind: "script",
        config: { alias: "Good night", sequence: [] },
      }),
    ).toContain("A script with this id exists");
    expect(
      await run("automations.change", {
        action: "save",
        id: "automation.from_yaml",
        config: fresh,
      }),
    ).toContain("defined in YAML outside the editor");
    expect(
      await run("automations.change", {
        action: "save",
        config: { alias: "x", triggers: [], key: "(hidden)" },
      }),
    ).toContain("config holds (hidden)");
  });

  it("deletes, switches and runs automations", async () => {
    expect(
      await preview("automations.change", { action: "delete", id: "1700000000001" }),
    ).toContain(
      'Would delete automation.lights_off "Lights off at night" (id 1700000000001). Its configuration now:',
    );
    expect(
      await preview("automations.change", { action: "disable", id: "Lights off at night" }),
    ).toBe('Would switch off automation.lights_off "Lights off at night", now on.\n');
    expect(
      await preview("automations.change", { action: "run", id: "automation.lights_off" }),
    ).toContain("Its actions run now, its conditions are skipped.");
    expect(posted).toEqual([]);
    expect(
      await run("automations.change", { action: "run", kind: "script", id: "Good night" }),
    ).toBe("Done: ran script.good_night.\n");
    expect(posted.at(-1)).toEqual({
      method: "POST",
      path: "/api/services/script/turn_on",
      body: { entity_id: "script.good_night" },
    });
    expect(await run("automations.change", { action: "delete", id: "1700000000001" })).toContain(
      "Deleted automation.lights_off",
    );
    expect(posted.at(-1)!.method).toBe("DELETE");
  });

  it("sends any command once confirmed, with a preview first", async () => {
    expect(
      await preview("api.change", {
        type: "config/area_registry/create",
        fields: { name: "Hall" },
      }),
    ).toBe(
      'Would send the command config/area_registry/create to Home Assistant:\n{"type":"config/area_registry/create","name":"Hall"}\n',
    );
    expect(commands).toEqual([]);
    expect(
      await run("api.change", { type: "config/area_registry/create", fields: { name: "Hall" } }),
    ).toContain("Done: config/area_registry/create.");
    expect(
      await preview("api.change", {
        method: "DELETE",
        path: "/api/config/automation/config/1700000000001",
      }),
    ).toContain('Now:\n{"id":"1700000000001"');
  });

  it("says when the token is wrong", async () => {
    // A runner of its own with a wrong token.
    const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
    const { code } = readCode((manifest as { code: unknown }).code, app);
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
    runner.useSettings(async () => ({ url: ha, token: "wrong" }));
    await runner.load([
      {
        id: "home_assistant",
        name: "Home Assistant",
        version: "0.4.0",
        module: readFileSync(`${dir}/code/home_assistant.wasm`),
        code: code!,
        confirmed: [ha],
      },
    ]);
    const t = runner.tools().find((x) => x.name === "home_assistant.config.read")!;
    expect(text(await t.run({ area: "areas" }))).toBe(
      "Home Assistant does not accept the token. Check it under Settings of the package.",
    );
  });

  it("never shows the token, webhook ids or other secrets", () => {
    const all = answers.join("\n");
    expect(all).not.toContain(TOKEN);
    expect(all).not.toContain(WEBHOOK);
    expect(all).not.toContain("made-up-camera-token");
    expect(all).not.toContain("made-up-in-log");
  });
});
