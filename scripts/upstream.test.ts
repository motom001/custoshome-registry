import { readFileSync, readdirSync } from "node:fs";
import { describe, expect, it } from "vitest";
import * as up from "./upstream.mjs";

describe("upstream.yaml", () => {
  const packages = up.readConfig(readFileSync("upstream.yaml", "utf8"));

  it("has an entry for every package and none for a package that does not exist", () => {
    expect(Object.keys(packages).sort()).toEqual(readdirSync("packages").sort());
  });

  it("names why a package has nothing to watch", () => {
    const silent = Object.entries<{ watch: unknown[]; note?: string }>(packages)
      .filter(([, entry]) => !entry.watch.length && !entry.note)
      .map(([id]) => id);
    expect(silent).toEqual([]);
  });
});

describe("readConfig", () => {
  const one = (source: string) => `packages:\n  x:\n    docs: https://x\n    watch:\n${source}`;

  it("refuses an unknown kind, a page without pattern and a known that is no string", () => {
    expect(() => up.readConfig(one("      - { name: a, kind: rss }"))).toThrow(/kind/);
    expect(() =>
      up.readConfig(one("      - { name: a, kind: page, url: https://x.example }")),
    ).toThrow(/pattern/);
    expect(() =>
      up.readConfig(one("      - { name: a, kind: npm, package: p, known: 3.1 }")),
    ).toThrow(/quotes/);
  });

  it("refuses a release without owner/name", () => {
    expect(() => up.readConfig(one("      - { name: a, kind: release, repo: core }"))).toThrow(
      /owner\/name/,
    );
  });
});

describe("helpers", () => {
  it("keeps only the part of a version that is compared", () => {
    expect(up.normalise("2026.12.3", "minor")).toBe("2026.12");
    expect(up.normalise("v10.11.2", "major")).toBe("10");
    expect(up.normalise("docker-v29.1.0", "minor")).toBe("29.1");
    expect(up.normalise("v10.11.2", undefined)).toBe("v10.11.2");
  });

  it("extracts the first group of a pattern, else hashes", () => {
    expect(up.extract("## v1.57 API changes\n## v1.56 API changes", "## (v[\\d.]+) API")).toBe(
      "v1.57",
    );
    expect(up.extract("abc")).toMatch(/^sha256:[0-9a-f]{16}$/);
    expect(() => up.extract("abc", "x(\\d)")).toThrow(/not found/);
  });

  it("reads the text of a page and the newest entry of a feed", () => {
    expect(up.pageText("<p>Version <b>6.7</b></p><script>var v = 1</script>")).toBe("Version 6.7");
    expect(
      up.firstEntry(
        "<rss><channel><title>Blog</title><item><title><![CDATA[New API]]></title><link>https://a.example/1</link></item></channel></rss>",
      ),
    ).toEqual({ value: "New API", link: "https://a.example/1" });
  });

  it("keeps a table cell on one line and its pipes and backslashes literal", () => {
    expect(up.cell("a|b\\c\nd")).toBe("a\\|b\\\\c d");
  });

  it("finds hints of breaking changes in release notes", () => {
    expect(up.hints("## Features\n- Faster\n- **Breaking:** `/api/old` removed\n- Docs")).toEqual([
      "**Breaking:** `/api/old` removed",
    ]);
  });

  it("writes an issue that names only what changed and ends with its state", () => {
    const results = [
      { source: { name: "Release", known: "1.2" }, value: "1.3", link: "https://a.example" },
      { source: { name: "Spec", known: "sha256:aa" }, value: "sha256:aa" },
    ];
    const body = up.issueBody("x", { docs: "https://x.example" }, results, "X");
    expect(body).toContain("<!-- upstream:x -->");
    expect(body).toContain("| Release | 1.2 | [1.3](https://a.example) |");
    expect(body).not.toContain("| Spec");
    expect(body.endsWith('<!-- state:{"Release":"1.3"} -->')).toBe(true);
  });
});
