import { generateKeyPairSync } from "node:crypto";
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
 * The ugreen package in the real runner of @basis-app/packages, against a made-up UGOS with the paths of its web
 * API. Made-up data only. Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const USER = "custoshome";
const PASSWORD = "made-up-password-789";

// The key of the made-up NAS; the test decrypts with plain arithmetic, as Node refuses PKCS #1 v1.5 decryption.
const { publicKey, privateKey } = generateKeyPairSync("rsa", { modulusLength: 2048 });
const jwk = privateKey.export({ format: "jwk" });
const big = (b64url: string) => BigInt(`0x${Buffer.from(b64url, "base64url").toString("hex")}`);
const N = big(jwk.n!);
const D = big(jwk.d!);
const powmod = (b: bigint, e: bigint, m: bigint) => {
  let r = 1n;
  b %= m;
  for (; e > 0n; e >>= 1n, b = (b * b) % m) if (e & 1n) r = (r * b) % m;
  return r;
};
const decrypt = (b64: string) => {
  const m = powmod(BigInt(`0x${Buffer.from(b64, "base64").toString("hex")}`), D, N);
  const block = Buffer.from(m.toString(16).padStart(512, "0"), "hex");
  expect(block[0]).toBe(0);
  expect(block[1]).toBe(2);
  const zero = block.indexOf(0, 2);
  expect(zero).toBeGreaterThanOrEqual(10);
  return block.subarray(zero + 1).toString("utf8");
};
const PEM_B64 = Buffer.from(publicKey.export({ type: "spki", format: "pem" }) as string).toString(
  "base64",
);
const DER_B64 = (publicKey.export({ type: "spki", format: "der" }) as Buffer).toString("base64");

const ok = (data: unknown) => ({ code: 200, msg: "success", data });
const MACHINE = {
  common: { model: "DXP4800 Plus", system_version: "1.9.0.0001", serial: "MADE-UP-SERIAL" },
  hardware: { cpu: [{ model: "Made-up CPU", core: 4, thread: 8 }] },
};
const STATUS = {
  status: 0,
  message: "The system is running normally.",
  last_boot_date: "2026-12-01",
  last_boot_time: "08:00:00",
};
const TEMPERATURE = { status: 0, message: "", fan_status: 0 };
const STAT = {
  overview: { cpu: [{ used_percent: 12, temp: 45 }], mem: [{ used_percent: 37 }] },
  mem: { structure: { total: 8_000_000_000 } },
  disk: {
    series: [
      { name: "sda", temperature: 34 },
      { name: "sdb", temperature: 0 },
      { name: "nvme0n1", temperature: 41 },
    ],
  },
};
const POOLS = {
  result: [
    {
      name: "pool1",
      label: "Storage pool 1",
      level: "raid1",
      status: 0,
      total: 4_000_000_000_000,
      used: 3_000_000_000_000,
      total_disk_num: 2,
      volumes: [
        {
          name: "volume1",
          label: "Volume 1",
          filesystem: "btrfs",
          status: 0,
          health: 0,
          total: 3_900_000_000_000,
          used: 3_000_000_000_000,
          available: 900_000_000_000,
        },
      ],
    },
  ],
};
const DISKS = {
  result: [
    {
      name: "sda",
      dev_name: "/dev/sda",
      label: "Disk 1",
      slot: "sata1",
      brand: "Made-up",
      model: "HDD 4T",
      interface_type: "sata",
      size: 4_000_000_000_000,
      status: 1,
      temperature: 33,
      power_on_hours: 12000,
      is_standby: false,
      is_support_smart: true,
    },
    {
      name: "sdb",
      dev_name: "/dev/sdb",
      label: "Disk 2",
      slot: "sata2",
      brand: "Made-up",
      model: "HDD 4T",
      interface_type: "sata",
      size: 4_000_000_000_000,
      status: 2,
      temperature: 0,
      power_on_hours: 30000,
      is_standby: true,
      is_support_smart: true,
    },
    {
      name: "nvme0n1",
      label: "M.2 SSD 1",
      slot: "nvme1",
      brand: "Made-up",
      model: "SSD 256G",
      interface_type: "m2",
      size: 256_000_000_000,
      status: 1,
      power_on_hours: 27000,
      is_support_smart: true,
    },
  ],
};
// SMART of the disks; asking for one that sleeps would wake it.
const SMART: Record<string, unknown> = {
  "/dev/sda": {
    is_testing: false,
    last: { last_time: 0, next_time: 0, status: 0 },
    report: [
      { id: 5, label: "Reallocated Sectors Count", name: "reallocated_sector_ct", value: 0 },
      { id: 197, label: "Current Pending Sector Count", name: "current_pending_sector", value: 0 },
    ],
  },
  "/dev/nvme0n1": {
    is_testing: false,
    last: { last_time: 1_793_800_800, next_time: 1_794_405_600, status: 1 },
    report: [
      { id: 1, label: "Temperature", name: "temperature", value: 41 },
      { id: 2, label: "Available Spare", name: "available_spare", value: 100 },
      { id: 4, label: "Percentage Used", name: "percentage_used", value: 12 },
      { id: 6, label: "Data Units Written", name: "data_units_written", value: 40_000_000 },
      { id: 13, label: "Temperature Sensors", name: "temperature_sensors", value: [45, 41] },
    ],
  },
};

let server: Server;
let nas: string;
const asked: string[] = [];
let valid = "";
let logins = 0;
let keyFormat = PEM_B64;
let tools: Map<string, PackageToolHandle>;
const answers: string[] = [];

