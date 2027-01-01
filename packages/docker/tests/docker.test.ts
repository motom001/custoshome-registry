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
import { serviceProblems } from "../../../scripts/service.ts";
import { afterAll, afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";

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
      "com.docker.compose.project.config_files":
        "/srv/garden/compose.yaml,/srv/garden/compose.override.yaml",
      "com.docker.compose.project.working_dir": "/srv/garden",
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
    Labels: {
      "com.docker.compose.project": "garden",
      "com.docker.compose.service": "weather",
      "com.docker.compose.project.config_files":
        "/srv/garden/compose.yaml,/srv/garden/compose.override.yaml",
      "com.docker.compose.depends_on": "db:service_healthy:false",
    },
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
// The database of the stack "garden" as compose started it: a secret in its environment that must never show.
const DB_INSPECT = {
  Name: "/garden-db",
  Config: {
    Image: "postgres:17",
    Env: ["POSTGRES_PASSWORD=made-up-secret-789", "PATH=/usr/local/bin:/usr/bin", "PGDATA=/data"],
    Labels: { "com.docker.compose.project": "garden", "com.docker.compose.service": "db" },
  },
  HostConfig: {
    RestartPolicy: { Name: "unless-stopped" },
    NetworkMode: "garden_default",
    PortBindings: {
      "5432/tcp": [{ HostIp: "", HostPort: "15432" }],
      "9187/tcp": [{ HostIp: "127.0.0.1", HostPort: "9187" }],
    },
  },
  Mounts: [
    { Type: "volume", Name: "garden_data", Destination: "/data", RW: true },
    {
      Type: "bind",
      Source: "/srv/garden/init",
      Destination: "/docker-entrypoint-initdb.d",
      RW: false,
    },
  ],
  NetworkSettings: { Networks: { garden_default: { IPAddress: "172.20.0.5" } } },
};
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

// Images of a made-up server: one in use by its id only (its tag moved on), one of a stopped container, three unused.
const id = (c: string) => `sha256:${c.repeat(64)}`;
const image = (c: string, tags: string[], more: object = {}) => ({
  Id: id(c),
  RepoTags: tags,
  Size: 100_000_000,
  Created: 1_765_000_000,
  ...more,
});
const MANY_IMAGES = [
  image("a", [], { RepoDigests: ["ghcr.io/example/garden@sha256:0"] }),
  image("b", ["example/weather:1.2"]),
  image("c", [], { RepoDigests: ["ghcr.io/example/garden@sha256:1"] }),
  image("d", ["example/old:1"]),
  image("e", ["example/refused:1"]),
  image("f", ["example/two:1", "example/two:latest"]),
];
const USERS = [
  { Names: ["/garden"], Image: id("a"), ImageID: id("a"), State: "running" },
  { Names: ["/weather"], Image: "example/weather:1.2", ImageID: id("b"), State: "exited" },
];
let manyImages = false;
/** Further images beside MANY_IMAGES; null: the proxy refuses the list of images. */
let moreImages: object[] | null = [];
// For the state of the service: every state a container can be in, and a container whose tag moved on.
const labels = (service: string, more: object = {}) => ({
  "com.docker.compose.project": "garden",
  "com.docker.compose.service": service,
  ...more,
});
// Who an app says it is, made up; a quote has to arrive as it is.
const APP_LABELS = {
  "de.basis-app.schema": "1",
  "de.basis-app.id": "demo_pantry",
  "org.opencontainers.image.title": 'Demo "pantry"',
  "org.opencontainers.image.source": "https://github.com/example/demo-pantry",
};
let longTitle = "";
const STATES = [
  // Kept by an update: no service of its own that is down.
  {
    Names: ["/garden-custoshome-old"],
    Image: "example/garden:1",
    ImageID: id("a"),
    State: "exited",
    Status: "Exited (0) 2 minutes ago",
    Labels: {},
  },
  {
    Id: "aa11",
    Names: ["/garden"],
    Image: id("a"),
    ImageID: id("a"),
    State: "running",
    Status: "Up 5 days (healthy)",
    Labels: labels("app", {
      ...APP_LABELS,
      "org.opencontainers.image.version": "3.4.1",
      "com.example.token": "made-up-secret",
    }),
  },
  {
    Names: ["/weather"],
    Image: "example/weather:1.2",
    ImageID: id("b"),
    State: "running",
    Status: "Up 2 hours (unhealthy)",
    Labels: labels("weather", { "com.docker.compose.container-number": "2" }),
  },
  {
    Names: ["/db"],
    Image: "postgres:17",
    ImageID: id("c"),
    State: "exited",
    Status: "Exited (1) 2 hours ago",
  },
  {
    Names: ["/web"],
    Image: "example/web",
    ImageID: id("d"),
    State: "restarting",
    Status: "Restarting (1) 3 seconds ago",
    Labels: {
      "org.opencontainers.image.ref.name": "ubuntu",
      "org.opencontainers.image.version": "24.04",
      get "org.opencontainers.image.title"() {
        return longTitle || "Web";
      },
    },
  },
  {
    Names: ["/job"],
    State: "exited",
    Labels: labels("job", { "com.docker.compose.oneoff": "True" }),
  },
];
const STATE_IMAGES = [
  image("a", [], { RepoDigests: ["ghcr.io/example/garden@sha256:0a"] }),
  image("b", ["example/weather:1.2"]),
  image("c", ["postgres:17"], { RepoDigests: ["postgres@sha256:0c"] }),
  image("d", ["example/web:latest"], { RepoDigests: ["example/web@sha256:0d"] }),
];
let states = false;
let refused = false;
/** Whether the proxy lets images be removed, as CustosHome does for this package; others refuse it. */
let removing = false;
const deleted: string[] = [];
/** What CustosHome answers to a step of an update; without it, the proxy knows no such steps. */
let updating: { status: number; body: unknown } | null = null;

/** Other containers for the search by similar names: name, compose service, stack, image, state. */
let named: Array<[string, string, string, string, string]> | null = null;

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
    if (updating && url.pathname.startsWith("/custoshome/")) {
      res.statusCode = updating.status;
      return json(updating.body);
    }
    if (req.method === "DELETE" && removing) {
      if (req.url === `/images/${id("e")}`) {
        res.statusCode = 409;
        return json({ message: "image is being used by a build" });
      }
      deleted.push(req.url ?? "");
      return json([{ Deleted: id("c") }]);
    }
    if (req.method !== "GET") {
      res.statusCode = 403;
      return json({ message: "refused by the proxy" });
    }
    if (refused) {
      res.statusCode = 403;
      return json({ message: "refused by the proxy" });
    }
    if (named && url.pathname === "/containers/json")
      return json(
        named.map(([name, service, project, Image, State]) => ({
          Names: [`/${name}`],
          Image,
          State,
          Labels: { "com.docker.compose.service": service, "com.docker.compose.project": project },
        })),
      );
    if (states && url.pathname === "/containers/json") return json(STATES);
    if (states && url.pathname === "/images/json") return json(STATE_IMAGES);
    if (url.pathname === "/containers/aa11/json")
      return json({
        Config: { Image: "ghcr.io/example/garden:next", Env: ["KEY=made-up-secret-1"] },
      });
    if (manyImages && url.pathname === "/containers/json") return json(USERS);
    if (manyImages && url.pathname === "/images/json") {
      if (moreImages) return json([...MANY_IMAGES, ...moreImages]);
      res.statusCode = 403;
      return json({ message: "refused by the proxy" });
    }
    if (url.pathname === "/containers/json")
      return json(
        url.searchParams.get("all") === "1"
          ? CONTAINERS
          : [...CONTAINERS.slice(0, 1), ...(withHostMode ? [HOST_MODE] : [])],
      );
    if (url.pathname === "/containers/weather/json") return json(INSPECT);
    if (url.pathname === "/containers/garden-db/json") return json(DB_INSPECT);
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
  const CHANGES = [
    "docker.containers.forget",
    "docker.containers.replace",
    "docker.containers.restore",
    "docker.images.pull",
    "docker.images.remove",
  ];
  it("offers nineteen tools; what changes something is locked until allowed", () => {
    expect([...tools.keys()].sort()).toEqual([
      "docker.containers.forget",
      "docker.containers.inspect",
      "docker.containers.list",
      "docker.containers.logs",
      "docker.containers.replace",
      "docker.containers.restore",
      "docker.containers.stats",
      "docker.discovery.findings",
      "docker.images.list",
      "docker.images.pull",
      "docker.images.remove",
      "docker.networks.list",
      "docker.projects.compose",
      "docker.projects.list",
      "docker.service.items",
      "docker.service.sensors",
      "docker.system.info",
      "docker.updates.list",
      "docker.volumes.list",
    ]);
    for (const [name, t] of tools) {
      expect(t.kind, name).toBe(CHANGES.includes(name) ? "write" : "read");
      expect(Boolean(t.preview), name).toBe(CHANGES.includes(name));
      if (CHANGES.includes(name)) expect(t.assistant, name).toBe("none");
    }
  });

  it("says how Docker and every container are doing, in service 1", async () => {
    states = true;
    try {
      const answer = await tools.get("docker.service.items")!.run({});
      expect(serviceProblems("items", answer.data, "docker")).toEqual([]);
      const items = (answer.data as { items: Array<Record<string, unknown>> }).items;
      expect(items[0]).toMatchObject({ id: "docker:engine", status: "ok", version: "29.0.0" });
      // The tag moved on: name and tag come from the settings of the container, the digest from its image.
      expect(items[1]).toEqual({
        id: "docker:garden/app",
        name: "garden",
        kind: "container",
        status: "ok",
        reasons: [],
        version: "3.4.1",
        lookup: { from: "image", image: "ghcr.io/example/garden", tag: "next" },
        image: { name: "ghcr.io/example/garden", tag: "next", digest: "sha256:0a" },
        labels: APP_LABELS,
      });
      // Built here: no digest, so nowhere to look.
      expect(items[2]).toEqual({
        id: "docker:garden/weather/2",
        name: "weather",
        kind: "container",
        status: "degraded",
        reasons: [{ id: "unhealthy" }],
        version: "1.2",
        image: { name: "example/weather", tag: "1.2", digest: null },
      });
      expect(items[3]).toMatchObject({
        id: "docker:db",
        status: "down",
        reasons: [{ id: "stopped", detail: "Exited (1) 2 hours ago" }],
        version: "17",
        lookup: { from: "image", image: "docker.io/library/postgres", tag: "17" },
      });
      // The version of the Ubuntu below is not the version of the app.
      expect(items[4]).toMatchObject({
        status: "down",
        reasons: [{ id: "restarting" }],
        version: null,
        lookup: { image: "docker.io/example/web", tag: "latest" },
        labels: { "org.opencontainers.image.title": "Web" },
      });
      expect(items).toHaveLength(5);
      expect(JSON.stringify(answer)).not.toContain("made-up-secret");

      const sensors = await tools.get("docker.service.sensors")!.run({});
      expect(serviceProblems("sensors", sensors.data)).toEqual([]);
      const values = (sensors.data as { sensors: Array<{ value: number; affected?: object[] }> })
        .sensors;
      expect(values.map((x) => x.value)).toEqual([2, 2, 1, 0, 0]);
      // The same ids as in service.items.
      expect(values.map((x) => x.affected)).toEqual([
        undefined,
        [
          { id: "docker:db", name: "db", detail: "Exited (1) 2 hours ago" },
          { id: items[4]!.id, name: items[4]!.name, detail: expect.stringContaining("Restarting") },
        ],
        [
          {
            id: "docker:garden/weather/2",
            name: "weather",
            detail: expect.stringContaining("(unhealthy)"),
          },
        ],
        [],
        undefined,
      ]);
    } finally {
      states = false;
    }
  });

  it("leaves the labels out before it loses the state of a container", async () => {
    states = true;
    longTitle = "x".repeat(70_000);
    try {
      const answer = await tools.get("docker.service.items")!.run({});
      expect(serviceProblems("items", answer.data, "docker")).toEqual([]);
      const items = (answer.data as { items: object[] }).items;
      expect(items).toHaveLength(5);
      for (const item of items) expect(item).not.toHaveProperty("labels");
    } finally {
      states = false;
      longTitle = "";
    }
  });

  it("says that Docker refuses, instead of guessing", async () => {
    refused = true;
    try {
      const answer = await tools.get("docker.service.items")!.run({});
      expect(serviceProblems("items", answer.data, "docker")).toEqual([]);
      expect(answer).toMatchObject({
        failed: true,
        data: { items: [{ status: "unknown", reasons: [{ id: "access_denied" }] }] },
      });
    } finally {
      refused = false;
    }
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
  });

  it("answers a name that does not fit with the containers probably meant", async () => {
    const ask = async (container: string) =>
      (await tools.get("docker.containers.inspect")!.run({ container })) as {
        text: string;
        failed?: boolean;
        data: { similar: Array<{ name: string }> };
      };
    named = [
      ["dns.example.org", "dns", "net", "ghcr.io/example/resolver:2", "running"],
      ["garden.example.org", "garden", "garden", "ghcr.io/example/garden:next", "running"],
      ["garden-db", "db", "garden", "postgres:17", "exited"],
      ["garden.example.org-custoshome-old", "garden", "garden", "example/garden:1", "exited"],
      ["home-assistant", "ha", "home", "example/hub:1", "running"],
    ];
    try {
      const answer = await ask("garden");
      expect(answer).toMatchObject({
        failed: true,
        text: "No container with that name. Did you mean: garden.example.org (running), garden-db (exited)?",
        data: {
          error: { status: 404, message: "No container with that name." },
          similar: [
            { name: "garden.example.org", state: "running" },
            { name: "garden-db", state: "exited" },
          ],
          similar_total: 2,
        },
      });
      for (const [wanted, meant] of [
        ["dns", ["dns.example.org"]], // the compose service
        ["Resolver", ["dns.example.org"]], // the image
        ["postgres", ["garden-db"]],
        ["homeassistant", ["home-assistant"]], // separators do not count
        ["home_asistent", ["home-assistant"]], // typos
        ["my-assistant", ["home-assistant"]], // only a shared word
        ["x", []],
      ] as const)
        expect(
          (await ask(wanted)).data.similar.map((x) => x.name),
          wanted,
        ).toEqual(meant);
      expect((await ask("printer")).text).toBe(
        "No container with that name. None is similar either: containers.list with all true names every container.",
      );
      for (const tool of ["logs", "stats"])
        expect(await run(`docker.containers.${tool}`, { container: "dns" })).toBe(
          "No container with that name. Did you mean: dns.example.org (running)?",
        );
      named = Array.from({ length: 7 }, (_, i) => [
        `web-${i}`,
        "web",
        `p${i}`,
        "example/web:1",
        "running",
      ]);
      const many = await ask("web");
      expect(many.data.similar).toHaveLength(5);
      expect(many.text).toContain("web-4 (running) and 2 more?");
    } finally {
      named = null;
    }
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
      "1 image, 450.0 MB together; 0 unused by any container, 0 B (less on disk: images share layers):\n- postgres:17, 450.0 MB, created 2025-12-06, used by garden-db\n",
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
      "1 compose stack:\n- garden: 1 of 2 running, not complete\n  compose file: /srv/garden/compose.yaml,/srv/garden/compose.override.yaml\n  - db (garden-db): running, Up 3 days\n  - weather (weather): exited, Exited (1) 2 hours ago\n",
    );
    expect(await run("docker.volumes.list")).toBe(
      "2 volumes:\n- garden-data (local): used by garden-db\n- old-cache (local): used by no container\n",
    );
    expect(await run("docker.networks.list")).toBe(
      "2 networks:\n- bridge (bridge), 172.17.0.0/16\n- garden_default (bridge), 172.20.0.0/16: garden-db\n",
    );
  });

  it("answers every list as data too", async () => {
    const data = async (name: string, input: Record<string, unknown> = {}) =>
      (await tools.get(name)!.run(input)).data;
    expect(await data("docker.containers.list")).toEqual({
      containers: [
        {
          name: "garden-db",
          id: null,
          image: "postgres:17",
          state: "running",
          status: "Up 3 days",
          project: "garden",
          service: "db",
        },
      ],
    });
    expect(await data("docker.projects.list")).toEqual({
      projects: [
        {
          name: "garden",
          running: 1,
          total: 2,
          complete: false,
          compose_files: ["/srv/garden/compose.yaml", "/srv/garden/compose.override.yaml"],
          working_dir: "/srv/garden",
          containers: [
            {
              service: "db",
              name: "garden-db",
              image: "postgres:17",
              state: "running",
              status: "Up 3 days",
              running: true,
            },
            {
              service: "weather",
              name: "weather",
              image: "example/weather:1.2",
              state: "exited",
              status: "Exited (1) 2 hours ago",
              running: false,
            },
          ],
        },
      ],
      without_project: 0,
    });
    const inspect = (await data("docker.containers.inspect", { container: "weather" })) as {
      container: Record<string, unknown>;
    };
    expect(inspect.container).toMatchObject({
      name: "weather",
      state: "exited",
      health: "unhealthy",
      exit_code: 1,
      restarts: 4,
      restart_policy: "unless-stopped",
      finished: "2026-12-12T10:00:00Z",
      networks: [{ name: "bridge", ip: "172.17.0.9", ip6: null }],
      ports: [
        { port: 8080, protocol: "tcp", published: [{ host: "0.0.0.0", port: 18080 }] },
        { port: 9090, protocol: "udp", published: [] },
      ],
    });
    expect(JSON.stringify(inspect)).not.toContain("made-up-secret");
    expect(await data("docker.containers.stats", { container: "garden-db" })).toEqual({
      containers: [
        {
          name: "garden-db",
          memory: { used_bytes: 200_000_000, limit_bytes: 1_000_000_000 },
          cpu_percent: 40,
          network: { in_bytes: 5_000_000, out_bytes: 2_000_000 },
          processes: 12,
        },
      ],
    });
    expect(await data("docker.volumes.list")).toEqual({
      volumes: [
        { name: "garden-data", driver: "local", project: null, used_by: ["garden-db"] },
        { name: "old-cache", driver: "local", project: null, used_by: [] },
      ],
    });
    expect(await data("docker.networks.list")).toEqual({
      networks: [
        {
          name: "bridge",
          driver: "bridge",
          internal: false,
          project: null,
          subnets: ["172.17.0.0/16"],
          containers: [],
        },
        {
          name: "garden_default",
          driver: "bridge",
          internal: false,
          project: null,
          subnets: ["172.20.0.0/16"],
          containers: ["garden-db"],
        },
      ],
    });
    expect(await data("docker.images.list")).toEqual({
      size_bytes: 450_000_000,
      unused: 0,
      unused_size_bytes: 0,
      images: [
        {
          id: null,
          tags: ["postgres:17"],
          size_bytes: 450_000_000,
          created: "2025-12-06T05:46:40Z",
          used_by: ["garden-db"],
        },
      ],
    });
    expect(await data("docker.system.info")).toEqual({
      version: "29.0.0",
      os: "Made-up Linux",
      architecture: "x86_64",
      containers: { total: 2, running: 1, paused: 0, stopped: 1 },
      images: 1,
      cpus: 4,
      memory_bytes: 8_000_000_000,
    });
  });

  it("rebuilds the compose file of a stack without the values of its environment", async () => {
    const answer = await tools.get("docker.projects.compose")!.run({ project: "garden" });
    expect(answer.text).toBe(
      [
        "# Compose stack garden, rebuilt from its 2 containers (1 running).",
        "# The file itself lies on the Docker host: /srv/garden/compose.yaml,/srv/garden/compose.override.yaml",
        "# Values of environment variables, labels and commands are left out; names of volumes and",
        "# networks are the ones Docker uses (with the stack's prefix).",
        "name: garden",
        "services:",
        "  db:",
        "    # running: Up 3 days",
        '    image: "postgres:17"',
        '    container_name: "garden-db"',
        "    restart: unless-stopped",
        "    networks:",
        '      - "garden_default"',
        "    ports:",
        '      - "15432:5432"',
        '      - "127.0.0.1:9187:9187"',
        "    volumes:",
        '      - "garden_data:/data"',
        '      - "/srv/garden/init:/docker-entrypoint-initdb.d:ro"',
        "    environment:",
        '      "POSTGRES_PASSWORD": "…"',
        '      "PGDATA": "…"',
        "  weather:",
        "    # exited: Exited (1) 2 hours ago",
        '    image: "example/weather:1.2"',
        '    container_name: "weather"',
        "    restart: unless-stopped",
        "    depends_on:",
        '      - "db"',
        "    networks:",
        '      - "bridge"',
        "    environment:",
        '      "API_KEY": "…"',
        "",
      ].join("\n"),
    );
    const data = answer.data as { services: Array<Record<string, unknown>> };
    expect(data).toMatchObject({
      project: "garden",
      running: 1,
      total: 2,
      complete: false,
      compose_files: ["/srv/garden/compose.yaml", "/srv/garden/compose.override.yaml"],
    });
    expect(data.services[0]).toEqual({
      service: "db",
      name: "garden-db",
      image: "postgres:17",
      state: "running",
      status: "Up 3 days",
      running: true,
      restart: "unless-stopped",
      depends_on: [],
      network_mode: null,
      networks: ["garden_default"],
      ports: [
        { host: null, published: 15432, target: 5432, protocol: "tcp" },
        { host: "127.0.0.1", published: 9187, target: 9187, protocol: "tcp" },
      ],
      volumes: [
        { type: "volume", source: "garden_data", target: "/data", read_only: false },
        {
          type: "bind",
          source: "/srv/garden/init",
          target: "/docker-entrypoint-initdb.d",
          read_only: true,
        },
      ],
      environment: ["POSTGRES_PASSWORD", "PGDATA"],
    });
    expect(data.services[1]).toMatchObject({
      service: "weather",
      depends_on: ["db"],
      running: false,
    });
    expect(JSON.stringify(answer)).not.toContain("made-up-secret");
    expect(await run("docker.projects.compose", { project: "nothing" })).toBe(
      "No compose stack named nothing.",
    );
  });
});

