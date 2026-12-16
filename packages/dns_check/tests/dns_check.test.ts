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
 * The dns_check package in the real runner of @basis-app/packages. The package sends no DNS packet itself: it asks
 * CustosHome through `api`, so a made-up API stands in for the gateway here (POST /network/dns, /network/dns/compare,
 * /network/adblock) and the test checks what the package asks and how it says the answers. Made-up data only.
 * Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: { "network.dns": "custoshome.right.network.dns" } };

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
    module = readFileSync(`${dir}/code/dns_check.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/dns_check");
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
    { id: "dns_check", name: "DNS check", version: "0.1.0", module, code: code!, confirmed: [] },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});

beforeEach(() => {
  asked.length = 0;
  settings = { servers: "192.168.1.2\n192.168.1.1", ranges: "" };
});

const run = async (name: string, input: Record<string, unknown> = {}) =>
  (await tools.get(name)!.run(input)) as { text: string; data?: unknown };

const record = (name: string, type: string, data: string, ttl = 300) => ({ name, type, ttl, data });

describe("dns_check package", () => {
  it("offers three tools, all read-only, and needs only the right network.dns", () => {
    expect([...tools.keys()].sort()).toEqual([
      "dns_check.adblock.test",
      "dns_check.dns.compare",
      "dns_check.dns.query",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
    expect(rights).toEqual(["network.dns"]);
  });

  it("looks up a name at the first server of the settings", async () => {
    reply = () => ({
      status: 200,
      body: {
        server: "192.168.1.2",
        transport: "udp",
        name: "nas.home.example",
        rcode: "NOERROR",
        authenticated: false,
        truncated: false,
        answers: [record("nas.home.example", "A", "192.168.1.10")],
        ms: 3,
      },
    });
    const a = await run("dns_check.dns.query", { name: "nas.home.example" });
    expect(asked).toEqual([
      {
        method: "POST",
        path: "/network/dns",
        body: { name: "nas.home.example", type: "A", server: "192.168.1.2", transport: "udp" },
      },
    ]);
    expect(a.text).toBe(
      "nas.home.example A at 192.168.1.2 (UDP): NOERROR, 1 record, 3 ms.\n" +
        "  nas.home.example A 192.168.1.10 (TTL 300)\n",
    );
    expect(a.data).toMatchObject({ rcode: "NOERROR" });
  });

  it("asks DNS over HTTPS for an https:// server and passes type and port", async () => {
    reply = () => ({
      status: 200,
      body: {
        rcode: "NOERROR",
        authenticated: true,
        answers: [record("home.example", "MX", "10 mail.home.example")],
        ms: 20,
      },
    });
    const a = await run("dns_check.dns.query", {
      name: "home.example",
      type: "MX",
      server: "https://dns.home.example/dns-query",
      port: 8443,
    });
    expect(asked[0]!.body).toEqual({
      name: "home.example",
      type: "MX",
      server: "https://dns.home.example/dns-query",
      transport: "doh",
      port: 8443,
    });
    expect(a.text).toContain(
      "(DNS over HTTPS): NOERROR, 1 record, 20 ms, DNSSEC checked by the server.",
    );
  });

  it("chooses the transport by the scheme and says how CustosHome understood a web page address", async () => {
    reply = () => ({
      status: 200,
      body: {
        server: "192.168.1.2",
        transport: "udp",
        note: "http://192.168.1.2:8085 is the address of a web page; asked 192.168.1.2 on the DNS port instead",
        name: "nas.home.example",
        rcode: "NOERROR",
        answers: [record("nas.home.example", "A", "192.168.1.10")],
        ms: 3,
      },
    });
    settings = { ...settings, servers: "http://192.168.1.2:8085" };
    const a = await run("dns_check.dns.query", { name: "nas.home.example" });
    expect((asked[0]!.body as { transport: string }).transport).toBe("udp");
    expect(a.text.split("\n")[0]).toBe(
      "Note: http://192.168.1.2:8085 is the address of a web page; asked 192.168.1.2 on the DNS port instead.",
    );
    asked.length = 0;
    await run("dns_check.dns.query", {
      name: "nas.home.example",
      server: "tls://dns.home.example",
    });
    expect((asked[0]!.body as { transport: string }).transport).toBe("dot");
  });

  it("asks for a server when none is given or set", async () => {
    settings = {};
    reply = () => ({ status: 500, body: {} });
    const a = await run("dns_check.dns.query", { name: "x.home.example" });
    expect(asked).toEqual([]);
    expect(a.text).toContain("Which DNS server should be asked?");
  });

  it("compares the servers of the settings and says when they differ", async () => {
    reply = () => ({
      status: 200,
      body: {
        name: "nas.home.example",
        type: "A",
        results: [
          {
            server: "192.168.1.2",
            transport: "udp",
            rcode: "NOERROR",
            answers: [record("nas.home.example", "A", "192.168.1.10")],
            ms: 2,
          },
          { server: "192.168.1.1", transport: "udp", rcode: "NXDOMAIN", answers: [], ms: 5 },
        ],
      },
    });
    const a = await run("dns_check.dns.compare", { name: "nas.home.example" });
    expect(asked[0]!.body).toEqual({
      name: "nas.home.example",
      type: "A",
      servers: [
        { server: "192.168.1.2", transport: "udp" },
        { server: "192.168.1.1", transport: "udp" },
      ],
    });
    expect(a.text).toBe(
      "nas.home.example A at 2 servers: the answers differ.\n" +
        "  192.168.1.2 (UDP): NOERROR, A 192.168.1.10, 2 ms\n" +
        "  192.168.1.1 (UDP): NXDOMAIN, no records, 5 ms\n",
    );
  });

  it("says when servers agree, whatever the order of their records", async () => {
    const two = [record("x", "A", "192.168.1.10"), record("x", "A", "192.168.1.11")];
    reply = () => ({
      status: 200,
      body: {
        results: [
          { server: "192.168.1.2", transport: "udp", rcode: "NOERROR", answers: two, ms: 1 },
          {
            server: "192.168.1.3",
            transport: "dot",
            rcode: "NOERROR",
            answers: [...two].reverse(),
            ms: 9,
          },
        ],
      },
    });
    const a = await run("dns_check.dns.compare", {
      name: "x",
      servers: [{ server: "192.168.1.2" }, { server: "192.168.1.3", transport: "dot" }],
    });
    expect(a.text.split("\n")[0]).toBe("x A at 2 servers: all give the same answer.");
    expect(a.text).toContain("192.168.1.3 (DNS over TLS)");
  });

  it("tests ad blocking and names what got through", async () => {
    reply = () => ({
      status: 200,
      body: {
        server: "192.168.1.2",
        transport: "udp",
        blocked: 2,
        of: 3,
        results: [
          { name: "ads.example", rcode: "NOERROR", blocked: "0.0.0.0", answers: [] },
          { name: "tracker.example", rcode: "NXDOMAIN", blocked: "NXDOMAIN", answers: [] },
          {
            name: "pixel.example",
            rcode: "NOERROR",
            blocked: null,
            answers: [record("pixel.example", "A", "203.0.113.7")],
          },
        ],
      },
    });
    const a = await run("dns_check.adblock.test", {
      domains: ["ads.example", "tracker.example", "pixel.example"],
    });
    expect(asked[0]).toEqual({
      method: "POST",
      path: "/network/adblock",
      body: {
        server: "192.168.1.2",
        transport: "udp",
        domains: ["ads.example", "tracker.example", "pixel.example"],
      },
    });
    expect(a.text).toBe(
      "Ad blocking at 192.168.1.2 (UDP): 2 of 3 test domains blocked.\n" +
        "  ads.example: blocked (0.0.0.0)\n" +
        "  tracker.example: blocked (NXDOMAIN)\n" +
        "  pixel.example: not blocked (A 203.0.113.7)\n",
    );
  });

  it("explains a server outside the fence, a missing right and an old CustosHome", async () => {
    reply = () => ({
      status: 403,
      body: {
        error: "server outside the allowed ranges",
        server: "198.51.100.53",
        reason: "outside",
        ranges: ["192.168.1.0/24"],
      },
    });
    let a = await run("dns_check.dns.query", { name: "x", server: "198.51.100.53" });
    expect(a.text).toBe(
      "198.51.100.53 is outside the allowed ranges. Allowed are private ranges: 192.168.1.0/24. An admin can " +
        'allow more ranges or name the server in the settings of the package ("Allowed ranges", "DNS servers").',
    );
    reply = () => ({ status: 403, body: { error: "right network.dns missing" } });
    a = await run("dns_check.dns.query", { name: "x" });
    expect(a.text).toContain('confirms the right "network.dns"');
    reply = () => ({ status: 404, body: {} });
    a = await run("dns_check.adblock.test");
    expect(a.text).toContain("does not offer DNS checks yet");
    reply = () => ({ status: 429, body: { error: "too many lookups, at most 60 a minute" } });
    a = await run("dns_check.dns.query", { name: "x" });
    expect(a.text).toBe(
      "Too many lookups: too many lookups, at most 60 a minute. Try again in a minute.",
    );
  });
});
