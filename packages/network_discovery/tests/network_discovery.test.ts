import { readFileSync } from "node:fs";
import { parse } from "yaml";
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
 * The network_discovery package in the real runner of @basis-app/packages. The package sends nothing itself: it asks
 * CustosHome through `api`, so a made-up API stands in for the gateway here (POST /network/mdns, /network/ssdp) and
 * the test checks what the package asks and how it says the answers. Made-up data only.
 * Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: { "network.listen": "custoshome.right.network.listen" } };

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
    module = readFileSync(`${dir}/code/network_discovery.wasm`);
  } catch {
    throw new Error(
      "Build the module first: WASI_SDK=… bash code/build.sh in packages/network_discovery",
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
      id: "network_discovery",
      name: "Network discovery",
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
  settings = { seconds: 2, ranges: "" };
});

const run = async (name: string, input: Record<string, unknown> = {}) =>
  (await tools.get(name)!.run(input)) as { text: string; data?: unknown };

const SERVICES = {
  seconds: 2,
  services: [
    {
      type: "_hue._tcp",
      name: "Hue Bridge - 1A2B3C",
      hostname: "hue-bridge.local",
      port: 443,
      addresses: ["192.168.1.40"],
      txt: { bridgeid: "001788fffe1a2b3c", modelid: "BSB002" },
      from: "192.168.1.40",
    },
    {
      type: "_ipp._tcp",
      name: "Office Printer",
      hostname: "printer.local",
      port: 631,
      addresses: ["192.168.1.50"],
      txt: { ty: "Example LaserJet" },
      from: "192.168.1.50",
    },
    {
      type: "_workstation._tcp",
      name: "",
      hostname: null,
      port: null,
      addresses: [],
      txt: {},
      from: "",
    },
  ],
};
const DEVICES = {
  seconds: 2,
  target: "ssdp:all",
  devices: [
    {
      st: "urn:ses-com:device:SatIPServer:1",
      usn: "uuid:00000000-0000-4000-8000-000000000003::urn:ses-com:device:SatIPServer:1",
      location: "http://192.168.1.60:8080/desc.xml",
      server: "Linux/3.x UPnP/1.1 Example/1.0",
      from: "192.168.1.60",
      deviceType: "urn:ses-com:device:SatIPServer:1",
      friendlyName: "Example SAT>IP",
      manufacturer: "Example",
      modelName: "8100",
    },
    {
      st: "upnp:rootdevice",
      usn: "uuid:00000000-0000-4000-8000-000000000001::upnp:rootdevice",
      location: "http://192.168.1.1:49000/igddesc.xml",
      server: "Example Router UPnP/1.0",
      from: "192.168.1.1",
      deviceType: "urn:dslforum-org:device:InternetGatewayDevice:1",
    },
  ],
};

beforeEach(() => {
  reply = (r) =>
    r.path === "/network/mdns" ? { status: 200, body: SERVICES } : { status: 200, body: DEVICES };
});

