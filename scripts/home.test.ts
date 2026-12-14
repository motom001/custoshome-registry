import { existsSync, readdirSync, readFileSync } from "node:fs";
import { join } from "node:path";
import { fileURLToPath } from "node:url";
import { parse } from "yaml";
import { describe, expect, it } from "vitest";
import { homeProblems } from "./home.ts";

// Made-up devices only.
const lamp = {
  id: "demo:lamp-1",
  name: "Hall lamp",
  room: "Hall",
  kind: "dimmable_light",
  values: {
    on_off: { value: true, changed: "2026-12-13T07:12:00Z" },
    level: { value: 40, unit: "%" },
  },
  other: { effect: { value: "none" } },
  reachable: true,
};

describe("home 1", () => {
  it("takes an answer in the shared language, with fields of the package's own", () => {
    expect(homeProblems("devices.get", { ...lamp, product: "Demo bulb" })).toEqual([]);
    expect(homeProblems("devices.list", { devices: [lamp], total: 1 })).toEqual([]);
    expect(
      homeProblems("rooms.list", {
        rooms: [{ id: "demo:hall", name: "Hall", in: null, devices: 1 }],
      }),
    ).toEqual([]);
    expect(
      homeProblems("scenes.list", { scenes: [{ id: "demo:s1", name: "Evening", room: null }] }),
    ).toEqual([]);
  });

  it("names what does not fit: a kind, a unit, a value outside the table, a time", () => {
    expect(
      homeProblems("devices.get", {
        ...lamp,
        kind: "lamp",
        values: {
          level: { value: 0.4, unit: "0-1" },
          dim: { value: 0.4 },
          on_off: { value: true, changed: "2026-12-13T07:12:00+01:00" },
        },
      }),
    ).toEqual([
      "/kind must be equal to one of the allowed values",
      "/values must NOT have additional properties: dim",
      '/values/on_off/changed must match pattern "^\\d{4}-\\d{2}-\\d{2}T\\d{2}:\\d{2}(:\\d{2}(\\.\\d+)?)?Z$"',
      "/values/level/unit must be equal to constant",
    ]);
    expect(
      homeProblems("rooms.list", { rooms: [{ id: "hall", name: "Hall", devices: 1 }] }),
    ).toEqual([
      "/rooms/0 must have required property 'in'",
      '/rooms/0/id must match pattern "^[a-z][a-z0-9_]*:.+$"',
    ]);
  });
});

describe("packages that declare home", () => {
  const root = fileURLToPath(new URL("../packages", import.meta.url));
  const declaring = readdirSync(root).filter((p) => {
    const m = parse(readFileSync(join(root, p, "manifest.yaml"), "utf8")) as {
      contents?: Record<string, string>;
    };
    return !!m.contents?.home;
  });

  it("name only tools they bring, and check their answers in their own tests", () => {
    expect(declaring.sort()).toEqual(["home_assistant", "homey", "hue", "zigbee2mqtt"]);
    for (const p of declaring) {
      const m = parse(readFileSync(join(root, p, "manifest.yaml"), "utf8")) as {
        contents: Record<string, string>;
        code: { tools: { name: string }[] };
      };
      const own = new Set(m.code.tools.map((t) => t.name));
      const entries = parse(readFileSync(join(root, p, m.contents.home!), "utf8")) as {
        tool: string;
      }[];
      expect(
        entries.filter((e) => !own.has(e.tool)),
        p,
      ).toEqual([]);
      const tests = readdirSync(join(root, p, "tests"))
        .filter((f) => f.endsWith(".test.ts"))
        .map((f) => readFileSync(join(root, p, "tests", f), "utf8"))
        .join("\n");
      expect(existsSync(join(root, p, "tests")) && tests.includes("homeProblems("), p).toBe(true);
    }
  });
});
