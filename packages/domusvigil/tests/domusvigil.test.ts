import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { parseManifestText } from "@basis-app/packages";
import { describe, expect, it } from "vitest";

/** The pass-through description of the domusvigil package: which upstream tools count as reading. */
const dir = fileURLToPath(new URL("..", import.meta.url));
const read = (path: string) => parseManifestText(readFileSync(`${dir}${path}`, "utf8")).value;
const manifest = read("manifest.yaml") as {
  contents: Record<string, string>;
  settings: { key: string; type: string }[];
};
const upstream = read("contents/upstream.yaml") as {
  address: string;
  path: string;
  signIn: { kind: string; setting: string };
  separator?: string;
  other: string;
  read: string[];
  limit: number;
};
const reads = (tool: string) => upstream.read.some((r) => new RegExp(r, "u").test(tool));

describe("domusvigil pass-through", () => {
  it("takes the address and a sealed key from its own settings", () => {
    const types = Object.fromEntries(manifest.settings.map((s) => [s.key, s.type]));
    expect(types[upstream.address]).toBe("address");
    expect(upstream.path).toBe("/mcp");
    expect(upstream.signIn.kind).toBe("token");
    expect(types[upstream.signIn.setting]).toBe("secret");
  });

  it("adds nothing to what DomusVigil asks CustosHome, so it never watches itself", () => {
    // `service` would put it into service.items.list and service.sensors.list.
    expect(manifest.contents).toEqual({
      mcpUpstream: "contents/upstream.yaml",
      discovery: "contents/discovery.yaml",
    });
  });

  it("puts every tool into the group home and leaves room for a whole answer", () => {
    expect(upstream.separator).toBeUndefined();
    expect(upstream.other).toBe("home");
    expect(upstream.limit).toBeGreaterThanOrEqual(20_000);
  });

  it("counts only the four listing tools as reading", () => {
    for (const tool of ["list_open_faults", "list_services", "list_updates", "list_history"])
      expect(reads(tool), tool).toBe(true);
    for (const tool of ["install_update", "mute_fault", "list_updates_and_install", "list_keys"])
      expect(reads(tool), tool).toBe(false);
  });
});
