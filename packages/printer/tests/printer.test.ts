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
 * The printer package in the real runner of @basis-app/packages, against two made-up printers that speak IPP
 * (RFC 8010) over HTTP. Made-up data only. Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const USER = "made-up-user";
const PASSWORD = "made-up-password-123";

// ---- A little IPP, enough for the made-up printers ----

type Val = string | number | boolean | Date;
type Attrs = Record<string, { tag: number; values: Val[] }>;

const T = {
  int: 0x21,
  bool: 0x22,
  enum: 0x23,
  date: 0x31,
  text: 0x41,
  name: 0x42,
  kw: 0x44,
  uri: 0x45,
};

function encodeValue(tag: number, v: Val): Buffer {
  if (tag === T.int || tag === T.enum) {
    const b = Buffer.alloc(4);
    b.writeInt32BE(v as number);
    return b;
  }
  if (tag === T.bool) return Buffer.from([v ? 1 : 0]);
  if (tag === T.date) {
    // Local time two hours ahead of UTC, to check the package turns it into UTC.
    const d = new Date((v as Date).getTime() + 2 * 3600_000);
    return Buffer.from([
      d.getUTCFullYear() >> 8,
      d.getUTCFullYear() & 0xff,
      d.getUTCMonth() + 1,
      d.getUTCDate(),
      d.getUTCHours(),
      d.getUTCMinutes(),
      d.getUTCSeconds(),
      0,
      "+".charCodeAt(0),
      2,
      0,
    ]);
  }
  return Buffer.from(String(v), "utf8");
}

function encode(status: number, groups: [number, Attrs][]): Buffer {
  const parts: Buffer[] = [Buffer.from([2, 0, status >> 8, status & 0xff, 0, 0, 0, 1])];
  const attr = (tag: number, name: string, value: Buffer) => {
    const h = Buffer.alloc(3);
    h[0] = tag;
    h.writeUInt16BE(Buffer.byteLength(name), 1);
    const l = Buffer.alloc(2);
    l.writeUInt16BE(value.length);
    parts.push(h, Buffer.from(name), l, value);
  };
  for (const [group, attrs] of groups) {
    parts.push(Buffer.from([group]));
    for (const [name, a] of Object.entries(attrs))
      a.values.forEach((v, i) => attr(a.tag, i ? "" : name, encodeValue(a.tag, v)));
    if (group === 0x04) {
      // A collection the package did not ask for: it must skip it whole.
      attr(0x34, "media-col-ready", Buffer.alloc(0));
      attr(0x4a, "", Buffer.from("media-size"));
      attr(0x34, "", Buffer.alloc(0));
      attr(0x4a, "", Buffer.from("x-dimension"));
      attr(T.int, "", encodeValue(T.int, 21000));
      attr(0x37, "", Buffer.alloc(0));
      attr(0x37, "", Buffer.alloc(0));
    }
  }
  parts.push(Buffer.from([3]));
  return Buffer.concat(parts);
}

interface Request {
  op: number;
  attrs: Record<string, string[]>;
}

function decode(b: Buffer): Request {
  const op = b.readUInt16BE(2);
  // A Map, not an object: names come off the wire, and one such as __proto__ must stay a plain name.
  const attrs = new Map<string, string[]>();
  let i = 8;
  let last = "";
  while (i < b.length) {
    const tag = b[i++];
    if (tag === 3) break;
    if (tag < 0x10) continue;
    const nl = b.readUInt16BE(i);
    const name = b.subarray(i + 2, i + 2 + nl).toString();
    i += 2 + nl;
    const vl = b.readUInt16BE(i);
    const v = b.subarray(i + 2, i + 2 + vl);
    i += 2 + vl;
    if (name) last = name;
    const value = tag === T.int || tag === T.enum ? String(v.readInt32BE()) : v.toString();
    attrs.set(last, [...(attrs.get(last) ?? []), value]);
  }
  return { op, attrs: Object.fromEntries(attrs) };
}

