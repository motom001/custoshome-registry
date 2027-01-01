import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import {
  PackageRunner,
  memoryLogger,
  memoryStore,
  parseManifestText,
  readCode,
} from "@basis-app/packages";
import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { previewText } from "../../../scripts/preview.ts";
import { PASSWORD, TOKEN, USER, esphomeServer } from "./server.js";

/**
 * The package in the real runner of @basis-app/packages, against the made-up Device Builder of server.ts. Made-up
 * data only. Needs the module: run npm run build:code first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
type Server = Awaited<ReturnType<typeof esphomeServer>>;
type Answer = { text: string; failed: boolean };

/** 32 bytes in base64, as ESPHome makes its keys; written out it would look like a real one to the check for secrets. */
const KEY = Buffer.from("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdef").toString("base64");
const LAMP = `substitutions:
  wifi_code: "made-up-sub"
esphome:
  name: lamp
  friendly_name: Hall lamp
api:
  encryption:
    key: "${KEY}"
ota:
  - platform: esphome
    password: 'made-up-it''s'
wifi:
  ssid: !secret wifi_ssid
  password: "made-up-wifi"
  networks: [{ ssid: Guest, password: made-up-guest, hidden: true }, { ssid: Other }]
  ap:
    password: \${wifi_code} # from above
switch:
  - platform: gpio
    pin: D1
    name: Relay
`;
/** Secrets in every shape YAML allows; none of the made-up words may be seen. */
const TRICKY = `mqtt:
  broker: 192.0.2.7
  password: |-
    made-up-block
    made-up-more
  client_certificate_key: >
    made-up-folded
  username: sam
  token: "made-up-open
    made-up-end" # note
  psk:
    made-up-next-line
list:
  - private_key: |
      made-up-pem
    name: after
external_components:
  - source: https://bot:made-up-pat@git.example.org/x.git
http_request:
  headers:
    Authorization: Bearer made-up-bearer
image: http://cam.example.org/snap?token=made-up-query&size=2
# password: made-up-comment
lambda: |-
  request->header("X", "Bearer made-up-lambda"); auto k = "${KEY}";
matrix_keypad:
  key: A
  has_diodes: false
end: visible
`;

const device = (name: string, friendly: string, more: object, state: object) => ({
  name,
  friendly_name: friendly,
  configuration: `${name}.yaml`,
  comment: null,
  load_error: "",
  area: "Hall",
  target_platform: "esp8266",
  board_id: "d1_mini",
  address: `${name}.local`,
  ip: "192.0.2.21",
  api_enabled: true,
  api_encrypted: true,
  has_pending_changes: false,
  update_available: false,
  directly_referenced_integrations: ["api", "wifi"],
  runtime_state: {
    state: "online",
    active_source: "mdns",
    deployed_version: "2026.12.2",
    offline_seconds: null,
    ...state,
  },
  ...more,
});
const fleet = () => [
  device(
    "lamp",
    "Hall lamp",
    { update_available: true, has_pending_changes: true },
    { deployed_version: "2026.9.1" },
  ),
  device("attic", "Küche oben", { area: "Attic" }, { state: "offline", offline_seconds: 7200 }),
  device("plug-1", "Plug one", {}, {}),
  device("plug-2", "Plug two", { load_error: "its file name is used twice" }, { state: "unknown" }),
];

async function connect(server: Server, settings: Record<string, string> = {}) {
  const app = { events: {}, rights: {} };
  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(problems).toEqual([]);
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
  runner.useSettings(async () => ({ address: `${server.base}/`, ...settings }));
  await runner.load([
    {
      id: "esphome",
      name: "ESPHome",
      version: "0.1.0",
      module: readFileSync(`${dir}/code/esphome.wasm`),
      code: code!,
      confirmed: [server.base],
    },
  ]);
  const tools = new Map(runner.tools().map((t) => [t.name.replace("esphome.", ""), t]));
  const answer = (result: unknown): Answer => {
    const text = JSON.stringify(result);
    for (const secret of [KEY, PASSWORD, TOKEN, "made-up"]) expect(text).not.toContain(secret);
    return typeof result === "string"
      ? { text: result, failed: false }
      : { text: (result as Answer).text, failed: (result as Answer).failed ?? false };
  };
  return {
    tools,
    run: async (name: string, input: Record<string, unknown> = {}) =>
      answer(await tools.get(name)!.run(input)),
    preview: async (name: string, input: Record<string, unknown>) =>
      answer(await previewText(tools.get(name)!, input)),
  };
}

