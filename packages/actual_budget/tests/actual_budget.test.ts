import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import {
  PackageRunner,
  memoryLogger,
  memoryStore,
  parseManifestText,
  readCode,
} from "@basis-app/packages";
import { afterAll, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { type Change, KEY, PASSWORD, type Row, SECRET, actualServer } from "./server.js";

/**
 * The package in the real runner of @basis-app/packages, against the made-up Actual of server.ts. Made-up data only.
 * Needs the module: run npm run build:code first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
type Server = Awaited<ReturnType<typeof actualServer>>;

const mapped = (rows: Row[], column: string) => rows.map((r) => ({ id: r.id!, [column]: r.id! }));
const categories: Row[] = [
  { id: "c-pay", name: "Salary", is_income: 1, cat_group: "g-in", sort_order: 1 },
  { id: "c-food", name: "Groceries", cat_group: "g-home", sort_order: 1 },
  { id: "c-rent", name: "Rent", cat_group: "g-home", sort_order: 2 },
  { id: "c-fuel", name: "Fuel", cat_group: "g-car", sort_order: 1 },
];
const payees: Row[] = [
  { id: "p-shop", name: "Corner shop" },
  { id: "p-work", name: "Employer" },
  { id: "p-home", name: "Landlord" },
  { id: "p-giro", name: "", transfer_acct: "a-giro" },
  { id: "p-cash", name: "", transfer_acct: "a-cash" },
  { id: "p-save", name: "", transfer_acct: "a-save" },
];
/** Two years of small purchases, so that the file has more than a few pages. */
const small: Row[] = Array.from({ length: 480 }, (_, i) => ({
  id: `small-${i}`,
  acct: "a-giro",
  amount: -100,
  date: 20240100 + Math.floor(i / 40) * 100 + 1 + (i % 28),
  description: "p-shop",
  category: "c-food",
  sort_order: i,
}));
const DATA: Record<string, Row[]> = {
  accounts: [
    { id: "a-giro", name: "Checking", sort_order: 1 },
    { id: "a-cash", name: "Cash", sort_order: 2 },
    { id: "a-save", name: "Savings", offbudget: 1, sort_order: 1 },
  ],
  category_groups: [
    { id: "g-in", name: "Income", is_income: 1, sort_order: 9 },
    { id: "g-home", name: "Home", sort_order: 1 },
    { id: "g-car", name: "Car", sort_order: 2 },
  ],
  categories,
  payees,
  category_mapping: mapped(categories, "transferId"),
  payee_mapping: mapped(payees, "targetId"),
  transactions: [
    ...small,
    {
      id: "t-pay",
      acct: "a-giro",
      amount: 300000,
      date: 20250101,
      description: "p-work",
      category: "c-pay",
    },
    {
      id: "t-rent",
      acct: "a-giro",
      amount: -90000,
      date: 20250102,
      description: "p-home",
      category: "c-rent",
      reconciled: 1,
    },
    {
      id: "t-split",
      acct: "a-giro",
      amount: -5000,
      date: 20250110,
      description: "p-shop",
      isParent: 1,
      cleared: 0,
    },
    {
      id: "t-s1",
      acct: "a-giro",
      amount: -3000,
      date: 20250110,
      description: "p-shop",
      category: "c-food",
      isChild: 1,
      parent_id: "t-split",
      notes: "x".repeat(3000),
    },
    {
      id: "t-s2",
      acct: "a-giro",
      amount: -2000,
      date: 20250110,
      description: "p-shop",
      category: "c-fuel",
      isChild: 1,
      parent_id: "t-split",
    },
    {
      id: "t-out",
      acct: "a-giro",
      amount: -10000,
      date: 20250115,
      description: "p-cash",
      transferred_id: "t-in",
    },
    {
      id: "t-in",
      acct: "a-cash",
      amount: 10000,
      date: 20250115,
      description: "p-giro",
      transferred_id: "t-out",
    },
    { id: "t-gone", acct: "a-giro", amount: -777, date: 20250116, tombstone: 1 },
  ],
  zero_budgets: [
    { id: "202501-c-food", month: 202501, category: "c-food", amount: 50000 },
    { id: "202501-c-rent", month: 202501, category: "c-rent", amount: 80000 },
  ],
  preferences: [{ id: "defaultCurrencyCode", value: "EUR" }],
  notes: [{ id: "c-food", note: "Food for the week" }],
  rules: [
    {
      id: "r-1",
      conditions_op: "and",
      conditions: JSON.stringify([{ field: "description", op: "is", value: "p-shop" }]),
      actions: JSON.stringify([{ op: "set", field: "category", value: "c-food" }]),
    },
  ],
};

async function connect(server: Server, settings: Record<string, string>) {
  const app = { events: {}, rights: {} };
  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(problems).toEqual([]);
  const runner = new PackageRunner({
    app,
    accounts: {
      ensure: async (p) => ({ id: `svc-${p.id}` }),
      remove: async () => {},
      paused: async () => false,
      call: async () => ({ status: 403, body: new Uint8Array() }),
    },
    store: memoryStore(),
    logger: memoryLogger(),
    limits: { seconds: 10 },
  });
  runner.useSettings(async () => ({ address: `${server.base}/`, ...settings }));
  await runner.load([
    {
      id: "actual_budget",
      name: "Actual Budget",
      version: "0.1.0",
      module: readFileSync(`${dir}/code/actual_budget.wasm`),
      code: code!,
      confirmed: [server.base],
    },
  ]);
  const tools = new Map(runner.tools().map((t) => [t.name.replace("actual_budget.", ""), t]));
  const answer = (result: unknown) => {
    const text = JSON.stringify(result);
    for (const secret of [KEY, PASSWORD, SECRET, "made-up-token-abc"])
      expect(text).not.toContain(secret);
    return typeof result === "string" ? result : (result as { text: string }).text;
  };
  return {
    tools,
    run: async (name: string, input: Record<string, unknown> = {}) =>
      answer(await tools.get(name)!.run(input)),
    preview: async (name: string, input: Record<string, unknown>) =>
      answer(await tools.get(name)!.preview!(input)),
  };
}

/** What a list of changes makes of each row: { "transactions/<id>": { amount: … } }. */
function rowsOf(changes: Change[]) {
  const rows: Record<string, Record<string, unknown>> = {};
  for (const c of changes) (rows[`${c.dataset}/${c.row}`] ??= {})[c.column] = c.value;
  return rows;
}

describe("reading", () => {
  let server: Server;
  let actual: Awaited<ReturnType<typeof connect>>;
  beforeAll(async () => {
    server = await actualServer(DATA);
    actual = await connect(server, { key: KEY });
  });
  afterAll(() => server.close());

  it("offers nine tools that read and three that change, each of these with a preview", () => {
    const kinds = [...actual.tools.values()].map((t) => `${t.kind} ${Boolean(t.preview)}`);
    expect(kinds.filter((k) => k === "read false")).toHaveLength(9);
    expect(kinds.filter((k) => k === "write true")).toHaveLength(3);
  });

  it("lists the budget and the accounts with their balances", async () => {
    const budgets = await actual.run("budgets.list");
    expect(budgets).toContain("1 budget on this server:\n- Made-up home");
    expect(budgets).toContain("envelope budget, currency EUR, 485 transactions");
    const text = await actual.run("accounts.list");
    // 3000 − 900 − 50 − 100 − 480 × 1
    expect(text).toContain(
      "- Checking: 1470.00 (cleared 1520.00, not cleared -50.00), 484 transactions",
    );
    expect(text).toContain("- Cash: 100.00");
    expect(text).toContain("- Savings: 0.00, off budget");
  });

  it("finds transactions, with the parts of a split and both sides of a transfer", async () => {
    const text = await actual.run("transactions.list", { from: "2025-01-10", to: "2025-01-31" });
    expect(text).toMatch(/^3 transactions, sum -50\.00/);
    expect(text).toContain(
      "- 2025-01-10 -50.00 Corner shop → split, Checking, not cleared (id t-split)\n",
    );
    expect(text).toContain("  - part -20.00 → Car / Fuel (id t-s2)\n");
    expect(text).toContain("- 2025-01-15 100.00 Transfer: Checking, Cash (id t-in)\n");
    expect(text).not.toContain("t-gone");
    expect(await actual.run("transactions.list", { payee: "shop", limit: 1 })).toContain(
      "offset: 1 goes on",
    );
  });

  it("computes a month as Actual does", async () => {
    const text = await actual.run("budget.get", { month: "2025-01" });
    // Of 2024 nothing was budgeted: 480.00 were overspent, month by month.
    expect(text).toContain("To budget: 1220.00\n");
    expect(text).toContain("- Groceries: budgeted 500.00, spent 30.00, left 470.00\n");
    expect(text).toContain("- Rent: budgeted 800.00, spent 900.00, left -100.00 OVERSPENT\n");
    expect(text).toContain("- Fuel: budgeted 0.00, spent 20.00, left -20.00 OVERSPENT\n");
    // Overspending comes off the next month's money to budget; what is left stays in the category.
    const next = await actual.run("budget.get", { month: "2025-02" });
    expect(next).toContain("To budget: 1100.00\n");
    expect(next).toContain("- Groceries: budgeted 0.00, spent 0.00, left 470.00\n");
  });

  it("sums up, and tells categories, payees, rules and schedules in words", async () => {
    const report = await actual.run("reports.get", { from: "2025-01-01", to: "2025-01-31" });
    expect(report).toContain("950.00");
    expect(report).toContain("- Home / Rent: 900.00 (95 %), 1 transaction\n");
    expect(await actual.run("categories.list")).toContain(
      '- Groceries, note "Food for the week" (id c-food)',
    );
    expect(await actual.run("payees.list", { query: "corner" })).toContain(
      "- Corner shop: 481 transactions",
    );
    expect(await actual.run("rules.list")).toContain(
      "- if payee is Corner shop → set category Home / Groceries (id r-1)",
    );
    expect(await actual.run("schedules.list")).toMatch(/no schedule/i);
  });

  it("reads without sending anything", () => {
    expect(server.sent).toEqual([]);
    expect(server.requests.some((r) => r.includes("/account/login"))).toBe(false);
  });
});

describe("syncing", () => {
  it("takes over what other devices synced since, the newest change of a cell wins", async () => {
    const server = await actualServer(DATA);
    const amount = { dataset: "transactions", row: "t-rent", column: "amount" };
    server.sync("2025-02-01T10:00:00.000Z", { ...amount, value: -95000 });
    server.sync("2025-01-20T10:00:00.000Z", { ...amount, value: -1 });
    server.sync("2025-02-02T10:00:00.000Z", {
      dataset: "payees",
      row: "p-home",
      column: "name",
      value: "Übel & Söhne",
    });
    const actual = await connect(server, { key: KEY });
    expect(await actual.run("transactions.list", { payee: "übel" })).toContain(
      "-950.00 Übel & Söhne → Home / Rent",
    );
    await server.close();
  });

  it("signs in with the password and out again", async () => {
    const server = await actualServer(DATA);
    const actual = await connect(server, { key: PASSWORD, budget: "made-up home" });
    expect(await actual.run("accounts.list")).toContain("Checking");
    expect(server.requests[0]).toBe("POST /account/login");
    expect(server.requests.at(-1)).toBe("POST /account/logout");
    expect(server.opened.size).toBe(0);
    await server.close();
  });

  it("says what is wrong with key, budget or encryption password", async () => {
    const server = await actualServer(DATA, { encrypted: true });
    const failed = async (settings: Record<string, string>) =>
      (await connect(server, settings)).run("accounts.list");
    expect(await failed({ key: "actual_wrong" })).toContain("does not accept the API key (401)");
    expect(await failed({ key: "wrong" })).toContain("does not accept the API key or password");
    expect(await failed({ key: KEY, budget: "Holiday" })).toContain(
      "is not there. There are:\n- Made-up home",
    );
    expect(await failed({ key: KEY })).toContain("Enter its encryption password");
    expect(await failed({ key: KEY, encryption_password: "wrong" })).toContain(
      "password does not fit",
    );
    await server.close();
  });

  it("reads and changes an encrypted budget", async () => {
    const server = await actualServer(DATA, { encrypted: true });
    server.sync("2025-02-01T10:00:00.000Z", {
      dataset: "accounts",
      row: "a-cash",
      column: "name",
      value: "Purse",
    });
    const actual = await connect(server, { key: KEY, encryption_password: SECRET });
    const input = { action: "account_rename", account: "Purse", name: "Wallet" };
    expect(await actual.run("setup.change", input)).toContain("account Purse is now called Wallet");
    expect(server.sent).toEqual([
      [{ dataset: "accounts", row: "a-cash", column: "name", value: "Wallet" }],
    ]);
    expect(await actual.run("accounts.list")).toContain("- Wallet: 100.00");
    await server.close();
  });
});

describe("changing", () => {
  let server: Server;
  let actual: Awaited<ReturnType<typeof connect>>;
  beforeEach(async () => {
    server = await actualServer(DATA);
    actual = await connect(server, { key: KEY });
    return () => server.close();
  });
  const nothing = async (tool: string, input: Record<string, unknown>) => {
    const text = await actual.run(tool, input);
    expect(text).toMatch(/^Nothing was changed\. /);
    expect(server.sent).toEqual([]);
    return text;
  };

  it("only shows a preview until it is confirmed", async () => {
    const input = {
      action: "add",
      transactions: [
        {
          account: "Cash",
          date: "2025-02-01",
          amount: -4.5,
          payee: "Kiosk",
          category: "Groceries",
          notes: 'ice "big"',
        },
      ],
    };
    const preview = await actual.preview("transactions.change", input);
    expect(preview).toBe(
      'Preview, nothing is changed yet:\n- new payee "Kiosk"\n- 2025-02-01 -4.50 Kiosk → Home / Groceries, Cash, "ice "big""\n',
    );
    expect(server.sent).toEqual([]);
    const done = await actual.run("transactions.change", input);
    expect(done).toBe(preview.replace("Preview, nothing is changed yet", "Done"));
    const rows = rowsOf(server.sent[0]!);
    const [payee] = Object.entries(rows).find(([k]) => k.startsWith("payees/"))!;
    const id = payee.slice(7);
    expect(rows[`payee_mapping/${id}`]).toEqual({ targetId: id });
    expect(Object.entries(rows).find(([k]) => k.startsWith("transactions/"))![1]).toMatchObject({
      acct: "a-cash",
      amount: -450,
      date: 20250201,
      description: id,
      category: "c-food",
      notes: 'ice "big"',
      cleared: 0,
    });
    expect(await actual.run("accounts.list")).toContain("- Cash: 95.50");
  });

  it("writes both sides of a transfer, the category only on the budget's side", async () => {
    const transfer = {
      account: "Savings",
      date: "2025-02-01",
      amount: 20,
      transfer_account: "Checking",
    };
    await actual.run("transactions.change", {
      action: "add",
      transactions: [{ ...transfer, category: "Car/Fuel" }],
    });
    const rows = Object.entries(rowsOf(server.sent[0]!)).map(
      ([k, v]) => ({ id: k.slice(13), ...v }) as Row,
    );
    expect(rows).toHaveLength(2);
    const [saved, giro] = rows as [Row, Row];
    expect(saved).toMatchObject({
      acct: "a-save",
      amount: 2000,
      description: "p-giro",
      transferred_id: giro.id,
    });
    expect(saved.category).toBeUndefined();
    expect(giro).toMatchObject({
      acct: "a-giro",
      amount: -2000,
      description: "p-save",
      category: "c-fuel",
      transferred_id: saved.id,
    });
  });

  it("changes nothing when one entry does not fit", async () => {
    const good = { account: "Cash", date: "2025-02-01", amount: -1 };
    const add = (bad: object) =>
      nothing("transactions.change", { action: "add", transactions: [good, bad] });
    expect(await add({ ...good, splits: [{ amount: -0.4 }] })).toContain(
      "Transaction 2: The parts add up to -0.40, the transaction is -1.00.",
    );
    expect(await add({ ...good, category: "Grocerie" })).toContain("Grocerie");
    expect(await add({ ...good, amount: 1.234 })).toContain("more decimals");
    expect(await add({ ...good, date: "2025-02-30" })).toContain("no date");
    expect(await add({ ...good, transfer_account: "Checking", category: "Rent" })).toContain(
      "takes no category",
    );
    await nothing("transactions.change", {
      action: "update",
      transactions: [{ id: "t-split", amount: -60 }],
    });
    await nothing("transactions.change", { action: "delete", ids: ["t-s1"] });
  });

  it("updates, and keeps splits and transfers together", async () => {
    const text = await actual.run("transactions.change", {
      action: "update",
      transactions: [
        { id: "t-in", amount: 120, notes: "more" },
        {
          id: "t-split",
          amount: -60,
          date: "2025-01-11",
          splits: [{ amount: -60, category: "Fuel" }],
        },
        { id: "t-rent", category: "Rent", notes: "paid" },
      ],
    });
    expect(text).toContain("before: 2025-01-15 100.00 Transfer: Checking");
    expect(text).toContain("reconciled with the bank");
    const rows = rowsOf(server.sent[0]!);
    expect(rows["transactions/t-in"]).toEqual({ amount: 12000, notes: "more" });
    expect(rows["transactions/t-out"]).toEqual({ amount: -12000, notes: "more" });
    expect(rows["transactions/t-split"]).toEqual({ date: 20250111, amount: -6000 });
    expect(rows["transactions/t-s1"]).toMatchObject({ tombstone: 1 });
    expect(rows["transactions/t-rent"]).toEqual({ notes: "paid" });
    expect(Object.values(rows).at(-2)).toMatchObject({
      parent_id: "t-split",
      isChild: 1,
      amount: -6000,
      category: "c-fuel",
    });
  });

  it("deletes a split with its parts and a transfer on both sides", async () => {
    await actual.run("transactions.change", {
      action: "delete",
      ids: ["t-split", "t-out", "t-in"],
    });
    const gone = Object.entries(rowsOf(server.sent[0]!));
    expect(gone.map(([k]) => k.slice(13)).sort()).toEqual([
      "t-in",
      "t-out",
      "t-s1",
      "t-s2",
      "t-split",
    ]);
    expect(gone.every(([, v]) => v.tombstone === 1)).toBe(true);
  });

  it("sets, moves, holds and copies budgets", async () => {
    const change = (input: object) => actual.run("budget.change", { month: "2025-01", ...input });
    const text = await change({
      action: "set",
      amounts: [
        { category: "Fuel", amount: 60 },
        { category: "Rent", amount: 900 },
      ],
    });
    expect(text).toContain("- Home / Rent: budgeted 800.00 → 900.00, left -100.00 → 0.00\n");
    expect(text).toContain("To budget in 2025-01: 1220.00 → 1060.00\n");
    const rows = rowsOf(server.sent[0]!);
    expect(rows["zero_budgets/202501-c-rent"]).toEqual({ amount: 90000 });
    expect(rows["zero_budgets/202501-c-fuel"]).toEqual({
      month: 202501,
      category: "c-fuel",
      amount: 6000,
    });
    expect(await change({ action: "move", from: "Fuel", to: "to_budget", amount: 10 })).toContain(
      "1060.00 → 1070.00",
    );
    expect(await change({ action: "hold", amount: 70 })).toContain("1070.00 → 1000.00");
    expect(rowsOf(server.sent[2]!)).toEqual({ "zero_budget_months/2025-01": { buffered: 7000 } });
    expect(await change({ month: "2025-02", action: "copy_last_month" })).toContain(
      "- Car / Fuel: budgeted 0.00 → 50.00",
    );
    expect(await change({ action: "set", amounts: [{ category: "Salary", amount: 1 }] })).toContain(
      "income category",
    );
  });

  it("deletes a used category only when told where its money goes", async () => {
    const input = { action: "category_delete", category: "Groceries" };
    expect(await nothing("setup.change", input)).toContain("transfer_category");
    await actual.run("setup.change", { ...input, transfer_category: "Fuel" });
    const rows = rowsOf(server.sent[0]!);
    expect(rows["category_mapping/c-food"]).toEqual({ transferId: "c-fuel" });
    expect(rows["categories/c-food"]).toEqual({ tombstone: 1 });
    expect(rows["zero_budgets/202501-c-fuel"]).toMatchObject({ amount: 50000 });
    expect(await actual.run("budget.get", { month: "2025-01" })).toContain(
      "- Fuel: budgeted 500.00, spent 50.00",
    );
  });

  it("creates and closes accounts and merges payees", async () => {
    const setup = (input: object) => actual.run("setup.change", input as Record<string, unknown>);
    await setup({ action: "account_create", name: "Purse", balance: 12.5 });
    expect(await actual.run("accounts.list")).toContain("- Purse: 12.50");
    expect(await setup({ action: "account_close", account: "Purse" })).toContain(
      "still holds 12.50",
    );
    expect(
      await setup({ action: "account_close", account: "Purse", transfer_account: "Cash" }),
    ).toMatch(/^Done/);
    const accounts = await actual.run("accounts.list");
    expect(accounts).toContain("- Cash: 112.50");
    expect(accounts).not.toContain("Purse");
    expect(
      await setup({ action: "payee_merge", payees: ["Landlord"], into: "Employer" }),
    ).toContain("(1 transaction)");
    expect(await actual.run("payees.list")).not.toContain("Landlord");
  });
});
