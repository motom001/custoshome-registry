import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import {
  PackageRunner,
  type PackageToolHandle,
  memoryLogger,
  memoryStore,
  parseManifestText,
  readCode,
} from "@basis-app/packages";
import { beforeAll, beforeEach, describe, expect, it } from "vitest";
import { previewText } from "../../../scripts/preview.ts";

/**
 * The netcup package in the real runner of @basis-app/packages, against a made-up netcup with both of its APIs.
 * Made-up data only. Needs the module: run npm run build:code first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const KEY = "k".repeat(64);
const LEGACY = { customer_number: "10001", legacy_api_key: "made-up-legacy", api_password: "pw-7" };
const SECRETS = [KEY, LEGACY.legacy_api_key, LEGACY.api_password, "made-up-session"];

type Json = Record<string, unknown>;
type Entry = { identifier: string; name: string; type: string; rdata: string; ttl: number | null };
type Old = { id: string; hostname: string; type: string; priority: string; destination: string };

const entry = (identifier: string, name: string, type: string, rdata: string, more: Json = {}) => ({
  identifier,
  name,
  type,
  rdata,
  ttl: 300 as number | null,
  immutable: false,
  ...more,
});
const old = (id: string, hostname: string, type: string, destination: string): Old => ({
  id,
  hostname,
  type,
  priority: "0",
  destination,
});

let domains: { id: number; fqdn: string; isDnsManaged: boolean }[];
let records: Entry[];
let zone: Old[];
let changes: Json[];
let actions: string[];
let paths: string[];
let settings: Json;
let special: ((path: string) => Response | "fail" | undefined) | undefined;
let runner: PackageRunner;
let tools: Map<string, PackageToolHandle>;
const answers: string[] = [];

const ok = (result: unknown, meta: unknown = null) =>
  Response.json({ success: true, errors: [], messages: [], meta, result });
const no = (status: number, code: string, message: string) =>
  Response.json({ success: false, errors: [{ code, message }], result: null }, { status });

/** The REST API: lists in pages of at most 50, nextPage stuck at 1. */
function rest(url: URL, init: RequestInit): Response {
  // netcup reads the header only when it is written like this.
  if ((init.headers as Record<string, string>).Authorization !== `Bearer ${KEY}`)
    return no(400, "authenticationError", "Authentication token was not passed.");
  const path = url.pathname.replace("/v1", "");
  const list = (all: unknown[]) => {
    const page = Number(url.searchParams.get("page"));
    const perPage = Number(url.searchParams.get("perPage"));
    if (perPage > 50) return no(400, "validationError", "Entries per page may be a maximum of 50.");
    if (!all.length) return no(404, "resourceDoesNotExist", "nothing");
    return ok(all.slice((page - 1) * perPage, page * perPage), {
      pagination: { page, perPage, nextPage: 1, lastPage: Math.ceil(all.length / perPage) },
    });
  };
  if (path === "/domain") return list(domains);
  if (path === "/domain/7/dns/revision")
    return list([
      ...Array.from({ length: 60 }, (_, i) => ({
        identifier: `old-${i}`,
        createdAt: `2026-11-01T10:00:${String(i).padStart(2, "0")}Z`,
        state: "committed",
      })),
      { identifier: "live", createdAt: "2026-12-10T10:00:00Z", state: "committed" },
      { identifier: "new", createdAt: "2026-12-11T10:00:00Z", state: "draft" },
    ]);
  if (path === "/domain/7/dns/revision/live/record") return list(records);
  if (path === "/domain/7/changeset" && init.method === "POST") {
    const body = JSON.parse(Buffer.from(init.body as Uint8Array).toString()) as {
      create: Entry[];
      delete: Entry[];
    };
    changes.push(body);
    for (const d of body.delete) {
      const at = records.findIndex(
        (r) => r.name === d.name && r.type === d.type && r.rdata === d.rdata && r.ttl === d.ttl,
      );
      if (at < 0) return no(422, "validationError", "The record to delete does not exist.");
      records.splice(at, 1);
    }
    records.push(...body.create.map((c, i) => entry(`n${i}`, c.name, c.type, c.rdata, c)));
    return ok({ identifier: "next", state: "committed" });
  }
  return no(404, "resourceDoesNotExist", "nothing");
}

