import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { parseManifestText } from "@basis-app/packages";
import { describe, expect, it } from "vitest";

/** The pass-through description of the domusvox package: which upstream tools count as reading. */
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
};
const reads = (tool: string) => upstream.read.some((r) => new RegExp(r, "u").test(tool));

describe("domusvox pass-through", () => {
  it("takes the address and a sealed AI key from its own settings", () => {
    expect(manifest.contents).toEqual({
      mcpUpstream: "contents/upstream.yaml",
      discovery: "contents/discovery.yaml",
    });
    const types = Object.fromEntries(manifest.settings.map((s) => [s.key, s.type]));
    expect(types[upstream.address]).toBe("address");
    expect(upstream.path).toBe("/mcp");
    expect(upstream.signIn.kind).toBe("token");
    expect(types[upstream.signIn.setting]).toBe("secret");
  });

  it("puts every tool into the group house", () => {
    expect(upstream.separator).toBeUndefined();
    expect(upstream.other).toBe("house");
  });

  it("counts only tools that read as reading", () => {
    for (const tool of [
      "list_homes",
      "house_overview",
      "describe_room",
      "search_catalogue",
      "house_state",
      "check_house",
      "list_rules",
      "describe_fuse_box",
      "list_suggestions",
    ])
      expect(reads(tool), tool).toBe(true);
    for (const tool of [
      "suggest_place",
      "suggest_part",
      "suggest_circuit",
      "suggest_remove",
      "discard_suggestion",
      "list_homes_and_delete",
      "describe_room_then_remove",
    ])
      expect(reads(tool), tool).toBe(false);
  });
});
