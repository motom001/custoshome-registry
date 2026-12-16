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
 * The tls_check package in the real runner of @basis-app/packages. The package opens no connection itself: it asks
 * CustosHome through `api`, so a made-up API stands in for the gateway here (POST /network/tls) and the test checks
 * what the package asks and how it says the answers. Made-up data only.
 * Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: { "network.tls": "custoshome.right.network.tls" } };

type Answer = { status: number; body: unknown };
let reply: (r: ApiRequest) => Answer;
const asked: ApiRequest[] = [];
let settings: Record<string, unknown> = {};
let tools: Map<string, PackageToolHandle>;
let rights: readonly string[] = [];

beforeAll(async () => {
  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/tls_check.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/tls_check");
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
      id: "tls_check",
      name: "Certificate check",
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
  settings = {
    hosts: "nas.home.example:5001\nsmtp://mail.home.example:587\n[fd00::5]:8443",
    ranges: "",
  };
});

const run = async (name: string, input: Record<string, unknown> = {}) =>
  (await tools.get(name)!.run(input)) as { text: string; data?: unknown };

const cert = (host: string, over: Record<string, unknown> = {}) => ({
  host,
  port: 443,
  protocol: "https",
  address: "192.168.1.5",
  trusted: true,
  trustError: null,
  nameFits: true,
  names: [host],
  validFrom: "2026-10-01T00:00:00.000Z",
  validTo: "2027-03-01T00:00:00.000Z",
  daysLeft: 76,
  tlsVersion: "TLSv1.3",
  cipher: "TLS_AES_256_GCM_SHA384",
  chain: [
    {
      subject: host,
      issuer: "Example Home CA",
      validFrom: "2026-10-01T00:00:00.000Z",
      validTo: "2027-03-01T00:00:00.000Z",
      fingerprint256: "AA:BB",
    },
  ],
  ms: 12,
  ...over,
});

