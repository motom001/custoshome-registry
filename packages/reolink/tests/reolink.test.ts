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
import { afterAll, beforeAll, beforeEach, describe, expect, it } from "vitest";

/**
 * The reolink package in the real runner of @basis-app/packages, against a made-up Reolink camera or NVR that answers
 * /cgi-bin/api.cgi like the real one (token login, a JSON array of commands per POST). Made-up data only. Needs the
 * module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const USER = "custos";
const PASSWORD = 'made-up-pässword:"42"';
const TOKEN = "a1b2c3d4e5f6";

type Cmd = { cmd: string; action?: number; param?: Record<string, unknown> };
type Answer = { cmd: string; code: number; value?: unknown; error?: unknown };

let nvr = false;
let rtspEnable = 1;
let level = "guest";
let password = PASSWORD;
const asked: { url: string; cmds: Cmd[] }[] = [];
const sessions = { open: 0, logins: 0, logouts: 0 };

const time = (h: number, m: number, s: number) => ({
  year: 2026,
  mon: 12,
  day: 13,
  hour: h,
  min: m,
  sec: s,
});
const FILES = [
  {
    // motion only: the example from the ReolinkLinux wiki
    name: "Mp4Record/2026-12-13/RecM01_20261213_075939_080140_6D28808_1A468F9.mp4",
    StartTime: time(7, 59, 39),
    EndTime: time(8, 1, 40),
    size: "27554041",
    type: "main",
  },
  {
    name: "Mp4Record/2026-12-13/RecM02_20261213_145918_150032_6D28C08_32F1DF.mp4",
    StartTime: time(14, 59, 18),
    EndTime: time(15, 0, 32),
    size: 3338719,
    type: "main",
  },
  {
    name: "Mp4Record/2026-12-13/RecS07_20261213_171146_171238_0_6D28908000_21E67C.mp4",
    StartTime: time(17, 11, 46),
    EndTime: time(17, 12, 38),
    size: "2221692",
    type: "main",
  },
];

function answer(c: Cmd): Answer {
  const ok = (value: unknown): Answer => ({ cmd: c.cmd, code: 0, value });
  const channel = (c.param?.channel as number | undefined) ?? 0;
  switch (c.cmd) {
    case "GetDevInfo":
      return ok({
        DevInfo: nvr
          ? {
              model: "RLN8-410",
              name: "NVR",
              type: "NVR",
              exactType: "NVR",
              hardVer: "H3MB18",
              firmVer: "v3.3.0.282_23081500",
              channelNum: 8,
              diskNum: 1,
              serial: "00000000000000",
            }
          : {
              model: "RLC-810A",
              name: "Front door",
              type: "IPC",
              exactType: "IPC",
              hardVer: "IPC_523128M8MP",
              firmVer: "v3.1.0.2368_23062700",
              channelNum: 1,
              diskNum: 1,
              serial: "00000000000000",
            },
      });
    case "GetChannelstatus":
      return nvr
        ? ok({
            count: 2,
            status: [
              { channel: 0, name: "Garden", online: 1, typeInfo: "RLC-520A", uid: "" },
              { channel: 1, name: "Garage", online: 0, typeInfo: "E1 Outdoor", uid: "" },
            ],
          })
        : { cmd: c.cmd, code: 1, error: { detail: "not support", rspCode: -9 } };
    case "GetTime":
      return ok({ Time: { ...time(17, 20, 5), timeZone: -3600 } });
    case "GetNetPort":
      return ok({
        NetPort: {
          httpEnable: 1,
          httpPort: 80,
          httpsEnable: 1,
          httpsPort: 443,
          rtspEnable,
          rtspPort: 554,
          rtmpEnable: 0,
          rtmpPort: 1935,
          onvifEnable: 1,
          onvifPort: 8000,
        },
      });
    case "GetHddInfo":
      return ok({
        HddInfo: [{ capacity: 61440, format: 1, mount: 1, number: 0, size: 15360, storageType: 2 }],
      });
    case "GetUser":
      return ok({
        User: [
          { userName: "admin", level: "admin" },
          { userName: USER, level },
        ],
      });
    case "GetMdState":
      return ok({ channel, state: channel === 0 ? 1 : 0 });
    case "GetAiState":
      return ok({
        channel,
        people: { alarm_state: 1, support: 1 },
        vehicle: { alarm_state: 0, support: 1 },
        dog_cat: { alarm_state: 0, support: 1 },
        face: { alarm_state: 0, support: 0 },
      });
    case "GetEnc":
      return ok({
        Enc: {
          channel,
          audio: 1,
          mainStream: {
            size: "3840*2160",
            vType: "h265",
            frameRate: 25,
            bitRate: 6144,
          },
          subStream: { size: "640*360", vType: "h264", frameRate: 15, bitRate: 256 },
        },
      });
    case "GetRecV20":
      return ok({ Rec: { channel, enable: 1, overwrite: 1, saveDay: 0 } });
    case "Search": {
      const search = c.param?.Search as { StartTime: { day: number } };
      return ok({
        SearchResult: {
          channel,
          Status: [{ year: 2026, mon: 12, table: "1100000000001100000000000000000" }],
          File: search.StartTime.day === 13 ? FILES : undefined,
        },
      });
    }
    default:
      return { cmd: c.cmd, code: 1, error: { detail: "not support", rspCode: -9 } };
  }
}

let server: Server;
let base: string;
let tools: Map<string, PackageToolHandle>;
const answers: string[] = [];

beforeAll(async () => {
  server = createServer((req, res) => {
    let raw = "";
    req.on("data", (d: Buffer) => (raw += d.toString("utf8")));
    req.on("end", () => {
      const url = new URL(req.url ?? "/", "http://reolink");
      if (url.pathname !== "/cgi-bin/api.cgi") return void res.writeHead(404).end();
      if (req.method !== "POST") return void res.writeHead(405).end();
      const cmds = JSON.parse(raw) as Cmd[];
      asked.push({ url: req.url ?? "", cmds });
      res.setHeader("content-type", "application/json");
      if (url.searchParams.get("cmd") !== cmds[0]?.cmd) return void res.end("[]");
      if (cmds[0].cmd === "Login") {
        const user = cmds[0].param?.User as { userName: string; password: string };
        if (user.userName !== USER || user.password !== PASSWORD)
          return void res.end(
            JSON.stringify([
              { cmd: "Login", code: 1, error: { detail: "login failed", rspCode: -7 } },
            ]),
          );
        sessions.open++;
        sessions.logins++;
        return void res.end(
          JSON.stringify([
            { cmd: "Login", code: 0, value: { Token: { leaseTime: 3600, name: TOKEN } } },
          ]),
        );
      }
      if (url.searchParams.get("token") !== TOKEN)
        return void res.end(
          JSON.stringify(
            cmds.map((c) => ({
              cmd: c.cmd,
              code: 1,
              error: { detail: "please login first", rspCode: -6 },
            })),
          ),
        );
      if (cmds[0].cmd === "Logout") {
        sessions.open--;
        sessions.logouts++;
        return void res.end(JSON.stringify([{ cmd: "Logout", code: 0, value: { rspCode: 200 } }]));
      }
      res.end(JSON.stringify(cmds.map(answer)));
    });
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  base = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/reolink.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/reolink");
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
  runner.useSettings(async () => ({ address: `${base}/`, username: USER, password }));
  await runner.load([
    {
      id: "reolink",
      name: "Reolink cameras",
      version: "0.1.0",
      module,
      code: code!,
      confirmed: [base],
    },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(() => new Promise<void>((done) => server.close(() => done())));
beforeEach(() => {
  nvr = false;
  rtspEnable = 1;
  level = "guest";
  password = PASSWORD;
});

const run = async (name: string, input: Record<string, unknown> = {}) => {
  const result = await tools.get(name)!.run(input);
  answers.push(JSON.stringify(result));
  return (result as { text: string }).text;
};

describe("reolink package", () => {
  it("offers six tools, all read-only", () => {
    expect([...tools.keys()].sort()).toEqual([
      "reolink.channels.list",
      "reolink.detection.state",
      "reolink.device.info",
      "reolink.recordings.list",
      "reolink.storage.info",
      "reolink.streams.list",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
  });

  it("gives an overview of a camera", async () => {
    const text = await run("reolink.device.info");
    expect(text).toBe(
      'Reolink RLC-810A camera "Front door", hardware IPC_523128M8MP, firmware v3.1.0.2368_23062700.\n' +
        "1 channel, 1 storage.\n" +
        "Time on the device: 2026-12-13 17:20:05.\n" +
        "Ports on: HTTP 80, HTTPS 443, RTSP 554, ONVIF 8000; off: RTMP.\n",
    );
    expect(text).not.toContain("serial");
  });

  it("warns when the user is an admin", async () => {
    level = "admin";
    expect(await run("reolink.device.info")).toContain(
      'Note: the user of this package is an admin of the device. A user with the level "guest" is enough and safer.\n',
    );
  });

  it("lists the channels of an NVR", async () => {
    nvr = true;
    expect(await run("reolink.channels.list")).toBe(
      '2 channels:\n- 0 "Garden", RLC-520A, online\n- 1 "Garage", E1 Outdoor, offline\n',
    );
    expect(await run("reolink.device.info")).toContain(
      'Reolink RLN8-410 NVR "NVR", hardware H3MB18, firmware v3.3.0.282_23081500.\n2 channels (1 online), 1 storage.\n',
    );
  });

  it("reads motion and AI detection right now", async () => {
    expect(await run("reolink.detection.state")).toBe(
      'Detection right now:\n- channel 0 "Front door": motion yes; AI: person yes, vehicle no, animal no\n',
    );
    nvr = true;
    // only online channels unless one is asked for
    expect(await run("reolink.detection.state")).toBe(
      'Detection right now:\n- channel 0 "Garden": motion yes; AI: person yes, vehicle no, animal no\n',
    );
    expect(await run("reolink.detection.state", { channel: 1 })).toContain(
      '- channel 1 "Garage": motion no;',
    );
    expect(await run("reolink.detection.state", { channel: 5 })).toBe(
      "This device has no channel 5. Channels: 0, 1.",
    );
  });

  it("lists the recordings of today with their triggers", async () => {
    const text = await run("reolink.recordings.list");
    expect(text).toBe(
      'Recordings of channel 0 "Front door" on 2026-12-13 (main stream): 3. Triggered by person 1, vehicle 1, motion 3.\n' +
        "- 17:11:46–17:12:38 (52 s), vehicle and motion, 2.2 MB\n" +
        "- 14:59:18–15:00:32 (1 min 14 s), person and motion, 3.3 MB\n" +
        "- 07:59:39–08:01:40 (2 min 1 s), motion, 27.6 MB\n" +
        "Days with recordings in 2026-12: 1, 2, 13, 14.\n",
    );
    const search = asked.at(-2)!.cmds[0];
    expect(search.cmd).toBe("Search");
    expect(search.param).toEqual({
      Search: {
        channel: 0,
        onlyStatus: 0,
        streamType: "main",
        StartTime: { year: 2026, mon: 12, day: 13, hour: 0, min: 0, sec: 0 },
        EndTime: { year: 2026, mon: 12, day: 13, hour: 23, min: 59, sec: 59 },
      },
    });
    expect(await run("reolink.recordings.list", { date: "2026-12-12", limit: 1 })).toBe(
      'Recordings of channel 0 "Front door" on 2026-12-12 (main stream): none.\n' +
        "Days with recordings in 2026-12: 1, 2, 13, 14.\n",
    );
    expect(await run("reolink.recordings.list", { limit: 1 })).toContain(
      "The newest 1:\n- 17:11:46–17:12:38 (52 s), vehicle and motion, 2.2 MB\nDays",
    );
  });

  it("reads storage and recording", async () => {
    expect(await run("reolink.storage.info")).toBe(
      "1 storage:\n- SD card 0: 60.0 GB, 15.0 GB free (75% used)\n" +
        'Recording:\n- channel 0 "Front door": on, overwrites the oldest when full\n',
    );
  });

  it("lists stream addresses and a go2rtc block without credentials", async () => {
    const host = new URL(base).hostname;
    const text = await run("reolink.streams.list");
    expect(text).toContain(
      '- channel 0 "Front door"\n  main: 3840*2160 h265, 25 fps, 6144 kbit/s\n  sub: 640*360 h264, 15 fps, 256 kbit/s\n',
    );
    expect(text).toContain(
      `  RTSP: rtsp://<user>:<password>@${host}:554/h265Preview_01_main and …/h264Preview_01_sub\n`,
    );
    expect(text).toContain("RTMP (and so FLV) is off on the device.\n");
    expect(text).toContain(
      `streams:\n  front_door:\n    - rtsp://<user>:<password>@${host}:554/h265Preview_01_main\n` +
        `  front_door_sub:\n    - rtsp://<user>:<password>@${host}:554/h264Preview_01_sub\n`,
    );
    expect(text).toContain("use the sub stream for WebRTC");
    rtspEnable = 0;
    expect(await run("reolink.streams.list")).toContain(
      "RTSP is off on the device: switch it on under Network > Advanced > Port settings.\n",
    );
  });

  it("signs out after every call and only sends reading commands", () => {
    expect(sessions.logins).toBeGreaterThan(10);
    expect(sessions.logouts).toBe(sessions.logins);
    expect(sessions.open).toBe(0);
    const reading = /^(Get[A-Za-z0-9]+|Search|Login|Logout)$/;
    expect(asked.flatMap((a) => a.cmds.map((c) => c.cmd)).every((c) => reading.test(c))).toBe(true);
    expect(asked.every((a) => a.cmds[0].cmd === "Login" || a.url.includes(`token=${TOKEN}`))).toBe(
      true,
    );
  });

  it("never shows the password or the token", () => {
    const all = answers.join("\n");
    expect(all).not.toContain("pässword");
    expect(all).not.toContain(TOKEN);
  });

  it("explains a wrong password", async () => {
    password = "wrong";
    const before = sessions.logins;
    expect(await run("reolink.device.info")).toBe(
      "The Reolink device does not accept the user name or password. Check them under Settings of the package.",
    );
    expect(sessions.logins).toBe(before);
  });
});