describe("network_discovery package", () => {
  it("offers three tools, all read-only, and needs only the right network.listen", () => {
    expect([...tools.keys()].sort()).toEqual([
      "network_discovery.discovery.findings",
      "network_discovery.mdns.list",
      "network_discovery.ssdp.list",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
    expect(rights).toEqual(["network.listen"]);
  });

  it("lists mDNS services by type, with plain words for known types", async () => {
    const a = await run("network_discovery.mdns.list");
    expect(asked).toEqual([{ method: "POST", path: "/network/mdns", body: { seconds: 2 } }]);
    expect(a.text).toBe(
      "mDNS, 2 s: 2 services of 3 types.\n" +
        "_hue._tcp (Hue bridge):\n" +
        "  Hue Bridge - 1A2B3C at 192.168.1.40:443 (hue-bridge.local); bridgeid=001788fffe1a2b3c, modelid=BSB002\n" +
        "_ipp._tcp (printer (IPP)):\n" +
        "  Office Printer at 192.168.1.50:631 (printer.local); ty=Example LaserJet\n" +
        "_workstation._tcp (computer):\n" +
        "  (no instance named)\n",
    );
    const only = await run("network_discovery.mdns.list", { type: "_ipp._tcp", seconds: 5 });
    expect(asked.at(-1)!.body).toEqual({ seconds: 5 });
    expect(only.text.split("\n")[0]).toBe("mDNS, 5 s: 1 service of 1 type.");
  });

  it("lists SSDP answers by address, with what the description says", async () => {
    const a = await run("network_discovery.ssdp.list", { target: "upnp:rootdevice" });
    expect(asked[0]!.body).toEqual({ seconds: 2, target: "upnp:rootdevice" });
    expect(a.text).toBe(
      "SSDP, 2 s: 2 answers.\n" +
        "192.168.1.60:\n" +
        '  urn:ses-com:device:SatIPServer:1, "Example SAT>IP", Example 8100\n' +
        "192.168.1.1:\n" +
        "  upnp:rootdevice, device urn:dslforum-org:device:InternetGatewayDevice:1, server Example Router UPnP/1.0\n",
    );
  });

  it("says when nothing answers, and why that may be", async () => {
    reply = (r) => ({
      status: 200,
      body: r.path === "/network/mdns" ? { services: [] } : { devices: [] },
    });
    expect((await run("network_discovery.mdns.list")).text).toContain("network_mode: host");
    expect((await run("network_discovery.ssdp.list")).text).toContain("network_mode: host");
  });

  it("gives findings that match the signs of the packages", async () => {
    const a = await run("network_discovery.discovery.findings");
    expect(asked.map((r) => r.path)).toEqual(["/network/mdns", "/network/ssdp"]);
    const findings = (a.data as { findings: Array<Record<string, unknown>> }).findings;
    expect(findings).toEqual([
      {
        type: "mdns",
        value: "_hue._tcp",
        host: "192.168.1.40",
        port: 443,
        source: "mDNS Hue Bridge - 1A2B3C",
      },
      {
        type: "mdns",
        value: "_ipp._tcp",
        host: "192.168.1.50",
        port: 631,
        source: "mDNS Office Printer",
      },
      {
        type: "ssdp",
        value: "urn:ses-com:device:SatIPServer:1",
        host: "192.168.1.60",
        port: 8080,
        source: "SSDP Example SAT>IP",
      },
      {
        type: "ssdp",
        value: "urn:dslforum-org:device:InternetGatewayDevice:1",
        host: "192.168.1.1",
        port: 49000,
        source: "SSDP Example Router UPnP/1.0",
      },
    ]);
    expect(a.text).toBe("4 findings: 2 mDNS services, 2 SSDP answers.");
    // Each finding has a sign in the package that should be suggested for it.
    const signs = (p: string) =>
      (
        parse(readFileSync(`${dir}/../${p}/contents/discovery.yaml`, "utf8")) as { key: string }[]
      ).map((s) => s.key);
    expect(signs("hue")).toContain("mdns:_hue._tcp");
    expect(signs("printer")).toContain("mdns:_ipp._tcp");
    expect(signs("xoro_satip")).toContain("ssdp:urn:ses-com:device:SatIPServer:1");
    expect(signs("fritzbox")).toContain("ssdp:urn:dslforum-org:device:InternetGatewayDevice:1");
  });

  it("explains a missing right and a CustosHome without the network search", async () => {
    reply = () => ({ status: 403, body: { error: "right network.listen missing" } });
    expect((await run("network_discovery.mdns.list")).text).toContain(
      'confirms the right "network.listen"',
    );
    expect((await run("network_discovery.discovery.findings")).text).toContain(
      'confirms the right "network.listen"',
    );
    reply = () => ({ status: 404, body: {} });
    expect((await run("network_discovery.ssdp.list")).text).toContain(
      "does not offer the network search yet",
    );
    reply = () => ({
      status: 429,
      body: { error: "another search is running, try again shortly" },
    });
    expect((await run("network_discovery.mdns.list")).text).toBe(
      "Not now: another search is running, try again shortly.",
    );
  });
});