describe("tls_check package", () => {
  it("offers two tools, both read-only, and needs only the right network.tls", () => {
    expect([...tools.keys()].sort()).toEqual([
      "tls_check.certificate.check",
      "tls_check.certificates.check",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
    expect(rights).toEqual(["network.tls"]);
  });

  it("checks one certificate and reads protocol and port from the host", async () => {
    reply = () => ({
      status: 200,
      body: cert("mail.home.example", { port: 587, protocol: "submission" }),
    });
    const a = await run("tls_check.certificate.check", {
      host: "submission://mail.home.example:587",
    });
    expect(asked).toEqual([
      {
        method: "POST",
        path: "/network/tls",
        body: { host: "mail.home.example", protocol: "submission", port: 587 },
      },
    ]);
    expect(a.text).toBe(
      "mail.home.example:587 (submission): fine, valid for 76 more days (until 2027-03-01).\n" +
        "Names: mail.home.example.\n" +
        "Valid from 2026-10-01 to 2027-03-01. TLSv1.3, TLS_AES_256_GCM_SHA384. 12 ms.\n" +
        "Chain: mail.home.example, issued by Example Home CA, until 2027-03-01\n",
    );
    expect(a.data).toMatchObject({ trusted: true });
  });

  it("says why a certificate is not trusted and when it does not fit", async () => {
    reply = () => ({
      status: 200,
      body: cert("192.168.1.5", {
        trusted: false,
        trustError: "DEPTH_ZERO_SELF_SIGNED_CERT",
        nameFits: false,
        daysLeft: -3,
        names: ["nas.home.example"],
      }),
    });
    const a = await run("tls_check.certificate.check", { host: "192.168.1.5", port: 5001 });
    expect(asked[0]!.body).toEqual({ host: "192.168.1.5", port: 5001 });
    expect(a.text.split("\n")[0]).toBe(
      "192.168.1.5:443 (https): PROBLEM, ended 3 days ago (until 2027-03-01), not for this name, self-signed.",
    );
  });

  it("checks the hosts of the settings and sorts problems first", async () => {
    settings = { ...settings, warn_days: 30 };
    reply = (r) => {
      const host = (r.body as { host: string }).host;
      if (host === "nas.home.example") return { status: 200, body: cert(host, { port: 5001 }) };
      if (host === "mail.home.example")
        return { status: 200, body: cert(host, { port: 587, protocol: "smtp", daysLeft: 9 }) };
      return { status: 502, body: { error: "connect ECONNREFUSED" } };
    };
    const a = await run("tls_check.certificates.check");
    expect(asked.map((r) => r.body)).toEqual([
      { host: "nas.home.example", port: 5001 },
      { host: "mail.home.example", protocol: "smtp", port: 587 },
      { host: "fd00::5", port: 8443 },
    ]);
    expect(a.text).toBe(
      "3 services checked: 1 fine, 1 need attention, 0 with a problem, 1 not reachable. Attention means: not " +
        "trusted, or ending within 30 days.\n" +
        "fd00::5: no TLS connection, connect ECONNREFUSED.\n" +
        "  mail.home.example:587 (smtp): attention, valid for 9 more days (until 2027-03-01).\n" +
        "  nas.home.example:5001 (https): fine, valid for 76 more days (until 2027-03-01).\n",
    );
    expect((a.data as { results: unknown[] }).results).toHaveLength(3);
  });

  it("explains a host outside the fence, a missing right and an old CustosHome", async () => {
    reply = () => ({
      status: 403,
      body: { error: "outside the allowed ranges", reason: "outside", ranges: ["192.168.1.0/24"] },
    });
    let a = await run("tls_check.certificate.check", { host: "www.example.org" });
    expect(a.text).toBe(
      "www.example.org is outside the allowed ranges. Allowed are private ranges: 192.168.1.0/24. Behind a " +
        'reverse proxy in the home network, name its address apart (address, or "www.example.org@<address>" in ' +
        "the settings): the host is then sent as SNI. An admin can allow more ranges or name the host in the " +
        'settings of the package ("Allowed ranges", "Hosts"; *.home.example names every host below it).',
    );
    // A range of the setting that was not taken, and where the ranges came from.
    reply = () => ({
      status: 403,
      body: {
        error: "outside the allowed ranges",
        reason: "outside",
        address: "192.168.2.2",
        ranges: ["192.168.1.0/24"],
        from: "own",
        refused: [
          {
            range: "192.168.0.0/8",
            problem: "wider than the private block 192.168.0.0/16",
            meant: "192.168.0.0/16",
          },
        ],
      },
    });
    a = await run("tls_check.certificate.check", {
      host: "nas.home.example",
      address: "192.168.2.2",
    });
    expect(a.text).toContain(
      "Allowed are private ranges: 192.168.1.0/24 (the networks CustosHome is in). Not taken: 192.168.0.0/8, " +
        "wider than the private block 192.168.0.0/16 (did you mean 192.168.0.0/16?).",
    );
    expect(a.text).not.toContain("Behind a reverse proxy");
    reply = () => ({ status: 403, body: { error: "right network.tls missing" } });
    a = await run("tls_check.certificate.check", { host: "nas.home.example" });
    expect(a.text).toContain('confirms the right "network.tls"');
    reply = () => ({ status: 404, body: {} });
    a = await run("tls_check.certificates.check", { hosts: ["a.home.example", "b.home.example"] });
    expect(asked).toHaveLength(4);
    expect(a.text).toContain("does not offer certificate checks yet");
  });

  it("connects to an address apart from the name, from the input and from name@address in the settings", async () => {
    reply = (r) => ({
      status: 200,
      body: cert((r.body as { host: string }).host, { address: "192.168.1.2" }),
    });
    const a = await run("tls_check.certificate.check", {
      host: "nas.home.example",
      address: "192.168.1.2",
    });
    expect(asked[0]!.body).toEqual({ host: "nas.home.example", address: "192.168.1.2" });
    expect(a.text.split("\n")[0]).toBe(
      "nas.home.example:443 (https via 192.168.1.2): fine, valid for 76 more days (until 2027-03-01).",
    );
    asked.length = 0;
    settings = { hosts: "nas.home.example@192.168.1.2\nsmtp://mail.home.example:587@192.168.1.3" };
    await run("tls_check.certificates.check");
    expect(asked.map((r) => r.body)).toEqual([
      { host: "nas.home.example", address: "192.168.1.2" },
      { host: "mail.home.example", address: "192.168.1.3", protocol: "smtp", port: 587 },
    ]);
  });

  it("asks for hosts when none are given or set", async () => {
    settings = {};
    expect((await run("tls_check.certificates.check")).text).toContain(
      "Which services should be checked?",
    );
    expect(asked).toEqual([]);
  });
});
