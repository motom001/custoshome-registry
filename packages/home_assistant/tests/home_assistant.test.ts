import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { parseManifestText } from "@basis-app/packages";
import { describe, expect, it } from "vitest";

/** The manifest of the home_assistant package: code only, its own address and a sealed token. */
const dir = fileURLToPath(new URL("..", import.meta.url));
const manifest = parseManifestText(readFileSync(`${dir}manifest.yaml`, "utf8")).value as {
  contents: Record<string, string>;
  code: {
    addresses: string[];
    settings: { key: string; type: string }[];
    tools: { name: string }[];
  };
};

describe("home_assistant manifest", () => {
  it("brings code with an address and a sealed token, and no pass-through any more", () => {
    expect(manifest.contents).toEqual({
      home: "contents/home.yaml",
      service: "contents/service.yaml",
      discovery: "contents/discovery.yaml",
    });
    const types = Object.fromEntries(manifest.code.settings.map((s) => [s.key, s.type]));
    expect(types).toEqual({ url: "address", token: "secret" });
    expect(manifest.code.addresses).toEqual(["url"]);
  });

  it("keeps the tool count small: 20 tools for all of Home Assistant", () => {
    expect(manifest.code.tools).toHaveLength(20);
  });
});