const WRITES =
  /^(edit_config|cancel_job|devices\/(create|archive|unarchive|edit_friendly_name)|version_history\/restore|firmware\/(install|compile|clean|clear).*)$/;

let server: Server;
let esphome: Awaited<ReturnType<typeof connect>>;
const written = () => server.asked.filter((a) => WRITES.test(a.name));
beforeEach(async () => {
  server = await esphomeServer(
    {
      "lamp.yaml": LAMP,
      "attic.yaml": TRICKY,
      "plug-1.yaml": "esphome:\n  name: plug-1\nswitch:\n  pin: D99\n",
    },
    fleet(),
  );
  esphome = await connect(server);
});
afterEach(() => server.close());

describe("reading", () => {
  it("lists the devices with what is open", async () => {
    const { text } = await esphome.run("devices.list");
    expect(text).toContain("4 devices, ESPHome 2026.12.2:\n");
    expect(text).toContain(
      "- Hall lamp (lamp.yaml): online, area Hall, 192.0.2.21, esp8266, firmware 2026.9.1, update to 2026.12.2 available, configuration changed since the last install\n",
    );
    expect(text).toContain("- Küche oben (attic.yaml): offline for 2 h, area Attic");
    expect(text).toContain("PROBLEM: its file name is used twice");
    expect(text).toContain("not taken over yet: New plug");
    expect((await esphome.run("devices.list", { updates: true })).text).toMatch(/^1 of 4 devices/);
    expect((await esphome.run("devices.list", { state: "offline" })).text).toContain("attic.yaml");
    expect((await esphome.run("devices.list", { query: "KÜCHE" })).text).toMatch(/^1 of 4/);
    expect((await esphome.run("system.info")).text).toContain(
      "4 devices: 2 online, 1 offline, 1 unknown",
    );
  });

  it("finds a device by file, name or part of a name, and asks when several fit", async () => {
    expect((await esphome.run("devices.get", { device: "hall LAMP" })).text).toContain(
      "File: lamp.yaml",
    );
    expect((await esphome.run("devices.get", { device: "plug" })).text).toContain(
      "Several devices fit",
    );
    const none = await esphome.run("devices.get", { device: "garage" });
    expect(none).toEqual({ text: expect.stringContaining("knows no device"), failed: true });
  });

  it("hides passwords and keys in every shape, and nothing else", async () => {
    const lamp = (await esphome.run("configs.read", { device: "lamp" })).text;
    expect(lamp).toContain("    key: <hidden>\n");
    expect(lamp).toContain("  ssid: !secret wifi_ssid\n  password: <hidden>\n");
    expect(lamp).toContain("[{ ssid: Guest, password: <hidden>, hidden: true }, { ssid: Other }]");
    expect(lamp).toContain("    password: ${wifi_code} # from above\n");
    const tricky = (await esphome.run("configs.read", { device: "attic" })).text;
    for (const kept of [
      "  broker: 192.0.2.7\n",
      "  username: sam\n",
      "# note\n",
      "    name: after\n",
      "https://<hidden>@git.example.org/x.git",
      "?token=<hidden>&size=2",
      "  key: A\n",
      "end: visible\n",
    ])
      expect(tricky).toContain(kept);
    // The lines stay the same ones, so that line numbers fit.
    const body = tricky.slice(tricky.indexOf("\n\n") + 2);
    expect(body.split("\n")).toHaveLength(TRICKY.split("\n").length);
  });

  it("does not tell by searching what a password contains", async () => {
    expect((await esphome.run("configs.search", { query: "made-up-wifi" })).text).toContain(
      "No configuration",
    );
    expect((await esphome.run("configs.search", { query: "relay" })).text).toBe(
      "lamp.yaml:\n  line 21:     name: Relay\n",
    );
  });

  it("validates, listens to logs and explains components", async () => {
    expect((await esphome.run("configs.validate", { device: "lamp" })).text).toBe(
      "lamp.yaml is valid for ESPHome 2026.12.2.\nWARNING something is deprecated\n",
    );
    const bad = (await esphome.run("configs.validate", { device: "plug-1" })).text;
    expect(bad).toContain("NOT valid");
    expect(bad).toContain("  password: <hidden>\n  Cannot resolve pin");
    expect((await esphome.run("devices.logs", { device: "lamp", level: "INFO" })).text).toContain(
      "8 seconds, 2 of 9 lines:\n[I][app:1]: hello\n",
    );
    expect((await esphome.run("devices.logs", { device: "attic" })).text).toContain(
      "Can't connect",
    );
    const dht = (await esphome.run("catalog.component", { component: "sensor.dht" })).text;
    expect(dht).toContain("- pin (pin, required): The pin\n");
    expect(dht).toContain('Default "auto" One of: DHT11, DHT22\n');
    expect(dht).toContain("  - name (string)\n");
    expect(dht).not.toContain("setup_priority");
    expect((await esphome.run("configs.history", { device: "lamp" })).text).toContain(
      "- abc1234, 2026-01-01 00:00 UTC",
    );
    expect(written()).toEqual([]);
  });
});

