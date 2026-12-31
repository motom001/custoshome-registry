import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { parseManifestText } from "@basis-app/packages";
import { describe, expect, it } from "vitest";

/** The pass-through description of the domuspagina package: which upstream tools count as reading. */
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
  uploads: { tool: string; path: string; maxMB: number; endings: string[] }[];
};
const reads = (tool: string) => upstream.read.some((r) => new RegExp(r, "u").test(tool));

describe("domuspagina pass-through", () => {
  it("takes the address and a sealed key from its own settings", () => {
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

  it("lets CustosHome pass a ZIP file on to the address DomusPagina names", () => {
    expect(upstream.uploads).toHaveLength(1);
    const [upload] = upstream.uploads;
    expect(upload).toMatchObject({ tool: "upload_link", maxMB: 50, endings: ["zip"] });
    const path = new RegExp(`(?:${upload!.path})$`, "u");
    expect(path.exec("/upload/made-up_token123")?.[0]).toBe("/upload/made-up_token123");
    expect(path.test("/upload/made-up/../mcp")).toBe(false);
  });

  it("puts every tool into the group sites", () => {
    expect(upstream.separator).toBeUndefined();
    expect(upstream.other).toBe("sites");
  });

  it("counts only tools that read as reading", () => {
    for (const tool of ["list_sites", "list_files", "read_file", "show_log"])
      expect(reads(tool), tool).toBe(true);
    for (const tool of [
      "publish_files",
      "upload_link",
      "restart_site",
      "go_back",
      "read_file_then_publish",
      "list_sites_and_remove",
    ])
      expect(reads(tool), tool).toBe(false);
  });
});
