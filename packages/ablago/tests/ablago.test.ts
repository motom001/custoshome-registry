import { readFileSync } from "node:fs";
import { createServer, type Server } from "node:http";
import type { AddressInfo } from "node:net";
import { fileURLToPath } from "node:url";
import {
  PackageRunner,
  type PackageToolHandle,
  memoryLogger,
  memoryStore,
  parseManifestText,
  readCode,
} from "@basis-app/packages";
import { afterAll, beforeAll, describe, expect, it } from "vitest";

/**
 * The ablago package in the real runner of @basis-app/packages, against a made-up Ablago with the paths and answers
 * of its API /api/v1. Made-up data only. Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const KEY = "dms_made-up-key-123";

const T_CONTRACT = "00000000-0000-4000-8000-00000000c001";
const T_COMPANY = "00000000-0000-4000-8000-00000000c002";
const T_INVOICE = "00000000-0000-4000-8000-00000000c003";
const F_POWER = "00000000-0000-4000-8000-0000000000f1";
const F_INTERNET = "00000000-0000-4000-8000-0000000000f2";
const F_COMPANY = "00000000-0000-4000-8000-0000000000f3";
const F_INVOICE = "00000000-0000-4000-8000-0000000000f4";
const D_CONTRACT = "00000000-0000-4000-8000-0000000000d1";
const D_EMPTY = "00000000-0000-4000-8000-0000000000d2";
const D_STATEMENT = "00000000-0000-4000-8000-0000000000d3";
const D_UNCLEAR = "00000000-0000-4000-8000-0000000000d4";

// Two days that are always overdue and always ahead, so the tests do not depend on today.
const LONG_AGO = "2020-01-31";
const FAR_AHEAD = "2099-12-31";

const TYPES = [
  {
    id: T_CONTRACT,
    name: "Vertrag",
    mehrzahl: "Verträge",
    felder: [
      { key: "anbieter", label: "Anbieter", typ: "referenz" },
      { key: "beginn", label: "Beginn", typ: "datum" },
      { key: "kuendigungsfrist", label: "Kündigungsfrist", typ: "zeitraum" },
      { key: "monatlich", label: "Monatlich", typ: "betrag" },
      { key: "aktiv", label: "Aktiv", typ: "janein" },
      { key: "zugang", label: "Zugang", typ: "passwort" },
      { key: "rechnungen", label: "Rechnungen", typ: "tabelle" },
      { key: "bemerkung", label: "Bemerkung", typ: "langtext" },
    ],
  },
  {
    id: T_COMPANY,
    name: "Firma",
    mehrzahl: "Firmen",
    felder: [{ key: "name", label: "Name", typ: "text" }],
  },
  {
    id: T_INVOICE,
    name: "Rechnung",
    mehrzahl: "Rechnungen",
    felder: [
      { key: "betrag", label: "Betrag", typ: "betrag" },
      { key: "steuersatz", label: "Steuersatz", typ: "prozent" },
    ],
  },
  { id: "00000000-0000-4000-8000-00000000c004", name: "Benutzer", system: "benutzer", felder: [] },
];

const folder = (id: string, typId: string, titel: string, werte: Record<string, unknown>) => ({
  id,
  typId,
  titel,
  werte,
  erstellt: "2026-01-05T10:00:00.000Z",
  geaendert: "2026-11-20T08:30:00.000Z",
});
const POWER = folder(F_POWER, T_CONTRACT, "Strom Musterwerk", {
  anbieter: F_COMPANY,
  beginn: "2025-03-01",
  kuendigungsfrist: { anzahl: 3, einheit: "monate" },
  monatlich: { betrag: 49.9, waehrung: "EUR" },
  aktiv: true,
  zugang: { gesetzt: true, lesbar: false },
  bemerkung: "Zähler im Keller.\nAbschlag jährlich.",
});
const INTERNET = folder(F_INTERNET, T_CONTRACT, "Internet Beispielnetz", {
  kuendigungsfrist: { anzahl: 1, einheit: "monate" },
});
const COMPANY = folder(F_COMPANY, T_COMPANY, "Musterwerk GmbH", { name: "Musterwerk GmbH" });
const INVOICE = folder(F_INVOICE, T_INVOICE, "Rechnung R-2026-17", {
  betrag: { betrag: 120.5, waehrung: "EUR" },
  steuersatz: 19,
});

const TASKS = [
  {
    id: "a1",
    mappeId: F_INTERNET,
    art: "manuell",
    text: "Router zurückschicken",
    datum: null,
    erledigt: null,
    mappeTitel: "Internet Beispielnetz",
    typId: T_CONTRACT,
  },
  {
    id: "a2",
    mappeId: F_POWER,
    art: "frist",
    text: "Kündigungsfrist endet",
    datum: FAR_AHEAD,
    erledigt: null,
    mappeTitel: "Strom Musterwerk",
    typId: T_CONTRACT,
  },
  {
    id: "a3",
    mappeId: F_INVOICE,
    art: "erinnerung",
    text: "Rechnung bezahlen",
    datum: LONG_AGO,
    erledigt: null,
    mappeTitel: "Rechnung R-2026-17",
    typId: T_INVOICE,
  },
  {
    id: "a4",
    mappeId: F_INVOICE,
    art: "manuell",
    text: "Done long ago",
    datum: null,
    erledigt: "2026-02-01T00:00:00.000Z",
    mappeTitel: "Rechnung R-2026-17",
    typId: T_INVOICE,
  },
];

const CONTRACT_TEXT = `Stromliefervertrag\n\nDie Kündigungsfrist beträgt drei Monate zum Monatsende.\n${"Lorem ipsum. ".repeat(3000)}Ende.`;

/** A line of a page: every text ends at its column (amounts, headers) or starts there (`<`). */
const row = (...cells: [text: string, at: number, side?: "<"][]) =>
  cells.reduce((l, [text, at, side]) => l.padEnd(side ? at : at - text.length) + text, "");
