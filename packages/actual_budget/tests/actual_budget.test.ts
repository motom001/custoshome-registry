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

  it("offers nine tools that read and five that change, each of these with a preview", () => {
    const kinds = [...actual.tools.values()].map((t) => `${t.kind} ${Boolean(t.preview)}`);
    expect(kinds.filter((k) => k === "read false")).toHaveLength(9);
    expect(kinds.filter((k) => k === "write true")).toHaveLength(5);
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

  it("tidies up many payees, categories, accounts and notes with one confirmation", async () => {
    const changes = [
      { action: "payee_merge", payees: ["Landlord"], into: "Employer" },
      { action: "payee_rename", payee: "Employer", name: "Landlord" },
      { action: "payee_rename", payee: "Corner shop", name: "Corner" },
      { action: "category_create", name: "Snacks", group: "Home" },
      { action: "category_delete", category: "Groceries", transfer_category: "Snacks" },
      { action: "account_rename", account: "Cash", name: "Purse" },
      { action: "note_set", account: "Purse", note: "In the drawer" },
    ];
    const preview = await actual.preview("setup.change", { action: "many", changes });
    expect(preview).toContain(
      ":\n7 changes: 1 payee_merge, 2 payee_rename, 1 category_create, 1 category_delete, 1 account_rename, 1 note_set\n- ",
    );
    expect(preview).toContain("- payee Employer takes over: Landlord (1 transaction)\n");
    expect(preview).toContain("- payee Employer is now called Landlord\n");
    expect(server.sent).toEqual([]);
    const text = await actual.run("setup.change", { action: "many", changes });
    expect(text).toBe(preview.replace("Preview, nothing is changed yet", "Done"));
    expect(server.sent).toHaveLength(1);
    const rows = rowsOf(server.sent[0]!);
    expect(rows["payee_mapping/p-home"]).toEqual({ targetId: "p-work" });
    expect(rows["payees/p-work"]).toEqual({ name: "Landlord" });
    // The money of the deleted category goes to the one made in the same call.
    expect(await actual.run("budget.get", { month: "2025-01" })).toContain(
      "- Snacks: budgeted 500.00",
    );
  });

  it("changes nothing when some of many do not fit, and says all of it", async () => {
    const text = await nothing("setup.change", {
      action: "many",
      changes: [
        { action: "payee_merge", payees: ["Landlord"], into: "Employer" },
        { action: "payee_delete", payee: "Employer" },
        { action: "payee_rename", payee: "Nobody", name: "Somebody" },
        { action: "payee_rename", payee: "Employer", name: "Corner shop" },
      ],
    });
    expect(text).toMatch(/Change 2: Employer is used by \d+ transactions; merge it/);
    expect(text).toContain('Change 3: There is no payee "Nobody".');
    expect(text).toContain('Change 4: There is already "Corner shop"');
    expect(await nothing("setup.change", { action: "many" })).toContain("changes is missing");
  });
});

/** A monthly instalment far ahead, so that the tests do not depend on today. */
const loan = (n: number, more: Row = {}, date: object = {}) => ({
  schedule: { id: `s-${n}`, name: `Loan ${n}`, rule: `sr-${n}`, ...more } as Row,
  rule: {
    id: `sr-${n}`,
    conditions_op: "and",
    conditions: JSON.stringify([
      { op: "is", field: "description", value: "p-home" },
      { op: "is", field: "acct", value: "a-giro" },
      {
        op: "isapprox",
        field: "date",
        value: {
          start: "2090-01-15",
          frequency: "monthly",
          interval: 1,
          patterns: [],
          endMode: "never",
          ...date,
        },
      },
      { op: "is", field: "amount", value: -10000 * n },
    ]),
    actions: JSON.stringify([{ op: "link-schedule", value: `s-${n}` }]),
  } as Row,
  next: {
    id: `n-${n}`,
    schedule_id: `s-${n}`,
    local_next_date: 20900115,
    local_next_date_ts: 5,
    base_next_date: 20900115,
    base_next_date_ts: 5,
  } as Row,
});