// ---- The made-up printers ----

const at = new Date("2026-12-13T09:15:00Z");
const LASER: Attrs = {
  "printer-name": { tag: T.name, values: ["Office_Laser"] },
  "printer-info": { tag: T.text, values: ["Office laser"] },
  "printer-make-and-model": { tag: T.text, values: ["Example LaserJet 400"] },
  "printer-location": { tag: T.text, values: ["Study"] },
  "printer-state": { tag: T.enum, values: [5] },
  "printer-state-reasons": {
    tag: T.kw,
    values: ["media-empty-error", "toner-low-warning", "other-report"],
  },
  "printer-state-message": { tag: T.text, values: ["Load paper in tray 2"] },
  "printer-is-accepting-jobs": { tag: T.bool, values: [true] },
  "queued-job-count": { tag: T.int, values: [2] },
  "printer-up-time": { tag: T.int, values: [86400] },
  "marker-names": { tag: T.name, values: ["Black Toner", "Drum"] },
  "marker-colors": { tag: T.name, values: ["#000000", "none"] },
  "marker-types": { tag: T.kw, values: ["toner", "opc"] },
  "marker-levels": { tag: T.int, values: [8, 70] },
  "marker-low-levels": { tag: T.int, values: [10, 5] },
  "marker-high-levels": { tag: T.int, values: [100, 100] },
};
const INKJET: Attrs = {
  "printer-name": { tag: T.name, values: ["Inkjet"] },
  "printer-make-and-model": { tag: T.text, values: ["Example InkTank 7"] },
  "printer-state": { tag: T.enum, values: [3] },
  "printer-state-reasons": { tag: T.kw, values: ["none"] },
  "printer-is-accepting-jobs": { tag: T.bool, values: [true] },
  "queued-job-count": { tag: T.int, values: [0] },
  "marker-names": { tag: T.name, values: ["Cyan", "Magenta", "Yellow", "Black"] },
  "marker-colors": { tag: T.name, values: ["#00FFFF", "#FF00FF", "#FFFF00", "#000000"] },
  "marker-types": {
    tag: T.kw,
    values: ["ink-cartridge", "ink-cartridge", "ink-cartridge", "ink-cartridge"],
  },
  "marker-levels": { tag: T.int, values: [55, 40, -3, 255] },
  "marker-high-levels": { tag: T.int, values: [100, 100, 100, 255] },
};
const JOBS: Attrs[] = [
  {
    "job-id": { tag: T.int, values: [41] },
    "job-name": { tag: T.name, values: ["Shopping list"] },
    "job-state": { tag: T.enum, values: [6] },
    "job-originating-user-name": { tag: T.name, values: ["anna"] },
    "date-time-at-creation": { tag: T.date, values: [at] },
    "job-k-octets": { tag: T.int, values: [120] },
    "job-impressions-completed": { tag: T.int, values: [0] },
  },
  {
    "job-id": { tag: T.int, values: [42] },
    "job-name": { tag: T.name, values: ["Train tickets"] },
    "job-state": { tag: T.enum, values: [3] },
    "job-originating-user-name": { tag: T.name, values: ["ben"] },
    "date-time-at-creation": { tag: T.date, values: [new Date(at.getTime() + 60_000)] },
  },
];

let server: Server;
let origin: string;
const asked: string[] = [];
const ops = new Set<number>();
let tools: Map<string, PackageToolHandle>;
let settings: Record<string, Record<string, string>> = {};
const answers: string[] = [];