/** The legacy API: one address, actions, a session. */
function legacy(init: RequestInit): Response {
  const { action, param } = JSON.parse(Buffer.from(init.body as Uint8Array).toString()) as {
    action: string;
    param: Json;
  };
  actions.push(action);
  const good = (responsedata: unknown) =>
    Response.json({ status: "success", statuscode: 2000, responsedata });
  const bad = (longmessage: string) =>
    Response.json({ status: "error", statuscode: 4013, longmessage, responsedata: "" });
  if (param.customernumber !== "10001" || param.apikey !== LEGACY.legacy_api_key)
    return bad("The login to the API failed.");
  if (action === "login")
    return param.apipassword === LEGACY.api_password
      ? good({ apisessionid: "made-up-session" })
      : bad("The login to the API failed.");
  expect(param).not.toHaveProperty("apipassword");
  if (param.apisessionid !== "made-up-session") return bad("The session id is not valid.");
  if (action === "logout") return good("");
  if (param.domainname !== "example.net") return bad("Domain not found.");
  if (action === "infoDnsZone") return good({ name: "example.net", ttl: "86400", serial: "1" });
  if (action === "infoDnsRecords") return good({ dnsrecords: zone });
  if (action === "updateDnsRecords") {
    const set = (param.dnsrecordset as { dnsrecords: Old[] }).dnsrecords;
    changes.push(param.dnsrecordset as Json);
    zone = zone.map((r) => set.find((s) => s.id === r.id) ?? r);
    return good({ dnsrecords: zone });
  }
  return bad("Unknown action.");
}