/** A made-up statement; the second page stands five characters further left. */
const page = (by: number) => [
  row(
    ["Datum", 53 - by, "<"],
    ["Buchungstext", 72 - by, "<"],
    ["Ausgaben", 170 - by],
    ["Einnahmen", 200 - by],
    ["Guthaben/Kredit", 222 - by],
  ),
  "",
  row(
    ["24.01", 53 - by, "<"],
    ["MÜSTERMARKT  EUR 9,65 K1", 72 - by, "<"],
    ["5,99", 170 - by],
    ["863,52 -", 222 - by],
  ),
  row(["KARTE 0000", 72 - by, "<"]),
  row(
    ["29.01", 53 - by, "<"],
    ["GUTSCHRIFT", 72 - by, "<"],
    ["1.150,00", 200 - by],
    ["286,48", 220 - by],
  ),
  "",
  row(["Summe", 72 - by, "<"], ["5,99", 170 - by], ["1.150,00", 200 - by]),
  row(["Verfügbar", 72 - by, "<"], ["286,48", 220 - by]),
];
const STATEMENT = Array.from({ length: 120 }, (_, i) => page(i % 2 ? 5 : 0).join("\n")).join(
  "\n\n",
);
const COMPACT_PAGE = `Datum  Buchungstext  | Ausgaben | Einnahmen | Guthaben/Kredit
24.01  MÜSTERMARKT  EUR 9,65 K1  | 5,99 | | 863,52 -
KARTE 0000
29.01  GUTSCHRIFT  | | 1.150,00 | 286,48
Summe  | 5,99 | 1.150,00
Verfügbar  | | | 286,48`;
// The last amount stands in none of the headed columns.
const UNCLEAR = [
  row(["Text", 20, "<"], ["Ausgaben", 60], ["Einnahmen", 80], ["Saldo", 100]),
  row(["Markt", 20, "<"], ["45,00", 60], ["100,00", 100]),
  "",
  row(["Limit", 20, "<"], ["12,00", 130]),
].join("\n");

