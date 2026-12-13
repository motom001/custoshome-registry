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
 * The jellyfin package in the real runner of @basis-app/packages, against a made-up Jellyfin with the paths of its
 * REST API. Made-up data only. Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const KEY = "0123456789abcdef0123456789abcdef";
const MIN = 600_000_000; // ticks of one minute

const FILM = {
  Id: "f1",
  Name: "Mountain Film",
  Type: "Movie",
  ProductionYear: 2019,
  RunTimeTicks: 102 * MIN,
  CommunityRating: 7.46,
  DateCreated: "2026-12-12T18:00:00.0000000Z",
};
const EPISODE = {
  Id: "e1",
  Name: "The Harbour",
  Type: "Episode",
  SeriesName: "Example Series",
  ParentIndexNumber: 2,
  IndexNumber: 4,
  ProductionYear: 2024,
  RunTimeTicks: 45 * MIN,
  DateCreated: "2026-12-13T07:00:00.0000000Z",
};
const ALBUM = { Id: "a1", Name: "Test Album", Type: "MusicAlbum", ProductionYear: 2001 };
const LIBRARIES = [
  {
    Name: "Films",
    CollectionType: "movies",
    Locations: ["/media/films"],
    ItemId: "l1",
    RefreshStatus: "Idle",
  },
  {
    Name: "Series",
    CollectionType: "tvshows",
    Locations: ["/media/series", "/media/more-series"],
    ItemId: "l2",
    RefreshStatus: "Active",
  },
];
const SESSIONS = [
  {
    UserName: "family",
    Client: "Jellyfin Android TV",
    DeviceName: "Living room TV",
    NowPlayingItem: EPISODE,
    PlayState: { PositionTicks: 18 * MIN, IsPaused: true, PlayMethod: "Transcode" },
  },
  { UserName: "guest", Client: "Jellyfin Web", DeviceName: "Browser" },
];
const TASKS = [
  {
    Name: "Scan media library",
    Category: "Library",
    State: "Running",
    CurrentProgressPercentage: 42.3,
    LastExecutionResult: { Status: "Completed", EndTimeUtc: "2026-12-13T03:00:12Z" },
  },
  {
    Name: "Extract chapter images",
    Category: "Library",
    State: "Idle",
    LastExecutionResult: { Status: "Failed", EndTimeUtc: "2026-12-13T02:10:00Z" },
  },
  { Name: "Clean up logs", Category: "Maintenance", State: "Idle" },
];

let server: Server;
let jellyfin: string;
const asked: string[] = [];
let tools: Map<string, PackageToolHandle>;
let key = KEY;
const answers: string[] = [];