beforeAll(async () => {
  server = createServer((req, res) => {
    const chunks: Buffer[] = [];
    req.on("data", (c: Buffer) => chunks.push(c));
    req.on("end", () => {
      asked.push(`${req.method} ${req.url} ${req.headers["content-type"]}`);
      if (req.method !== "POST" || req.headers["content-type"] !== "application/ipp")
        return void res.writeHead(400).end();
      const ipp = decode(Buffer.concat(chunks));
      ops.add(ipp.op);
      const send = (b: Buffer) => {
        res.setHeader("content-type", "application/ipp");
        res.end(b);
      };
      const op = { 0x01: { "attributes-charset": { tag: 0x47, values: ["utf-8"] } } as Attrs };
      if (req.url === "/ipp/print") {
        expect(ipp.attrs["printer-uri"]).toEqual([`ipp://${origin.slice(7)}/ipp/print`]);
        if (ipp.op === 0x0b)
          return send(
            encode(0, [
              [0x01, op[0x01]],
              [0x04, LASER],
            ]),
          );
        if (ipp.op === 0x0a) {
          expect(ipp.attrs.limit).toEqual(["20"]);
          const jobs = ipp.attrs["which-jobs"]?.[0] === "completed" ? [] : JOBS;
          return send(
            encode(0, [[0x01, op[0x01]], ...jobs.map((j) => [0x02, j] as [number, Attrs])]),
          );
        }
      }
      if (req.url === "/printers/Inkjet") {
        if (ipp.op === 0x0b)
          return send(
            encode(0, [
              [0x01, op[0x01]],
              [0x04, INKJET],
            ]),
          );
        if (ipp.op === 0x0a) {
          const basic = `Basic ${Buffer.from(`${USER}:${PASSWORD}`).toString("base64")}`;
          // CUPS answers a missing sign-in with HTTP 401.
          if (req.headers.authorization !== basic) return void res.writeHead(401).end();
          return send(encode(0, [[0x01, op[0x01]]]));
        }
      }
      res.writeHead(404).end();
    });
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  origin = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;
  // One instance per printer (ADR 0004 of basis-app), each with its own address and sign-in.
  settings = {
    default: { address: origin },
    inkjet: { address: `${origin}/printers/Inkjet` },
    attic: { address: `${origin}/ipp/missing` },
  };

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/printer.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/printer");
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
  runner.useSettings(async (_id, instance) => settings[instance ?? "default"] ?? {});
  await runner.load([
    {
      id: "printer",
      name: "Printers",
      version: "0.1.0",
      module,
      code: code!,
      instances: [
        { id: "default", name: "Office", confirmed: [origin] },
        { id: "inkjet", name: "Inkjet in the study", confirmed: [origin] },
        { id: "attic", name: "Attic printer", confirmed: [origin] },
      ],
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

describe("printer package", () => {
  it("offers three tools, all read-only, each for one of the printers", () => {
    expect([...tools.keys()].sort()).toEqual([
      "printer.jobs.list",
      "printer.status.get",
      "printer.supplies.list",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
    expect(tools.get("printer.status.get")!.inputSchema).toMatchObject({
      properties: { instance: { enum: ["default", "inkjet", "attic"] } },
      required: ["instance"],
    });
  });

  it("shows the state of a printer with its reasons in plain words", async () => {
    const { text, data } = await call("printer.status.get", { instance: "default" });
    expect(text).toBe(
      "Office laser (Example LaserJet 400), Study: stopped, 2 jobs waiting.\n" +
        "Message: Load paper in tray 2\n" +
        "Reasons: out of paper (error), toner low (warning)\n" +
        "Supplies: Black Toner 8% (low), Drum 70%\n",
    );
    expect(data).toMatchObject({
      printers: [
        {
          printer: "default",
          name: "Office laser",
          state: "stopped",
          accepting: true,
          queued: 2,
          reasons: [
            { reason: "media-empty", severity: "error", words: "out of paper" },
            { reason: "toner-low", severity: "warning", words: "toner low" },
          ],
          supplies: [
            {
              name: "Black Toner",
              type: "toner",
              color: "#000000",
              level: 8,
              unit: "%",
              low: true,
            },
            { name: "Drum", type: "opc", level: 70, low: false },
          ],
        },
      ],
    });
    expect(await run("printer.status.get", { instance: "inkjet" })).toBe(
      "Inkjet (Example InkTank 7): idle, 0 jobs waiting.\n" +
        "Supplies: Cyan 55%, Magenta 40%, Yellow some left, Black 100%\n",
    );
  });

  it("needs the printer when there are several", async () => {
    await expect(tools.get("printer.status.get")!.run({})).rejects.toThrow(/instance/);
  });

  it("lists the supplies with level and whether they are low", async () => {
    expect(await run("printer.supplies.list", { instance: "default" })).toBe(
      "Office laser:\n- Black Toner 8% (low)\n- Drum 70%\n",
    );
    const { data } = await call("printer.supplies.list", { instance: "inkjet" });
    expect(data).toEqual({
      printers: [
        {
          printer: "inkjet",
          name: "Inkjet",
          supplies: [
            {
              name: "Cyan",
              type: "ink-cartridge",
              color: "#00FFFF",
              level: 55,
              unit: "%",
              low: false,
              known: true,
            },
            {
              name: "Magenta",
              type: "ink-cartridge",
              color: "#FF00FF",
              level: 40,
              unit: "%",
              low: false,
              known: true,
            },
            {
              name: "Yellow",
              type: "ink-cartridge",
              color: "#FFFF00",
              level: null,
              unit: "%",
              low: false,
              known: "some left",
            },
            {
              name: "Black",
              type: "ink-cartridge",
              color: "#000000",
              level: 100,
              unit: "%",
              low: false,
              known: true,
            },
          ],
        },
      ],
    });
  });

  it("lists the jobs in the queue, with times in UTC", async () => {
    const { text, data } = await call("printer.jobs.list", { instance: "default" });
    expect(text).toBe(
      "Office laser: 2 waiting jobs:\n" +
        "- #41 Shopping list: stopped, by anna, sent 2026-12-13T09:15\n" +
        "- #42 Train tickets: pending, by ben, sent 2026-12-13T09:16\n",
    );
    expect(data).toMatchObject({
      which: "not-completed",
      printers: [
        {
          printer: "default",
          jobs: [
            {
              id: 41,
              name: "Shopping list",
              state: "stopped",
              created: "2026-12-13T09:15:00Z",
              size_kb: 120,
            },
            { id: 42, state: "pending", size_kb: null },
          ],
        },
      ],
    });
    expect(await run("printer.jobs.list", { instance: "default", completed: true })).toBe(
      "Office laser: no completed jobs.\n",
    );
  });

  it("explains a queue that needs a sign-in, and signs in with that printer's settings", async () => {
    expect(await run("printer.jobs.list", { instance: "inkjet" })).toBe(
      "Inkjet: the queue cannot be read, the printer asks for a user name and password (401); set them in the settings of this printer.\n",
    );
    settings.inkjet = { ...settings.inkjet!, user: USER, password: PASSWORD };
    expect(await run("printer.jobs.list", { instance: "inkjet" })).toBe(
      "Inkjet: no waiting jobs.\n",
    );
  });

  it("says when a printer cannot be read, by the name of its instance", async () => {
    const { text, data } = await call("printer.status.get", { instance: "attic" });
    expect(text).toBe(
      "Attic printer has no IPP printer at this path (404); for many printers it is /ipp/print.\n",
    );
    expect(data).toEqual({
      printers: [{ printer: "attic", name: "Attic printer", reachable: false }],
    });
  });

  it("only reads, and never shows the password", async () => {
    expect([...ops].sort()).toEqual([0x0a, 0x0b]);
    expect(asked.every((a) => a.startsWith("POST /") && a.endsWith(" application/ipp"))).toBe(true);
    expect(answers.join("\n")).not.toContain(PASSWORD);
  });

  it("asks for the address when it is missing", async () => {
    const before = settings.attic;
    settings.attic = {};
    expect(await run("printer.status.get", { instance: "attic" })).toBe(
      "The address of the printer is missing in its settings.",
    );
    settings.attic = before!;
  });
});
