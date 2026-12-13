import { execFileSync } from "node:child_process";
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import type { AddressInfo } from "node:net";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { type Server, type TLSSocket, createServer } from "node:tls";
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
 * The google_cast package in the real runner of @basis-app/packages, against two made-up Cast devices that speak
 * the Cast protocol (length-prefixed protobuf over TLS) with a self-signed certificate made by openssl for the
 * test. Made-up data only. Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };

const NS = {
  connection: "urn:x-cast:com.google.cast.tp.connection",
  receiver: "urn:x-cast:com.google.cast.receiver",
  media: "urn:x-cast:com.google.cast.media",
};

/* ---- CastMessage, by hand ---- */

interface CastMessage {
  source: string;
  destination: string;
  namespace: string;
  payload: string;
}

const varint = (n: number) => {
  const out: number[] = [];
  do {
    let b = n & 0x7f;
    n >>>= 7;
    if (n) b |= 0x80;
    out.push(b);
  } while (n);
  return Buffer.from(out);
};
const str = (field: number, s: string) => {
  const b = Buffer.from(s);
  return Buffer.concat([varint((field << 3) | 2), varint(b.length), b]);
};
function encode(m: CastMessage): Buffer {
  const body = Buffer.concat([
    Buffer.from([0x08, 0x00]),
    str(2, m.source),
    str(3, m.destination),
    str(4, m.namespace),
    Buffer.from([0x28, 0x00]),
    str(6, m.payload),
  ]);
  const head = Buffer.alloc(4);
  head.writeUInt32BE(body.length);
  return Buffer.concat([head, body]);
}
function decode(all: Buffer): CastMessage[] {
  const out: CastMessage[] = [];
  let at = 0;
  while (at + 4 <= all.length) {
    const len = all.readUInt32BE(at);
    const m = all.subarray(at + 4, at + 4 + len);
    at += 4 + len;
    const fields: Record<number, string> = {};
    let i = 0;
    const read = () => {
      let v = 0;
      let shift = 0;
      for (;;) {
        const b = m[i++]!;
        v |= (b & 0x7f) << shift;
        if (!(b & 0x80)) return v;
        shift += 7;
      }
    };
    while (i < m.length) {
      const key = read();
      if ((key & 7) === 0) read();
      else {
        const n = read();
        fields[key >> 3] = m.subarray(i, i + n).toString();
        i += n;
      }
    }
    out.push({
      source: fields[2] ?? "",
      destination: fields[3] ?? "",
      namespace: fields[4] ?? "",
      payload: fields[6] ?? "",
    });
  }
  return out;
}

/* ---- Two made-up Cast devices ---- */

const TV = {
  status: {
    applications: [
      {
        appId: "233637DE",
        displayName: "YouTube",
        statusText: "YouTube",
        sessionId: "made-up-session",
        transportId: "made-up-transport",
        isIdleScreen: false,
        namespaces: [{ name: NS.media }, { name: "urn:x-cast:com.google.youtube.mdx" }],
      },
    ],
    volume: { level: 0.35, muted: false, controlType: "attenuation" },
    isActiveInput: true,
    isStandBy: false,
  },
};
const TV_MEDIA = [
  {
    mediaSessionId: 1,
    playerState: "PLAYING",
    currentTime: 754.2,
    media: {
      duration: 3725,
      metadata: { metadataType: 2, title: "A Made-up Episode", seriesTitle: "Demo House Stories" },
    },
  },
];
const KITCHEN = {
  status: {
    applications: [
      {
        appId: "E8C28D3C",
        displayName: "Backdrop",
        isIdleScreen: true,
        transportId: "idle",
        namespaces: [],
      },
    ],
    volume: { level: 1, muted: true },
    isStandBy: true,
  },
};

function selfSigned(where: string) {
  const key = join(where, "cast.key");
  const cert = join(where, "cast.crt");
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
      "/CN=made-up-cast-device",
    ]),
    { stdio: "ignore" },
  );
  return { key: readFileSync(key), cert: readFileSync(cert) };
}

const seen: CastMessage[] = [];

function castDevice(
  tls: { key: Buffer; cert: Buffer },
  receiver: object,
  media: object[] | null,
): Server {
  return createServer(tls, (socket: TLSSocket) => {
    socket.on("error", () => {});
    socket.on("data", (d: Buffer) => {
      for (const m of decode(d)) {
        seen.push(m);
        const p = JSON.parse(m.payload) as { type: string; requestId?: number };
        const reply = (namespace: string, payload: object) =>
          socket.write(
            encode({
              source: m.destination,
              destination: m.source,
              namespace,
              payload: JSON.stringify(payload),
            }),
          );
        if (m.namespace === NS.receiver && p.type === "GET_STATUS") {
          reply(NS.connection, { type: "PING" }); // something else in between, as real devices do
          reply(NS.receiver, { type: "RECEIVER_STATUS", requestId: p.requestId, ...receiver });
        }
        if (m.namespace === NS.media && p.type === "GET_STATUS" && media)
          reply(NS.media, { type: "MEDIA_STATUS", requestId: p.requestId, status: media });
      }
    });
  });
}

let where: string;
let tv: Server;
let kitchen: Server;
let tools: Map<string, PackageToolHandle>;
let settings: Record<string, Record<string, string>>;
const answers: string[] = [];

const listen = async (s: Server) => {
  await new Promise<void>((done) => s.listen(0, "127.0.0.1", done));
  return `https://127.0.0.1:${(s.address() as AddressInfo).port}`;
};

