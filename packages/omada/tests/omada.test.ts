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

let server: Server;
let controller: string;
const asked: string[] = [];
const bodies: string[] = [];
let valid = "token-1";
let issued = 0;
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
      const url = new URL(req.url ?? "/", "http://controller");
      if (url.pathname === "/api/info") return json(ok({ controllerVer: "5.15.0", omadacId: ID }));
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
      if (req.method !== "GET") return void res.writeHead(405).end();
      const base = `/openapi/v1/${ID}`;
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
      if (url.pathname === `${base}/sites/${SITE}/devices`) return paged(DEVICES);
      if (url.pathname === `${base}/sites/${SITE}/clients`) return paged(CLIENTS);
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
    address: controller,
    client_id: CLIENT,
    client_secret: SECRET,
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
  it("offers four tools, all read-only", () => {
    expect([...tools.keys()].sort()).toEqual([
      "omada.clients.list",
      "omada.devices.list",
      "omada.logs.list",
      "omada.network.overview",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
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

  it("only reads, and never shows the secret", () => {
    expect(asked.filter((a) => !a.startsWith("GET "))).toEqual(
      asked.filter((a) =>
        a.startsWith("POST /openapi/authorize/token?grant_type=client_credentials"),
      ),
    );
    expect(answers.join("\n")).not.toContain(SECRET);
  });
});