describe("schedules and rules", () => {
  const past = loan(3, {}, { start: "2024-01-15" });
  Object.assign(past.next, { local_next_date: 20240215, base_next_date: 20240215 });
  const loans = [loan(1), loan(2, {}, { endMode: "on_date", endDate: "2091-01-15" }), past];
  const data = {
    ...DATA,
    schedules: loans.map((l) => l.schedule),
    schedules_next_date: loans.map((l) => l.next),
    rules: [...DATA.rules!, ...loans.map((l) => l.rule)],
  };
  let server: Server;
  let actual: Awaited<ReturnType<typeof connect>>;
  beforeEach(async () => {
    server = await actualServer(data);
    actual = await connect(server, { key: KEY });
    return () => server.close();
  });
  const schedules = (input: Record<string, unknown>) => actual.run("schedules.change", input);
  const rules = (input: Record<string, unknown>) => actual.run("rules.change", input);
  const sentRows = () => rowsOf(server.sent.at(-1)!);
  const conditions = (id: string) =>
    JSON.parse(String(sentRows()[`rules/${id}`]!.conditions)) as {
      field: string;
      op: string;
      value: unknown;
    }[];

  it("lists schedules with id, rhythm and end, and which rules belong to one", async () => {
    const list = await actual.run("schedules.list");
    expect(list).toContain(
      "- Loan 1: next 2090-01-15, payee Landlord, account Checking, monthly on day 15 from 2090-01-15, without end, amount -100.00 (id s-1)\n",
    );
    expect(list).toContain(
      "monthly on day 15 from 2090-01-15, ends on 2091-01-15, amount -200.00 (id s-2)\n",
    );
    expect(list).toContain("- Loan 3: next 2024-02-15 (IN THE PAST)");
    expect(await actual.run("rules.list")).toContain(
      "link to schedule Loan 1 (id sr-1, belongs to the schedule)\n",
    );
  });

  it("changes the end of several schedules in one call, and nothing before it is confirmed", async () => {
    const input = {
      action: "update",
      schedules: [
        { id: "s-1", end: "2092-06-15" },
        { id: "Loan 2", end: "2093-01-15" },
        { id: "s-3", occurrences: 1000 },
      ],
    };
    const preview = await actual.preview("schedules.change", input);
    expect(preview).toMatch(
      /^Preview, nothing is changed yet:\n- before: Loan 1: .*without end.*\n {2}after: {2}Loan 1: .*ends on 2092-06-15/,
    );
    expect(preview).toContain("ends on 2091-01-15");
    expect(server.sent).toEqual([]);
    expect(await schedules(input)).toBe(preview.replace("Preview, nothing is changed yet", "Done"));
    // Only the rules change: name, account, amount and the coming date stay, also the one that is overdue.
    expect(Object.keys(sentRows()).sort()).toEqual(["rules/sr-1", "rules/sr-2", "rules/sr-3"]);
    const old = JSON.parse(String(loans[0]!.rule.conditions)) as { value: object }[];
    expect(conditions("sr-1")).toEqual([
      old[0],
      old[1],
      { ...old[2], value: { ...old[2]!.value, endMode: "on_date", endDate: "2092-06-15" } },
      old[3],
    ]);
    const list = await actual.run("schedules.list");
    expect(list).toMatch(/Loan 1: next 2090-01-15.*ends on 2092-06-15/);
    expect(list).toMatch(/Loan 2: next 2090-01-15.*ends on 2093-01-15/);
    expect(list).toMatch(/Loan 3: next 2024-02-15.*ends after 1000 times/);
    expect(await schedules(input)).toContain("Nothing to change");
  });

  it("adds a schedule with its rule and its next date", async () => {
    const text = await schedules({
      action: "add",
      schedules: [
        {
          name: "Savings plan",
          date: "2090-01-01",
          amount: -100,
          amount_to: -50,
          account: "Checking",
          transfer_account: "Savings",
          frequency: "monthly",
          interval: 3,
          patterns: [
            { type: "day", value: -1 },
            { type: "FR", value: 2 },
          ],
          weekend: "before",
          occurrences: 4,
          enters_itself: true,
        },
      ],
    });
    expect(text).toContain(
      "- new: Savings plan: next 2090-01-13, payee Transfer: Savings, account Checking, every 3 months on the last day and the 2nd Friday from 2090-01-01, ends after 4 times on 2090-10-31, from weekends to the Friday before, amount between -100.00 and -50.00, enters itself",
    );
    const rows = Object.entries(sentRows());
    const [key, schedule] = rows.find(([k]) => k.startsWith("schedules/"))!;
    const id = key.slice(10);
    expect(schedule).toMatchObject({ name: "Savings plan", posts_transaction: 1 });
    const rule = rows.find(([k]) => k === `rules/${String(schedule.rule)}`)![1];
    expect(JSON.parse(String(rule.actions))).toEqual([{ op: "link-schedule", value: id }]);
    expect(JSON.parse(String(rule.conditions))).toContainEqual({
      op: "isbetween",
      field: "amount",
      value: { num1: -10000, num2: -5000 },
    });
    const next = rows.find(([k]) => k.startsWith("schedules_next_date/"))![1];
    expect(next).toMatchObject({
      schedule_id: id,
      local_next_date: 20900113,
      base_next_date: 20900113,
    });
    expect(next.local_next_date_ts).toBe(next.base_next_date_ts);
  });

  it("moves the next date, changes amount, payee and name, and deletes", async () => {
    await schedules({
      action: "update",
      schedules: [
        {
          id: "s-1",
          date: "2090-02-28",
          amount: -99.5,
          amount_type: "about",
          payee: "Bank",
          name: "Car",
        },
      ],
    });
    expect(conditions("sr-1").find((c) => c.field === "amount")).toEqual({
      op: "isapprox",
      field: "amount",
      value: -9950,
    });
    expect(sentRows()["schedules_next_date/n-1"]).toMatchObject({ base_next_date: 20900228 });
    const list = await actual.run("schedules.list");
    expect(list).toContain(
      "- Car: next 2090-02-28, payee Bank, account Checking, monthly on day 28 from 2090-02-28",
    );
    expect(list).toContain("amount about -99.50");
    await schedules({ action: "delete", ids: ["s-1"] });
    expect(sentRows()).toEqual({
      "schedules/s-1": { tombstone: 1 },
      "rules/sr-1": { tombstone: 1 },
    });
  });

  it("changes no schedule when one entry does not fit", async () => {
    const update = (bad: object) =>
      schedules({
        action: "update",
        schedules: [
          { id: "s-1", amount: -1 },
          { id: "s-2", ...bad },
        ],
      });
    expect(await update({ end: "2089-01-01" })).toContain(
      "Schedule 2: With these dates it would never happen",
    );
    expect(await update({ end: "soon" })).toContain(
      'end is never or a date like 2026-12-31, not "soon"',
    );
    expect(await update({ name: "Loan 3" })).toContain('already a schedule "Loan 3"');
    expect(await update({ end: "never", occurrences: 3 })).toContain("either end or occurrences");
    expect(await update({ account: "", enters_itself: true })).toContain("needs an account");
    expect(
      await schedules({ action: "update", schedules: [{ id: "Loan", end: "never" }] }),
    ).toContain("no schedule");
    expect(server.sent).toEqual([]);
  });

  it("adds, changes and deletes rules", async () => {
    const text = await rules({
      action: "add",
      rules: [
        {
          match: "any",
          stage: "post",
          conditions: [
            { field: "imported_payee", op: "contains", value: "KIOSK" },
            { field: "payee", op: "oneOf", values: ["Corner shop", "p-work"] },
            { field: "amount", op: "gt", amount: 20, direction: "out" },
          ],
          actions: [
            { field: "category", value: "Home/Groceries" },
            { op: "append-notes", value: "#kiosk" },
          ],
        },
      ],
    });
    expect(text).toContain(
      '- new: if imported payee contains "KIOSK" or payee is one of Corner shop, Employer or amount going out is more than 20.00 → set category Home / Groceries, add "#kiosk" after the notes [post] (id ',
    );
    const [key, row] = Object.entries(sentRows())[0]!;
    expect(row).toMatchObject({ stage: "post", conditions_op: "or" });
    expect(JSON.parse(String(row.conditions))).toEqual([
      { op: "contains", field: "imported_description", value: "KIOSK" },
      { op: "oneOf", field: "description", value: ["p-shop", "p-work"] },
      { op: "gt", field: "amount", value: 2000, options: { outflow: true } },
    ]);
    const id = key.slice(6);
    const changed = await rules({
      action: "update",
      rules: [{ id, actions: [{ field: "category", value: "Fuel" }] }],
    });
    expect(changed).toMatch(
      /before: .*Groceries.*\n {2}after: .*KIOSK.*→ set category Car \/ Fuel \[post\]/,
    );
    expect(sentRows()).toEqual({
      [key]: { actions: '[{"op":"set","field":"category","value":"c-fuel"}]' },
    });
    await rules({ action: "delete", ids: [id, "r-1"] });
    expect(sentRows()).toEqual({ [key]: { tombstone: 1 }, "rules/r-1": { tombstone: 1 } });
  });

  it("leaves the rule of a schedule alone, and refuses what Actual would not take", async () => {
    const refused = "belongs to the schedule Loan 1 (id s-1) and stays as it is";
    expect(await rules({ action: "update", rules: [{ id: "sr-1", match: "any" }] })).toContain(
      refused,
    );
    expect(await rules({ action: "delete", ids: ["r-1", "sr-1"] })).toContain(refused);
    const add = (condition: object) =>
      rules({
        action: "add",
        rules: [{ conditions: [condition], actions: [{ field: "category", value: "Fuel" }] }],
      });
    expect(await add({ field: "payee", value: "Nobody" })).toContain('no payee "Nobody"');
    expect(await add({ field: "amount", op: "contains", amount: 1 })).toContain(
      "cannot be compared",
    );
    expect(server.sent).toEqual([]);
  });
});
