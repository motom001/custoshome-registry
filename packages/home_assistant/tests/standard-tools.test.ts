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
import { serviceProblems } from "../../../scripts/service.ts";
import { afterAll, beforeAll, describe, expect, it } from "vitest";

/**
 * The standard tools of the home_assistant package in the real runner of @basis-app/packages, against a made-up
 * Home Assistant with the paths of its REST API. Made-up data only. Needs the module: run code/build.sh first.
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const TOKEN = "made-up-token-321";
let urls: Record<string, unknown> = {};
const at = "2026-12-13T09:15:00.000000+00:00";

const state = (entity_id: string, s: string, attributes: Record<string, unknown>) => ({
  entity_id,
  state: s,
  attributes,
  last_changed: at,
  last_updated: at,
});
const STATES = [
  state("light.ceiling", "on", {
    friendly_name: "Ceiling lamp",
    brightness: 102,
    color_temp_kelvin: 2700,
    supported_color_modes: ["color_temp"],
  }),
  state("switch.coffee", "off", { friendly_name: "Coffee machine", device_class: "outlet" }),
  state("binary_sensor.kitchen_window", "on", {
    friendly_name: "Kitchen window",
    device_class: "window",
  }),
  state("climate.attic", "heat", {
    friendly_name: "Radiator attic",
    current_temperature: 17.5,
    temperature: 19,
  }),
  state("sensor.living_temperature", "21.5", {
    friendly_name: "Living room temperature",
    device_class: "temperature",
    unit_of_measurement: "°C",
  }),
  state("cover.terrace", "unavailable", { friendly_name: "Terrace blind" }),
  state("sensor.sun_next_dawn", "2026-12-14T06:30:00+00:00", {
    friendly_name: "Next dawn",
    device_class: "timestamp",
  }),
  state("automation.lights_off", "on", {
    friendly_name: "Lights off at night",
    last_triggered: "2026-12-12T23:00:00+00:00",
  }),
  state("automation.holiday", "off", { friendly_name: "Holiday mode" }),
  state("scene.movie", "scening", { friendly_name: "Movie evening" }),
  state("person.someone", "home", { friendly_name: "Someone" }),
];
const AREAS = [
  {
    id: "kitchen",
    name: "Kitchen",
    floor: "Ground floor",
    entities: ["switch.coffee", "binary_sensor.kitchen_window"],
  },
  {
    id: "living_room",
    name: "Living room",
    floor: "Ground floor",
    entities: ["light.ceiling", "sensor.living_temperature", "scene.movie"],
  },
  { id: "attic", name: "Attic", floor: null, entities: ["climate.attic"] },
];
const HISTORY = [
  [
    { state: "20", last_changed: "2026-12-13T06:00:00+00:00" },
    { state: "21", last_changed: "2026-12-13T07:00:00+00:00" },
    { state: "unavailable", last_changed: "2026-12-13T08:00:00+00:00" },
    { state: "22.5", last_changed: "2026-12-13T09:00:00+00:00" },
  ],
];

let server: Server;
let ha: string;
const asked: string[] = [];
let tools: Map<string, PackageToolHandle>;
const answers: string[] = [];

beforeAll(async () => {
  server = createServer((req, res) => {
    let body = "";
    req.on("data", (c) => (body += c));
    req.on("end", () => {
      asked.push(`${req.method} ${req.url}`);
      const json = (b: unknown) => {
        res.setHeader("content-type", "application/json");
        res.end(JSON.stringify(b));
      };
      if (req.headers.authorization !== `Bearer ${TOKEN}`) return void res.writeHead(401).end("{}");
      const url = new URL(req.url ?? "/", "http://ha");
      if (req.method === "POST" && url.pathname === "/api/template") {
        expect(JSON.parse(body).template).toContain("areas()");
        res.setHeader("content-type", "text/plain");
        return void res.end(JSON.stringify(AREAS));
      }
      if (req.method !== "GET") return void res.writeHead(405).end();
      if (url.pathname === "/api/states") return json(STATES);
      if (url.pathname === "/api/config")
        return json({
          version: "2026.12.1",
          state: "RUNNING",
          location_name: "Made-up home",
          ...urls,
        });
      if (
        url.pathname.startsWith("/api/history/period/") &&
        url.searchParams.get("filter_entity_id") === "sensor.living_temperature"
      )
        return json(HISTORY);
      res.writeHead(404).end("{}");
    });
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  ha = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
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
    limits: { seconds: 10 },
  });
  runner.useSettings(async () => ({ url: `${ha}/`, token: TOKEN }));
  await runner.load([
    {
      id: "home_assistant",
      name: "Home Assistant",
      version: "0.2.0",
      module,
      code: code!,
      confirmed: [ha],
    },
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

describe("home_assistant standard tools", () => {
  it("offers the nine tools of level 1, all read-only", () => {
    const level1 = [...tools.keys()].filter(
      (n) => n.split(".").length === 3 && !/\.(read|change)$/u.test(n),
    );
    expect(level1.sort()).toEqual([
      "home_assistant.automations.list",
      "home_assistant.devices.get",
      "home_assistant.devices.list",
      "home_assistant.history.get",
      "home_assistant.rooms.list",
      "home_assistant.scenes.list",
      "home_assistant.service.items",
      "home_assistant.service.sensors",
      "home_assistant.system.info",
    ]);
    expect(level1.every((n) => tools.get(n)!.kind === "read" && !tools.get(n)!.preview)).toBe(true);
  });

  it("says how it is doing without the WebSocket API too: what it cannot read stays unknown", async () => {
    const { data } = await call("home_assistant.service.items");
    expect(serviceProblems("items", data, "home_assistant")).toEqual([]);
    expect(data).toEqual({
      items: [
        {
          id: "home_assistant:core",
          name: "Home Assistant",
          kind: "app",
          status: "ok",
          reasons: [],
          version: "2026.12.1",
          lookup: { from: "github", repo: "home-assistant/core" },
        },
      ],
    });
    const sensors = await call("home_assistant.service.sensors");
    expect(serviceProblems("sensors", sensors.data)).toEqual([]);
    const values = (
      sensors.data as { sensors: Array<{ id: string; value: number; affected?: object[] }> }
    ).sensors;
    expect(values.map((s) => [s.id.slice("home_assistant:".length), s.value])).toEqual([
      ["updates", 0],
      ["repairs", null],
      ["failed_integrations", null],
      ["registry_devices", null],
      ["unreachable_devices", null],
      ["devices", 6],
      ["unreachable", 1],
    ]);
    // Updates come from the states, and none waits; what could not be read names no entries.
    expect(values.map((s) => s.affected)).toEqual([[], ...Array(6).fill(undefined)]);
  });

  it("names the address Home Assistant gives itself for the browser, in both answers", async () => {
    const named = async (given: Record<string, unknown>) => {
      urls = given;
      const items = (await call("home_assistant.service.items")).data;
      const sensors = (await call("home_assistant.service.sensors")).data;
      expect(serviceProblems("items", items)).toEqual([]);
      expect(serviceProblems("sensors", sensors)).toEqual([]);
      const { address } = items as { address?: string };
      expect((sensors as { address?: string }).address).toBe(address);
      return address;
    };
    const external_url = "https://homeassistant.example.org";
    const internal_url = "http://192.168.1.20:8123";
    try {
      expect(await named({ external_url, internal_url })).toBe(external_url);
      expect(await named({ external_url: null, internal_url })).toBe(internal_url);
      expect(await named({ external_url: "https://me:secret@ha.example.org" })).toBeUndefined();
      // The made-up server answers at 127.0.0.1, which means another machine in the browser of a person.
      expect(await named({ external_url: null, internal_url: null })).toBeUndefined();
    } finally {
      urls = {};
    }
  });

  it("lists areas with their floor and devices", async () => {
    const { text, data } = await call("home_assistant.rooms.list");
    expect(text).toBe(
      "3 rooms:\n- Kitchen, in Ground floor: 2 devices\n- Living room, in Ground floor: 2 devices\n- Attic: 1 device\n",
    );
    expect(data).toMatchObject({
      rooms: [{ id: "ha:kitchen", name: "Kitchen", in: "Ground floor", devices: 2 }, {}, {}],
    });
  });

  it("lists devices in the same kinds and values as Homey", async () => {
    const all = await run("home_assistant.devices.list");
    expect(all).toContain("6 devices:");
    expect(all).toContain("- Ceiling lamp (Living room (Ground floor), dimmable_light): on");
    expect(all).toContain("- Kitchen window (Kitchen (Ground floor), contact_sensor): open");
    expect(all).toContain("- Radiator attic (Attic, thermostat): 17.5°C");
    expect(all).toContain("- Terrace blind (no room, window_covering), not reachable");
    expect(all).not.toContain("Next dawn");
    expect(all).not.toContain("Someone");
    expect(await run("home_assistant.devices.list", { room: "ground floor", kind: "plug" })).toBe(
      "1 device:\n- Coffee machine (Kitchen (Ground floor), plug): off\n",
    );
    const { data } = await call("home_assistant.devices.list", { query: "lamp" });
    expect(data).toEqual({
      devices: [
        {
          id: "ha:light.ceiling",
          name: "Ceiling lamp",
          room: "Living room",
          kind: "dimmable_light",
          reachable: true,
          values: { on_off: { value: true, changed: "2026-12-13T09:15:00.000000Z" } },
        },
      ],
    });
  });

  it("shows a device with all its values", async () => {
    const lamp = await call("home_assistant.devices.get", { device: "ha:light.ceiling" });
    expect(lamp.text).toContain("- level: 40%");
    expect(lamp.text).toContain("- color_temperature: 2700 K");
    expect(lamp.data).toMatchObject({ values: { level: { value: 40, unit: "%" } } });
    const thermo = await run("home_assistant.devices.get", { device: "radiator" });
    expect(thermo).toContain("- target_temperature: 19°C");
    expect(thermo).toContain("- thermostat_mode: heat");
  });

  it("lists automations and scenes", async () => {
    expect(await run("home_assistant.automations.list")).toBe(
      "2 automations, 1 of them on:\n- Lights off at night: on, last run 2026-12-12T23:00\n- Holiday mode: off\n",
    );
    expect(await run("home_assistant.scenes.list")).toBe(
      "1 scene:\n- Movie evening in Living room\n",
    );
  });

  it("reads the history of a value", async () => {
    const { text, data } = await call("home_assistant.history.get", {
      device: "Living room temperature",
    });
    expect(text).toContain("3 values from 2026-12-13T06:00 to 2026-12-13T09:00");
    expect(text).toContain("lowest 20.0°C, highest 22.5°C, average 21.2°C, last 22.5°C");
    expect(data).toMatchObject({
      device: "ha:sensor.living_temperature",
      value: "temperature",
      unit: "°C",
    });
    expect(
      asked.some(
        (a) =>
          a.includes("filter_entity_id=sensor.living_temperature&end_time=") &&
          a.endsWith("&minimal_response&no_attributes"),
      ),
    ).toBe(true);
    expect(
      await run("home_assistant.history.get", {
        device: "Living room temperature",
        value: "power",
      }),
    ).toBe("The device has no such value. devices.get shows its values.");
  });

  it("gives an overview", async () => {
    expect(await run("home_assistant.system.info")).toBe(
      "Home Assistant 2026.12.1, reachable.\nDevices: 6, 1 of them not reachable.\n",
    );
  });

  it("only reads, and never shows the token", () => {
    expect(
      asked.filter((a) => !a.startsWith("GET ")).every((a) => a === "POST /api/template"),
    ).toBe(true);
    expect(answers.join("\n")).not.toContain(TOKEN);
  });

  it("speaks the shared language home 1", async () => {
    const problems: string[] = [];
    const check = async (tool: HomeTool, input: Record<string, unknown> = {}) =>
      problems.push(
        ...homeProblems(tool, (await call(`home_assistant.${tool}`, input)).data).map(
          (p) => `${tool} ${p}`,
        ),
      );
    for (const tool of ["rooms.list", "devices.list", "scenes.list"] as const) await check(tool);
    const { devices } = (await call("home_assistant.devices.list")).data as {
      devices: { id: string }[];
    };
    for (const d of devices) await check("devices.get", { device: d.id });
    expect(problems).toEqual([]);
  });
});
