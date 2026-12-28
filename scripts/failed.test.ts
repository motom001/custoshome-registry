import { existsSync, readdirSync, readFileSync } from "node:fs";
import {
  memoryLogger,
  memoryStore,
  type PackageCode,
  PackageRunner,
  parseManifestText,
  readCode,
  type SettingField,
  ToolFailed,
} from "@basis-app/packages";
import { describe, expect, it } from "vitest";

/**
 * A tool that could not do its job says so with `"failed": true` (ABI of @basis-app/packages): only then the
 * assistant sees an error, the connection test turns red and CustosHome lists the call as failed. Every package with
 * code is asked here without settings, and with a device that refuses the sign-in. Made-up data only; needs the
 * modules (`npm run build:code`).
 */
const rights = ["network.dns", "network.listen", "network.scan", "network.tls"];
const app = {
  events: {},
  rights: Object.fromEntries(rights.map((r) => [r, `custoshome.right.${r}`])),
};
const root = new URL("../packages/", import.meta.url);
const ADDRESS = "https://device.home.example";
const withCode = readdirSync(root).filter((id) => existsSync(new URL(`${id}/code`, root)));

const madeUp = (s: SettingField): unknown =>
  s.type === "address" ? ADDRESS : s.type === "secret" || s.required ? "a".repeat(40) : undefined;

/** The answers of every read tool that needs no input. */
async function ask(id: string, settings: (code: PackageCode) => Record<string, unknown>) {
  const manifest = parseManifestText(readFileSync(new URL(`${id}/manifest.yaml`, root), "utf8"))
    .value as { code: { module: string } };
  const code = readCode(manifest.code, app).code!;
  const runner = new PackageRunner({
    app,
    accounts: {
      ensure: async (p) => ({ id: `svc-${p.id}` }),
      remove: async () => {},
      paused: async () => false,
      call: async () => ({
        status: 403,
        body: new TextEncoder().encode('{"error":"not confirmed"}'),
      }),
    },
    store: memoryStore(),
    logger: memoryLogger(),
    limits: { seconds: 10 },
    fetch: async () => new Response('{"error":"unauthorized"}', { status: 401 }),
  });
  runner.useSettings(async () => settings(code));
  const module = readFileSync(new URL(`${id}/${manifest.code.module}`, root));
  const many = code.instances === "many";
  await runner.load([
    {
      id,
      name: id,
      version: "0.0.1",
      module,
      code,
      confirmed: [ADDRESS],
      ...(many ? { instances: [{ id: "demo", name: "Demo", confirmed: [ADDRESS] }] } : {}),
    },
  ]);
  const input = many ? { instance: "demo" } : {};
  const open = runner
    .tools()
    .filter((t) => t.kind === "read" && !t.inputSchema?.required?.some((r) => r !== "instance"));
  expect(open.length).toBeGreaterThan(0);
  return Promise.all(
    open.map(async (t) => ({
      tool: t.name,
      // A call that breaks off is logged as failed anyway.
      answer: await t.run(input).catch((e: unknown) => {
        if (e instanceof ToolFailed) return { text: e.reason, failed: true };
        throw e;
      }),
    })),
  );
}

describe("a tool that could not do its job is marked as failed", () => {
  it.each(withCode)("%s", async (id) => {
    const answers = [
      ...(await ask(id, () => ({}))),
      ...(await ask(id, (code) =>
        Object.fromEntries((code.settings ?? []).map((s) => [s.key, madeUp(s)])),
      )),
    ];
    for (const { tool, answer } of answers)
      expect(answer, tool).toMatchObject({ text: expect.stringMatching(/\S/u), failed: true });
  });
});
