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
 * The xoro_satip package in the real runner of @basis-app/packages, against a made-up Xoro with the two CGI paths
 * of its web interface. Made-up data only. Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const USER = "admin";
const PASSWORD = "made-up-password-123";
let proxyOn = false;
const authorizations: Array<string | undefined> = [];

const idle = (n: number) => ({
  frontend: {
    name: `frontend ${n}`,
    tt: "Satellite",
    tm: "none",
    ip: "none",
    playing: "no",
    ls: "no",
    ber: "0",
    sq: "0",
    fq: "0.00",
    sr: "0",
    pol: "none",
    rs: "none",
    mod: "none",
    pids: "none",
  },
});
const STATUS = {
  status: "0",
  server_info: {
    fwv: "2.2.21",
    hwv: "1.3",
    sdi: "1",
    sfn: "Example SAT>IP",
    nsf: "8",
    ntf: "0",
    ncf: "0",
    nca: "2",
    top: "60",
    dnt: "2026-12-13 15:58:24",
    cpu: "0.00",
    mem: "34",
    upt: "12 days; 03:10",
    mac: "00:00:5e:00:53:01",
  },
  frontends: [
    {
      frontend: {
        name: "frontend 1",
        tt: "Satellite",
        tm: "unicast",
        ip: "192.0.2.21",
        playing: "yes",
        ls: "yes",
        ber: "12",
        sq: "380",
        fq: "11494.00",
        sr: "22000",
        pol: "h",
        rs: "dvbs2",
        mod: "8psk",
        pids: "0,17,18,5100,5101",
      },
    },
    {
      frontend: {
        ...idle(2).frontend,
        tm: "unicast",
        ip: "192.0.2.22",
        playing: "yes",
        ls: "no",
        fq: "12603.00",
        pol: "h",
        sr: "22000",
        rs: "dvbs",
        mod: "qpsk",
      },
    },
    ...[3, 4, 5, 6, 7, 8].map(idle),
  ],
};

let server: Server;
let xoro: string;
const asked: string[] = [];
let tools: Map<string, PackageToolHandle>;
let settings: Record<string, string> = {};
// Sessions the made-up Xoro handed out; it knows a client only by the cookie, as the real one does.
const sessions = new Set<string>();
let next = 1;
const answers: string[] = [];