beforeAll(async () => {
  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/netcup.wasm`);
  } catch {
    throw new Error("Build the module first: npm run build:code in the registry root");
  }
  runner = new PackageRunner({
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
    refusals: { limit: 1000 },
    fetch: (async (input: string | URL, init: RequestInit = {}) => {
      const url = new URL(String(input));
      paths.push(url.pathname);
      const other = special?.(url.pathname);
      if (other === "fail") throw new Error("socket hang up");
      if (other) return other;
      if (url.origin === "https://api.netcup.com") return rest(url, init);
      expect(url.href).toBe("https://ccp.netcup.net/run/webservice/servers/endpoint.php?JSON");
      return legacy(init);
    }) as typeof fetch,
  });
  runner.useSettings(async () => settings);
  await runner.load([
    { id: "netcup", name: "netcup", version: "0.2.0", module, code: code!, confirmed: [] },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});

beforeEach(() => {
  domains = [
    { id: 7, fqdn: "example.org", isDnsManaged: true },
    { id: 8, fqdn: "example.net", isDnsManaged: false },
  ];
  records = [
    entry("r1", "@", "A", "192.0.2.10"),
    entry("r2", "home", "A", "192.0.2.20"),
    entry("r3", "home", "AAAA", "2001:db8::20"),
    entry("r4", "home", "TXT", 'say "hi"'),
    entry("r5", "www", "CNAME", "example.org."),
    entry("r6", "twice", "A", "192.0.2.1"),
    entry("r7", "twice", "A", "192.0.2.2"),
    entry("r8", "fixed", "A", "192.0.2.3", { immutable: true }),
    entry("r9", "plain", "A", "192.0.2.4", { ttl: null }),
  ];
  zone = [
    old("41", "@", "A", "192.0.2.50"),
    old("42", "home", "A", "192.0.2.60"),
    old("43", "@", "MX", "mail.example.net."),
  ];
  changes = [];
  actions = [];
  paths = [];
  special = undefined;
  settings = {
    api_key: KEY,
    ...LEGACY,
    changeable:
      "A home.example.org\nAAAA home.example.org\ncname WWW.example.org.\nA twice.example.org\nA fixed.example.org\nA gone.example.org\nA plain.example.org\nA home.example.net\nA example.com",
  };
});

const call = async (tool: string, input: Json = {}) => {
  const r = await tools.get(`netcup.${tool}`)!.run(input);
  answers.push(JSON.stringify(r));
  return r;
};
const done = async (tool: string, input: Json = {}) => {
  const r = await call(tool, input);
  expect(r.failed, r.text).toBeFalsy();
  return r;
};
const refused = async (input: Json) => {
  const r = await call("dns.set", input);
  expect(r.failed, r.text).toBe(true);
  return r.text;
};
const HOME = { name: "home.example.org", value: "203.0.113.7" };

describe("netcup package", () => {
  it("offers two tools that read and one that changes", () => {
    expect([...tools.values()].map((t) => [t.name, t.kind])).toEqual([
      ["netcup.domains.list", "read"],
      ["netcup.dns.list", "read"],
      ["netcup.dns.set", "write"],
    ]);
  });

  it("lists the domains of all pages and where they are", async () => {
    expect((await done("domains.list")).data).toEqual({
      domains: [
        { domain: "example.org", cloud_dns: true },
        { domain: "example.net", cloud_dns: false },
      ],
    });
    domains = Array.from({ length: 107 }, (_, i) => ({
      id: i + 1,
      fqdn: `d${i}.example`,
      isDnsManaged: false,
    }));
    expect((await done("domains.list")).text).toContain("107 domains, 0 on CloudDNS");
    expect(actions).toEqual([]);
  });

  it("lists the live records of both systems and which may be changed", async () => {
    const r = await done("dns.list", { domain: "example.org", query: "home" });
    expect(r.data).toEqual({
      domain: "example.org",
      records: [
        ["A", "192.0.2.20", true],
        ["AAAA", "2001:db8::20", true],
        ["TXT", 'say "hi"', false],
      ].map(([type, value, may_change]) => ({
        name: "home.example.org",
        type,
        value,
        ttl: 300,
        may_change,
      })),
    });
    const o = await done("dns.list", { domain: "Example.net." });
    expect(o.text).toContain("- A home.example.net: 192.0.2.60 (TTL 86400), may be changed");
    expect(o.text).toContain("- A example.net: 192.0.2.50 (TTL 86400)\n");
    expect(actions).toEqual(["login", "infoDnsZone", "infoDnsRecords", "logout"]);
    expect((await call("dns.list", { domain: "example.com" })).failed).toBe(true);
  });
});

describe("changing a record on CloudDNS", () => {
  it("sends one changeset with just this record and keeps its TTL", async () => {
    const r = await done("dns.set", HOME);
    expect(r.data).toEqual({
      changed: true,
      domain: "example.org",
      name: "home.example.org",
      type: "A",
      value: "203.0.113.7",
      previous: "192.0.2.20",
      ttl: 300,
      api: "rest",
    });
    expect(changes).toEqual([
      {
        autoCommit: true,
        strict: true,
        create: [{ name: "home", type: "A", rdata: "203.0.113.7", ttl: 300 }],
        delete: [{ name: "home", type: "A", rdata: "192.0.2.20", ttl: 300 }],
      },
    ]);
    expect(actions).toEqual([]);
  });

  it("sends nothing when the value is there already, however it is written", async () => {
    await done("dns.set", HOME);
    expect((await done("dns.set", HOME)).data).toMatchObject({ changed: false });
    const v6 = { name: HOME.name, type: "AAAA", value: "2001:0DB8:0:0::20" };
    expect((await done("dns.set", v6)).data).toMatchObject({ changed: false });
    const www = { name: "www.example.org", type: "CNAME", value: "Example.org" };
    expect((await done("dns.set", www)).data).toMatchObject({ changed: false });
    expect(changes).toHaveLength(1);
  });

  it("sets IPv6, a name and a TTL", async () => {
    await done("dns.set", { name: HOME.name, type: "AAAA", value: "2001:db8::1:2" });
    await done("dns.set", {
      name: "www.example.org",
      type: "CNAME",
      value: "home.example.org",
    });
    await done("dns.set", { ...HOME, value: "192.0.2.20", ttl: 60 });
    expect(changes.map((c) => (c.create as Json[])[0])).toEqual([
      { name: "home", type: "AAAA", rdata: "2001:db8::1:2", ttl: 300 },
      { name: "www", type: "CNAME", rdata: "home.example.org.", ttl: 300 },
      { name: "home", type: "A", rdata: "192.0.2.20", ttl: 60 },
    ]);
  });

  it("shows a preview and changes nothing with it", async () => {
    const tool = tools.get("netcup.dns.set")!;
    expect(await previewText(tool, HOME)).toContain(
      "Would change A home.example.org from 192.0.2.20 to 203.0.113.7 (TTL 300).",
    );
    expect(await previewText(tool, { ...HOME, name: "example.org" })).toContain("do not allow");
    expect(changes).toEqual([]);
  });

  it("says what netcup answered, and when it is not known whether the change arrived", async () => {
    // The TTL netcup holds is not the one the package has to assume.
    expect(await refused({ name: "plain.example.org", value: "192.0.2.9" })).toContain(
      "netcup did not take the change: netcup answered 422. validationError",
    );
    special = (path) => (path.endsWith("/changeset") ? "fail" : undefined);
    expect(await refused(HOME)).toContain("It is not known whether netcup took the change");
  });
});

describe("changing a record on the older name servers", () => {
  const OLD = { name: "home.example.net", value: "203.0.113.7" };

  it("sends only this record with its id, and signs out", async () => {
    const r = await done("dns.set", OLD);
    expect(r.data).toMatchObject({
      changed: true,
      previous: "192.0.2.60",
      ttl: 86400,
      api: "legacy",
    });
    expect(changes).toEqual([
      {
        dnsrecords: [
          {
            id: "42",
            hostname: "home",
            type: "A",
            priority: "",
            destination: "203.0.113.7",
            deleterecord: false,
          },
        ],
      },
    ]);
    expect(actions).toEqual([
      "login",
      "infoDnsZone",
      "infoDnsRecords",
      "updateDnsRecords",
      "logout",
    ]);
    expect((await done("dns.set", OLD)).data).toMatchObject({ changed: false });
    expect(changes).toHaveLength(1);
  });

  it("goes the other way by itself once netcup has moved the domain", async () => {
    domains = [{ id: 7, fqdn: "example.net", isDnsManaged: true }];
    expect((await done("dns.set", OLD)).data).toMatchObject({ changed: true, api: "rest" });
    expect(actions).toEqual([]);
  });

  it("says what is missing or wrong, and never sends a record without an id", async () => {
    expect(await refused({ ...OLD, ttl: 300 })).toContain("one TTL for all its records");
    zone = [{ ...zone[1]!, id: "" }];
    expect(await refused(OLD)).toContain("the record has no id");
    settings = { ...settings, api_password: "wrong" };
    expect(await refused(OLD)).toContain("legacy API refused: The login to the API failed.");
    settings = { ...settings, api_password: "" };
    expect(await refused(OLD)).toContain("Enter customer number, legacy API key and API password");
    expect(changes).toEqual([]);
  });
});

it("lets a single * stand for all records, and only then", async () => {
  settings = { ...settings, changeable: "*" };
  await call("dns.set", HOME);
  expect(changes).toHaveLength(1);
  // Without the * this one is refused; one that netcup itself holds fixed stays closed.
  const text = JSON.stringify(await call("dns.list", { domain: "example.org", type: "A" }));
  expect(text).toMatch(/- A example\.org: [^\\]*may be changed/);
  expect(text).not.toMatch(/- A fixed\.example\.org: [^\\]*may be changed/);
});

describe("what is refused", () => {
  it("any record that is not in the settings, before netcup is asked", async () => {
    expect(await refused({ name: "example.org", value: "203.0.113.7" })).toContain("do not allow");
    settings = { ...settings, changeable: "" };
    expect(await refused(HOME)).toContain("do not allow");
    settings = { ...settings, changeable: "* home.example.org" };
    expect(await refused(HOME)).toContain('not like "A home.example.org"');
    settings = { ...settings, changeable: "A home.example.org\nhome.example.org" };
    expect(await refused(HOME)).toContain('not like "A home.example.org": home.example.org');
    expect(paths).toEqual([]);
  });

  it("values that do not fit, such as those of a router without a connection", async () => {
    for (const value of [
      "0.0.0.0",
      "127.0.0.1",
      "192.0.2.300",
      "192.0.2",
      "01.2.3.4",
      "2001:db8::1",
      "255.255.255.255",
    ])
      await refused({ ...HOME, value });
    for (const value of [
      "::",
      "::1",
      "fe80::1",
      "1::2::3",
      "192.0.2.1",
      "1:2:3:4:5:6:7:8:9",
      "12345::",
    ])
      await refused({ ...HOME, type: "AAAA", value });
    await refused({ name: "www.example.org", type: "CNAME", value: "no name" });
    expect(paths).toEqual([]);
  });

  it("records that are missing, there twice or fixed", async () => {
    const value = "203.0.113.7";
    expect(await refused({ name: "gone.example.org", value })).toContain(
      "Create it once in the CCP",
    );
    expect(await refused({ name: "twice.example.org", value })).toContain("2 A records");
    expect(await refused({ name: "fixed.example.org", value })).toContain("does not let anybody");
    expect(await refused({ name: "example.com", value })).toContain(
      "has no domain for example.com",
    );
    expect(changes).toEqual([]);
  });

  it("a wrong key and too many requests, in plain words", async () => {
    special = () => no(400, "validationError", "More than 180 requests per minute.");
    expect(await refused(HOME)).toContain("Try again in a minute");
    special = () => "fail";
    expect(await refused(HOME)).toContain("cannot be reached");
    special = undefined;
    settings = { ...settings, api_key: "legacy-key-by-mistake" };
    expect(await refused(HOME)).toContain("does not accept the API key");
  });
});

describe("the records to choose from in the settings", () => {
  const lookup = async () => {
    const r = await runner.call("netcup", {
      kind: "action",
      json: JSON.stringify({ action: "lookup", setting: "changeable" }),
    });
    expect(r.ok, r.error ?? "").toBe(true);
    answers.push(r.result);
    return JSON.parse(r.result) as {
      columns?: unknown[];
      entries?: { value: string; note: string; cells: string[] }[];
      hint?: string;
      failed?: true;
      de?: { text?: string; hint?: string };
    };
  };

  it("lists the addresses and names of both systems", async () => {
    const r = await lookup();
    expect(r.entries).toContainEqual({
      value: "A home.example.org",
      note: "192.0.2.20",
      cells: ["home.example.org", "A", "example.org", "192.0.2.20"],
    });
    expect(r.entries).toContainEqual({
      value: "A example.net",
      note: "192.0.2.50",
      cells: ["example.net", "A", "example.net", "192.0.2.50"],
    });
    expect(r.columns).toHaveLength(4);
    const values = r.entries!.map((e) => e.value);
    expect(values).not.toContain("A fixed.example.org");
    expect(values.some((v) => /^(TXT|MX)/.test(v))).toBe(false);
    expect(r.hint).toBeUndefined();
  });

  it("says which domains are missing without the legacy keys, and why there is no list", async () => {
    settings = { api_key: KEY };
    const r = await lookup();
    expect(r.entries!.some((e) => e.value.endsWith("example.net"))).toBe(false);
    expect(r.de?.hint).toContain("(1)");
    settings = {};
    expect((await lookup()).de?.text).toBe("Trag zuerst den API-Schlüssel ein.");
    settings = { api_key: KEY, ...LEGACY, api_password: "wrong" };
    expect((await lookup()).de?.text).toContain("Die Legacy-API von netcup lehnt ab");
  });
});

it("never shows a key or the session in an answer", () => {
  for (const secret of SECRETS) expect(answers.join("\n")).not.toContain(secret);
});