describe("changing configurations", () => {
  const change = {
    action: "edit",
    device: "lamp",
    edits: [{ old_text: "pin: D1", new_text: "pin: D2" }],
  };

  it("previews an edit with the verdict of ESPHome and saves it only when confirmed", async () => {
    const seen = await esphome.preview("configs.change", change);
    expect(seen.text).toContain(
      "Line 20:\n  - pin: D1\n  + pin: D2\nESPHome finds the result valid.",
    );
    const broken = { ...change, edits: [{ old_text: "pin: D1", new_text: "pin: D99" }] };
    expect((await esphome.preview("configs.change", broken)).text).toContain(
      "ATTENTION, ESPHome finds errors in the result:\n- line 5: Cannot resolve",
    );
    expect(written()).toEqual([]);
    expect(server.yaml.get("lamp.yaml")).toBe(LAMP);
    expect((await esphome.run("configs.change", change)).text).toContain("Saved.");
    expect(server.yaml.get("lamp.yaml")).toBe(LAMP.replace("pin: D1", "pin: D2"));
  });

  it("refuses edits that would touch or give away a hidden value", async () => {
    const attempt = (old_text: string, new_text = "x") =>
      esphome.preview("configs.change", {
        action: "edit",
        device: "lamp",
        edits: [{ old_text, new_text }],
      });
    const guess = await attempt("made-up-wifi");
    expect(guess.text).toContain("not in the configuration");
    expect((await attempt("password: <hidden>")).text).toContain("Nothing was changed");
    expect((await attempt("pin: D1", "key: <hidden>")).text).toContain("Nothing was changed");
    expect((await attempt("platform:")).text).toContain("occurs 2 times");
    const open = await attempt("pin: D1", "pin: D1\n    password: made-up-new");
    expect(open.text).toContain("+     password: <hidden>");
    expect(open.text).toContain("openly");
    expect(written()).toEqual([]);
  });

  it("creates, goes back, archives and brings back", async () => {
    const make = { action: "create", name: "shed", friendly_name: "Shed", board: "d1_mini" };
    expect((await esphome.preview("configs.change", make)).text).toContain(
      "Creates shed.yaml for Shed",
    );
    expect((await esphome.run("configs.change", { ...make, name: "lamp" })).failed).toBe(true);
    expect((await esphome.run("configs.change", { ...make, name: "../x" })).failed).toBe(true);
    expect((await esphome.run("configs.change", { ...make, board: "nope" })).failed).toBe(true);
    expect(written()).toEqual([]);
    expect((await esphome.run("configs.change", make)).text).toContain("Created: shed.yaml.");
    expect(written()[0]!.args).toEqual({
      name: "shed",
      friendly_name: "Shed",
      board_id: "d1_mini",
    });

    const back = { action: "restore", device: "lamp", version: "abc1234" };
    const seen = (await esphome.preview("configs.change", back)).text;
    expect(seen).toContain("  +   password: <hidden>\n  -   password: <hidden>\n");
    expect(seen).toContain("  +   power_save_mode: light\n  -   power_save_mode: none\n");
    await esphome.run("configs.change", back);
    await esphome.run("configs.change", { action: "archive", device: "plug-1" });
    await esphome.run("configs.change", { action: "unarchive", device: "Plug one" });
    expect(written().slice(1)).toEqual([
      { name: "version_history/restore", args: { configuration: "lamp.yaml", sha: "abc1234" } },
      { name: "devices/archive", args: { configuration: "plug-1.yaml" } },
      { name: "devices/unarchive", args: { configuration: "plug-1.yaml" } },
    ]);
  });
});