let server: Server;
let ablago: string;
const asked: string[] = [];
let tools: Map<string, PackageToolHandle>;
let key = KEY;
const answers: string[] = [];

beforeAll(async () => {
  server = createServer((req, res) => {
    asked.push(`${req.method} ${req.url}`);
    const json = (body: unknown) => {
      res.setHeader("content-type", "application/json");
      res.end(JSON.stringify(body));
    };
    const url = new URL(req.url ?? "/", "http://ablago");
    const p = url.pathname;
    if (req.headers.authorization !== `Bearer ${KEY}`)
      return void res.writeHead(401).end('{"fehler":"Nicht angemeldet"}');
    if (req.method !== "GET") return void res.writeHead(405).end();
    if (p === "/api/v1/ich/zaehler")
      return json({
        neuePost: 2,
        zuErledigen: 3,
        ueberfaellig: 1,
        stand: 7,
        geaendert: "2026-12-13T07:00:00.000Z",
      });
    if (p === "/api/v1/typen") return json(TYPES);
    if (p === "/api/v1/aufgaben") return json(TASKS);
    if (p === "/api/v1/mappen") {
      const q = url.searchParams;
      if (q.get("passwoerter")) return void res.writeHead(400).end("{}");
      if (q.get("sicht") === "eingang")
        return json({
          gesamt: 3,
          von: 0,
          mappen: [INVOICE, INTERNET],
          bezuege: {},
          aufgaben: { [F_INVOICE]: "Rechnung bezahlen", [F_INTERNET]: "Router zurückschicken" },
        });
      if (q.get("sicht") !== "suche") return void res.writeHead(422).end("{}");
      const words = (q.get("suche") ?? "").toLowerCase();
      const link = new URLSearchParams(q.get("link") ?? "");
      let all = [POWER, INTERNET, COMPANY, INVOICE];
      if (link.get("typ")) all = all.filter((m) => m.typId === link.get("typ"));
      const hits = all.filter(
        (m) =>
          m.titel.toLowerCase().includes(words) ||
          (words === "kündigungsfrist" && m.id === F_POWER),
      );
      if (!hits.length)
        return json({
          gesamt: 0,
          von: 0,
          mappen: [],
          bezuege: {},
          unscharf: { statt: words, vorschlag: "strom", begriffe: {} },
        });
      const anzahl = Number(q.get("anzahl") ?? 100);
      return json({
        gesamt: hits.length,
        von: 0,
        mappen: hits.slice(0, anzahl),
        bezuege: {},
        ausschnitte:
          words === "kündigungsfrist"
            ? {
                [F_POWER]: {
                  dokument: "vertrag.pdf",
                  text: "Die \u0002Kündigungsfrist\u0003 beträgt\ndrei Monate",
                },
              }
            : {},
      });
    }
    if (p === `/api/v1/mappen/${F_POWER}`)
      return json({
        mappe: POWER,
        favorit: false,
        dokumente: [
          {
            id: D_CONTRACT,
            mappeId: F_POWER,
            name: "vertrag.pdf",
            erstellt: "2026-01-05T10:00:00.000Z",
          },
        ],
        notizen: [
          {
            id: "n1",
            mappeId: F_POWER,
            text: "Angerufen, **neuer** Abschlag ab März.",
            erstellt: "2026-02-10T09:00:00.000Z",
          },
        ],
        aufgaben: [TASKS[1]],
        erinnerungen: [
          {
            id: "e1",
            vorlage: "erinnern",
            vorlageName: "Erinnern",
            mappeId: F_POWER,
            datum: "2027-11-01",
            text: "Tarif vergleichen",
          },
        ],
        bezuege: { [F_COMPANY]: { titel: "Musterwerk GmbH", typId: T_COMPANY } },
        rueckverweise: [
          {
            quelleId: F_INVOICE,
            quelleTypId: T_INVOICE,
            feldKey: "vertrag",
            titel: "Rechnung R-2026-17",
          },
        ],
        aufbewahrenBis: null,
      });
    if (p === `/api/v1/dokumente/${D_CONTRACT}/volltext`)
      return json({ id: D_CONTRACT, name: "vertrag.pdf", sprache: "deu", text: CONTRACT_TEXT });
    if (p === `/api/v1/dokumente/${D_STATEMENT}/volltext`)
      return json({ id: D_STATEMENT, name: "auszug.pdf", sprache: "deu", text: STATEMENT });
    if (p === `/api/v1/dokumente/${D_UNCLEAR}/volltext`)
      return json({ id: D_UNCLEAR, name: "auszug.pdf", sprache: "deu", text: UNCLEAR });
    if (p === `/api/v1/dokumente/${D_EMPTY}/volltext`)
      return json({ id: D_EMPTY, name: "scan.pdf", ocr: { stand: "wartet" }, text: null });
    res.writeHead(404).end('{"fehler":"Nicht gefunden"}');
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  ablago = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/ablago.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/ablago");
  }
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
  runner.useSettings(async () => ({ address: `${ablago}/`, api_key: key }));
  await runner.load([
    { id: "ablago", name: "Ablago", version: "0.1.0", module, code: code!, confirmed: [ablago] },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(() => new Promise<void>((done) => server.close(() => done())));

const call = async (name: string, input: Record<string, unknown> = {}) => {
  const result = await tools.get(name)!.run(input);
  answers.push(JSON.stringify(result));
  return result as { text: string; data?: unknown };
};
const run = async (name: string, input: Record<string, unknown> = {}) =>
  (await call(name, input)).text;

describe("ablago package", () => {
  it("offers the seven tools of level 1, all read-only", () => {
    expect([...tools.keys()].sort()).toEqual([
      "ablago.documents.text",
      "ablago.folders.get",
      "ablago.folders.search",
      "ablago.inbox.list",
      "ablago.overview.get",
      "ablago.tasks.list",
      "ablago.types.list",
    ]);
    expect([...tools.values()].every((t) => t.kind === "read" && !t.preview)).toBe(true);
  });

  it("gives the counters", async () => {
    const { text, data } = await call("ablago.overview.get");
    expect(text).toContain(
      "New post: 2. To do: 3 folders. Overdue deadlines, reminders and tasks: 1.",
    );
    expect(data).toEqual({ new_post: 2, to_do: 3, overdue: 1 });
  });

  it("searches folders, with where the words were found", async () => {
    const { text, data } = await call("ablago.folders.search", { query: "Kündigungsfrist" });
    expect(text).toBe(
      `1 folder:\n- Strom Musterwerk (Vertrag), changed 2026-11-20, id ${F_POWER}\n  found in vertrag.pdf: Die «Kündigungsfrist» beträgt drei Monate\n`,
    );
    expect(data).toMatchObject({
      total: 1,
      folders: [{ id: F_POWER, title: "Strom Musterwerk", type: "Vertrag" }],
    });
    const search = asked.find((a) => a.includes("sicht=suche"))!;
    expect(search).toContain("suche=K%C3%BCndigungsfrist");
    expect(search).toContain("volltext=true");
  });

  it("filters the search by type and limits it", async () => {
    const some = await run("ablago.folders.search", { query: "e", type: "verträge", limit: 1 });
    expect(some).toMatch(/^1 of 2 folders:\n- (Strom|Internet)/u);
    expect(asked.at(-1)).toContain(`link=typ%3D${T_CONTRACT}`);
    expect(await run("ablago.folders.search", { query: "x", type: "Fahrzeug" })).toBe(
      "Ablago has no folder type of that name. types.list shows them.",
    );
    expect(await run("ablago.folders.search", { query: "gas" })).toBe(
      'No folder fits. Did you mean "strom"?',
    );
  });

  it("shows a folder with fields in plain words, but never its password", async () => {
    const { text, data } = await call("ablago.folders.get", { folder: F_POWER });
    expect(text).toContain(`Strom Musterwerk (Vertrag), id ${F_POWER}\n`);
    expect(text).toContain("- Anbieter: Musterwerk GmbH\n");
    expect(text).toContain("- Beginn: 2025-03-01\n");
    expect(text).toContain("- Kündigungsfrist: 3 months\n");
    expect(text).toContain("- Monatlich: 49.90 EUR\n");
    expect(text).toContain("- Aktiv: yes\n");
    expect(text).toContain("- Bemerkung: Zähler im Keller. Abschlag jährlich.\n");
    expect(text).not.toContain("Zugang");
    expect(text).not.toContain("Rechnungen:");
    expect(text).toContain(`- vertrag.pdf, id ${D_CONTRACT}, filed 2026-01-05\n`);
    expect(text).toContain(`Open tasks:\n- ${FAR_AHEAD}: Kündigungsfrist endet\n`);
    expect(text).toContain("Planned:\n- 2027-11-01: Erinnern, Tarif vergleichen\n");
    expect(text).toContain("Notes:\n- 2026-02-10: Angerufen, **neuer** Abschlag ab März.\n");
    expect(text).toContain(
      `Folders that point here:\n- Rechnung R-2026-17 (Rechnung), id ${F_INVOICE}\n`,
    );
    expect(data).toMatchObject({
      id: F_POWER,
      type: "Vertrag",
      fields: expect.arrayContaining([
        { key: "kuendigungsfrist", label: "Kündigungsfrist", value: "3 months" },
      ]),
      documents: [{ id: D_CONTRACT, name: "vertrag.pdf" }],
    });
    expect(JSON.stringify(data)).not.toContain("zugang");
  });

  it("finds a folder by words too, and says when there is none", async () => {
    const text = await run("ablago.folders.get", { folder: "strom" });
    expect(text).toMatch(/^Strom Musterwerk \(Vertrag\)/u);
    expect(await run("ablago.folders.get", { folder: "gas" })).toBe(
      "No folder fits. folders.search finds folders by other words.",
    );
    expect(
      await run("ablago.folders.get", { folder: "00000000-0000-4000-8000-0000000000ff" }),
    ).toBe("No folder with this id, or the account of the key may not read it.");
  });

  it("lists open tasks, dated first, overdue marked, and filters by days", async () => {
    const { text, data } = await call("ablago.tasks.list");
    const lines = text.split("\n");
    expect(lines[0]).toMatch(/^3 open tasks, 1 of them overdue \(today is \d{4}-\d{2}-\d{2}\):$/u);
    expect(lines[1]).toBe(
      `- ${LONG_AGO} (overdue) reminder: Rechnung bezahlen (folder Rechnung R-2026-17, Rechnung, id ${F_INVOICE})`,
    );
    expect(lines[2]).toBe(
      `- ${FAR_AHEAD} deadline: Kündigungsfrist endet (folder Strom Musterwerk, Vertrag, id ${F_POWER})`,
    );
    expect(lines[3]).toBe(
      `- task: Router zurückschicken (folder Internet Beispielnetz, Vertrag, id ${F_INTERNET})`,
    );
    expect(text).not.toContain("Done long ago");
    expect(data).toMatchObject({ tasks: [{ kind: "reminder", overdue: true }, {}, {}] });
    const soon = await run("ablago.tasks.list", { days: 30 });
    expect(soon).toContain("1 open task, 1 of them overdue");
    expect(soon).not.toContain("Router");
  });

  it("lists the folders to do with what is open", async () => {
    expect(await run("ablago.inbox.list", { limit: 2 })).toBe(
      `2 of 3 folders to do:\n- Rechnung R-2026-17 (Rechnung), changed 2026-11-20, id ${F_INVOICE}\n  open: Rechnung bezahlen\n- Internet Beispielnetz (Vertrag), changed 2026-11-20, id ${F_INTERNET}\n  open: Router zurückschicken\n`,
    );
  });

  it("reads the text of a document in pieces", async () => {
    const first = await call("ablago.documents.text", { document: D_CONTRACT });
    expect(first.text).toMatch(/^Stromliefervertrag/u);
    expect(first.text).toContain("drei Monate zum Monatsende");
    expect(first.text).not.toContain("vertrag.pdf");
    expect(first.text).not.toContain("continues");
    expect(Buffer.byteLength(first.text)).toBe(20000);
    expect(first.data).toMatchObject({
      id: D_CONTRACT,
      name: "vertrag.pdf",
      language: "deu",
      length: Buffer.byteLength(CONTRACT_TEXT),
      from: 0,
      next: 20000,
    });
    const rest = await call("ablago.documents.text", { document: D_CONTRACT, from: 20000 });
    expect(rest.text).toBe(Buffer.from(CONTRACT_TEXT).subarray(20000).toString());
    expect(rest.data).toMatchObject({ from: 20000, next: null });
    const empty = await call("ablago.documents.text", { document: D_EMPTY });
    expect(empty.text).toBe("");
    expect(empty.data).toMatchObject({
      name: "scan.pdf",
      language: null,
      text: null,
      note: "Ablago has no text of scan.pdf yet (text recognition: wartet).",
    });
    const past = await call("ablago.documents.text", { document: D_CONTRACT, from: 999999 });
    expect(past.text).toBe("");
    expect(past.data).toMatchObject({
      next: null,
      note: `The text of vertrag.pdf has only ${Buffer.byteLength(CONTRACT_TEXT)} characters.`,
    });
    expect(
      await run("ablago.documents.text", { document: "../../ich/zaehler/xxxxxxxxxxxxxxxxxxx" }),
    ).toBe("That is not the id of a document. folders.get lists the documents of a folder.");
  });

  it("gives a statement in a compact form that still tells the columns apart", async () => {
    const pieces: string[] = [];
    let from: number | null = 0;
    while (from !== null) {
      const { text, data } = await call("ablago.documents.text", {
        document: D_STATEMENT,
        compact: true,
        from,
      });
      expect(data).toMatchObject({ compact: true, from });
      pieces.push(text);
      from = (data as { next: number | null }).next;
    }
    expect(pieces.join("")).toBe(Array(120).fill(COMPACT_PAGE).join("\n"));
    expect(pieces.length).toBeGreaterThan(1);
    // Every piece ends with a whole line.
    expect(pieces.slice(0, -1).every((x) => x.endsWith("\n"))).toBe(true);
    expect(pieces.join("").length * 2).toBeLessThan(STATEMENT.length);
  });

  it("keeps the alignment where the columns of a statement are not clear", async () => {
    const { text } = await call("ablago.documents.text", { document: D_UNCLEAR, compact: true });
    expect(text).not.toContain("|");
    const [head, market, limit] = text.split("\n");
    expect(market!.indexOf("45,00") + 5).toBe(head!.indexOf("Ausgaben") + 8);
    expect(market!.indexOf("100,00") + 6).toBe(head!.length);
    expect(limit!.indexOf("12,00")).toBeGreaterThan(head!.length);
  });

  it("changes nothing without compact", async () => {
    const { text, data } = await call("ablago.documents.text", { document: D_UNCLEAR });
    expect(text).toBe(UNCLEAR);
    expect(data).not.toHaveProperty("compact");
  });

  it("lists the folder types with their fields, without password fields", async () => {
    const text = await run("ablago.types.list");
    expect(text).toContain("4 folder types:\n");
    expect(text).toContain(
      "- Vertrag: Anbieter, Beginn, Kündigungsfrist, Monatlich, Aktiv, Rechnungen, Bemerkung\n",
    );
    expect(text).toContain("- Benutzer (built in): no fields\n");
  });

  it("only reads, never asks for passwords, and never shows the API key", async () => {
    expect(asked.every((a) => a.startsWith("GET /api/v1/"))).toBe(true);
    expect(asked.some((a) => a.includes("passwoerter"))).toBe(false);
    expect(answers.join("\n")).not.toContain(KEY);
  });

  it("explains a wrong API key", async () => {
    key = "dms_wrong";
    expect(await run("ablago.overview.get")).toBe(
      "Ablago does not accept the API key (401). Check it under Settings of the package; it may have run out.",
    );
    key = KEY;
  });
});
