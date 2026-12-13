import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { parseManifestText } from "@basis-app/packages";
import { describe, expect, it } from "vitest";

/** The pass-through description of the home_assistant package: which upstream tools count as reading. */
const dir = fileURLToPath(new URL("..", import.meta.url));
const read = (path: string) => parseManifestText(readFileSync(`${dir}${path}`, "utf8")).value;
const manifest = read("manifest.yaml") as {
  contents: Record<string, string>;
  code: { settings: { key: string; type: string }[] };
};
const upstream = read("contents/upstream.yaml") as {
  address: string;
  signIn: { kind: string; setting: string };
  read: string[];
};
const reads = (tool: string) => upstream.read.some((r) => new RegExp(r, "u").test(tool));

describe("home_assistant pass-through", () => {
  it("takes the address and a sealed token from its own settings", () => {
    expect(manifest.contents).toEqual({
      mcpUpstream: "contents/upstream.yaml",
      discovery: "contents/discovery.yaml",
    });
    const types = Object.fromEntries(manifest.code.settings.map((s) => [s.key, s.type]));
    expect(types[upstream.address]).toBe("address");
    expect(upstream.signIn.kind).toBe("token");
    expect(types[upstream.signIn.setting]).toBe("secret");
  });

  it("counts only tools that read as reading", () => {
    for (const tool of [
      "homeassistant__GetLiveContext",
      "homeassistant__render_template",
      "homeassistant__search_actions",
      "llm__GetDateTime",
      "automation__list_automations",
      "automation__get_config",
      "config__get_area_settings",
      "config__get_entity_settings",
      "config__search_integrations",
      "history__get_history",
      "history__search_statistics",
      "repairs__get_issues",
      "search__search",
      "system_log__get_entries",
      "trace__list_traces",
    ])
      expect(reads(tool), tool).toBe(true);
    for (const tool of [
      "intent__HassTurnOn",
      "intent__HassTurnOff",
      "light__HassLightSet",
      "homeassistant__call_action",
      "assist_satellite__broadcast",
      "config__create_area",
      "config__delete_area",
      "config__update_entity_settings",
      "config__remove_entity",
      "config__reload_config_entry",
      "config__start_flow",
      "repairs__start_fix_flow",
      "energy__update_preferences",
    ])
      expect(reads(tool), tool).toBe(false);
  });
});
