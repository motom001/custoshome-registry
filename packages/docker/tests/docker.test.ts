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
 * The docker package in the real runner of @basis-app/packages, against a made-up Docker API. Made-up data only.
 * Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };

// The made-up engine: two containers, one image, an environment variable that must never show.
const CONTAINERS = [
  {
    Names: ["/garden-db"],
    Image: "postgres:17",
    State: "running",
    Status: "Up 3 days",
    Labels: {
      "com.docker.compose.project": "garden",
      "com.docker.compose.service": "db",
      VIRTUAL_HOST: "db.example.org",
      "traefik.http.routers.db.rule": "Host(`garden.example.org`)",
    },
    Mounts: [{ Type: "volume", Name: "garden-data" }],
    HostConfig: { NetworkMode: "garden_default" },
    NetworkSettings: { Networks: { garden_default: { IPAddress: "172.20.0.5" } } },
    Ports: [
      { IP: "0.0.0.0", PrivatePort: 5432, PublicPort: 15432, Type: "tcp" },
      { IP: "::", PrivatePort: 5432, PublicPort: 15432, Type: "tcp" },
      { IP: "127.0.0.1", PrivatePort: 9187, PublicPort: 9187, Type: "tcp" },
      { PrivatePort: 5433, Type: "tcp" },
    ],
  },
  {
    Names: ["/weather"],
    Image: "example/weather:1.2",
    State: "exited",
    Status: "Exited (1) 2 hours ago",
    Labels: { "com.docker.compose.project": "garden", "com.docker.compose.service": "weather" },
    Mounts: [],
    NetworkSettings: { Networks: {} },
  },
];
// A container on the host's network: no addresses and no ports in the list, only its exposed ports when inspected.
const HOST_MODE = {
  Id: "4f2a9c",
  Names: ["/dns.example.org"],
  Image: "example/dns:2",
  State: "running",
  Status: "Up 1 hour",
  Labels: {},
  HostConfig: { NetworkMode: "host" },
  NetworkSettings: { Networks: { host: { IPAddress: "" } } },
  Ports: [],
};
const HOST_INSPECT = {
  Name: "/dns.example.org",
  Config: {
    Image: "example/dns:2",
    Env: ["PASSWORD=made-up-secret-456"],
    ExposedPorts: { "53/tcp": {}, "53/udp": {}, "80/tcp": {}, "3000/tcp": {} },
  },
};
let withHostMode = false;
const INSPECT = {
  Name: "/weather",
  RestartCount: 4,
  Config: { Image: "example/weather:1.2", Env: ["API_KEY=made-up-secret-123"] },
  State: {
    Status: "exited",
    Restarting: false,
    ExitCode: 1,
    Error: "",
    StartedAt: "2026-12-12T08:00:00Z",
    FinishedAt: "2026-12-12T10:00:00Z",
    Health: { Status: "unhealthy" },
  },
  HostConfig: { RestartPolicy: { Name: "unless-stopped" }, NetworkMode: "bridge" },
  NetworkSettings: {
    Networks: { bridge: { IPAddress: "172.17.0.9" } },
    Ports: { "8080/tcp": [{ HostIp: "0.0.0.0", HostPort: "18080" }], "9090/udp": null },
  },
};
const STATS = {
  memory_stats: { usage: 300_000_000, limit: 1_000_000_000, stats: { inactive_file: 100_000_000 } },
  cpu_stats: {
    cpu_usage: { total_usage: 2_000_000 },
    system_cpu_usage: 100_000_000,
    online_cpus: 4,
  },
  precpu_stats: { cpu_usage: { total_usage: 1_000_000 }, system_cpu_usage: 90_000_000 },
  networks: { eth0: { rx_bytes: 5_000_000, tx_bytes: 2_000_000 } },
  pids_stats: { current: 12 },
};
const frame = (stream: number, text: string) => {
  const data = Buffer.from(text);
  const head = Buffer.alloc(8);
  head[0] = stream;
  head.writeUInt32BE(data.length, 4);
  return Buffer.concat([head, data]);
};