beforeAll(async () => {
  where = mkdtempSync(join(tmpdir(), "cast-test-"));
  const tls = selfSigned(where);
  tv = castDevice(tls, TV, TV_MEDIA);
  kitchen = castDevice(tls, KITCHEN, null);
  const tvAddress = await listen(tv);
  const kitchenAddress = await listen(kitchen);
  // A third address where nothing listens: a device that is fully off.
  const offAddress = "https://127.0.0.1:9";
  // One instance per device (ADR 0004 of basis-app), each with its own address.
  settings = {
    default: { address: tvAddress },
    kitchen: { address: kitchenAddress },
    hall: { address: offAddress },
  };

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/google_cast.wasm`);
  } catch {
    throw new Error(
      "Build the module first: WASI_SDK=… bash code/build.sh in packages/google_cast",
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
  runner.useSettings(async (_id, instance) => settings[instance ?? "default"] ?? {});
  await runner.load([
    {
      id: "google_cast",
      name: "Google Cast",
      version: "0.1.0",
      module,
      code: code!,
      instances: [
        { id: "default", name: "Living room TV", confirmed: [tvAddress] },
        { id: "kitchen", name: "Kitchen Chromecast", confirmed: [kitchenAddress] },
        { id: "hall", name: "Hall TV", confirmed: [offAddress] },
      ],
    },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(async () => {
  await new Promise<void>((done) => tv.close(() => done()));
  await new Promise<void>((done) => kitchen.close(() => done()));
  rmSync(where, { recursive: true, force: true });
});

const call = async (name: string, input: Record<string, unknown> = {}) => {
  const result = await tools.get(name)!.run(input);
  answers.push(JSON.stringify(result));
  return result as { text: string; data?: unknown };
};

describe("google_cast package", () => {
  it("offers three tools, all read-only, each for one of the devices", () => {
    expect([...tools.keys()].sort()).toEqual([
      "google_cast.devices.get",
      "google_cast.devices.list",
      "google_cast.system.info",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
    expect(tools.get("google_cast.devices.get")!.inputSchema).toMatchObject({
      properties: { instance: { enum: ["default", "kitchen", "hall"] } },
      required: ["instance"],
    });
  });

  it("lists the device of an instance with app, media, volume and standby", async () => {
    const { text, data } = await call("google_cast.devices.list", { instance: "default" });
    expect(text).toContain(
      "Living room TV: YouTube, playing: A Made-up Episode, Demo House Stories; volume 35 %.",
    );
    const devices = (data as { devices: Array<Record<string, unknown>> }).devices;
    expect(devices).toEqual([
      {
        id: "google_cast:default",
        name: "Living room TV",
        room: null,
        kind: "video_player",
        reachable: true,
        values: {
          on_off: { value: true },
          level: { value: 35, unit: "%" },
          app: { value: "YouTube" },
          playback_state: { value: "playing" },
        },
        other: { muted: { value: false }, active_input: { value: true } },
      },
    ]);
    const kitchen = await call("google_cast.devices.list", { instance: "kitchen" });
    expect(kitchen.text).toContain("Kitchen Chromecast: in standby; volume 100 %, muted.");
    expect(kitchen.text).not.toContain("Living room TV");
    expect((kitchen.data as { devices: unknown[] }).devices[0]).toMatchObject({
      id: "google_cast:kitchen",
      values: { on_off: { value: false }, app: { value: null } },
      other: { muted: { value: true } },
    });
    const hall = await call("google_cast.devices.list", { instance: "hall" });
    expect(hall.text).toContain("Hall TV: not reachable");
    expect((hall.data as { devices: unknown[] }).devices[0]).toMatchObject({
      id: "google_cast:hall",
      reachable: false,
      values: {},
    });
  });

  it("shows the device in full", async () => {
    const { text, data } = await call("google_cast.devices.get", { instance: "default" });
    expect(text).toContain("Position 12:34 of 1:02:05.");
    expect(text).toContain("Active input of the TV: yes.");
    expect(data).toMatchObject({
      other: {
        title: { value: "A Made-up Episode" },
        series: { value: "Demo House Stories" },
        position: { value: 754, unit: "s" },
        duration: { value: 3725, unit: "s" },
      },
    });
  });

  it("needs the instance when there are several", async () => {
    await expect(tools.get("google_cast.devices.get")!.run({})).rejects.toThrow(/instance/);
  });

  it("says whether the device answers", async () => {
    const tv = await call("google_cast.system.info", { instance: "default" });
    expect(tv.text).toContain("Living room TV answers.");
    expect(tv.data).toEqual({ system: "Google Cast", name: "Living room TV", reachable: true });
    const hall = await call("google_cast.system.info", { instance: "hall" });
    expect(hall.data).toEqual({ system: "Google Cast", name: "Hall TV", reachable: false });
  });

  it("only asks for status: CONNECT and GET_STATUS, nothing that changes the device", () => {
    const types = new Set(seen.map((m) => `${m.namespace} ${JSON.parse(m.payload).type}`));
    expect([...types].sort()).toEqual(
      [`${NS.media} GET_STATUS`, `${NS.connection} CONNECT`, `${NS.receiver} GET_STATUS`].sort(),
    );
    expect(
      seen
        .filter((m) => m.namespace === NS.media)
        .every((m) => m.destination === "made-up-transport"),
    ).toBe(true);
  });

  it("asks for an address of the right form", async () => {
    const before = settings.kitchen;
    settings.kitchen = { address: "http://127.0.0.1:8008" };
    const { text } = await call("google_cast.devices.list", { instance: "kitchen" });
    expect(text).toContain(
      "The address of Kitchen Chromecast is not of the form https://<IP address>:8009",
    );
    settings.kitchen = before!;
  });
});