beforeAll(async () => {
  server = createServer((req, res) => {
    let body = "";
    req.on("data", (c) => (body += c));
    req.on("end", () => {
      asked.push(`${req.method} ${req.url}`);
      const json = (b: unknown) => {
        res.setHeader("content-type", "application/json");
        res.end(JSON.stringify(b));
      };
      const url = new URL(req.url ?? "/", "http://nas");
      if (url.pathname === "/ugreen/v1/verify/check" && req.method === "POST") {
        expect(JSON.parse(body)).toEqual({ username: USER });
        res.setHeader("x-rsa-token", keyFormat);
        return json(ok({}));
      }
      if (url.pathname === "/ugreen/v1/verify/login" && req.method === "POST") {
        const b = JSON.parse(body);
        expect(b).toMatchObject({ is_simple: true, keepalive: true, otp: true, username: USER });
        if (decrypt(b.password) !== PASSWORD) return json({ code: 1001, msg: "wrong password" });
        logins++;
        valid = `token-${logins}`;
        return json(ok({ token: valid }));
      }
      if (url.searchParams.get("token") !== valid)
        return json({ code: 1024, msg: "token expired" });
      if (req.method !== "GET") return void res.writeHead(405).end();
      if (url.pathname === "/ugreen/v1/sysinfo/machine/common") return json(ok(MACHINE));
      if (url.pathname === "/ugreen/v1/desktop/components/data") {
        const id = url.searchParams.get("id");
        if (id === "desktop.component.SystemStatus") return json(ok(STATUS));
        if (id === "desktop.component.TemperatureMonitoring") return json(ok(TEMPERATURE));
      }
      if (url.pathname === "/ugreen/v1/taskmgr/stat/get_all") return json(ok(STAT));
      if (url.pathname === "/ugreen/v1/storage/pool/list") return json(ok(POOLS));
      if (url.pathname === "/ugreen/v2/storage/disk/list") return json(ok(DISKS));
      if (url.pathname === "/ugreen/v1/storage/disk/smart/info") {
        const smart = SMART[url.searchParams.get("disk") ?? ""];
        return json(smart ? ok(smart) : { code: 9999, msg: "Failed to operate" });
      }
      res.writeHead(404).end("{}");
    });
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  nas = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/ugreen.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/ugreen");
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
  runner.useSettings(async () => ({ address: `${nas}/`, username: USER, password: PASSWORD }));
  await runner.load([
    { id: "ugreen", name: "UGREEN NAS", version: "0.1.0", module, code: code!, confirmed: [nas] },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(() => new Promise<void>((done) => server.close(() => done())));

const run = async (name: string) => {
  const { text } = await tools.get(name)!.run({});
  answers.push(text);
  return text;
};

describe("ugreen package", () => {
  it("offers two tools, all read-only", () => {
    expect([...tools.keys()].sort()).toEqual(["ugreen.storage.list", "ugreen.system.info"]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
  });

  it("signs in with the encrypted password and gives the overview", async () => {
    expect(await run("ugreen.system.info")).toBe(
      "DXP4800 Plus, UGOS 1.9.0.0001\n" +
        "CPU: Made-up CPU, 4 cores\n" +
        "System: normal (The system is running normally.)\n" +
        "Running since 2026-12-01 08:00:00\n" +
        "Temperature: normal; fans: normal\n" +
        "CPU load 12%, CPU at 45 °C\n" +
        "Memory 37% used of 8.0 GB\n",
    );
    expect(logins).toBe(1);
  });

  it("lists pools, volumes and disks in words, with temperature and SMART of the disks awake", async () => {
    expect(await run("ugreen.storage.list")).toBe(
      "1 storage pool:\n" +
        "- Storage pool 1 (raid1, 2 disks): normal, 3.0 TB of 4.0 TB used (75%)\n" +
        "  - volume Volume 1 (btrfs): normal, health normal, 3.0 TB of 3.9 TB used (77%), 900.0 GB free\n" +
        "3 disks:\n" +
        "- Disk 1 (slot sata1): Made-up HDD 4T (sata), 4.0 TB, normal, 12000 hours on, 33 °C\n" +
        "  SMART: Reallocated Sectors Count: 0; Current Pending Sector Count: 0\n" +
        "- Disk 2 (slot sata2): Made-up HDD 4T (sata), 4.0 TB, warning, 30000 hours on, asleep\n" +
        "- M.2 SSD 1 (slot nvme1): Made-up SSD 256G (m2), 256.0 GB, normal, 27000 hours on, 41 °C\n" +
        "  SMART: last test passed on 2026-11-04; Temperature: 41; Available Spare: 100%; " +
        "Percentage Used: 12% (about 88% of its life left); Data Units Written: 20.5 TB; " +
        "Temperature Sensors: 45/41\n",
    );
    expect(logins).toBe(1);
    expect(asked.some((a) => a.includes("disk=%2Fdev%2Fsdb") || a.includes("disk=/dev/sdb"))).toBe(
      false,
    );
  });

  it("names codes nobody has named yet as codes", async () => {
    const pool = POOLS.result[0] as { status: unknown };
    pool.status = 42;
    expect(await run("ugreen.storage.list")).toContain("(raid1, 2 disks): code 42,");
    pool.status = 0;
  });

  it("signs in again when the NAS no longer accepts the token, also with a DER key", async () => {
    valid = "token-renewed-elsewhere";
    keyFormat = DER_B64;
    expect(await run("ugreen.system.info")).toContain("DXP4800 Plus");
    expect(logins).toBe(2);
  });

  it("only reads, and never shows the password", () => {
    const changing = asked.filter((a) => !a.startsWith("GET "));
    expect(changing.every((a) => a.startsWith("POST /ugreen/v1/verify/"))).toBe(true);
    expect(answers.join("\n") + asked.join("\n")).not.toContain(PASSWORD);
    expect(answers.join("\n")).not.toContain("MADE-UP-SERIAL");
  });
});
