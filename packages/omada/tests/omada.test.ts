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
import { serviceProblems } from "../../../scripts/service.ts";
import { afterAll, afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";

/**
 * The omada package in the real runner of @basis-app/packages, against a made-up Omada controller with the paths of
 * its Open API. Made-up data only. Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const ID = "made0up0omada0id";
const CLIENT = "made-up-client";
const SECRET = "made-up-secret-456";
const SITE = "site0home";

const ok = (result: unknown) => ({ errorCode: 0, msg: "Success.", result });
const DEVICES = [
  {
    mac: "AA-00-00-00-00-01",
    name: "Gateway",
    type: "gateway",
    model: "ER605",
    ip: "192.168.0.1",
    status: 1,
    uptime: "3day(s) 2h",
    cpuUtil: 7,
    memUtil: 41,
    firmwareVersion: "2.2.6",
  },
  {
    mac: "AA-00-00-00-00-02",
    name: "Switch office",
    type: "switch",
    model: "SG2210P",
    ip: "192.168.0.2",
    status: 1,
    uptime: "3day(s) 2h",
    cpuUtil: 3,
    memUtil: 50,
    firmwareVersion: "5.0.1",
    uplinkDeviceName: "Gateway",
  },
  {
    mac: "AA-00-00-00-00-03",
    name: "AP attic",
    type: "ap",
    model: "EAP650",
    ip: "192.168.0.3",
    status: 0,
  },
];
/** What the controller says about the firmware of the access point: up to date, it names no newest version. */
let apFirmware: Record<string, string> = { curFwVer: "1.3.13" };
const CLIENTS = [
  {
    mac: "BB-00-00-00-00-01",
    name: "Laptop",
    ip: "192.168.0.50",
    wireless: true,
    ssid: "Home",
    apName: "AP living room",
    signalLevel: 72,
    rssi: -58,
    uptime: 7260,
    trafficDown: 1_500_000_000,
    trafficUp: 200_000_000,
  },
  {
    mac: "BB-00-00-00-00-02",
    hostName: "printer",
    ip: "192.168.0.60",
    wireless: false,
    switchName: "Switch office",
    port: 4,
    uptime: 90000,
    vendor: "Made-up Printers",
    model: "Camera 2",
  },
  ...Array.from({ length: 100 }, (_, i) => ({
    mac: `CC-00-00-00-00-${i}`,
    name: `Sensor ${i}`,
    ip: `192.168.0.${100 + i}`,
    wireless: true,
    ssid: "IoT",
    apName: "AP attic",
  })),
];

/** Access points, clients and answers that only the test of the single access points adds. */
let moreDevices: unknown[] = [];
let moreClients: unknown[] = [];
let clientsMissing = 0;
let siteNetworks: unknown[] | null = null;
const ownNetworks: Record<string, unknown> = {};

let server: Server;
let controller: string;
const asked: string[] = [];
const bodies: string[] = [];
let valid = "token-1";
let secretSetting = SECRET;
let addressSetting = "";
let issued = 0;
let tools: Map<string, PackageToolHandle>;
const answers: string[] = [];
const changes: Array<{ method: string; path: string; body: unknown }> = [];
const SPEC = {
  openapi: "3.0.1",
  paths: {
    "/openapi/v1/{omadacId}/sites/{siteId}/clients/{clientMac}/ratelimit": {
      patch: {
        tags: ["Client"],
        summary: "Set ratelimit setting for given client",
        parameters: [
          { name: "omadacId", in: "path", required: true, schema: { type: "string" } },
          { name: "clientMac", in: "path", required: true, schema: { type: "string" } },
        ],
        requestBody: {
          content: { "application/json": { schema: { $ref: "#/components/schemas/RateLimit" } } },
        },
      },
    },
    "/openapi/v1/{omadacId}/sites/{siteId}/setting/service/ddns": {
      get: { tags: ["DNS"], summary: "Get Dynamic DNS list" },
    },
    "/openapi/v1/{omadacId}/msp/{mspId}/clients": {
      get: { tags: ["Client"], summary: "MSP client list" },
    },
  },
  components: {
    schemas: {
      RateLimit: {
        type: "object",
        required: ["enable"],
        properties: {
          enable: { type: "boolean", description: "Rate limit enable." },
          upUnit: { type: "integer", enum: [1, 2], description: "1: Kbps; 2: Mbps." },
        },
      },
    },
  },
};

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
      const url = new URL(req.url ?? "/", "http://controller");
      if (url.pathname === "/api/info") return json(ok({ controllerVer: "5.15.0", omadacId: ID }));
      if (url.pathname === "/v3/api-docs") return json(SPEC);
      if (url.pathname === "/openapi/authorize/token" && req.method === "POST") {
        bodies.push(body);
        const b = JSON.parse(body);
        if (b.client_id !== CLIENT || b.client_secret !== SECRET || b.omadacId !== ID)
          return json({ errorCode: -44106, msg: "The client id or client secret is invalid." });
        issued++;
        valid = `token-${issued}`;
        return json(
          ok({ accessToken: valid, tokenType: "bearer", expiresIn: 7200, refreshToken: "r" }),
        );
      }
      if (req.headers.authorization !== `AccessToken=${valid}`)
        return json({ errorCode: -44112, msg: "The access token has expired." });
      const base = `/openapi/v1/${ID}`;
      if (req.method !== "GET") {
        changes.push({
          method: req.method ?? "?",
          path: url.pathname.replace(`${base}/sites/${SITE}/`, ""),
          body: body ? JSON.parse(body) : null,
        });
        if (url.pathname.endsWith("/reboot") && url.pathname.includes("AA-00-00-00-00-01"))
          return json({ errorCode: -1005, msg: "No permission." });
        return json(ok(null));
      }
      const page = Number(url.searchParams.get("page") ?? 1);
      const size = Number(url.searchParams.get("pageSize") ?? 100);
      const paged = (rows: unknown[]) =>
        json(
          ok({
            totalRows: rows.length,
            currentPage: page,
            currentSize: size,
            data: rows.slice((page - 1) * size, page * size),
          }),
        );
      if (url.pathname === `${base}/sites`) return paged([{ siteId: SITE, name: "Home" }]);
      if (url.pathname === `${base}/sites/${SITE}/devices`)
        return paged([...DEVICES, ...moreDevices]);
      if (url.pathname === `${base}/sites/${SITE}/clients`) {
        const rows = [...CLIENTS, ...moreClients];
        return json(
          ok({
            totalRows: rows.length + clientsMissing,
            currentPage: page,
            currentSize: size,
            data: rows.slice((page - 1) * size, page * size),
          }),
        );
      }
      if (url.pathname === `/openapi/v2/${ID}/sites/${SITE}/wireless-network/ssids` && siteNetworks)
        return paged(siteNetworks);
      const own = url.pathname.match(/^\/openapi\/v2\/.*\/aps\/([^/]+)\/override$/)?.[1];
      if (own && ownNetworks[own]) return json(ok(ownNetworks[own]));
      if (url.pathname === `${base}/sites/${SITE}/dashboard/overview-diagram`)
        return json(
          ok({
            totalGatewayNum: 1,
            connectedGatewayNum: 1,
            totalSwitchNum: 1,
            connectedSwitchNum: 1,
            totalApNum: 2,
            connectedApNum: 1,
            totalClientNum: 102,
            wiredClientNum: 1,
            wirelessClientNum: 101,
            guestNum: 0,
          }),
        );
      if (url.pathname === `${base}/sites/${SITE}/gateways/AA-00-00-00-00-01/wan-status`)
        return json(
          ok([
            {
              name: "WAN1",
              status: 1,
              internetState: 1,
              ip: "203.0.113.7",
              isp: "Made-up Net",
              latency: 12,
              loss: 0,
              rxRate: 2_500_000,
              txRate: 250_000,
            },
            { name: "WAN2", status: 0, ip: "" },
          ]),
        );
      if (url.pathname === `${base}/sites/${SITE}/logs/alerts`) {
        expect(
          Number(url.searchParams.get("filters.timeEnd")) -
            Number(url.searchParams.get("filters.timeStart")),
        ).toBe(24 * 3600 * 1000);
        return paged([
          {
            time: Date.UTC(2026, 11, 13, 6, 30),
            level: "Warning",
            content: "AP attic was disconnected.",
          },
        ]);
      }
      if (url.pathname === `${base}/sites/${SITE}/logs/events`) return paged([]);
      const site = `${base}/sites/${SITE}`;
      if (url.pathname === `${site}/wireless-network/wlans`)
        return json(ok([{ id: "wlan0", name: "Default", primary: true }]));
      if (url.pathname === `${site}/wireless-network/wlans/wlan0/ssids`)
        return paged([
          { id: "ssid1", name: "Home", band: 3, security: 3, broadcast: true, vlanEnable: false },
          {
            id: "ssid2",
            name: "Guests",
            band: 1,
            security: 0,
            broadcast: false,
            guestNetEnable: true,
            vlanEnable: true,
            vlanId: 30,
          },
        ]);
      if (url.pathname === `${site}/wireless-network/ssids/ssid2`)
        return json(
          ok({ name: "Guests", ssidEnable: true, pskSetting: { securityKey: "made-up-wifi-key" } }),
        );
      if (url.pathname === `${site}/lan-networks`)
        return paged([
          {
            id: "net1",
            name: "LAN",
            vlan: 1,
            gatewaySubnet: "192.168.0.1/24",
            dhcpSettingsVO: { enable: true },
            primary: true,
          },
          {
            id: "net2",
            name: "IoT",
            vlan: 20,
            gatewaySubnet: "192.168.20.1/24",
            dhcpSettingsVO: { enable: false },
          },
        ]);
      if (url.pathname === `${site}/switches/ports/overview`)
        return paged([
          {
            port: 4,
            portName: "Printer",
            switchMac: "AA-00-00-00-00-02",
            switchName: "Switch office",
            supportPoe: true,
            poe: 1,
            profileName: "All",
            portStatus: { linkStatus: 1, linkSpeed: 3, duplex: 2, rx: 2_000_000, tx: 5_000_000 },
          },
          {
            port: 5,
            switchMac: "AA-00-00-00-00-02",
            switchName: "Switch office",
            supportPoe: false,
            disable: true,
            portStatus: { linkStatus: 0 },
          },
        ]);
      if (url.pathname === `${site}/switches/ports/poe-info`)
        return paged([{ port: 4, switchMac: "AA-00-00-00-00-02", power: 4.2, pdClass: "2" }]);
      if (url.pathname === `${site}/lan-profiles`)
        return paged([
          { id: "prof1", name: "All" },
          { id: "prof2", name: "IoT only" },
        ]);
      if (url.pathname === `${site}/setting/service/ddns`)
        return paged([
          {
            service: "made-up-ddns",
            hostname: "home.example",
            password: "made-up-ddns-password",
            username: "made-up-provider-user",
            radiusPwd: "made-up-radius-secret",
            wepKey: "made-up-wep-value",
            snmp: { community: "made-up-community", encryptionKeys: ["made-up-encryption"] },
            status: 1,
          },
        ]);
      if (url.pathname === `${site}/dashboard/wifi-summary`) {
        expect(Number(url.searchParams.get("end")) - Number(url.searchParams.get("start"))).toBe(
          6 * 3600,
        );
        return json(ok({ clientNum: 101, apNum: 2 }));
      }
      if (url.pathname.match(/devices\/AA-00-00-00-00-0\d\/latest-firmware-info$/))
        return json(
          ok(
            url.pathname.includes("-02/")
              ? { curFwVer: "5.0.1", lastFwVer: "5.0.3", fwReleaseLog: "Fixes made-up bugs." }
              : url.pathname.includes("-03/")
                ? apFirmware
                : { curFwVer: "2.2.6", lastFwVer: "2.2.6" },
          ),
        );
      if (url.pathname === `${site}/switches/AA-00-00-00-00-02`)
        return json(ok({ name: "Switch office", portNum: 10, poeRemain: 50.5 }));
      if (url.pathname === `${site}/clients/BB-00-00-00-00-01`)
        return json(
          ok({
            mac: "BB-00-00-00-00-01",
            name: "Laptop",
            ip: "192.168.0.50",
            channel: 36,
            snr: 40,
            blocked: false,
          }),
        );
      if (url.pathname === `${site}/insight/clients`)
        return paged(
          [
            {
              mac: "DD-00-00-00-00-01",
              name: "Old phone",
              lastSeen: Date.UTC(2026, 10, 1, 8, 0),
              ssid: "Home",
            },
            // Connected: "lastSeen" is the start of the connection.
            {
              mac: "BB-00-00-00-00-01",
              name: "Laptop",
              lastSeen: Date.UTC(2026, 9, 1, 8, 0),
              ssid: "Home",
            },
          ].filter((c) =>
            c.name.toLowerCase().includes(url.searchParams.get("searchKey")?.toLowerCase() ?? ""),
          ),
        );
      res.writeHead(404).end("{}");
    });
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  controller = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/omada.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/omada");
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
  runner.useSettings(async () => ({
    address: addressSetting || controller,
    client_id: CLIENT,
    client_secret: secretSetting,
  }));
  await runner.load([
    { id: "omada", name: "Omada", version: "0.1.0", module, code: code!, confirmed: [controller] },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(() => new Promise<void>((done) => server.close(() => done())));

const run = async (name: string, input: Record<string, unknown> = {}) => {
  const { text } = await tools.get(name)!.run(input);
  answers.push(text);
  return text;
};

describe("omada package", () => {
  it("offers few tools: ten read, two write with a preview", () => {
    expect([...tools.keys()].sort()).toEqual([
      "omada.api.change",
      "omada.api.read",
      "omada.clients.list",
      "omada.devices.list",
      "omada.discovery.findings",
      "omada.logs.list",
      "omada.network.change",
      "omada.network.overview",
      "omada.network.read",
      "omada.service.items",
      "omada.service.sensors",
      "omada.service.wifi",
    ]);
    for (const [name, t] of tools) {
      const write = name.endsWith(".change");
      expect(t.kind, name).toBe(write ? "write" : "read");
      expect(Boolean(t.preview), name).toBe(write);
    }
  });

  it("gives the network overview with the internet line", async () => {
    expect(await run("omada.network.overview")).toBe(
      "Site Home\n" +
        "  Gateways: 1 of 1 connected; switches: 1 of 1; access points: 1 of 2\n" +
        "  Clients: 102 (1 wired, 101 wireless, 0 guests)\n" +
        "  Internet over WAN1: online, IP 203.0.113.7, Made-up Net, latency 12 ms, loss 0.0%, now down 20.0 / up 2.0 Mbit/s\n" +
        "  Not connected: AP attic (access point), disconnected\n",
    );
    expect(JSON.parse(bodies[0])).toEqual({
      omadacId: ID,
      client_id: CLIENT,
      client_secret: SECRET,
    });
  });

  it("says how the network is doing, in service 1, with the names of Wi-Fi networks apart", async () => {
    const { data } = await tools.get("omada.service.items")!.run({});
    expect(serviceProblems("items", data, "omada")).toEqual([]);
    const items = (data as { items: Array<Record<string, unknown>> }).items;
    // WAN2 has neither link nor address nor a mode: a spare port, no internet line.
    expect(items.map((i) => [i.id, i.name, i.kind, i.status, i.version])).toEqual([
      ["omada:AA-00-00-00-00-01", "Gateway", "device", "ok", "2.2.6"],
      ["omada:wan/AA-00-00-00-00-01/WAN1", "Internet WAN1", "other", "ok", null],
      ["omada:AA-00-00-00-00-02", "Switch office", "device", "ok", "5.0.1"],
      ["omada:AA-00-00-00-00-03", "AP attic", "device", "down", null],
      ["omada:controller", "Omada Controller", "app", "ok", "5.15.0"],
    ]);
    expect(items[2]!.reported).toEqual({ update: true, version: "5.0.3" });
    expect(items[0]!.reported).toEqual({ update: false, version: null });
    expect(items[3]!.reported).toEqual({ update: false, version: null });
    // The Open API says nothing about updates of the controller itself.
    expect(items[4]).not.toHaveProperty("reported");
    expect(items[3]!.reasons).toEqual([{ id: "disconnected" }]);

    const sensors = await tools.get("omada.service.sensors")!.run({});
    expect(serviceProblems("sensors", sensors.data)).toEqual([]);
    const values = (sensors.data as { sensors: Array<Record<string, unknown>> }).sensors;
    expect(values.map((s) => s.value)).toEqual([102, 1, 101, 0, 1, 1, 1, true, 12, 0, null, null]);
    expect(values[6]!.normal).toEqual({ min: 2 });
    expect(values.slice(3, 8).map((s) => s.affected)).toEqual([
      undefined,
      [],
      [],
      [{ id: "omada:AA-00-00-00-00-03", name: "AP attic", detail: "Home" }],
      undefined,
    ]);

    const wifi = await tools.get("omada.service.wifi")!.run({});
    expect(serviceProblems("sensors", wifi.data)).toEqual([]);
    expect(
      (wifi.data as { sensors: Array<Record<string, unknown>> }).sensors.map((s) => [
        s.name,
        s.value,
      ]),
    ).toEqual([
      ["Clients in Home", 1],
      ["Clients in Guests", 0],
    ]);
    expect(JSON.stringify([data, sensors.data])).not.toMatch(/Clients in|IoT/);
  });

  describe("per access point", () => {
    const ap = (n: number, status = 1) => ({
      mac: `AA-00-00-00-01-${String(n).padStart(2, "0")}`,
      name: `AP ${n}`,
      type: "ap",
      status,
    });
    const networks = (...on: Array<boolean | undefined>) => ({
      ssidOverrides: on.map((ssidEnable, i) => ({
        ssidId: `ssid${i + 1}`,
        ssidName: `Made-up network ${i + 1}`,
        ssidPassword: "made-up-wifi-key",
        ssidEnable,
      })),
    });
    const sensors = async () => {
      const { data } = await tools.get("omada.service.sensors")!.run({});
      expect(serviceProblems("sensors", data)).toEqual([]);
      expect(JSON.stringify(data)).not.toMatch(/Made-up network|made-up-wifi-key/);
      return (data as { sensors: Array<Record<string, unknown>> }).sensors;
    };
    const perAp = async () =>
      Object.fromEntries(
        (await sensors())
          .filter((s) => /\/(clients|wifi_networks)$/.test(String(s.id)) && /AA-/.test(`${s.id}`))
          .map((s) => [String(s.id).replace("omada:AA-00-00-00-", ""), s.value]),
      );

    beforeEach(() => {
      moreDevices = [ap(1), ap(2), ap(3, 3)];
      moreClients = [
        { mac: "EE-1", wireless: true, apMac: "aa:00:00:00:01:01", apName: "Another name" },
        { mac: "EE-2", wireless: true, apName: "AP 1" },
        { mac: "EE-3", wireless: false, apName: "AP 1" },
      ];
      siteNetworks = [
        { id: "ssid1", name: "Made-up network 1", ssidEnable: true },
        { id: "ssid2", name: "Made-up network 2", ssidEnable: true },
        { id: "ssid3", name: "Made-up network 3", ssidEnable: false },
      ];
      // The list of an access point calls a network "on" that is off for the whole site, as the real controller does.
      ownNetworks[ap(1).mac] = networks(true, true, true);
      ownNetworks[ap(2).mac] = networks(true, false, true);
    });
    afterEach(() => {
      moreDevices = [];
      moreClients = [];
      clientsMissing = 0;
      siteNetworks = null;
      for (const mac of Object.keys(ownNetworks)) delete ownNetworks[mac];
    });

    it("counts clients and sent networks, null where it is not connected", async () => {
      expect(await perAp()).toEqual({
        "00-03/clients": null,
        "00-03/wifi_networks": null,
        "01-01/clients": 2,
        "01-01/wifi_networks": 2,
        "01-02/clients": 0,
        "01-02/wifi_networks": 1,
        "01-03/clients": null,
        "01-03/wifi_networks": null,
      });
      const one = (await sensors()).find((s) => s.id === "omada:AA-00-00-00-01-01/clients")!;
      expect(one).toMatchObject({
        item: "omada:AA-00-00-00-01-01",
        name: "Connected clients of AP 1",
        name_de: "Verbundene Clients von AP 1",
      });
      expect(one).not.toHaveProperty("normal");
    });

    it("says null, not 0, for what the controller does not say", async () => {
      clientsMissing = 5;
      delete ownNetworks[ap(1).mac];
      ownNetworks[ap(2).mac] = networks(undefined, true);
      const values = await perAp();
      expect(values["01-01/clients"]).toBeNull();
      expect(values["01-01/wifi_networks"]).toBeNull();
      expect(values["01-02/wifi_networks"]).toBeNull();
      siteNetworks = null;
      ownNetworks[ap(2).mac] = networks(true);
      expect((await perAp())["01-02/wifi_networks"]).toBeNull();
    });

    it("asks a bounded number of questions, and keeps the other sensors in a very large network", async () => {
      const many = Array.from({ length: 400 }, (_, i) => ({
        ...ap(i),
        mac: `AB-00-00-00-00-${i}`,
        name: `AP ${i} ${"ü".repeat(60)}`,
      }));
      moreDevices = many;
      for (const d of many) ownNetworks[d.mac] = networks(true);
      const before = asked.length;
      const all = await sensors();
      const questions = asked.slice(before);
      expect(questions.filter((q) => q.includes("/override")).length).toBe(60);
      expect(questions.length).toBeLessThan(80);
      expect(all.find((s) => s.id === `omada:${SITE}/clients`)!.value).toBe(102);
      const shown = all.filter((s) => String(s.id).endsWith("/wifi_networks"));
      expect(shown.length).toBeGreaterThan(60);
      expect(shown.slice(1, 61).every((s) => s.value === 1)).toBe(true);
      expect(shown.slice(61).every((s) => s.value === null)).toBe(true);
    });
  });

  it("lists network devices", async () => {
    const text = await run("omada.devices.list");
    expect(text).toContain("3 network devices:");
    expect(text).toContain(
      "- Switch office (switch SG2210P, site Home): connected, IP 192.168.0.2, up 3day(s) 2h, CPU 3%, memory 50%, firmware 5.0.1, uplink Gateway",
    );
    expect(await run("omada.devices.list", { query: "eap" })).toBe(
      "1 network device:\n- AP attic (access point EAP650, site Home): disconnected, IP 192.168.0.3\n",
    );
  });

  it("lists clients over every page, and filters", async () => {
    expect(await run("omada.clients.list")).toContain("102 connected clients:");
    expect(asked).toContain(`GET /openapi/v1/${ID}/sites/${SITE}/clients?page=2&pageSize=100`);
    expect(await run("omada.clients.list", { query: "laptop" })).toBe(
      "1 connected client:\n- Laptop: 192.168.0.50, Wi-Fi Home at AP living room, signal 72% (-58 dBm), connected 2h 1min, down 1.5 GB up 200.0 MB\n",
    );
    expect(await run("omada.clients.list", { wireless: false })).toBe(
      "1 connected client:\n- printer: 192.168.0.60, wired at Switch office port 4, connected 1d 1h\n",
    );
  });

  it("gives every client's MAC and IP address as a finding for the page Found", async () => {
    const r = (await tools.get("omada.discovery.findings")!.run({})) as {
      text: string;
      data: { findings: Record<string, unknown>[] };
    };
    expect(r.text).toBe("102 connected clients with MAC address.");
    expect(r.data.findings).toHaveLength(102);
    expect(r.data.findings[0]).toEqual({
      type: "mac",
      value: "BB-00-00-00-00-01",
      host: "192.168.0.50",
      source: "Omada client Laptop",
    });
    expect(r.data.findings[1]).toMatchObject({ source: "Omada client printer" });
  });

  it("reads alerts and events", async () => {
    expect(await run("omada.logs.list")).toBe(
      "1 alert in the last 24 hours:\n- 2026-12-13 06:30 UTC [Warning] AP attic was disconnected.\n",
    );
    expect(await run("omada.logs.list", { kind: "events", hours: 2 })).toBe(
      "No events in the last 2 hours.",
    );
  });

  it("keeps the token, and signs in again when it is no longer accepted", async () => {
    expect(issued).toBe(1);
    valid = "token-renewed-elsewhere";
    expect(await run("omada.devices.list", { query: "gateway" })).toContain("1 network device:");
    expect(issued).toBe(2);
  });

  it("read tools change nothing", () => {
    expect(changes).toEqual([]);
  });

  it("lists Wi-Fi networks, networks and switch ports", async () => {
    expect(await run("omada.network.read", { area: "wlans" })).toBe(
      "- Home (site Home, WLAN group Default): 2.4/5 GHz, WPA Personal, id ssid1\n" +
        "- Guests (site Home, WLAN group Default): 2.4 GHz, open, hidden, guest network, VLAN 30, id ssid2\n",
    );
    expect(await run("omada.network.read", { area: "networks" })).toBe(
      "Site Home:\n" +
        "- LAN: VLAN 1, subnet 192.168.0.1/24, DHCP on, default network, id net1\n" +
        "- IoT: VLAN 20, subnet 192.168.20.1/24, DHCP off, id net2\n",
    );
    expect(await run("omada.network.read", { area: "ports", device: "switch office" })).toBe(
      "2 switch ports:\n" +
        "- Switch office port 4 (Printer): link up 1 Gbit/s, PoE on 4.2 W (class 2), profile All, received 2.0 MB sent 5.0 MB\n" +
        "- Switch office port 5: switched off\n",
    );
  });

  it("gives a device and a client in detail, and the known clients", async () => {
    const device = await run("omada.devices.list", { device: "aa:00:00:00:00:02" });
    expect(device).toContain("Switch office (switch, site Home)");
    expect(device).toContain("poeRemain: 50.50");
    expect(device).toContain("Firmware: 5.0.1, newer: 5.0.3");
    expect(await run("omada.devices.list", { device: "a" })).toContain(
      "Several network devices fit",
    );
    const client = await run("omada.clients.list", { client: "192.168.0.50" });
    expect(client).toContain("Laptop (site Home)");
    expect(client).toContain("snr: 40");
    expect(client).toContain("blocked: no");
    expect(await run("omada.clients.list", { known: true, query: "phone" })).toBe(
      "1 known client (online and offline):\n- Old phone (DD-00-00-00-00-01), Wi-Fi Home, last seen 2026-11-01 08:00 UTC\n",
    );
    expect(
      asked.some((a) => a.includes("insight/clients?sorts.lastSeen=desc&searchKey=phone")),
    ).toBe(true);
  });

  it("says which known clients are online, and finds them by IP address, vendor and model", async () => {
    const line =
      "- Laptop (BB-00-00-00-00-01), IP 192.168.0.50, Wi-Fi Home, online now, connected 2h 1min\n";
    const known = (query: string) => run("omada.clients.list", { known: true, query });
    const head = "1 known client (online and offline):\n";
    expect(await known("laptop")).toBe(head + line);
    expect(await known("192.168.0.50")).toBe(head + line);
    const printer = await known("made-up printers");
    expect(printer).toContain("- printer (BB-00-00-00-00-02), IP 192.168.0.60, wired, online now");
    expect(await known("camera 2")).toContain("printer");
    expect(await run("omada.clients.list", { query: "camera 2" })).toContain("printer");
  });

  it("reads settings and insights, and hides secrets", async () => {
    const ddns = await run("omada.network.read", { area: "ddns" });
    expect(ddns).toContain(
      "Site Home, Dynamic DNS:\n  1 entry\n  - service: made-up-ddns\n    hostname: home.example",
    );
    expect(ddns).toContain("  1 entry\n");
    expect(ddns).toContain("password: (hidden)");
    expect(ddns).toContain("username: (hidden)");
    expect(ddns).toContain("radiusPwd: (hidden)");
    expect(ddns).not.toContain("made-up-provider-user");
    expect(ddns).toContain("wepKey: (hidden)");
    expect(ddns).not.toMatch(/made-up-(wep|community|encryption)/);
    expect(ddns).not.toContain("made-up-radius-secret");
    expect(ddns).not.toContain("made-up-ddns-password");
    expect(await run("omada.network.read", { area: "wifi_summary", hours: 6 })).toBe(
      "Site Home, Wi-Fi summary (last 6 hours):\n  clientNum: 101\n  apNum: 2\n",
    );
    expect(await run("omada.network.read", { area: "nope" })).toContain(
      "Name an area: sites, wlans, networks, ports, firmware, internet",
    );
  });

  it("reports nothing about updates when the controller names no firmware", async () => {
    const before = apFirmware;
    apFirmware = {};
    try {
      const { data } = await tools.get("omada.service.items")!.run({});
      const items = (data as { items: Array<Record<string, unknown>> }).items;
      expect(items.find((i) => i.name === "AP attic")).not.toHaveProperty("reported");
    } finally {
      apFirmware = before;
    }
  });

  it("checks firmware", async () => {
    const text = await run("omada.network.read", { area: "firmware" });
    expect(text).toContain("1 of 3 network devices have a newer firmware:");
    expect(text).toContain(
      "- Switch office (switch SG2210P): 5.0.1, newer: 5.0.3\n  Changes: Fixes made-up bugs.",
    );
  });

  it("finds endpoints in the controller's own description and reads any of them", async () => {
    const found = await run("omada.api.read", { find: "client ratelimit" });
    expect(found).toContain(
      "1 endpoint of the Open API fit:\n- PATCH /openapi/v1/{omadacId}/sites/{siteId}/clients/{clientMac}/ratelimit – Set ratelimit setting for given client [Client]",
    );
    expect(found).toContain("path clientMac (required): string");
    expect(found).toContain("enable (required): boolean – Rate limit enable.");
    expect(found).toContain("upUnit: integer (1|2)");
    expect(await run("omada.api.read", { find: "client" })).not.toContain("/msp/");
    const ddns = await run("omada.api.read", {
      path: "/openapi/v1/{omadacId}/sites/{siteId}/setting/service/ddns",
      query: { searchKey: "home & co" },
    });
    expect(ddns).toContain(
      `GET /openapi/v1/${ID}/sites/${SITE}/setting/service/ddns?searchKey=home%20%26%20co&page=1&pageSize=100`,
    );
    expect(ddns).not.toContain("made-up-ddns-password");
    expect(await run("omada.api.read", { path: "/openapi/../api/info" })).toContain(
      "must start with",
    );
    expect(
      await run("omada.api.read", {
        path: "/openapi/v1/{omadacId}/sites/{siteId}/clients/{clientMac}",
      }),
    ).toContain("Fill in {clientMac}");
    expect(changes).toEqual([]);
  });

  it("previews a change without making it", async () => {
    const t = (name: string) => tools.get(name)!;
    expect(
      await t("omada.network.change").preview!({ action: "client_block", client: "laptop" }),
    ).toBe(
      "Blocks Laptop (BB-00-00-00-00-01, IP 192.168.0.50) at site Home. It loses its connection and cannot connect again until it is unblocked.",
    );
    expect(
      await t("omada.network.change").preview!({ action: "wlan_off", wlan: "guests" }),
    ).toContain('Switches the Wi-Fi network "Guests" at site Home off.');
    expect(
      await t("omada.network.change").preview!({
        action: "port_set",
        device: "Switch office",
        port: 4,
        poe: false,
        profile: "IoT only",
      }),
    ).toBe(
      "Changes port 4 of Switch office at site Home: PoE off (a device powered over the cable goes off); port profile IoT only.",
    );
    expect(
      await t("omada.network.change").preview!({
        action: "device_upgrade",
        device: "Switch office",
      }),
    ).toContain("from 5.0.1 to 5.0.3");
    const change = await t("omada.api.change").preview!({
      method: "PATCH",
      path: "/openapi/v1/{omadacId}/sites/{siteId}/wireless-network/ssids/ssid2",
      body: { name: "Visitors" },
    });
    expect(change).toContain(
      `Sends PATCH /openapi/v1/${ID}/sites/${SITE}/wireless-network/ssids/ssid2 to the Omada controller with:\n{"name":"Visitors"}`,
    );
    expect(change).toContain("Now:\n  name: Guests");
    expect(change).not.toContain("made-up-wifi-key");
    expect(changes).toEqual([]);
  });

  it("makes the change once confirmed", async () => {
    expect(
      await run("omada.network.change", { action: "client_unblock", client: "BB-00-00-00-00-01" }),
    ).toBe("Unblocked Laptop.");
    expect(
      await run("omada.network.change", {
        action: "client_rename",
        client: "printer",
        name: "Printer hall",
      }),
    ).toBe('Renamed BB-00-00-00-00-02 to "Printer hall".');
    expect(await run("omada.network.change", { action: "wlan_on", wlan: "ssid2" })).toBe(
      'The Wi-Fi network "Guests" is on now.',
    );
    expect(
      await run("omada.network.change", {
        action: "port_set",
        device: "Switch office",
        port: 4,
        enabled: false,
        profile: "IoT only",
      }),
    ).toBe("Profile set. Port off. (port 4 of Switch office)");
    expect(
      await run("omada.network.change", {
        action: "port_power_cycle",
        device: "Switch office",
        port: 4,
      }),
    ).toContain("switched off and on");
    expect(await run("omada.network.change", { action: "device_locate", device: "AP attic" })).toBe(
      "The LED of AP attic flashes now.",
    );
    expect(
      await run("omada.api.change", {
        method: "PATCH",
        path: "/openapi/v1/{omadacId}/sites/{siteId}/clients/BB-00-00-00-00-01/ratelimit",
        body: { enable: true, upUnit: 2, upLimit: 10.5 },
      }),
    ).toBe(`Done: PATCH /openapi/v1/${ID}/sites/${SITE}/clients/BB-00-00-00-00-01/ratelimit.\n`);
    expect(changes).toEqual([
      { method: "POST", path: "clients/BB-00-00-00-00-01/unblock", body: {} },
      { method: "PATCH", path: "clients/BB-00-00-00-00-02/name", body: { name: "Printer hall" } },
      { method: "PATCH", path: "wireless-network/ssids/ssid2/enable", body: { ssidEnable: true } },
      {
        method: "PUT",
        path: "switches/AA-00-00-00-00-02/ports/4/profile",
        body: { profileId: "prof2" },
      },
      { method: "PUT", path: "switches/AA-00-00-00-00-02/ports/4/status", body: { status: 0 } },
      {
        method: "POST",
        path: "switches/AA-00-00-00-00-02/multi-ports/poe-recovery",
        body: { ports: [4] },
      },
      { method: "POST", path: "devices/AA-00-00-00-00-03/locate", body: { locateEnable: true } },
      {
        method: "PATCH",
        path: "clients/BB-00-00-00-00-01/ratelimit",
        body: { enable: true, upUnit: 2, upLimit: 10.5 },
      },
    ]);
  });

  it("says when the role may not change, and never sends a change twice", async () => {
    const before = changes.length;
    expect(await run("omada.network.change", { action: "device_reboot", device: "Gateway" })).toBe(
      "The Omada controller refused: No permission. (-1005). Changing needs an Open API application with the role Admin (or a role that may change this site).",
    );
    expect(changes.length).toBe(before + 1);
  });

  it("says why the controller cannot be read, instead of guessing", async () => {
    // Another secret on both sides: the made-up controller refuses it and the package has no token for it.
    secretSetting = "made-up-wrong-secret";
    valid = "none";
    try {
      const r = await tools.get("omada.service.items")!.run({});
      expect(serviceProblems("items", r.data, "omada")).toEqual([]);
      expect(r).toMatchObject({
        failed: true,
        data: {
          items: [
            { id: "omada:controller", status: "unknown", reasons: [{ id: "access_denied" }] },
          ],
        },
      });
      expect(await tools.get("omada.service.wifi")!.run({})).toMatchObject({
        failed: true,
        data: { sensors: [] },
      });
    } finally {
      secretSetting = SECRET;
    }
  });

  it("names the address of the controller for the browser in every answer of service 1", async () => {
    addressSetting = "https://192.168.1.10:8043/";
    try {
      for (const tool of ["items", "sensors", "wifi"]) {
        const { data } = await tools.get(`omada.service.${tool}`)!.run({});
        expect(serviceProblems(tool === "items" ? "items" : "sensors", data)).toEqual([]);
        expect(data).toMatchObject({ address: "https://192.168.1.10:8043" });
      }
    } finally {
      addressSetting = "";
    }
  });

  it("never shows the client secret", () => {
    expect(answers.join("\n")).not.toContain(SECRET);
  });
});
