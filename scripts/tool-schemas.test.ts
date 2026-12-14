import { readFileSync, readdirSync } from "node:fs";
import { Ajv } from "ajv";
import { describe, expect, it } from "vitest";
import { parse } from "yaml";

type Tool = { name: string; input?: Record<string, unknown> };

/**
 * Every tool's input is a valid JSON Schema without unknown keywords. An unquoted description with a comma inside
 * `{ … }` in YAML is cut at the comma, and the rest becomes keys of the schema (`title: null`): the Anthropic API then
 * refuses the tool, and the assistant never sees it (homey.home.read).
 */
describe("input schema of every tool", () => {
  it.each(readdirSync("packages").sort())("%s", (id) => {
    const m = parse(readFileSync(`packages/${id}/manifest.yaml`, "utf8")) as {
      code?: { tools?: Tool[] };
    };
    const problems: string[] = [];
    for (const t of m.code?.tools ?? []) {
      if (!t.input) continue;
      const ajv = new Ajv({ strict: true, strictTypes: false, strictRequired: false });
      if (!ajv.validateSchema(t.input)) {
        problems.push(`${t.name}: ${ajv.errorsText()}`);
        continue;
      }
      try {
        ajv.compile(t.input);
      } catch (error) {
        problems.push(`${t.name}: ${(error as Error).message}`);
      }
    }
    expect(problems).toEqual([]);
  });
});
