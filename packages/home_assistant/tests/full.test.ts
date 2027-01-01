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
import { serviceProblems } from "../../../scripts/service.ts";
import { afterAll, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { previewText } from "../../../scripts/preview.ts";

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
const FORM_PASSWORD = "made-up-form-password";
const DASHBOARD_SECRET = "made-up-dashboard-token";
/** Made-up keys of a radio network, built here so that none looks like a real one to a scanner. */
const radioKey = (n: number) => `0${n}`.repeat(16);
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

/** The same settings as Home Assistant 2027.1 gives them: three lists, and the older ones derived from them. */
const ENERGY_2027 = {
  ...ENERGY,
  sources: [{ resource: "electricity", type: "meter", stat_energy_from: "sensor.grid_in" }],
  devices: [{ resource: "electricity", stat_consumption: "sensor.washer_energy" }],
  device_consumption_gas: [],
  fixed_costs: [],
};
let energyNow: object = ENERGY;

/** The form of a made-up setup flow: a password that is already set, as in the options of MQTT. */
const FORM = {
  type: "form",
  flow_id: "f1",
  handler: "mqtt",
  step_id: "broker",
  errors: {},
  data_schema: [
    { name: "broker", required: true, selector: { text: {} } },
    { name: "password", description: { suggested_value: FORM_PASSWORD }, selector: { text: {} } },
  ],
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
    case "thread/list_datasets":
      return ok({
        channel: 15,
        translation_key: "network_settings_of_the_stick",
        network_key: { key: radioKey(1), seq: 0 },
        backups: [{ network_keys: [1, 2, 3], s2_unauthenticated_key: radioKey(2) }],
        active_dataset_tlvs: radioKey(3),
      });
    case "config/entity_registry/list":
      return ok([...ENTITIES, ...more.entities]);
    case "config/entity_registry/get": {
      const e = ENTITIES.find((x) => x.entity_id === m.entity_id);
      return e ? ok({ ...e, aliases: [], icon: null }) : err("Entity not found");
    }
    case "config/entity_registry/update":
      return ok({ entity_entry: { ...ENTITIES[0], ...m } });
    case "config/device_registry/list":
      return ok([...DEVICES, ...more.devices]);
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
        ...more.integrations,
      ]);
    case "frontend/get_translations":
      return m.language === "de" && m.category === "issues"
        ? ok({
            resources: {
              "component.demo.issues.low_disk.title": "Zu wenig Platz auf {disk} {odd",
              "component.demo.issues.low_disk.description": "Nicht gefragt",
            },
          })
        : err("Unknown");
    case "config/floor_registry/create":
      return m.name === "Refused" ? err("Name is in use") : ok({ floor_id: "new", name: m.name });
    case "config/area_registry/update":
      return ok({ ...AREAS[0], ...m });
    case "config/area_registry/delete":
      return ok("success");
    case "config/entity_registry/get_entries":
      return ok(
        Object.fromEntries(
          ENTITIES.filter((e) => (m.entity_ids as string[]).includes(e.entity_id)).map((e) => [
            e.entity_id,
            { ...e, aliases: [], icon: null, options: { sensor: { display_precision: 2 } } },
          ]),
        ),
      );
    case "search/related":
      return ok({ automation: ["automation.lights_off"], entity: ["light.ceiling"] });
    case "input_number/list":
      return ok([{ id: "target", name: "Target", min: 5, max: 30, step: 0.5, icon: "mdi:star" }]);
    case "input_number/update":
      return ok({ id: "target" });
    case "lovelace/dashboards/list":
      return ok([{ id: "house", title: "House", url_path: "my-house" }]);
    case "lovelace/config":
      return ok({
        background: "blue",
        views: [
          { title: "Home", path: "home", cards: [{ type: "markdown", token: DASHBOARD_SECRET }] },
          { title: "Garden", path: "garden", cards: [] },
        ],
      });
    case "lovelace/config/save":
      return ok(null);
    case "config_entries/flow/progress":
      return ok([
        {
          handler: "hue",
          flow_id: "f1",
          step_id: "link",
          context: { source: "zeroconf", title_placeholders: { name: "Bridge" } },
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
          ...moreRepairs,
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
      return ok(energyNow);
    case "energy/save_prefs":
      return ok({ ...energyNow, ...m });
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
      if (req.method === "GET" && path === "/api/states") return json([...STATES, ...more.states]);
      if (req.method === "GET" && path === "/api/config")
        return json({ version: "2026.12.1", state: "RUNNING", language: "de" });
      if (req.method === "GET" && path === "/api/states/update.home_assistant_core_update")
        return json({
          entity_id: "update.home_assistant_core_update",
          state: "on",
          attributes: { installed_version: "2026.12.1", latest_version: "2026.12.3" },
        });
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
      const flow = /^\/api\/config\/config_entries\/(options\/)?flow(\/f1)?$/u.exec(path);
      if (flow && req.method === "DELETE") return json({ message: "Flow aborted" });
      if (flow && !flow[2]) {
        const { handler } = JSON.parse(body) as { handler: string };
        if (handler === "nonsense") return json({ message: "Invalid handler specified" }, 404);
        return json(
          handler === "template"
            ? { type: "menu", flow_id: "f1", handler, step_id: "user", menu_options: ["sensor"] }
            : FORM,
        );
      }
      if (flow && req.method === "GET") return json(FORM);
      if (flow) {
        const answer = JSON.parse(body) as Record<string, string>;
        if (answer.next_step_id) return json(FORM);
        if (answer.broker === "bad") return json({ ...FORM, errors: { base: "cannot_connect" } });
        return json({
          type: "create_entry",
          title: "Broker",
          result: { entry_id: "e9", state: "loaded" },
        });
      }
      if (req.method === "DELETE" && path === "/api/config/config_entries/entry/e1")
        return json({ require_restart: true });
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
/** Repairs a test adds to the one that is always there. */
let moreRepairs: object[] = [];
/** What a test adds to the made-up home. */
const NOTHING = { devices: [], entities: [], states: [], integrations: [] };
let more: Record<keyof typeof NOTHING, object[]> = NOTHING;

const run = async (name: string, input: Record<string, unknown> = {}) => {
  const r = text(await tools.get(`home_assistant.${name}`)!.run(input));
  answers.push(r);
  return r;
};
const preview = async (name: string, input: Record<string, unknown>) => {
  const r = await previewText(tools.get(`home_assistant.${name}`)!, input);
  answers.push(r);
  return r;
};

describe("home_assistant beyond level 1", () => {
  it("says which integration fails and which repair is open, in service 1", async () => {
    moreRepairs = [
      { domain: "demo", issue_id: "a", severity: "critical", ignored: false },
      { domain: "demo", issue_id: "b", severity: "error", dismissed_version: "2026.12.0" },
    ];
    try {
      const { data } = await tools.get("home_assistant.service.items")!.run({});
      expect(serviceProblems("items", data, "home_assistant")).toEqual([]);
      expect(data).toMatchObject({
        items: [
          {
            id: "home_assistant:core",
            status: "degraded",
            reasons: [
              { id: "integration_failed", detail: "zha" },
              { id: "repair_needed", detail: "1" },
            ],
            version: "2026.12.1",
            reported: { update: true, version: "2026.12.3" },
          },
        ],
      });
      const sensors = await tools.get("home_assistant.service.sensors")!.run({});
      expect(serviceProblems("sensors", sensors.data)).toEqual([]);
      const values = (sensors.data as { sensors: Array<{ id: string; value: number }> }).sensors;
      expect(values.slice(1, 3).map((s) => s.value)).toEqual([2, 1]);
    } finally {
      moreRepairs = [];
    }
  });

  it("counts devices as Home Assistant does and names the entries behind each number", async () => {
    const device = (id: string, more: object = {}) => ({
      id,
      name: `Device ${id}`,
      name_by_user: null,
      area_id: null,
      disabled_by: null,
      ...more,
    });
    const entity = (device_id: string, n: number, state: string | null, disabled = false) => ({
      registry: {
        entity_id: `switch.${device_id}_${n}`,
        device_id,
        disabled_by: disabled ? "user" : null,
      },
      state: { entity_id: `switch.${device_id}_${n}`, state, attributes: {} },
    });
    const entities = [
      // A vacuum cleaner at work: one switch is missing, the others are not.
      entity("vacuum", 1, "unavailable"),
      entity("vacuum", 2, "on"),
      // Gone: what is disabled does not speak for it.
      entity("motion", 1, "unavailable"),
      entity("motion", 2, "unavailable"),
      entity("motion", 3, null, true),
      // "unknown" is an answer.
      entity("button", 1, "unavailable"),
      entity("button", 2, "unknown"),
      entity("off", 1, "unavailable"),
      entity("bare", 1, null, true),
    ];
    more = {
      devices: [
        device("vacuum"),
        device("motion", { name_by_user: "Motion hallway", area_id: "garden" }),
        device("button"),
        device("off", { disabled_by: "user" }),
        device("bare"),
      ],
      entities: entities.map((e) => e.registry),
      states: entities.filter((e) => e.state.state !== null).map((e) => e.state),
      integrations: [
        {
          entry_id: "e3",
          domain: "mail",
          title: "someone@example.org",
          state: "setup_error",
          reason: "No answer from https://me:made-up@example.org/api?key=made-up at all",
          disabled_by: null,
        },
        { entry_id: "e4", domain: "off", title: "Off", state: "setup_error", disabled_by: "user" },
      ],
    };
    moreRepairs = [
      {
        domain: "demo",
        issue_id: "disk_1",
        severity: "error",
        translation_key: "low_disk",
        translation_placeholders: { disk: "/data" },
      },
    ];
    try {
      const { data } = await tools.get("home_assistant.service.sensors")!.run({});
      expect(serviceProblems("sensors", data)).toEqual([]);
      const sensor = (id: string) =>
        (
          data as {
            sensors: Array<{ id: string; name: string; value: number; affected?: object[] }>;
          }
        ).sensors.find((s) => s.id === `home_assistant:${id}`)!;
      expect(sensor("registry_devices").value).toBe(DEVICES.length + 4);
      expect(sensor("unreachable_devices")).toMatchObject({
        name: "Devices not reachable",
        value: 1,
        affected: [
          {
            id: "motion",
            name: "Motion hallway",
            detail: "Garden",
            path: "/config/devices/device/motion",
          },
        ],
      });
      expect(sensor("unreachable")).toMatchObject({ name: "Entities not reachable", value: 5 });
      expect(sensor("unreachable").affected).toBeUndefined();
      expect(sensor("updates").affected).toEqual([
        {
          id: "update.home_assistant_core_update",
          name: "Core update",
          detail: "2026.12.2",
          path: "/config/updates",
        },
      ]);
      // A mail address is no name to pass on, and an address loses its sign-in and its query.
      expect(sensor("failed_integrations")).toMatchObject({
        value: 2,
        affected: [
          {
            id: "e2",
            name: "Zigbee",
            detail: "Cannot reach the stick",
            path: "/config/integrations/integration/zha",
          },
          {
            id: "e3",
            name: "mail",
            detail: "No answer from https://example.org/api at all",
            path: "/config/integrations/integration/mail",
          },
        ],
      });
      expect(sensor("repairs").affected).toEqual([
        {
          id: "homeassistant/deprecated_yaml",
          name: "homeassistant: deprecated_yaml",
          detail: "warning",
          path: "/config/repairs",
        },
        {
          id: "demo/disk_1",
          name: "Zu wenig Platz auf /data {odd",
          detail: "error",
          path: "/config/repairs",
        },
      ]);

      // Hundreds of long names: the list gets shorter, the number stays.
      const many = Array.from({ length: 300 }, (_, i) => entity(`lamp${i}`, 1, "unavailable"));
      more = {
        ...more,
        devices: many.map((e, i) => device(`lamp${i}`, { name: `Lämpchen ${"ü".repeat(200)}` })),
        entities: many.map((e) => e.registry),
        states: many.map((e) => e.state),
      };
      const long = (await tools.get("home_assistant.service.sensors")!.run({})) as {
        failed?: true;
        data: { sensors: Array<{ id: string; value: number; affected?: object[] }> };
      };
      expect(long.failed).toBeUndefined();
      expect(serviceProblems("sensors", long.data)).toEqual([]);
      const gone = long.data.sensors.find((s) => s.id.endsWith(":unreachable_devices"))!;
      expect([gone.value, gone.affected!.length]).toEqual([300, 100]);
    } finally {
      more = NOTHING;
      moreRepairs = [];
    }
  });

  it("says when Home Assistant last backed itself up, and nothing when it cannot know", async () => {
    const last = async (state: string | null, registry: object | null = {}) => {
      // Renamed on purpose: the registry says which entity it is.
      const entity_id = "sensor.my_backup";
      const entry = { entity_id, device_id: null, disabled_by: null, platform: "backup" };
      const translation_key = "last_successful_automatic_backup";
      more = {
        ...NOTHING,
        entities: [
          {
            ...entry,
            entity_id: "sensor.tried",
            translation_key: "last_attempted_automatic_backup",
          },
          ...(registry ? [{ ...entry, translation_key, ...registry }] : []),
        ],
        states: [
          { entity_id: "sensor.tried", state: "2026-12-31T03:00:00+00:00", attributes: {} },
          ...(state === null ? [] : [{ entity_id, state, attributes: {} }]),
        ],
      };
      const { data } = await tools.get("home_assistant.service.sensors")!.run({});
      expect(serviceProblems("sensors", data)).toEqual([]);
      const { sensors } = data as { sensors: Array<{ id: string; value: unknown }> };
      return sensors.find((s) => s.id === "home_assistant:last_backup");
    };
    try {
      expect(await last("2026-12-30T03:00:00+00:00")).toEqual({
        id: "home_assistant:last_backup",
        item: "home_assistant:core",
        name: "Last backup",
        name_de: "Letzte Sicherung",
        value: "2026-12-30T03:00:00Z",
        unit: null,
      });
      expect((await last("unknown"))!.value).toBeNull();
      expect(await last("unavailable")).toBeUndefined();
      expect(await last("yesterday")).toBeUndefined();
      expect(await last(null, { disabled_by: "user" })).toBeUndefined();
      expect(await last(null, null)).toBeUndefined();
      // Another integration may name a sensor alike.
      expect(await last("2026-12-30T03:00:00+00:00", { platform: "other" })).toBeUndefined();
    } finally {
      more = NOTHING;
    }
  });

  it("bundles everything into few tools: five that read, six that change with a preview", () => {
    const more = [...tools.keys()].filter((n) => /\.(read|change)$/u.test(n)).sort();
    expect(more).toEqual([
      "home_assistant.api.change",
      "home_assistant.api.read",
      "home_assistant.automations.change",
      "home_assistant.automations.read",
      "home_assistant.config.read",
      "home_assistant.dashboards.change",
      "home_assistant.data.read",
      "home_assistant.home.change",
      "home_assistant.integrations.change",
      "home_assistant.setup.change",
      "home_assistant.setup.read",
    ]);
    expect(tools.size).toBe(20);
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
    for (const json of [false, true]) {
      const radio = await run("api.read", { type: "thread/list_datasets", json });
      expect(radio).toContain("channel");
      expect(radio).toContain("network_settings_of_the_stick");
      for (const n of [1, 2, 3]) expect(radio).not.toContain(radioKey(n));
      expect(radio).not.toMatch(/1, ?2, ?3/);
    }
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

  it("reads and changes the energy settings of Home Assistant 2027.1", async () => {
    const wrong = { action: "energy_update", prefs: { sources: [] } };
    expect(await preview("home.change", wrong)).toContain(
      "prefs knows only energy_sources, device_consumption and device_consumption_water",
    );
    energyNow = ENERGY_2027;
    try {
      const read = await run("config.read", { area: "energy" });
      expect(read).toContain("sources:");
      expect(read).toContain("sensor.washer_energy");
      expect(read).not.toContain("energy_sources");
      expect(read).not.toContain("device_consumption");
      expect(
        await preview("home.change", { action: "energy_update", prefs: { devices: [] } }),
      ).toBe(
        'Would change the energy settings:\ndevices before:\n[{"resource":"electricity","stat_consumption":"sensor.washer_energy"}]\ndevices after:\n[]\n',
      );
      expect(
        await preview("home.change", {
          action: "energy_update",
          prefs: { device_consumption: [] },
        }),
      ).toContain("prefs knows only sources, devices and fixed_costs");
      expect(commands.some((c) => c.type === "energy/save_prefs")).toBe(false);
      await run("home.change", { action: "energy_update", prefs: { devices: [] } });
      expect(commands.find((c) => c.type === "energy/save_prefs")).toMatchObject({ devices: [] });
    } finally {
      energyNow = ENERGY;
    }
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

  it("creates many entries at once, nothing twice, and goes on when one fails", async () => {
    const items = [
      { name: "Upper floor", level: 1 },
      { name: "Ground floor" },
      { name: "Refused" },
      ...Array.from({ length: 12 }, (_, i) => ({ name: `Floor ${i}` })),
    ];
    const input = { action: "create", what: "floor", items };
    const p = await preview("setup.change", input);
    expect(p).toContain('- new floor "Upper floor"\n    level: - → 1\n');
    expect(p).toContain('floor "Ground floor": already there [ground], stays as it is');
    expect(commands.filter((c) => String(c.type).endsWith("/create"))).toEqual([]);
    const done = await run("setup.change", input);
    expect(done).toContain('- floor "Upper floor": done [new]');
    expect(done).toContain('- floor "Refused": FAILED: Name is in use');
    expect(done).toContain('- floor "Floor 11": done [new]');
    expect(done).toContain("13 done, 1 failed.");
    expect(commands.filter((c) => c.type === "config/floor_registry/create")).toHaveLength(14);
  });

  it("changes entries by name, with only what differs before and after", async () => {
    const input = {
      action: "update",
      what: "area",
      items: [
        { id: "Garden", floor: "Ground floor", labels: ["Evening"] },
        { id: "living_room", name: "Living room" },
        { id: "Cellar", name: "x" },
        { id: "Living room", floor: "Nowhere" },
      ],
    };
    const p = await preview("setup.change", input);
    expect(p).toContain(
      '- area "Garden" [garden]\n    floor_id: - → Ground floor\n    labels: - → Evening\n',
    );
    expect(p).toContain('- area "Living room": already so, stays as it is');
    expect(p).toContain('Cellar: FAILED: There is no area "Cellar".');
    expect(p).toContain('FAILED: No floor named "Nowhere"');
    commands.length = 0;
    await run("setup.change", input);
    expect(commands.filter((c) => String(c.type).endsWith("/update"))).toEqual([
      {
        id: 1,
        type: "config/area_registry/update",
        area_id: "garden",
        floor_id: "ground",
        labels: ["evening"],
      },
    ]);
  });

  it("keeps the other fields of a helper and clears one with an empty text", async () => {
    commands.length = 0;
    await run("setup.change", {
      action: "update",
      what: "input_number",
      items: [{ id: "Target", max: 28, icon: "" }],
    });
    expect(commands.at(-1)).toEqual({
      id: 1,
      type: "input_number/update",
      input_number_id: "target",
      name: "Target",
      min: 5,
      max: 28,
      step: 0.5,
    });
  });

  it("changes entities in bulk with their options", async () => {
    const input = {
      action: "update",
      what: "entity",
      items: [
        { id: "light.ceiling", name: "", area: "Garden", hidden: true },
        { id: "Outside", options_domain: "sensor", options: { display_precision: 1 } },
      ],
    };
    const p = await preview("setup.change", input);
    expect(p).toContain('area_id: Living room → Garden\n    hidden_by: - → "user"');
    expect(p).toContain('options: {"display_precision":2} → {"display_precision":1}');
    commands.length = 0;
    await run("setup.change", input);
    expect(commands.slice(-2)).toEqual([
      {
        id: 1,
        type: "config/entity_registry/update",
        entity_id: "light.ceiling",
        name: null,
        area_id: "garden",
        hidden_by: "user",
      },
      {
        id: 2,
        type: "config/entity_registry/update",
        entity_id: "sensor.outside",
        options_domain: "sensor",
        options: { display_precision: 1 },
      },
    ]);
  });

  it("deletes with a word on what uses it, integrations over REST", async () => {
    const area = { action: "delete", what: "area", items: [{ id: "Garden" }] };
    const p = await preview("setup.change", area);
    expect(p).toContain('- delete area "Garden" [garden]\n    used by: automation.lights_off\n');
    expect(p).toContain("This cannot be undone here");
    expect(commands.some((c) => c.type === "config/area_registry/delete")).toBe(false);
    expect(await run("setup.change", area)).toContain("1 done, 0 failed.");
    expect(
      await run("setup.change", {
        action: "delete",
        what: "integration",
        items: [{ id: "Hue Bridge" }],
      }),
    ).toContain('"Hue Bridge" [e1]: done, needs a restart');
    expect(posted.at(-1)).toMatchObject({
      method: "DELETE",
      path: "/api/config/config_entries/entry/e1",
    });
    const nothing = await tools.get("home_assistant.setup.change")!.run({
      action: "delete",
      what: "area",
      items: [{ id: "Cellar" }],
    });
    expect(nothing).toMatchObject({ failed: true });
  });

  it("sets up an integration step by step or in one go, passwords hidden", async () => {
    expect(
      await run("integrations.change", { action: "start", integration: "template" }),
    ).toContain('Choose with {"next_step_id": …}, one of: sensor');
    const steps = [{ next_step_id: "sensor" }, { broker: "good", password: "made-up-typed" }];
    const input = { action: "start", integration: "template", steps };
    posted.length = 0;
    expect(await preview("integrations.change", input)).toContain('"password":"(hidden)"');
    expect(posted).toEqual([]);
    expect(await run("integrations.change", input)).toContain('Done: "Broker" [e9], loaded.');
    expect(posted.map((x) => x.body)).toEqual([
      { handler: "template", show_advanced_options: true },
      ...steps,
    ]);
    const refused = await tools.get("home_assistant.integrations.change")!.run({
      action: "submit",
      flow: "f1",
      steps: [{ broker: "bad" }, { broker: "good" }],
    });
    expect(refused).toMatchObject({ failed: true });
    expect(text(refused)).toContain("cannot_connect");
    expect(text(refused)).toContain("1 of the answers were not used.");
    answers.push(text(refused));
    expect(await run("integrations.change", { action: "start", integration: "nonsense" })).toBe(
      "Home Assistant knows no such integration or open setup.",
    );
  });

  it("puts a password of a form back that came as (hidden)", async () => {
    expect(await run("setup.read", { what: "open_setups", id: "f1" })).toContain(
      '- password: {"text":{}}, now "(hidden)"',
    );
    await run("integrations.change", {
      action: "options",
      integration: "Hue Bridge",
      steps: [{ broker: "good", password: "(hidden)" }],
    });
    expect(posted.at(-1)).toEqual({
      method: "POST",
      path: "/api/config/config_entries/options/flow/f1",
      body: { broker: "good", password: FORM_PASSWORD },
    });
    expect(await run("setup.read", { what: "open_setups" })).toContain("- hue, flow f1, step link");
    expect(await run("api.read", { path: "/api/config/config_entries/options/flow/f1" })).toContain(
      "setup.read open_setups",
    );
  });

  it("changes one view and leaves the rest of the dashboard as it is", async () => {
    const input = {
      action: "view_save",
      dashboard: "House",
      view: "home",
      config: { title: "Start", path: "home", cards: [{ type: "markdown", token: "(hidden)" }] },
    };
    expect(await preview("dashboards.change", input)).toContain('"token":"(hidden)"');
    expect(commands.some((c) => c.type === "lovelace/config/save")).toBe(false);
    await run("dashboards.change", input);
    expect(commands.at(-1)).toEqual({
      id: 1,
      type: "lovelace/config/save",
      url_path: "my-house",
      config: {
        background: "blue",
        views: [
          { title: "Start", path: "home", cards: [{ type: "markdown", token: DASHBOARD_SECRET }] },
          { title: "Garden", path: "garden", cards: [] },
        ],
      },
    });
    await run("dashboards.change", { action: "view_delete", dashboard: "my-house", view: "0" });
    expect(commands.at(-1)).toMatchObject({
      config: { background: "blue", views: [{ title: "Garden", path: "garden", cards: [] }] },
    });
    expect(
      await run("dashboards.change", { action: "view_delete", dashboard: "my-house", view: "9" }),
    ).toContain("There is no such view");
  });

  it("saves several automations and scripts in one call", async () => {
    const items = [
      { config: { alias: "One", triggers: [], actions: [] } },
      { config: { alias: "Broken", actions: [] } },
      { kind: "script", config: { alias: "Good morning", sequence: [] } },
      { config: { alias: "Two", triggers: [], actions: [] } },
    ];
    posted.length = 0;
    expect(await preview("automations.change", { action: "save", items })).toContain(
      "4 of 4 would be sent.",
    );
    expect(posted).toEqual([]);
    const done = await run("automations.change", { action: "save", items });
    expect(done).toContain('Created the script "Good morning" (id good_morning)');
    expect(done).toContain("required key not provided @ data['triggers'] (Broken)");
    expect(done).toContain("3 of 4 done.");
    expect(new Set(posted.map((x) => x.path)).size).toBe(4);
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
    expect(all).not.toContain(FORM_PASSWORD);
    expect(all).not.toContain("made-up-typed");
    expect(all).not.toContain(DASHBOARD_SECRET);
  });
});
