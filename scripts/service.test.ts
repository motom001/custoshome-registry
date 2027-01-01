import { readdirSync, readFileSync } from "node:fs";
import { join } from "node:path";
import { fileURLToPath } from "node:url";
import { parse } from "yaml";
import { describe, expect, it } from "vitest";
import { serviceProblems } from "./service.ts";

// Made-up services only.
const item = {
  id: "demo:app",
  name: "Demo",
  kind: "app",
  status: "ok",
  reasons: [],
  version: "1.2.3",
};

describe("service 1", () => {
  it("takes items and sensors in the shared language", () => {
    expect(
      serviceProblems("items", {
        items: [
          { ...item, lookup: { from: "github", repo: "example-owner/example-app" } },
          {
            ...item,
            id: "demo:two",
            status: "down",
            reasons: [{ id: "stopped", detail: "exit code 1" }],
            version: null,
            reported: { update: true, version: "1.3.0" },
          },
        ],
      }),
    ).toEqual([]);
    const sensor = { item: "demo:app", name: "Queue", name_de: "Warteschlange", unit: null };
    expect(
      serviceProblems("sensors", {
        sensors: [
          { ...sensor, id: "demo:queue", value: 3, normal: { max: 10 } },
          { ...sensor, id: "demo:on", value: null, normal: { is: true } },
        ],
      }),
    ).toEqual([]);
  });

  it("takes the address for the browser, without credentials and query", () => {
    const at = (address: unknown) => [
      ...serviceProblems("items", { address, items: [item] }),
      ...serviceProblems("sensors", { address, sensors: [] }),
    ];
    for (const good of ["https://demo.example.org", "http://192.0.2.10:8123/demo"])
      expect(at(good)).toEqual([]);
    for (const wrong of [
      "demo.example.org",
      "https://me:secret@demo.example.org",
      "https://demo.example.org/?token=1",
      null,
    ])
      expect(at(wrong)).toHaveLength(2);
  });

  it("names what does not fit: ok with a reason, a problem without one, an id twice", () => {
    const wrong = (more: object) => serviceProblems("items", { items: [{ ...item, ...more }] });
    expect(wrong({ reasons: [{ id: "stopped" }] })).not.toEqual([]);
    expect(wrong({ status: "down" })).not.toEqual([]);
    expect(wrong({ status: "broken" })).not.toEqual([]);
    expect(wrong({ id: "app" })).not.toEqual([]);
    expect(serviceProblems("items", { items: [item, item] })).toEqual(["demo:app is there twice"]);
  });
});

describe("packages that declare service", () => {
  const root = fileURLToPath(new URL("../packages", import.meta.url));
  const read = (...path: string[]) => readFileSync(join(root, ...path), "utf8");
  type Manifest = { contents?: Record<string, string>; code: { tools: { name: string }[] } };
  const manifest = (p: string) => parse(read(p, "manifest.yaml")) as Manifest;
  const declaring = readdirSync(root).filter((p) => !!manifest(p).contents?.service);

  it("are these", () => {
    expect(declaring.sort()).toEqual([
      "adguard_home",
      "docker",
      "fritzbox",
      "github",
      "home_assistant",
      "omada",
    ]);
  });

  it.each(declaring)("%s names its tools, checks its answers and helps in two languages", (p) => {
    type Help = { name: string; means: string; steps: string[] };
    const entries = parse(read(p, manifest(p).contents!.service!)) as Array<
      Help & { key: string; tool?: string; de?: Help }
    >;
    const named = entries.flatMap((e) => (e.tool ? [e.tool] : []));
    const own = manifest(p).code.tools.map((t) => t.name);
    expect(named.sort()).toEqual(own.filter((n) => n.startsWith("service.")).sort());
    const tests = readdirSync(join(root, p, "tests")).filter((f) => f.endsWith(".test.ts"));
    expect(tests.some((f) => read(p, "tests", f).includes("serviceProblems("))).toBe(true);

    const help = entries.filter((e) => e.key.startsWith("service.help."));
    const reasons = help.map((e) => e.key.slice("service.help.".length, -":1".length));
    for (const e of help) {
      for (const h of [e, e.de!])
        for (const text of [h.name, h.means, ...h.steps]) {
          expect(text.trim(), e.key).not.toBe("");
          expect(text.length, e.key).toBeLessThanOrEqual(500);
        }
      expect(e.steps.length, e.key).toBeGreaterThan(0);
      expect(e.de!.steps.length, e.key).toBe(e.steps.length);
    }
    // Every reason the code can give has its help, and no help is left over.
    const code = read(p, "code", "main.c");
    const given = [...code.matchAll(/service_because\([^,;]+,[^,;]+, "([a-z_]+)"/gu)].map(
      (m) => m[1]!,
    );
    expect(given.length).toBeGreaterThan(2);
    expect(given.filter((r) => !reasons.includes(r))).toEqual([]);
    expect(reasons.filter((r) => !code.includes(`"${r}"`))).toEqual([]);
  });

  it("share one service.h", () => {
    const first = read(declaring[0]!, "code", "service.h");
    for (const p of declaring) expect(read(p, "code", "service.h") === first, p).toBe(true);
  });

  it("share one service_address.h, where they name an address", () => {
    const naming = declaring.filter((p) =>
      readdirSync(join(root, p, "code")).includes("service_address.h"),
    );
    expect(naming).toEqual(["adguard_home", "fritzbox", "home_assistant", "omada"]);
    const first = read(naming[0]!, "code", "service_address.h");
    for (const p of naming) expect(read(p, "code", "service_address.h") === first, p).toBe(true);
  });
});
