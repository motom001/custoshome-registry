import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { parseManifestText } from "@basis-app/packages";
import { describe, expect, it } from "vitest";

const dir = fileURLToPath(new URL("..", import.meta.url));
const read = (path: string) => parseManifestText(readFileSync(`${dir}${path}`, "utf8")).value;
interface Setting {
  key: string;
  type: string;
  required?: boolean;
}
const manifest = read("manifest.yaml") as { instances: string; settings: Setting[] };
const setting = (key: string) => manifest.settings.find((s) => s.key === key)!;

describe("webdav", () => {
  it("brings the settings CustosHome reads by name", () => {
    expect(manifest.settings.map((s) => [s.key, s.type])).toEqual([
      ["server", "text"],
      ["folder", "text"],
      ["user", "text"],
      ["password", "secret"],
      ["fingerprint", "text"],
    ]);
    // The start folder is a decision, never left out.
    expect(setting("folder").required).toBe(true);
    expect(manifest.instances).toBe("many");
    expect(read("contents/storage.yaml")).toEqual({ protocols: ["webdav"], maxMB: 200 });
  });

  it("fills in the address of a server found in the network", () => {
    const signs = read("contents/discovery.yaml") as { key: string; values: object }[];
    expect(signs.map((s) => [s.key, s.values])).toEqual([
      ["mdns:_webdavs._tcp", { server: "https://{host}:{port}/" }],
      ["mdns:_webdav._tcp", { server: "http://{host}:{port}/" }],
    ]);
  });
});
