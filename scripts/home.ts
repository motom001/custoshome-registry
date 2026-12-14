import { readFileSync } from "node:fs";
import { Ajv, type ValidateFunction } from "ajv";
import { expect } from "vitest";

/**
 * The shared language `home` 1 (CustosHome ADR 0003): every package that declares a tool in `contents/home.yaml`
 * checks the answers of that tool against `schema/home/1.json` in its own test, with its own made-up home.
 */
export const HOME_TOOLS = ["rooms.list", "devices.list", "devices.get", "scenes.list"] as const;
export type HomeTool = (typeof HOME_TOOLS)[number];

const schema = JSON.parse(readFileSync(new URL("../schema/home/1.json", import.meta.url), "utf8"));
const ajv = new Ajv({ allErrors: true, strict: false });
ajv.addSchema(schema);
const validators = new Map<HomeTool, ValidateFunction>();

/** What does not fit the contract, one line per problem; empty when the answer speaks `home` 1. */
export function homeProblems(tool: HomeTool, data: unknown): string[] {
  let validate = validators.get(tool);
  if (!validate) {
    validate = ajv.getSchema(`${schema.$id}#/$defs/${tool}`)!;
    validators.set(tool, validate);
  }
  if (validate(data)) return [];
  return (validate.errors ?? []).map(
    (e) =>
      `${e.instancePath || "/"} ${e.message}${e.params && "additionalProperty" in e.params ? `: ${String(e.params.additionalProperty)}` : ""}`,
  );
}

/** Fails the test with every problem at once. */
export function expectHome(tool: HomeTool, data: unknown) {
  expect(homeProblems(tool, data), `${tool} does not speak home 1`).toEqual([]);
}
