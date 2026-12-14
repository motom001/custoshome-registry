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
 * The tvheadend package in the real runner of @basis-app/packages, against a made-up TVHeadend with the paths of
 * its HTTP API. Made-up data only. Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const USER = "custoshome";
const PASSWORD = "made-up-password-123";
const basic = (u: string, p: string) => `Basic ${Buffer.from(`${u}:${p}`).toString("base64")}`;

// 2026-12-13 20:15 UTC and following.
const T = Date.UTC(2026, 11, 13, 20, 15) / 1000;
const CHANNELS = [
  { uuid: "c1", name: "Example One HD", number: 1, enabled: true },
  { uuid: "c2", name: "Example Two HD", number: 2, enabled: true },
  { uuid: "c3", name: "Test Radio", number: 101, enabled: false },
];
const NOW = [
  {
    channelName: "Example One HD",
    channelNumber: 1,
    title: "Evening news",
    start: T,
    stop: T + 900,
  },
  {
    channelName: "Example Two HD",
    channelNumber: 2,
    title: "Crime series",
    subtitle: "Episode 4",
    start: T - 600,
    stop: T + 2700,
  },
];
const SEARCH = [
  {
    channelName: "Example One HD",
    channelNumber: 1,
    title: "Mountain film",
    start: T + 86400,
    stop: T + 93600,
  },
];
const UPCOMING = [
  {
    uuid: "r1",
    disp_title: "Mountain film",
    channelname: "Example One HD",
    start: T + 86400,
    stop: T + 93600,
    status: "Scheduled for recording",
  },
];
const FINISHED = [
  {
    uuid: "r2",
    disp_title: "Old film",
    channelname: "Example Two HD",
    start: T - 86400,
    stop: T - 80000,
    status: "Completed OK",
    filesize: 3_200_000_000,
  },
];
const INPUTS = [
  {
    uuid: "i1",
    input: "SAT>IP DVB-S2 Tuner #1 (192.0.2.10)",
    stream: "Example One HD",
    subs: 1,
    bps: 8_500_000,
    signal: 49151,
    signal_scale: 1,
    snr: 12500,
    snr_scale: 2,
    unc: 0,
    cc: 2,
    te: 0,
  },
  { uuid: "i2", input: "SAT>IP DVB-S2 Tuner #2 (192.0.2.10)", stream: "", subs: 0 },
];
const SUBS = [
  {
    id: 1,
    title: "Living room TV",
    username: "family",
    channel: "Example One HD",
    state: "Running",
    start: T - 600,
    errors: 0,
  },
];

let server: Server;
let tvh: string;
const asked: string[] = [];
let tools: Map<string, PackageToolHandle>;
let password = PASSWORD;
let admin = true;
const answers: string[] = [];

