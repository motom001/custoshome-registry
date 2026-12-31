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
  default?: string;
  help?: string;
  options?: { value: string; label: string; de: { label: string } }[];
  de: { help?: string };
}
const manifest = read("manifest.yaml") as {
  instances: string;
  contents: Record<string, string>;
  settings: Setting[];
};
const setting = (key: string) => manifest.settings.find((s) => s.key === key)!;

describe("file_storage", () => {
  it("brings the settings CustosHome reads by name, with sealed secrets", () => {
    expect(manifest.settings.map((s) => [s.key, s.type])).toEqual([
      ["protocol", "choice"],
      ["server", "text"],
      ["folder", "text"],
      ["user", "text"],
      ["password", "secret"],
      ["private_key", "secret"],
      ["fingerprint", "text"],
    ]);
    // The start folder is a decision, never left out.
    expect(setting("folder").required).toBe(true);
    expect(manifest.instances).toBe("many");
    expect(manifest.contents).toEqual({ fileStorage: "contents/storage.yaml" });
    expect(read("contents/storage.yaml")).toEqual({ maxMB: 200 });
  });

  it("starts with SFTP and warns of plain FTP in both languages", () => {
    const protocol = setting("protocol");
    expect(protocol.default).toBe("sftp");
    expect(protocol.options!.map((o) => o.value)).toEqual([
      "sftp",
      "webdav",
      "ftps",
      "ftps_implicit",
      "ftp",
    ]);
    const ftp = protocol.options!.at(-1)!;
    expect(ftp.label).toContain("not encrypted");
    expect(ftp.de.label).toContain("unverschlüsselt");
    expect(protocol.help).toMatch(/^Warning/u);
    expect(protocol.de.help).toMatch(/^Achtung/u);
  });
});
