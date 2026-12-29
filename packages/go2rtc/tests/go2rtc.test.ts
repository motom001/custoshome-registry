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
 * The go2rtc package in the real runner of @basis-app/packages, against a made-up go2rtc with the paths and answers of
 * version 1.11. Made-up data only. Needs the module: run npm run build:code first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const PASSWORD = "made-up-api-password";
const CAMERA_PASSWORD = "made/up cam:pass";
const CAMERA_ENCODED = "made%2Fup%20cam%3Apass";
const SECRETS = [PASSWORD, CAMERA_PASSWORD, CAMERA_ENCODED, "made-up-query", "made-up-header"];
const COMMAND = "made-up-script.sh";

type Stream = { producers: object[]; consumers: object[] | null };
const h264 = { codec_name: "h264", codec_type: "video", width: 1280, height: 720 };
const start = (): Record<string, Stream> => ({
  garden: {
    producers: [
      {
        id: 1,
        format_name: "rtsp",
        protocol: "rtsp+tcp",
        remote_addr: "192.0.2.20:554",
        url: "rtsp://***@192.0.2.20:554/live",
        sdp: "v=0 made-up-sdp",
        medias: ["video, recvonly, H264", "audio, sendonly, PCMA/8000"],
        receivers: [{ id: 2, codec: h264, bytes: 2_500_000, packets: 900 }],
      },
      { url: "ffmpeg:garden#audio=opus" },
    ],
    consumers: [
      { id: 3, format_name: "preload", medias: ["video, sendonly, ANY"] },
      {
        id: 4,
        format_name: "webrtc",
        protocol: "udp",
        remote_addr: "192.0.2.50:50000",
        user_agent: "Made-up Browser",
        senders: [{ id: 5, codec: "H264", bytes: 1200, packets: 9, drops: 3 }],
      },
    ],
  },
  door: {
    producers: [
      {
        url: "http://192.0.2.21/cgi?user=admin&password=made-up-query#header=X-Key: made-up-header",
      },
    ],
    consumers: null,
  },
  script: { producers: [{ url: `exec:/config/${COMMAND} --login hidden` }], consumers: null },
});

let streams = start();
let preloads: Record<string, { query: string }> = {};
let saving = true;
let speaker = true;
let onvif: object | null = null;
let server: Server;
let base: string;
let asked: string[] = [];
let tools: Map<string, PackageToolHandle>;
let settings: Record<string, string>;
const answers: string[] = [];

const LOG = [
  { level: "info", version: "1.11.0", time: 1798572971666, message: "go2rtc" },
  {
    level: "warn",
    error: "dial tcp 192.0.2.21:80",
    url: "http://192.0.2.21/?pwd=made-up-query",
    time: 1798572972666,
  },
  { level: "error", error: "exec: exit status 1", source: `exec:${COMMAND}`, time: 1798572973666 },
];

