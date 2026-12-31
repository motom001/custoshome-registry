import { readFileSync } from "node:fs";
import { Ajv, type ValidateFunction } from "ajv";

/**
 * The shared language `service` 1 (CustosHome ADR 0004): every package that declares a tool in `contents/service.yaml`
 * checks the answers of that tool against `schema/service/1.json` in its own test, with made-up data.
 */
export type ServiceQuestion = "items" | "sensors";

const read = (path: string) => readFileSync(new URL(`../${path}`, import.meta.url), "utf8");
const schema = JSON.parse(read("schema/service/1.json"));
const ajv = new Ajv({ allErrors: true, strict: false });
ajv.addSchema(schema);
const validators = new Map<ServiceQuestion, ValidateFunction>();

/**
 * What does not fit the contract, one line per problem; empty when the answer speaks `service` 1. With `pkg` also the
 * reasons for which the package has no help.
 */
export function serviceProblems(question: ServiceQuestion, data: unknown, pkg?: string): string[] {
  let validate = validators.get(question);
  if (!validate) {
    validate = ajv.getSchema(`${schema.$id}#/$defs/${question}`)!;
    validators.set(question, validate);
  }
  if (!validate(data))
    return (validate.errors ?? []).map((e) => `${e.instancePath || "/"} ${e.message}`);
  const entries = (data as Record<string, Array<{ id: string; reasons?: { id: string }[] }>>)[
    question
  ]!;
  const problems: string[] = [];
  const ids = entries.map((e) => e.id);
  for (const id of new Set(ids.filter((id, i) => ids.indexOf(id) !== i)))
    problems.push(`${id} is there twice`);
  if (pkg) {
    const help = read(`packages/${pkg}/contents/service.yaml`);
    for (const r of new Set(entries.flatMap((e) => e.reasons ?? []).map((r) => r.id)))
      if (!help.includes(`"service.help.${r}:1"`)) problems.push(`no help for the reason ${r}`);
  }
  return problems;
}
