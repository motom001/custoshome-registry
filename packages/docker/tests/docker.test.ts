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
 * The docker package in the real runner of @basis-app/packages, against a made-up socket proxy. Made-up data only.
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
  },
  {
    Names: ["/weather"],
    Image: "example/weather:1.2",
    State: "exited",
    Status: "Exited (1) 2 hours ago",
  },
];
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
  HostConfig: { RestartPolicy: { Name: "unless-stopped" } },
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
      return json(url.searchParams.get("all") === "1" ? CONTAINERS : CONTAINERS.slice(0, 1));
    if (url.pathname === "/containers/weather/json") return json(INSPECT);
    if (url.pathname === "/containers/weather/logs") {
      res.setHeader("content-type", "application/vnd.docker.multiplexed-stream");
      return void res.end(
        Buffer.concat([frame(1, "starting\n"), frame(2, "error: no answer from example.org\n")]),
      );
    }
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
  it("offers five tools, all read-only", () => {
    expect([...tools.keys()].sort()).toEqual([
      "docker.containers.inspect",
      "docker.containers.list",
      "docker.containers.logs",
      "docker.images.list",
      "docker.system.info",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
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
});