beforeAll(async () => {
  server = createServer((req, res) => {
    asked.push(`${req.method} ${req.url}`);
    const json = (body: unknown) => {
      res.setHeader("content-type", "application/json");
      res.end(JSON.stringify(body));
    };
    if (req.headers.authorization !== `MediaBrowser Token="${KEY}"`)
      return void res.writeHead(401).end();
    if (req.method !== "GET") return void res.writeHead(405).end();
    const url = new URL(req.url ?? "/", "http://jellyfin");
    const q = url.searchParams;
    switch (url.pathname) {
      case "/System/Info":
        return json({
          ServerName: "Media server",
          Version: "12.0.1",
          HasUpdateAvailable: true,
          HasPendingRestart: false,
        });
      case "/Items/Counts":
        return json({
          MovieCount: 120,
          SeriesCount: 8,
          EpisodeCount: 310,
          AlbumCount: 40,
          SongCount: 512,
          BookCount: 0,
        });
      case "/Sessions":
        return json(SESSIONS);
      case "/Library/VirtualFolders":
        return json(LIBRARIES);
      case "/ScheduledTasks":
        return json(TASKS);
      case "/Items": {
        if (q.get("sortBy") === "DateCreated") {
          const items = q.get("includeItemTypes") === "Movie" ? [FILM] : [EPISODE, FILM];
          return json({ Items: items, TotalRecordCount: items.length === 1 ? 1 : 57 });
        }
        const term = (q.get("searchTerm") ?? "").toLowerCase();
        const items = [FILM, EPISODE, ALBUM].filter(
          (i) =>
            i.Name.toLowerCase().includes(term) &&
            (q.get("includeItemTypes") ?? "").split(",").includes(i.Type),
        );
        return json({ Items: items, TotalRecordCount: items.length });
      }
    }
    res.writeHead(404).end();
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  jellyfin = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/jellyfin.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/jellyfin");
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
  runner.useSettings(async () => ({ address: `${jellyfin}/`, api_key: key }));
  await runner.load([
    {
      id: "jellyfin",
      name: "Jellyfin",
      version: "0.1.0",
      module,
      code: code!,
      confirmed: [jellyfin],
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

describe("jellyfin package", () => {
  it("offers six tools, all read-only", () => {
    expect([...tools.keys()].sort()).toEqual([
      "jellyfin.items.latest",
      "jellyfin.items.search",
      "jellyfin.libraries.list",
      "jellyfin.sessions.list",
      "jellyfin.system.info",
      "jellyfin.tasks.list",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
  });

  it("shows what is playing", async () => {
    const { text, data } = await call("jellyfin.sessions.list");
    expect(text).toBe(
      "1 playing, 2 clients connected:\n" +
        "- family on Living room TV (Jellyfin Android TV): Example Series – S2E4 The Harbour, 40%, paused, transcoding\n",
    );
    expect(data).toMatchObject({
      sessions: [
        {
          user: "family",
          playing: { id: "e1", kind: "episode", season: 2, episode: 4, minutes: 45 },
          position_minutes: 18,
          paused: true,
          method: "Transcode",
        },
        { user: "guest", playing: null },
      ],
    });
  });

  it("lists libraries with folders and a running scan", async () => {
    expect(await run("jellyfin.libraries.list")).toBe(
      "2 libraries:\n- Films (movies): /media/films\n- Series (tvshows): /media/series, /media/more-series, scan: Active\n",
    );
  });

  it("searches the library, by kind too, and encodes the input", async () => {
    const { text, data } = await call("jellyfin.items.search", { query: "film" });
    expect(text).toBe("Found: 1\n- Mountain Film (2019), movie, 1:42 h\n");
    expect(data).toMatchObject({
      items: [{ id: "f1", kind: "movie", year: 2019, minutes: 102, rating: 7.5 }],
      total: 1,
    });
    expect(await run("jellyfin.items.search", { query: "album", kind: "album" })).toBe(
      "Found: 1\n- Test Album (2001), album\n",
    );
    expect(await run("jellyfin.items.search", { query: "x&isFavorite=true" })).toBe(
      "Nothing in the library fits.",
    );
    expect(asked.some((a) => a.includes("searchTerm=x%26isFavorite%3Dtrue&"))).toBe(true);
  });

  it("lists the latest additions", async () => {
    expect(await run("jellyfin.items.latest", { limit: 2 })).toBe(
      "Added last: 2 of 57\n" +
        "- Example Series – S2E4 The Harbour, episode, 45 min, added 2026-12-13\n" +
        "- Mountain Film (2019), movie, 1:42 h, added 2026-12-12\n",
    );
    expect(asked).toContain(
      "GET /Items?recursive=true&limit=2&sortBy=DateCreated&sortOrder=Descending&includeItemTypes=Movie,Episode,MusicAlbum&fields=ProductionYear,DateCreated",
    );
    expect(await run("jellyfin.items.latest", { kind: "movie" })).toContain("Added last: 1\n");
  });

  it("lists scheduled tasks and flags failures", async () => {
    expect(await run("jellyfin.tasks.list")).toBe(
      "3 tasks, 1 running, 1 failed last time:\n" +
        "- Scan media library (Library): running, 42%\n" +
        "- Extract chapter images (Library): last Failed 2026-12-13T02:10\n" +
        "- Clean up logs (Maintenance): never ran\n",
    );
  });

  it("gives an overview", async () => {
    expect(await run("jellyfin.system.info")).toBe(
      "Media server, Jellyfin 12.0.1, reachable. An update is available.\n" +
        "Library: 120 movies, 8 series, 310 episodes, 40 albums, 512 songs, 0 books.\n" +
        "Clients: 2 connected, 1 playing.\n",
    );
  });

  it("only reads, and never shows the API key", async () => {
    expect(asked.every((a) => a.startsWith("GET /"))).toBe(true);
    expect(answers.join("\n")).not.toContain(KEY);
  });

  it("explains a wrong key and refuses a broken one", async () => {
    key = "wrong";
    expect(await run("jellyfin.system.info")).toBe(
      "Jellyfin does not accept the API key (401). Check it under Settings of the package.",
    );
    key = 'abc", "X-Other": "1';
    expect(await run("jellyfin.system.info")).toBe(
      "The API key of Jellyfin in the settings holds characters a key never has.",
    );
    key = KEY;
  });
});
