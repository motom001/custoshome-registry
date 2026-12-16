import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import {
  type ApiRequest,
  PackageRunner,
  type PackageToolHandle,
  memoryLogger,
  memoryStore,
  parseManifestText,
  readCode,
} from "@basis-app/packages";
import { beforeAll, beforeEach, describe, expect, it } from "vitest";

/**
 * The network_scan package in the real runner of @basis-app/packages. The package sends nothing itself: it asks
 * CustosHome through `api`, so a made-up API stands in for the gateway here (POST /network/ping, /network/ports,
 * /network/http) and the test checks what the package asks and how it says the answers. Made-up data only.
 * Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: { "network.scan": "custoshome.right.network.scan" } };

type Answer = { status: number; body: unknown };
let reply: (r: ApiRequest) => Answer;
const asked: ApiRequest[] = [];
let settings: Record<string, string> = {};
let tools: Map<string, PackageToolHandle>;
let rights: readonly string[] = [];

beforeAll(async () => {
  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/network_scan.wasm`);
  } catch {
    throw new Error(
      "Build the module first: WASI_SDK=… bash code/build.sh in packages/network_scan",
    );
  }
  const runner = new PackageRunner({
    app,
    accounts: {
      ensure: async (p, r) => {
        rights = r;
        return { id: `svc-${p.id}` };
      },
      remove: async () => {},
      paused: async () => false,
      call: async (_account, request) => {
        asked.push(request);
        const a = reply(request);
        return { status: a.status, body: new TextEncoder().encode(JSON.stringify(a.body)) };
      },
    },
    store: memoryStore(),
    logger: memoryLogger(),
    limits: { seconds: 10 },
  });
  runner.useSettings(async () => settings);
  await runner.load([
    {
      id: "network_scan",
      name: "Network scan",
      version: "0.1.0",
      module,
      code: code!,
      confirmed: [],
    },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});

beforeEach(() => {
  asked.length = 0;
  settings = { ranges: "192.168.1.0/24" };
});

const run = async (name: string, input: Record<string, unknown> = {}) =>
  (await tools.get(name)!.run(input)) as { text: string; data?: unknown };

describe("network_scan package", () => {
  it("offers three tools, all read-only, and needs only the right network.scan", () => {
    expect([...tools.keys()].sort()).toEqual([
      "network_scan.hosts.ping",
      "network_scan.http.identify",
      "network_scan.ports.check",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
    expect(rights).toEqual(["network.scan"]);
  });

  it("knocks on the allowed ranges when no targets are named", async () => {
    reply = () => ({
      status: 200,
      body: {
        targets: "192.168.1.0/24",
        ports: [80, 443, 22, 445, 8080],
        checked: 254,
        up: [
          { address: "192.168.1.1", up: true, how: "open 443", ms: 3 },
          { address: "192.168.1.30", up: true, how: "refused 80", ms: 2 },
        ],
        ms: 4120,
      },
    });
    const a = await run("network_scan.hosts.ping");
    expect(asked).toEqual([
      { method: "POST", path: "/network/ping", body: { targets: "192.168.1.0/24" } },
    ]);
    expect(a.text).toBe(
      "2 of 254 addresses answered (4120 ms).\n" +
        "  192.168.1.1: open 443, 3 ms\n" +
        "  192.168.1.30: refused 80, 2 ms\n" +
        "This is a TCP knock, not ICMP: a host that drops every connection stays unseen.\n",
    );
    await run("network_scan.hosts.ping", { targets: "192.168.1.10-20", ports: [22, 80] });
    expect(asked.at(-1)!.body).toEqual({ targets: "192.168.1.10-20", ports: [22, 80] });
  });

  it("sorts the ports of a host into open, closed and silent", async () => {
    reply = () => ({
      status: 200,
      body: {
        host: "nas.home.example",
        address: "192.168.1.30",
        checked: 4,
        ports: [
          { port: 22, state: "open", ms: 1 },
          { port: 80, state: "closed", ms: 1 },
          { port: 443, state: "open", ms: 2 },
          { port: 3389, state: "filtered", ms: 1500 },
        ],
        ms: 1502,
      },
    });
    const a = await run("network_scan.ports.check", {
      host: "nas.home.example",
      ports: [22, 80, 443, 3389],
    });
    expect(asked[0]!.body).toEqual({ host: "nas.home.example", ports: [22, 80, 443, 3389] });
    expect(a.text).toBe(
      "nas.home.example (192.168.1.30): 4 ports checked in 1502 ms.\n" +
        "Open (2): 22, 443.\n" +
        "Closed (1): 80.\n" +
        "No answer or unreachable (1): 3389.\n",
    );
  });

  it("names title, server and redirect of a web page", async () => {
    reply = () => ({
      status: 200,
      body: {
        host: "router.home.example",
        address: "192.168.1.1",
        port: 443,
        status: 302,
        title: "Example Router",
        server: "Example-Router",
        location: "/login",
        poweredBy: null,
        tls: true,
        ms: 40,
      },
    });
    const a = await run("network_scan.http.identify", { host: "router.home.example", tls: true });
    expect(asked[0]!.body).toEqual({ host: "router.home.example", tls: true });
    expect(a.text).toBe(
      'https://router.home.example:443: status 302, title "Example Router", server Example-Router, redirects to /login.',
    );
  });

  it("explains targets outside the fence, a missing right and an old CustosHome", async () => {
    reply = () => ({
      status: 403,
      body: {
        error: "outside the allowed ranges",
        outside: ["10.0.0.1"],
        ranges: ["192.168.1.0/24"],
      },
    });
    expect((await run("network_scan.hosts.ping", { targets: "10.0.0.1" })).text).toBe(
      "This lies outside the allowed ranges. Outside: 10.0.0.1. Allowed are private ranges: 192.168.1.0/24. An " +
        'admin can allow more private ranges in the settings of the package ("Allowed ranges").',
    );
    reply = () => ({ status: 403, body: { error: "right network.scan missing" } });
    expect((await run("network_scan.ports.check", { host: "x" })).text).toContain(
      'confirms the right "network.scan"',
    );
    reply = () => ({ status: 404, body: {} });
    expect((await run("network_scan.http.identify", { host: "x" })).text).toContain(
      "does not offer the network scan yet",
    );
    reply = () => ({ status: 400, body: { error: "targets not valid" } });
    expect((await run("network_scan.hosts.ping", { targets: "10.0.0.0/8" })).text).toBe(
      "Not a valid question: targets not valid.",
    );
  });
});