let server: Server;
let proxy: string;
const asked: string[] = [];
let tools: Map<string, PackageToolHandle>;

beforeAll(async () => {
  server = createServer((req, res) => {
    asked.push(`${req.method} ${req.url}`);
    const json = (body: unknown) => {
      res.setHeader("content-type", "application/json");
      res.end(JSON.stringify(body));
    };
    const url = new URL(req.url ?? "/", "http://proxy");
    if (req.method !== "GET") return void res.writeHead(403).end();
    if (url.pathname === "/containers/json")
      return json(
        url.searchParams.get("all") === "1"
          ? CONTAINERS
          : [...CONTAINERS.slice(0, 1), ...(withHostMode ? [HOST_MODE] : [])],
      );
    if (url.pathname === "/containers/weather/json") return json(INSPECT);
    if (url.pathname === "/containers/4f2a9c/json") return json(HOST_INSPECT);
    if (url.pathname === "/containers/weather/logs") {
      res.setHeader("content-type", "application/vnd.docker.multiplexed-stream");
      return void res.end(
        Buffer.concat([frame(1, "starting\n"), frame(2, "error: no answer from example.org\n")]),
      );
    }
    if (url.pathname === "/containers/garden-db/stats") return json(STATS);
    if (url.pathname === "/volumes")
      return json({
        Volumes: [
          { Name: "garden-data", Driver: "local" },
          { Name: "old-cache", Driver: "local" },
        ],
      });
    if (url.pathname === "/networks")
      return json([
        { Name: "bridge", Driver: "bridge", IPAM: { Config: [{ Subnet: "172.17.0.0/16" }] } },
        {
          Name: "garden_default",
          Driver: "bridge",
          IPAM: { Config: [{ Subnet: "172.20.0.0/16" }] },
        },
      ]);
    if (url.pathname === "/images/json")
      return json([{ RepoTags: ["postgres:17"], Size: 450_000_000, Created: 1_765_000_000 }]);
    if (url.pathname === "/info")
      return json({
        ServerVersion: "29.0.0",
        OperatingSystem: "Made-up Linux",
        Architecture: "x86_64",
        Containers: 2,
        ContainersRunning: 1,
        ContainersPaused: 0,
        ContainersStopped: 1,
        Images: 1,
        NCPU: 4,
        MemTotal: 8_000_000_000,
      });
    res.writeHead(404).end(JSON.stringify({ message: "No such container" }));
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  proxy = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/docker.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/docker");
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
  runner.useSettings(async () => ({ proxy }));
  await runner.load([
    { id: "docker", name: "Docker", version: "0.1.0", module, code: code!, confirmed: [proxy] },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(() => new Promise<void>((done) => server.close(() => done())));

const run = async (name: string, input: Record<string, unknown> = {}) =>
  (await tools.get(name)!.run(input)).text;

describe("docker package", () => {
  it("offers ten tools, all read-only", () => {
    expect([...tools.keys()].sort()).toEqual([
      "docker.containers.inspect",
      "docker.containers.list",
      "docker.containers.logs",
      "docker.containers.stats",
      "docker.discovery.findings",
      "docker.images.list",
      "docker.networks.list",
      "docker.projects.list",
      "docker.system.info",
      "docker.volumes.list",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
  });

  it("names running containers as findings for the page Found", async () => {
    const answer = await tools.get("docker.discovery.findings")!.run({});
    expect(answer.text).toBe("1 running container, 1 with a published port.");
    expect(answer.data).toEqual({
      findings: [
        {
          type: "docker.image",
          value: "postgres:17",
          source: "container garden-db",
          ports: [15432, 9187],
          port: 15432,
          host: "",
          status: "Up 3 days",
          mode: "garden_default",
          networks: [{ name: "garden_default", ip: "172.20.0.5" }],
          private: [5432, 9187, 5433],
          domains: ["db.example.org", "garden.example.org"],
        },
      ],
    });
  });

  it("names the exposed ports of a container on the host's network, never its environment", async () => {
    withHostMode = true;
    try {
      const answer = await tools.get("docker.discovery.findings")!.run({});
      const data = answer.data as { findings: Array<Record<string, unknown>> };
      expect(data.findings[1]).toEqual({
        type: "docker.image",
        value: "example/dns:2",
        source: "container dns.example.org",
        ports: [],
        status: "Up 1 hour",
        mode: "host",
        networks: [],
        private: [53, 80, 3000],
        domains: ["dns.example.org"],
      });
      expect(JSON.stringify(answer)).not.toContain("made-up-secret-456");
    } finally {
      withHostMode = false;
    }
  });

  it("lists running containers, or all", async () => {
    expect(await run("docker.containers.list")).toBe(
      "1 container running:\n- garden-db: running, Up 3 days (image postgres:17)\n",
    );
    const all = await run("docker.containers.list", { all: true });
    expect(all).toContain("2 containers:");
    expect(all).toContain("- weather: exited, Exited (1) 2 hours ago (image example/weather:1.2)");
  });

  it("shows a container without its environment", async () => {
    const text = await run("docker.containers.inspect", { container: "weather" });
    expect(text).toContain("Container weather");
    expect(text).toContain("Health: unhealthy");
    expect(text).toContain("Exit code: 1");
    expect(text).toContain("Restarts: 4");
    expect(text).toContain("Restart policy: unless-stopped");
    expect(text).toContain("Network mode: bridge");
    expect(text).toContain("Network bridge: 172.17.0.9");
    expect(text).toContain("Port 8080/tcp: published on 0.0.0.0:18080");
    expect(text).toContain("Port 9090/udp: not published");
    expect(text).not.toContain("made-up-secret-123");
    expect(await run("docker.containers.inspect", { container: "nothing" })).toBe(
      "No container with that name.",
    );
  });

  it("reads the framed log and asks only for the given number of lines", async () => {
    expect(await run("docker.containers.logs", { container: "weather", lines: 20 })).toBe(
      "starting\nerror: no answer from example.org\n",
    );
    expect(asked).toContain("GET /containers/weather/logs?stdout=1&stderr=1&tail=20");
  });

  it("never puts a bad name into a path", async () => {
    const before = asked.length;
    expect(await run("docker.containers.logs", { container: "../../info" })).toBe(
      "Give the name or id of a container.",
    );
    expect(asked.length).toBe(before);
  });

  it("lists images and gives an overview", async () => {
    expect(await run("docker.images.list")).toBe(
      "1 image, 450.0 MB together:\n- postgres:17, 450.0 MB, created 2025-12-06\n",
    );
    const info = await run("docker.system.info");
    expect(info).toContain("Docker 29.0.0 on Made-up Linux (x86_64)");
    expect(info).toContain("Containers: 2 (1 running, 0 paused, 1 stopped)");
  });

  it("reads the resources of containers", async () => {
    expect(await run("docker.containers.stats", { container: "garden-db" })).toBe(
      "- garden-db: memory 200.0 MB (20.0% of the limit), CPU 40.0%, network in 5.0 MB out 2.0 MB, processes 12\n",
    );
    expect(await run("docker.containers.stats")).toBe(
      "Memory of 1 running container (CPU only for one container at a time):\n- garden-db: memory 200.0 MB (20.0% of the limit)\n",
    );
    expect(asked).toContain("GET /containers/garden-db/stats?stream=false&one-shot=true");
  });

  it("lists compose stacks, volumes and networks", async () => {
    expect(await run("docker.projects.list")).toBe(
      "1 compose stack:\n- garden: 1 of 2 running, not complete\n  - db (garden-db): running, Up 3 days\n  - weather (weather): exited, Exited (1) 2 hours ago\n",
    );
    expect(await run("docker.volumes.list")).toBe(
      "2 volumes:\n- garden-data (local): used by garden-db\n- old-cache (local): used by no container\n",
    );
    expect(await run("docker.networks.list")).toBe(
      "2 networks:\n- bridge (bridge), 172.17.0.0/16\n- garden_default (bridge), 172.20.0.0/16: garden-db\n",
    );
  });
});