describe("firmware", () => {
  it("shows what an install means, starts it once for each device and follows it", async () => {
    const install = { action: "install", devices: ["lamp", "attic.yaml", "Hall lamp"] };
    const seen = (await esphome.preview("firmware.run", install)).text;
    expect(seen).toContain(
      "firmware 2026.9.1 → 2026.12.2, with the changes of the configuration\n",
    );
    expect(seen).toContain("offline: built now, installed when it is online again");
    expect(written()).toEqual([]);
    const started = (await esphome.run("firmware.run", install)).text;
    expect(started).toContain(
      "- job1 for lamp.yaml\n- job3 for attic.yaml, installs when the device is online\n",
    );
    expect(written()).toEqual([
      { name: "firmware/install_bulk", args: { configurations: ["lamp.yaml", "attic.yaml"] } },
    ]);
    expect((await esphome.run("jobs.get", { job: "job1" })).text).toContain(
      "Belongs to it:\n- job2 install on the device lamp.yaml, queued",
    );
    expect((await esphome.run("jobs.list", { device: "lamp" })).text).toMatch(
      /^2 firmware jobs, newest first:\n- job2/,
    );
    expect(
      (await esphome.preview("firmware.run", { action: "cancel", job: "job1" })).text,
    ).toContain("Cancels job job1");
    expect((await esphome.run("firmware.run", { action: "cancel", job: "job1" })).text).toContain(
      "cancelled",
    );
  });

  it("starts nothing when one of the devices does not fit", async () => {
    for (const devices of [["lamp", "garage"], ["lamp", "plug-2"], []]) {
      const answer = await esphome.run("firmware.run", { action: "install", devices });
      expect(answer.failed).toBe(true);
    }
    expect(written()).toEqual([]);
  });
});

describe("signing in", () => {
  it("signs in with the password and out again", async () => {
    const locked = await esphomeServer({ "lamp.yaml": LAMP }, fleet(), { password: true });
    const good = await connect(locked, { username: USER, password: PASSWORD });
    expect((await good.run("configs.validate", { device: "lamp" })).text).toContain("is valid");
    expect(locked.asked.map((a) => a.name)).toEqual([
      "auth/login",
      "devices/list",
      "validate_config",
      "auth/logout",
    ]);
    expect(locked.tokens.size).toBe(0);
    const wrong = await connect(locked, { username: USER, password: "wrong" });
    expect((await wrong.run("devices.list")).text).toContain(
      "does not accept the user name or password",
    );
    expect((await (await connect(locked)).run("devices.list")).text).toContain(
      "asks for a sign-in",
    );
    await locked.close();
  });
});