describe("updating a container", () => {
  const PLAN = {
    step: "replace",
    container: "weather",
    image: "example/weather:1.2",
    to: "example/weather:1.3",
    image_id: id("b"),
    to_id: id("c"),
    kept: "weather-custoshome-old",
  };
  const input = { container: "weather", tag: "1.3" };
  beforeEach(() => {
    asked.length = 0;
    updating = null;
  });
  afterAll(() => {
    updating = null;
  });

  it("previews with a request that only reads", async () => {
    updating = { status: 200, body: PLAN };
    const p = String(await tools.get("docker.containers.replace")!.preview!(input));
    expect(p).toContain(
      "Would move weather from example/weather:1.2 (bbbbbbbbbbbb) to example/weather:1.3 (cccccccccccc).",
    );
    expect(p).toContain("kept, stopped, as weather-custoshome-old");
    expect(p).toContain("back up first");
    expect(asked).toEqual(["GET /custoshome/containers/weather/replace?tag=1.3"]);
  });

  it("takes each step and names its job", async () => {
    updating = { status: 202, body: { ...PLAN, job: 7 } };
    for (const [tool, step, says] of [
      ["images.pull", "pull?tag=1.3", "Pulling the image example/weather:1.3 for weather"],
      ["containers.replace", "replace?tag=1.3", "Moving weather from"],
      ["containers.restore", "restore", "Bringing back the old container of weather"],
      ["containers.forget", "forget", "Removing weather-custoshome-old"],
    ] as const) {
      asked.length = 0;
      const r = await tools
        .get(`docker.${tool}`)!
        .run(step.includes("tag") ? input : { container: "weather" });
      expect(asked).toEqual([`POST /custoshome/containers/weather/${step}`]);
      expect(r.text).toContain(says);
      expect(r.text).toContain("updates.list says when job 7 is done");
      expect(r.data).toMatchObject({ container: "weather", job: 7 });
      expect(r.failed).not.toBe(true);
    }
  });

  it("passes on why CustosHome refuses, and says when it is too old", async () => {
    const replace = tools.get("docker.containers.replace")!;
    updating = { status: 409, body: { message: "weather does not run." } };
    const r = await replace.run(input);
    expect(r).toMatchObject({ failed: true, text: "weather does not run. Nothing was changed." });
    updating = {
      status: 403,
      body: { message: "refused by CustosHome: path not on the reading list" },
    };
    expect((await replace.run(input)).text).toContain("update CustosHome first");
    updating = null;
    expect((await replace.run(input)).failed).toBe(true);
  });

  it("names similar containers, but takes no step for them", async () => {
    updating = { status: 404, body: { message: "No container wether." } };
    const r = await tools.get("docker.containers.forget")!.run({ container: "wether" });
    expect(r).toMatchObject({
      failed: true,
      text: "No container wether. Nothing was changed. Did you mean: weather (exited)?",
    });
    expect(asked).toEqual([
      "POST /custoshome/containers/wether/forget",
      "GET /containers/json?all=1",
    ]);
    // The container is there, only its old one is not: nothing to suggest.
    updating = { status: 404, body: { message: "No old container of weather is kept." } };
    const kept = await tools.get("docker.containers.forget")!.run({ container: "weather" });
    expect(kept.text).toBe("No old container of weather is kept. Nothing was changed.");
  });

  it("sends nothing for a name or tag that is none", async () => {
    for (const bad of [
      { container: "../weather" },
      { container: "weather", tag: "1.3&image=evil" },
      { container: "weather", tag: "evil:1" },
    ])
      expect((await tools.get("docker.containers.replace")!.run(bad)).failed).toBe(true);
    expect(asked).toEqual([]);
  });

  it("lists what runs and what is kept", async () => {
    updating = {
      status: 200,
      body: {
        jobs: [
          {
            id: 7,
            step: "pull",
            container: "weather",
            image: "example/weather:1.3",
            state: "failed",
            says: "no space left on device.",
            started: "2026-12-31T10:00:00.000Z",
            ended: "2026-12-31T10:01:00.000Z",
          },
        ],
        kept: [
          {
            container: "garden",
            image: "example/garden:2",
            state: "running",
            status: "Up 2 minutes (healthy)",
            kept: "garden-custoshome-old",
            kept_image: "example/garden:1",
          },
        ],
      },
    };
    const r = await tools.get("docker.updates.list")!.run({});
    expect(r.text).toContain("job 7, pull weather: failed, no space left on device.");
    expect(r.text).toContain("garden-custoshome-old with example/garden:1, for garden");
    expect(r.data).toEqual(updating.body);
    updating = null;
    expect((await tools.get("docker.updates.list")!.run({})).failed).toBe(true);
  });
});