beforeAll(async () => {
  server = createServer((req, res) => {
    asked.push(`${req.method} ${req.url}`);
    const json = (body: unknown) => {
      res.setHeader("content-type", "application/json");
      res.end(JSON.stringify(body));
    };
    if (req.headers.authorization !== basic(USER, PASSWORD)) return void res.writeHead(401).end();
    if (req.method !== "GET") return void res.writeHead(405).end();
    const url = new URL(req.url ?? "/", "http://tvh");
    const q = url.searchParams;
    switch (url.pathname) {
      case "/api/serverinfo":
        return json({ sw_version: "4.3-2512", api_version: 19, name: "Tvheadend" });
      case "/api/channel/grid":
        return json({ entries: CHANNELS, total: CHANNELS.length });
      case "/api/epg/events/grid": {
        if (q.get("mode") === "now") {
          const list = q.get("channel")
            ? NOW.filter((e) => e.channelName === q.get("channel"))
            : NOW;
          return json({ entries: list, totalCount: list.length });
        }
        const list = q.get("title") === "Mountain film" ? SEARCH : [];
        return json({ entries: list, totalCount: list.length ? 3 : 0 });
      }
      case "/api/dvr/entry/grid_upcoming":
        return json({ entries: UPCOMING, total: UPCOMING.length });
      case "/api/dvr/entry/grid_finished":
        return json({ entries: FINISHED, total: FINISHED.length });
      case "/api/dvr/entry/grid_failed":
        return json({ entries: [], total: 0 });
      case "/api/status/inputs":
        if (!admin) return void res.writeHead(403).end();
        return json({ entries: INPUTS, totalCount: INPUTS.length });
      case "/api/status/subscriptions":
        if (!admin) return void res.writeHead(403).end();
        return json({ entries: SUBS, totalCount: SUBS.length });
    }
    res.writeHead(404).end();
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  tvh = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/tvheadend.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/tvheadend");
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
  runner.useSettings(async () => ({ address: `${tvh}/`, username: USER, password }));
  await runner.load([
    { id: "tvheadend", name: "TVHeadend", version: "0.1.0", module, code: code!, confirmed: [tvh] },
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

describe("tvheadend package", () => {
  it("offers seven tools, all read-only", () => {
    expect([...tools.keys()].sort()).toEqual([
      "tvheadend.channels.list",
      "tvheadend.clients.list",
      "tvheadend.epg.now",
      "tvheadend.epg.search",
      "tvheadend.recordings.list",
      "tvheadend.system.info",
      "tvheadend.tuners.list",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
  });

  it("lists channels and filters by name", async () => {
    const { text, data } = await call("tvheadend.channels.list");
    expect(text).toBe(
      "3 channels, 1 of them off:\n- 1 Example One HD\n- 2 Example Two HD\n- 101 Test Radio (off)\n",
    );
    expect(data).toMatchObject({
      channels: expect.arrayContaining([
        { id: "c3", number: 101, name: "Test Radio", enabled: false },
      ]),
    });
    expect(await run("tvheadend.channels.list", { query: "radio" })).toBe(
      "1 channel, 1 of them off:\n- 101 Test Radio (off)\n",
    );
    expect(await run("tvheadend.channels.list", { query: "nothing" })).toBe("No channel fits.");
  });

  it("shows what is on now, on all channels or one", async () => {
    const { text, data } = await call("tvheadend.epg.now");
    expect(text).toBe(
      "On now (UTC):\n- Example One HD: 20:15–20:30 Evening news\n- Example Two HD: 20:05–21:00 Crime series (Episode 4)\n",
    );
    expect(data).toMatchObject({
      now: [
        {
          channel: "Example One HD",
          number: 1,
          title: "Evening news",
          subtitle: null,
          start: "2026-12-13T20:15:00Z",
          stop: "2026-12-13T20:30:00Z",
        },
        expect.anything(),
      ],
    });
    expect(await run("tvheadend.epg.now", { channel: "Example Two HD" })).toContain("Crime series");
    expect(asked).toContain(
      "GET /api/epg/events/grid?mode=now&limit=1000&channel=Example%20Two%20HD",
    );
  });

  it("searches the guide and encodes the input", async () => {
    expect(await run("tvheadend.epg.search", { title: "Mountain film" })).toBe(
      "1 programme in the guide (UTC), 3 in all:\n- Example One HD: 2026-12-14 20:15–22:15 Mountain film\n",
    );
    expect(await run("tvheadend.epg.search", { title: "a&mode=now/../x", limit: 5 })).toBe(
      "Nothing in the guide fits.",
    );
    expect(asked).toContain(
      "GET /api/epg/events/grid?limit=5&sort=start&dir=ASC&title=a%26mode%3Dnow%2F..%2Fx",
    );
    expect(await run("tvheadend.epg.search", {})).toBe("Give a title, a channel or both.");
  });

  it("lists recordings by status", async () => {
    expect(await run("tvheadend.recordings.list")).toBe(
      "1 upcoming recording (UTC):\n- 2026-12-14 20:15, Example One HD: Mountain film, Scheduled for recording\n",
    );
    const { text, data } = await call("tvheadend.recordings.list", { status: "finished" });
    expect(text).toContain("Old film, Completed OK, 3.2 GB");
    expect(data).toMatchObject({
      status: "finished",
      recordings: [{ id: "r2", bytes: 3200000000 }],
    });
    expect(await run("tvheadend.recordings.list", { status: "failed" })).toBe(
      "No failed recordings.",
    );
  });

  it("shows tuners with signal and errors, and clients", async () => {
    const { text, data } = await call("tvheadend.tuners.list");
    expect(text).toBe(
      "2 tuners, 1 in use:\n" +
        "- SAT>IP DVB-S2 Tuner #1 (192.0.2.10): Example One HD, 1 subscription, signal 75%, SNR 12.5 dB, 8.5 Mbit/s, errors: 0 uncorrected, 2 continuity, 0 transport\n" +
        "- SAT>IP DVB-S2 Tuner #2 (192.0.2.10): idle\n",
    );
    expect(data).toMatchObject({
      tuners: [
        { signal: { value: 75, unit: "%" }, snr: { value: 12.5, unit: "dB" } },
        { stream: null, signal: null },
      ],
    });
    expect(await run("tvheadend.clients.list")).toBe(
      "1 stream (UTC):\n- Living room TV (family): Example One HD, Running, since 2026-12-13 20:05\n",
    );
  });

  it("gives an overview, also without admin rights", async () => {
    expect(await run("tvheadend.system.info")).toBe(
      "Tvheadend, version 4.3-2512, API 19, reachable.\nRecordings planned: 1.\nRecordings failed: 0.\nTuners: 2, 1 in use.\n",
    );
    admin = false;
    expect(await run("tvheadend.system.info")).not.toContain("Tuners");
    expect(await run("tvheadend.tuners.list")).toBe(
      'TVHeadend refuses this (403). In the access entry of the user, "Change parameters" must include "Rights", otherwise the ticked rights do not count; tuners and clients also need "Admin".',
    );
    admin = true;
  });

  it("only reads, and never shows the password", async () => {
    expect(asked.every((a) => a.startsWith("GET /api/"))).toBe(true);
    expect(answers.join("\n")).not.toContain(PASSWORD);
    expect(answers.join("\n")).not.toContain(Buffer.from(`${USER}:${PASSWORD}`).toString("base64"));
  });

  it("explains a refused login", async () => {
    password = "wrong";
    expect(await run("tvheadend.system.info")).toContain(
      "TVHeadend does not let the package in (401).",
    );
    password = PASSWORD;
  });
});