beforeAll(async () => {
  server = createServer((req, res) => {
    let body = "";
    req.on("data", (c) => (body += c));
    req.on("end", () => {
      asked.push(`${req.method} ${req.url} ${body}`);
      authorizations.push(req.headers.authorization);
      if (proxyOn)
        return void res
          .writeHead(401, { "www-authenticate": 'Basic realm="Authorization required"' })
          .end();
      if (req.method !== "POST") return void res.writeHead(405).end();
      const form = new URLSearchParams(body);
      if (req.url === "/cgi-bin/login.cgi" && form.get("cmd") === "login") {
        if (form.get("username") === USER && form.get("password") === PASSWORD) {
          const id = `made-up-session-${next++}`;
          sessions.add(id);
          res.setHeader("set-cookie", `SESSIONID=${id}; Path=/; HttpOnly`);
        }
        res.setHeader("content-type", "text/html");
        return void res.end("<html><title>XORO-8100 > Basic Information</title></html>");
      }
      if (req.url === "/cgi-bin/index.cgi" && form.get("cmd") === "basic_info") {
        // Without a login the made-up Xoro answers with its login page, as a guess of what the real one does.
        const id = /SESSIONID=([^;]+)/.exec(req.headers.cookie ?? "")?.[1];
        if (!id || !sessions.has(id))
          return void res.end("<html><form action=/cgi-bin/login.cgi></form></html>");
        res.setHeader("content-type", "text/plain");
        return void res.end(JSON.stringify(STATUS));
      }
      res.writeHead(404).end();
    });
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  xoro = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;
  settings = { address: `${xoro}/`, username: USER, password: PASSWORD };

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/xoro_satip.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/xoro_satip");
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
    {
      id: "xoro_satip",
      name: "Xoro SAT>IP Server",
      version: "0.1.0",
      module,
      code: code!,
      confirmed: [xoro],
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

describe("xoro_satip package", () => {
  it("offers two tools, both read-only", () => {
    expect([...tools.keys()].sort()).toEqual(["xoro_satip.system.info", "xoro_satip.tuners.list"]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
  });

  it("logs in when the status is refused, keeps the session cookie for the call, then gives an overview", async () => {
    expect(await run("xoro_satip.system.info")).toBe(
      'Xoro SAT>IP Server 8100 "Example SAT>IP", firmware 2.2.21, hardware 1.3, reachable.\n' +
        "Tuners: 8, 2 in use. Clients: 2.\nMemory used: 34%.\nRunning for 12 days; 03:10.\n",
    );
    expect(asked.map((a) => a.split(" ").slice(0, 2).join(" "))).toEqual([
      "POST /cgi-bin/index.cgi",
      "POST /cgi-bin/login.cgi",
      "POST /cgi-bin/index.cgi",
    ]);
    expect(asked[1]).toContain(`cmd=login&username=admin&password=made-up-password-123`);
  });

  it("shows the tuners in use, with level and quality as the web interface computes them", async () => {
    const { text, data } = await call("xoro_satip.tuners.list");
    expect(text).toBe(
      "8 tuners, 2 in use:\n" +
        "- Tuner 1: playing for 192.0.2.21 (unicast), 11494 H 22000, dvbs2/8psk, level 7.5 dBm, quality 80%, PIDs 0,17,18,5100,5101\n" +
        "- Tuner 2: playing, no lock for 192.0.2.22 (unicast), 12603 H 22000, dvbs/qpsk, no signal\n",
    );
    expect(data).toMatchObject({
      tuners: [
        {
          number: 1,
          playing: true,
          locked: true,
          frequency_mhz: 11494,
          polarisation: "h",
          symbol_rate: 22000,
          standard: "dvbs2",
          level_dbm: 7.5,
          quality: 80,
        },
        { number: 2, locked: false, level_dbm: null },
        { number: 3, playing: false, client: null, frequency_mhz: null },
        expect.anything(),
        expect.anything(),
        expect.anything(),
        expect.anything(),
        expect.anything(),
      ],
    });
    const all = await run("xoro_satip.tuners.list", { all: true });
    expect(all).toContain("- Tuner 8: idle\n");
  });

  it("posts nothing but the status command and the login, and never shows the password", async () => {
    expect(
      asked.every((a) =>
        / \/cgi-bin\/index\.cgi cmd=basic_info$| \/cgi-bin\/login\.cgi cmd=login&/.test(a),
      ),
    ).toBe(true);
    expect(answers.join("\n")).not.toContain(PASSWORD);
    expect(asked.some((a) => a.includes("gmi"))).toBe(false);
  });

  it("sends no proxy login, even if old settings still hold one, and explains a 401", async () => {
    proxyOn = true;
    settings = {
      ...settings,
      proxy_username: "proxy-user",
      proxy_password: "made-up-proxy-secret",
    };
    const before = asked.length;
    expect(await run("xoro_satip.system.info")).toBe(
      "The address asks for a login the package does not know, usually a proxy in front of the Xoro. Use the local address of the Xoro.",
    );
    expect(asked.length - before).toBe(1);
    expect(authorizations.every((a) => a === undefined)).toBe(true);
    expect(answers.join("\n")).not.toContain("made-up-proxy-secret");
    proxyOn = false;
    const { proxy_username: _u, proxy_password: _p, ...rest } = settings;
    settings = rest;
  });

  it("starts every call without a session", async () => {
    const before = asked.length;
    await run("xoro_satip.system.info");
    expect(asked.slice(before).map((a) => a.split(" ")[1])).toEqual([
      "/cgi-bin/index.cgi",
      "/cgi-bin/login.cgi",
      "/cgi-bin/index.cgi",
    ]);
  });

  it("explains a refused login", async () => {
    settings = { ...settings, password: "wrong" };
    expect(await run("xoro_satip.system.info")).toContain("The Xoro does not hand out its status.");
    settings = { ...settings, username: "" };
    const before = asked.length;
    expect(await run("xoro_satip.system.info")).toContain("The Xoro does not hand out its status.");
    expect(asked.slice(before).every((a) => a.includes("index.cgi"))).toBe(true);
  });
});