describe("unused images", () => {
  const remove = () => tools.get("docker.images.remove")!;
  const list = async (input: Record<string, unknown> = {}) =>
    (await tools.get("docker.images.list")!.run(input)) as {
      text: string;
      data: { unused: number; images: Array<{ id: string; used_by: string[] }> };
    };
  beforeEach(() => {
    manyImages = true;
    removing = true;
    deleted.length = 0;
  });
  afterEach(() => {
    moreImages = [];
  });
  afterAll(() => {
    manyImages = false;
    removing = false;
  });
  const sensors = async () => {
    const answer = await tools.get("docker.service.sensors")!.run({});
    expect(answer.failed).toBeFalsy();
    expect(serviceProblems("sensors", answer.data)).toEqual([]);
    const all = (answer.data as { sensors: Array<{ id: string; affected?: object[] }> }).sensors;
    const one = (id: string) => all.find((s) => s.id === id)!;
    return { count: one("docker:images_unused"), size: one("docker:images_unused_size") };
  };

  it("counts them as a sensor like images.list, the largest first, without a normal range", async () => {
    moreImages = [
      image("7", [], { Size: 1_234_000_000 }),
      image("8", ["<none>:<none>"], {
        RepoDigests: ["example/moved@sha256:2"],
        Size: 300_000_000,
      }),
    ];
    const { count, size } = await sensors();
    expect(count).toEqual({
      id: "docker:images_unused",
      item: "docker:engine",
      name: "Images no container uses",
      name_de: "Images, die kein Container nutzt",
      value: (await list({ unused: true })).data.images.length,
      unit: null,
      affected: [
        // Neither tag nor repository: its short id.
        { id: "7".repeat(64), name: "7".repeat(12), detail: "1.2 GB, 2025-12-06" },
        { id: "8".repeat(64), name: "example/moved", detail: "300.0 MB, 2025-12-06" },
        { id: "c".repeat(64), name: "ghcr.io/example/garden", detail: "100.0 MB, 2025-12-06" },
        { id: "d".repeat(64), name: "example/old:1", detail: "100.0 MB, 2025-12-06" },
        { id: "e".repeat(64), name: "example/refused:1", detail: "100.0 MB, 2025-12-06" },
        {
          id: "f".repeat(64),
          name: "example/two:1, example/two:latest",
          detail: "100.0 MB, 2025-12-06",
        },
      ],
    });
    expect(size).toEqual({
      id: "docker:images_unused_size",
      item: "docker:engine",
      name: "Size of the unused images",
      name_de: "Speicher der ungenutzten Images",
      value: 1.93,
      unit: "GB",
    });
  });

  it("names the 20 largest in the sensor and still counts all", async () => {
    moreImages = Array.from({ length: 30 }, (_, n) =>
      image("0", [`example/many:${n}`], {
        Id: `sha256:${String(n).padStart(64, "0")}`,
        Size: 200_000_000 + n * 1_000_000,
      }),
    );
    const { count } = await sensors();
    expect(count).toMatchObject({ value: 34 });
    expect(count.affected!.map((a) => (a as { name: string }).name)).toEqual(
      Array.from({ length: 20 }, (_, n) => `example/many:${29 - n}`),
    );
  });

  it("says that the numbers of the images are unknown when Docker does not list them", async () => {
    moreImages = null;
    const { count, size } = await sensors();
    expect(count).toMatchObject({ value: null });
    expect(count).not.toHaveProperty("affected");
    expect(size).toMatchObject({ value: null, unit: "GB" });
  });

  it("names who uses an image, by its id and also when the container is stopped", async () => {
    const all = await list();
    expect(all.data.images.map((i) => i.used_by)).toEqual([
      ["garden"],
      ["weather"],
      [],
      [],
      [],
      [],
    ]);
    expect(all.text).toContain("4 unused by any container, 400.0 MB");
    expect(all.text).toContain(
      "- <none> from ghcr.io/example/garden, id aaaaaaaaaaaa, 100.0 MB, created 2025-12-06, used by garden\n",
    );
  });

  it("lists only the unused ones", async () => {
    const unused = await list({ unused: true });
    expect(unused.data.images.map((i) => i.id[0])).toEqual(["c", "d", "e", "f"]);
    expect(unused.text).not.toContain("used by garden");
  });

  it("previews without removing, and keeps what is in use", async () => {
    const p = String(
      await remove().preview!({ images: ["c".repeat(12), id("d"), id("a"), id("b")] }),
    );
    expect(p).toContain("Would remove 2 images for good, up to 200.0 MB");
    expect(p).toContain("- example/old:1, id dddddddddddd");
    expect(p).toMatch(/Would stay:\n.*used by garden\n.*used by weather\n/);
    expect(deleted).toEqual([]);
  });

  it("removes exactly the given unused images, by full id, each once", async () => {
    const r = await remove().run({ images: ["c".repeat(12), id("c"), id("a"), id("b"), id("9")] });
    expect(deleted).toEqual([`/images/${id("c")}`]);
    expect(r.text).toContain("Removed 1 image, up to 100.0 MB");
    expect(r.text).toContain("999999999999: no image with this id");
    expect(r.data).toMatchObject({
      removed: [{ id: "c".repeat(64) }],
      kept: [{ id: "a".repeat(64) }, { id: "b".repeat(64) }, { id: "9".repeat(64) }],
    });
  });

  it("keeps an image with several tags, which Docker removes only when forced", async () => {
    const r = await remove().run({ images: [id("f")] });
    expect(r.text).toContain("example/two:1, example/two:latest, id ffffffffffff");
    expect(r.text).toContain("has several tags");
    expect(deleted).toEqual([]);
  });

  it("says why Docker refused an image", async () => {
    const r = await remove().run({ images: [id("e")] });
    expect(r.failed).toBe(true);
    expect(r.text).toContain("Nothing was removed.");
    expect(r.text).toContain("image is being used by a build");
  });

  it("is locked for AI assistants until allowed in its own row, and needs only delete", () => {
    expect(remove().assistant).toBe("none");
    expect(remove().rights).toEqual(["D"]);
  });

  it("passes on why a proxy refuses to remove", async () => {
    removing = false;
    const r = await remove().run({ images: [id("c")] });
    expect(r.failed).toBe(true);
    expect(r.text).toContain("refused by the proxy");
  });

  it("asks nothing for a bad id", async () => {
    const before = asked.length;
    const r = await remove().run({ images: ["../containers/garden"] });
    expect(r.failed).toBe(true);
    expect(asked.length).toBe(before);
  });
});