beforeAll(async () => {
  server = createServer((req, res) => {
    const url = new URL(req.url ?? "/", "http://go2rtc");
    const q = url.searchParams;
    asked.push(`${req.method} ${req.url}`);
    const json = (body: unknown) => {
      res.writeHead(200, { "content-type": "application/json" });
      res.end(JSON.stringify(body));
    };
    const text = (status: number, body = "") => void res.writeHead(status).end(`${body}\n`);
    const expected = `Basic ${Buffer.from(`admin:${PASSWORD}`).toString("base64")}`;
    if (req.headers.authorization !== expected) return text(401, "Unauthorized");
    const save = () =>
      saving ? text(200) : text(400, "open /config/go2rtc.yaml: read-only file system");
    const src = q.get("src") ?? "";
    const route = `${req.method} ${url.pathname}`;
    if (route === "GET /rtc/api")
      return json({
        config_path: "/config/go2rtc.yaml",
        host: "x",
        rtsp: { listen: ":8554", default_query: "video&audio" },
        version: "1.11.0",
      });
    if (route === "GET /rtc/api/streams") {
      if (!src) return json(streams);
      if (!streams[src]) return text(404);
      if (q.has("video") && src !== "garden")
        return text(500, "streams: dial tcp 192.0.2.21:80: i/o timeout");
      return json(streams[src]);
    }
    if (route === "PUT /rtc/api/streams") {
      if (q.getAll("src").some((s) => s.includes("refused")))
        return text(400, "streams: source not supported");
      streams[q.get("name")!] = {
        producers: q.getAll("src").map((s) => ({ url: s.replace(/:\/\/[^/@]+@/u, "://***@") })),
        consumers: null,
      };
      return save();
    }
    if (route === "DELETE /rtc/api/streams") {
      delete streams[src];
      return save();
    }
    if (route === "GET /rtc/api/preload") return json(preloads);
    if (route === "PUT /rtc/api/preload") {
      if (src === "door") return text(500, "streams: dial tcp");
      preloads[src] = { query: url.search.replace(/^\?src=[^&]*&/u, "") };
      return text(200);
    }
    if (route === "DELETE /rtc/api/preload") {
      delete preloads[src];
      return text(200);
    }
    if (route === "POST /rtc/api/ffmpeg" || route === "POST /rtc/api/streams")
      return speaker ? text(200) : text(500, "can't find consumer");
    if (route === "POST /rtc/api/restart") return text(200);
    if (route === "GET /rtc/api/log")
      return text(200, LOG.map((l) => JSON.stringify(l)).join("\n"));
    if (route === "GET /rtc/api/onvif") return onvif ? json(onvif) : text(404, "no sources");
    text(404, "404 page not found");
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  base = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/go2rtc.wasm`);
  } catch {
    throw new Error("Build the module first: npm run build:code in the registry root");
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
  runner.useSettings(async () => settings);
  await runner.load([
    { id: "go2rtc", name: "go2rtc", version: "0.1.0", module, code: code!, confirmed: [base] },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(() => new Promise<void>((done) => server.close(() => done())));

beforeEach(() => {
  streams = start();
  preloads = { garden: { query: "audio=&video=" } };
  saving = true;
  speaker = true;
  onvif = null;
  asked = [];
  settings = {
    address: `${base}/rtc/`,
    username: "admin",
    password: PASSWORD,
    camera_user: "viewer",
    camera_password: CAMERA_PASSWORD,
  };
});

type Answer = { text: string; failed?: boolean };
const call = async (name: string, input: Record<string, unknown> = {}): Promise<Answer> => {
  const answer = (await tools.get(`go2rtc.${name}`)!.run(input)) as Answer;
  answers.push(answer.text);
  return answer;
};
const run = async (name: string, input: Record<string, unknown> = {}) =>
  (await call(name, input)).text;
const preview = async (name: string, input: Record<string, unknown> = {}) => {
  const answer = await tools.get(`go2rtc.${name}`)!.preview!(input);
  const text = typeof answer === "string" ? answer : (answer as Answer).text;
  answers.push(text);
  return text;
};
const changes = () => asked.filter((a) => !a.startsWith("GET "));
const add = (...sources: string[]) => ({ action: "add", name: "porch", sources });

describe("go2rtc package", () => {
  it("offers five tools that read and four that change something", () => {
    const kinds = [...tools.values()].map((t) => `${t.kind} ${t.name}`).sort();
    expect(kinds).toEqual([
      "read go2rtc.cameras.find",
      "read go2rtc.log.list",
      "read go2rtc.streams.get",
      "read go2rtc.streams.list",
      "read go2rtc.system.info",
      "write go2rtc.app.restart",
      "write go2rtc.streams.change",
      "write go2rtc.streams.keep",
      "write go2rtc.streams.play",
    ]);
  });

  it("gives an overview", async () => {
    expect(await run("system.info")).toBe(
      "go2rtc 1.11.0\nStreams: 3, 1 running, 1 viewer\nKept connected: 1\nRTSP server: :8554\n" +
        "Configuration: /config/go2rtc.yaml\n",
    );
  });

  it("lists streams without passwords, headers and commands", async () => {
    expect(await run("streams.list")).toBe(
      "3 streams:\n" +
        "- garden: running, 1 viewer, kept connected; rtsp://***@192.0.2.20:554/live (+1 more)\n" +
        "- door: idle, no viewers; http://192.0.2.21/cgi?user=admin&password=***#header=***\n" +
        "- script: idle, no viewers; exec:(command not shown)\n",
    );
    expect(await run("streams.list", { active: true })).toContain("1 stream:\n- garden");
    expect(await run("streams.list", { query: "192.0.2.21" })).toContain("1 stream:\n- door");
    expect(await run("streams.list", { query: "made-up-query" })).toBe("No stream fits.");
  });

  it("shows a stream", async () => {
    const text = await run("streams.get", { name: "garden", check: true });
    expect(text).toContain(
      "Stream garden: running, 1 viewer, kept connected\nCheck: the source answers\n",
    );
    expect(text).toContain(
      "- rtsp://***@192.0.2.20:554/live: connected (rtsp, rtsp+tcp, 192.0.2.20:554)\n" +
        "  offers: video, recvonly, H264; audio, sendonly, PCMA/8000 (speaker)\n" +
        "  receives: h264 1280x720 (2.5 MB)\n",
    );
    expect(text).toContain(
      "- webrtc, udp, 192.0.2.50:50000, Made-up Browser\n  gets: H264 (1 kB, 3 packets dropped)\n",
    );
    expect(text).toContain(`Watch in the browser: ${base}/rtc/stream.html?src=garden\n`);
    expect(text).toContain("RTSP: rtsp://127.0.0.1:8554/garden\n");
    expect(text).not.toContain("sdp");
    expect(await run("streams.get", { name: "door", check: true })).toContain(
      "Check: FAILED, no picture and no sound: streams: dial tcp 192.0.2.21:80: i/o timeout\n",
    );
    expect(await call("streams.get", { name: "nobody" })).toMatchObject({ failed: true });
  });

  it("reads the log, newest first", async () => {
    expect(await run("log.list")).toBe(
      "3 lines of the log, newest first:\n" +
        "2026-12-29 19:36:13 UTC error: error=exec: exit status 1 source=exec:(command not shown)\n" +
        "2026-12-29 19:36:12 UTC warn: error=dial tcp 192.0.2.21:80 url=http://192.0.2.21/?pwd=***\n" +
        "2026-12-29 19:36:11 UTC info: go2rtc version=1.11.0\n",
    );
    expect(await run("log.list", { level: "warn", limit: 1 })).toContain("1 line of the log");
    expect(await run("log.list", { query: "nothing like it" })).toBe("No line of the log fits.");
  });

  it("finds cameras", async () => {
    expect(await run("cameras.find")).toContain("found no cameras");
    onvif = {
      sources: [{ name: "192.0.2.30", url: "onvif://user:pass@192.0.2.30", info: "Made-up Cam" }],
    };
    expect(await run("cameras.find")).toBe(
      "1 found:\n- 192.0.2.30 (Made-up Cam): onvif://{user}:{password}@192.0.2.30\n",
    );
    asked = [];
    const real = `onvif://viewer:${CAMERA_ENCODED}@192.168.9.30:8000`;
    onvif = { sources: [{ name: "Cam stream0", url: `${real}?subtype=main` }] };
    expect(await run("cameras.find", { address: "192.168.9.30:8000" })).toBe(
      "1 found:\n- Cam stream0: onvif://{user}:{password}@192.168.9.30:8000?subtype=main\n",
    );
    expect(asked).toEqual([`GET /rtc/api/onvif?src=${encodeURIComponent(real)}`]);
    asked = [];
    for (const address of [
      "192.0.2.30",
      "camera.example.org",
      "192.168.9.30@example.org",
      "192.168.9.30:80/x",
    ])
      expect(await call("cameras.find", { address })).toMatchObject({ failed: true });
    expect(asked).toEqual([]);
  });

  it("adds a stream with the sign-in from the settings", async () => {
    const input = add("rtsp://{user}:{password}@192.168.9.20/live?a=1", "ffmpeg:porch#audio=opus");
    const list =
      "Sources:\n- rtsp://{user}:{password}@192.168.9.20/live?a=1\n- ffmpeg:porch#audio=opus\n";
    expect(await preview("streams.change", input)).toBe(`Would add the stream porch.\n${list}`);
    expect(changes()).toEqual([]);
    expect(await run("streams.change", input)).toContain(`Added the stream porch.\n${list}`);
    expect(changes()).toEqual([
      `PUT /rtc/api/streams?name=porch&src=${encodeURIComponent(
        `rtsp://viewer:${CAMERA_ENCODED}@192.168.9.20/live?a=1`,
      )}&src=${encodeURIComponent("ffmpeg:porch#audio=opus")}`,
    ]);
  });

  it.each([
    "rtsp://{user}:{password}@camera.local/live",
    "rtsp://admin:{password}@10.0.0.5:554/live",
    "tapo://{password}@172.20.0.5",
    "rtsp://{user}:{password}@[fd00::5]/live",
    "http://192.168.9.20/snap.jpg?user={user}&password={password}",
    "ffmpeg:rtsp://{user}:{password}@192.168.9.20/live#video=h264#width=640#hardware",
    "ffmpeg:garden#video=copy#audio=pcma/8000",
    "rtsp://cameras.example.org/public#backchannel=0",
  ])("takes the source %s", async (source) => {
    expect((await call("streams.change", add(source))).failed).toBeUndefined();
    expect(changes()).toHaveLength(1);
  });

  it.each([
    ["a command", `exec:${COMMAND}`],
    ["a command", `echo:${COMMAND}`],
    ["an expression", "expr:1+1"],
    ["a scheme in capitals", `EXEC:${COMMAND}`],
    ["an unknown kind", "wyoming://192.168.9.20"],
    ["a file", "ffmpeg:/etc/passwd"],
    ["a file", "ffmpeg:go2rtc.yaml#video=copy"],
    ["a file", "ffmpeg:file:///etc/passwd"],
    ["a device", "ffmpeg:device?video=0"],
    ["raw FFmpeg options", "ffmpeg:garden#raw=-f"],
    ["another input", "ffmpeg:garden#input=x"],
    ["another output", "ffmpeg:garden#video=/config/x"],
    ["an FFmpeg filter", "ffmpeg:garden#drawtext=textfile=/etc/passwd"],
    ["spaces", "rtsp://192.168.9.20/live -y /config/x"],
    ["quotes", "http://192.168.9.20/'x'"],
    ["a variable of the server", "rtsp://192.168.9.20/${HOME}"],
    ["a written password", "rtsp://admin:written@192.168.9.20/live"],
    ["a written password alone", "tapo://written@192.168.9.20"],
    ["a hidden password", "rtsp://***@192.168.9.20/live"],
    ["a written password in the query", "http://192.168.9.20/?user=a&password=written"],
    ["a header", "http://192.168.9.20/#header=X-Key:written"],
    ["the sign-in for the internet", "rtsp://{user}:{password}@cameras.example.org/live"],
    ["the sign-in for a public address", "rtsp://{user}:{password}@192.0.2.20/live"],
    [
      "the sign-in for a disguised address",
      "rtsp://{user}:{password}@192.168.9.20@example.org/live",
    ],
    ["the sign-in for a number", "rtsp://{user}:{password}@3221225994/live"],
    ["the sign-in for an octal address", "rtsp://{user}:{password}@010.0.0.5/live"],
    ["the password in a public query", "http://example.org/?password={password}"],
    ["the password in a path", "http://example.org/{password}"],
    ["two addresses", "http://192.168.9.20/?u={user}&to=http://example.org"],
    ["no address", "rtsp:live"],
  ])("refuses %s: %s", async (_, source) => {
    const answer = await call("streams.change", add("rtsp://192.168.9.20/ok", source));
    expect(answer.failed).toBe(true);
    expect(answer.text).toMatch(/^Nothing was changed\. Source /u);
    expect(answer.text).not.toContain("written@");
    expect(answer.text).not.toContain("=written");
    expect(changes()).toEqual([]);
  });

  it("wants the sign-in of the cameras in the settings", async () => {
    settings = { ...settings, camera_user: "", camera_password: "" };
    expect(await run("streams.change", add("rtsp://{user}:{password}@192.168.9.20/"))).toContain(
      "{user} needs the user name of the cameras in the settings",
    );
  });

  it("changes a stream and keeps it connected", async () => {
    const input = { action: "update", name: "garden", sources: ["rtsp://192.168.9.20/new"] };
    const text = await preview("streams.change", input);
    expect(text).toBe(
      "Would change the stream garden.\nSources before:\n- rtsp://***@192.0.2.20:554/live\n" +
        "- ffmpeg:garden#audio=opus\nSources after:\n- rtsp://192.168.9.20/new\n" +
        "Right now: 1 viewer; they see the new sources after connecting again.\n",
    );
    expect(changes()).toEqual([]);
    expect((await call("streams.change", input)).failed).toBeUndefined();
    expect(changes()).toEqual([
      "PUT /rtc/api/streams?name=garden&src=rtsp%3A%2F%2F192.168.9.20%2Fnew",
      "PUT /rtc/api/preload?src=garden&audio=&video=",
    ]);
  });

  it("removes a stream together with its preload", async () => {
    const input = { action: "remove", name: "garden" };
    expect(await preview("streams.change", input)).toContain("Would remove the stream garden.\n");
    expect(changes()).toEqual([]);
    expect(await run("streams.change", input)).toContain("Removed the stream garden.\n");
    expect(changes()).toEqual([
      "DELETE /rtc/api/preload?src=garden",
      "DELETE /rtc/api/streams?src=garden",
    ]);
  });

  it("changes nothing that does not fit", async () => {
    const source = ["rtsp://192.168.9.20/"];
    for (const input of [
      { action: "add", name: "garden", sources: source },
      { action: "add", name: "../x", sources: source },
      { action: "add", name: "porch" },
      { action: "update", name: "nobody", sources: source },
      { action: "remove", name: "nobody" },
      { action: "remove", name: "door", sources: source },
    ])
      expect(await call("streams.change", input)).toMatchObject({ failed: true });
    expect(changes()).toEqual([]);
  });

  it("says when go2rtc refuses a source or cannot save", async () => {
    expect(await call("streams.change", add("rtsp://192.168.9.20/refused"))).toEqual({
      text: "go2rtc refused it, nothing was changed: streams: source not supported",
      failed: true,
    });
    saving = false;
    const answer = await call("streams.change", add("rtsp://192.168.9.20/"));
    expect(answer.failed).toBe(true);
    expect(answer.text).toContain(
      "The stream is added, but go2rtc could not write its configuration",
    );
  });

  it("keeps a stream connected and ends it", async () => {
    expect(await run("streams.keep", { name: "garden", on: true })).toContain("nothing to change");
    expect(await call("streams.keep", { name: "door", on: true })).toMatchObject({ failed: true });
    asked = [];
    expect(await preview("streams.keep", { name: "script", on: true })).toContain("Would keep");
    expect(changes()).toEqual([]);
    await run("streams.keep", { name: "script", on: true });
    await run("streams.keep", { name: "garden", on: false });
    expect(changes()).toEqual([
      "PUT /rtc/api/preload?src=script&video&audio",
      "DELETE /rtc/api/preload?src=garden",
    ]);
  });

  it("plays sound on a camera", async () => {
    const speak = { action: "say", name: "garden", text: `It's "dinner" & more` };
    expect(await preview("streams.play", speak)).toBe(
      "Would say on the camera garden: It’s dinner & more",
    );
    expect(changes()).toEqual([]);
    await run("streams.play", speak);
    await run("streams.play", { action: "play", name: "garden", url: "https://example.org/a.mp3" });
    await run("streams.play", { action: "stop", name: "garden" });
    expect(changes()).toEqual([
      `POST /rtc/api/ffmpeg?dst=garden&text=${encodeURIComponent("It’s dinner & more")}`,
      `POST /rtc/api/ffmpeg?dst=garden&file=${encodeURIComponent("https://example.org/a.mp3")}`,
      "POST /rtc/api/streams?dst=garden&src=",
    ]);
    asked = [];
    for (const url of [
      "/etc/passwd",
      "file:///etc/passwd",
      "https://example.org/a#input=x",
      "http://a/ -y b",
    ])
      expect(await call("streams.play", { action: "play", name: "garden", url })).toMatchObject({
        failed: true,
      });
    expect(changes()).toEqual([]);
    speaker = false;
    expect(await run("streams.play", speak)).toContain("no speaker go2rtc can use");
  });

  it("restarts go2rtc", async () => {
    expect(await preview("app.restart")).toContain("Would restart go2rtc.");
    expect(changes()).toEqual([]);
    expect(await run("app.restart")).toContain("go2rtc restarts.");
    expect(changes()).toEqual(["POST /rtc/api/restart"]);
  });

  it("explains what is wrong with the settings", async () => {
    settings = { ...settings, password: "wrong" };
    expect(await run("system.info")).toContain("refuses the user name or password");
    settings = { address: base };
    expect(await run("system.info")).toContain("wants a user name and password");
    settings = {};
    expect(await run("system.info")).toContain("Enter the address");
  });

  it("never showed a password, key, header or command", () => {
    expect(answers.length).toBeGreaterThan(50);
    for (const answer of answers) for (const s of SECRETS) expect(answer).not.toContain(s);
    const read = answers.filter((a) => !a.startsWith("Nothing was changed"));
    for (const answer of read) expect(answer).not.toContain(COMMAND);
  });
});
