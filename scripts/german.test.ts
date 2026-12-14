import { readFileSync, readdirSync } from "node:fs";
import { describe, expect, it } from "vitest";
import { parse } from "yaml";

type Texts = { de?: Record<string, unknown> };
type Tool = Texts & { name: string };
type Setting = Texts & { key: string; help?: string };

/**
 * Every text a person sees exists in German too. The catalogue page and CustosHome show a tool's German
 * title and description and a setting's German name and help; the English ones stay for the AI assistant.
 */
describe("German texts of every package", () => {
  for (const id of readdirSync("packages").sort()) {
    const m = parse(readFileSync(`packages/${id}/manifest.yaml`, "utf8")) as {
      code?: { tools?: Tool[]; settings?: Setting[] };
    };
    it(id, () => {
      const missing: string[] = [];
      const has = (o: Texts, field: string) =>
        typeof o.de?.[field] === "string" && (o.de[field] as string).trim() !== "";
      for (const t of m.code?.tools ?? [])
        for (const field of ["title", "description"])
          if (!has(t, field)) missing.push(`tool ${t.name}: de.${field}`);
      for (const s of m.code?.settings ?? []) {
        if (!has(s, "name")) missing.push(`setting ${s.key}: de.name`);
        if (s.help && !has(s, "help")) missing.push(`setting ${s.key}: de.help`);
      }
      expect(missing).toEqual([]);
    });
  }
});
