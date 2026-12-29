import { createCipheriv, pbkdf2Sync, randomBytes } from "node:crypto";
import { createServer } from "node:http";
import type { AddressInfo } from "node:net";
import { crc32, deflateRawSync } from "node:zlib";
import {
  EncryptedDataSchema,
  MessageEnvelopeSchema,
  MessageSchema,
  SyncRequestSchema,
  SyncResponseSchema,
  Timestamp,
  create,
  fromBinary,
  merkle,
  toBinary,
} from "@actual-app/crdt";

/*
 * A made-up Actual server with one budget: the paths of the real one, and its sync built with Actual's own CRDT
 * library, so the package is measured against Actual and not against itself. Made-up data only.
 */
const { DatabaseSync } = process.getBuiltinModule("node:sqlite");

export const KEY = "actual_made-up-key-1";
export const PASSWORD = "made-up-password-7";
export const SECRET = "made-up-secret-3";
const TOKEN = "made-up-token-abc";
const FILE = "file-1";
const GROUP = "11111111-2222-4333-8444-555555555555";

type Cell = string | number | null;
export type Row = Record<string, Cell>;

/** The columns of the tables of Actual that count here. */
const TABLES: Record<string, string> = {
  accounts:
    "name TEXT, offbudget INTEGER DEFAULT 0, closed INTEGER DEFAULT 0, sort_order REAL, last_reconciled TEXT, account_id TEXT, account_sync_source TEXT, tombstone INTEGER DEFAULT 0",
  transactions:
    "isParent INTEGER DEFAULT 0, isChild INTEGER DEFAULT 0, acct TEXT, category TEXT, amount INTEGER, description TEXT, notes TEXT, date INTEGER, financial_id TEXT, error TEXT, imported_description TEXT, starting_balance_flag INTEGER DEFAULT 0, transferred_id TEXT, sort_order REAL, tombstone INTEGER DEFAULT 0, cleared INTEGER DEFAULT 1, reconciled INTEGER DEFAULT 0, parent_id TEXT, schedule TEXT",
  categories:
    "name TEXT, is_income INTEGER DEFAULT 0, cat_group TEXT, sort_order REAL, hidden INTEGER DEFAULT 0, tombstone INTEGER DEFAULT 0",
  category_groups:
    "name TEXT, is_income INTEGER DEFAULT 0, sort_order REAL, hidden INTEGER DEFAULT 0, tombstone INTEGER DEFAULT 0",
  payees: "name TEXT, transfer_acct TEXT, tombstone INTEGER DEFAULT 0",
  category_mapping: "transferId TEXT",
  payee_mapping: "targetId TEXT",
  zero_budgets:
    "month INTEGER, category TEXT, amount INTEGER DEFAULT 0, carryover INTEGER DEFAULT 0",
  reflect_budgets:
    "month INTEGER, category TEXT, amount INTEGER DEFAULT 0, carryover INTEGER DEFAULT 0",
  zero_budget_months: "buffered INTEGER DEFAULT 0",
  preferences: "value TEXT",
  notes: "note TEXT",
  rules:
    "stage TEXT, conditions TEXT, actions TEXT, conditions_op TEXT, tombstone INTEGER DEFAULT 0",
  schedules:
    "name TEXT, rule TEXT, completed INTEGER DEFAULT 0, posts_transaction INTEGER DEFAULT 0, tombstone INTEGER DEFAULT 0",
  schedules_next_date:
    "schedule_id TEXT, local_next_date INTEGER, local_next_date_ts INTEGER, base_next_date INTEGER, base_next_date_ts INTEGER, tombstone INTEGER DEFAULT 0",
};

/** The budget as an SQLite file; pages of 1 KB, so that trees get deep and long texts overflow. */
function budgetFile(rows: Record<string, Row[]>): Buffer {
  const db = new DatabaseSync(":memory:");
  db.exec("PRAGMA page_size = 1024");
  for (const [table, columns] of Object.entries(TABLES)) {
    db.exec(`CREATE TABLE ${table} (id TEXT PRIMARY KEY, ${columns})`);
    for (const row of rows[table] ?? []) {
      const names = Object.keys(row);
      db.prepare(
        `INSERT INTO ${table} (${names.join(", ")}) VALUES (${names.map(() => "?").join(", ")})`,
      ).run(...Object.values(row));
    }
  }
  db.exec("CREATE TABLE messages_clock (id INTEGER PRIMARY KEY, clock TEXT)");
  db.exec(
    "CREATE TABLE messages_crdt (id INTEGER PRIMARY KEY, timestamp TEXT NOT NULL UNIQUE, dataset TEXT NOT NULL, row TEXT NOT NULL, column TEXT NOT NULL, value BLOB NOT NULL)",
  );
  db.prepare("INSERT INTO messages_clock VALUES (1, ?)").run(
    JSON.stringify({ timestamp: "1970-01-01T00:00:00.000Z-0000-0000000000000000", merkle: {} }),
  );
  const path = `/tmp/actual-budget-test-${process.pid}-${randomBytes(4).toString("hex")}.sqlite`;
  db.exec(`VACUUM INTO '${path}'`);
  db.close();
  const fs = process.getBuiltinModule("node:fs");
  const file = fs.readFileSync(path);
  fs.rmSync(path);
  return file;
}

/** A zip with one compressed file, as Actual uploads it. */
function zip(name: string, content: Buffer): Buffer {
  const packed = deflateRawSync(content);
  const common = Buffer.alloc(26);
  common.writeUInt16LE(20, 0);
  common.writeUInt16LE(8, 4);
  common.writeUInt32LE(crc32(content), 10);
  common.writeUInt32LE(packed.length, 14);
  common.writeUInt32LE(content.length, 18);
  common.writeUInt16LE(name.length, 22);
  const local = Buffer.concat([Buffer.from("PK\x03\x04"), common, Buffer.from(name), packed]);
  const central = Buffer.concat([
    Buffer.from("PK\x01\x02\x14\x00", "latin1"),
    common,
    Buffer.alloc(14),
    Buffer.from(name),
  ]);
  const end = Buffer.alloc(22);
  end.write("PK\x05\x06", "latin1");
  end.writeUInt16LE(1, 8);
  end.writeUInt16LE(1, 10);
  end.writeUInt32LE(central.length, 12);
  end.writeUInt32LE(local.length, 16);
  return Buffer.concat([local, central, end]);
}

export interface Change {
  dataset: string;
  row: string;
  column: string;
  value: Cell;
}

const text = (v: Cell) => (v === null ? "0:" : typeof v === "number" ? `N:${v}` : `S:${v}`);
const cell = (v: string): Cell =>
  v.startsWith("N:") ? Number(v.slice(2)) : v.startsWith("S:") ? v.slice(2) : null;

export async function actualServer(
  rows: Record<string, Row[]>,
  options: { encrypted?: boolean } = {},
) {
  const salt = "bWFkZS11cC1zYWx0";
  const key = pbkdf2Sync(SECRET, salt, 10_000, 32, "sha512");
  const seal = (data: Uint8Array) => {
    const iv = randomBytes(12);
    const cipher = createCipheriv("aes-256-gcm", key, iv);
    const sealed = Buffer.concat([cipher.update(data), cipher.final()]);
    return { iv, authTag: cipher.getAuthTag(), data: sealed };
  };
  let archive = zip("db.sqlite", budgetFile(rows));
  let encryptMeta: object | null = null;
  if (options.encrypted) {
    const s = seal(archive);
    archive = s.data;
    encryptMeta = {
      keyId: "key-1",
      algorithm: "aes-256-gcm",
      iv: s.iv.toString("base64"),
      authTag: s.authTag.toString("base64"),
    };
  }

  const stored: { timestamp: string; isEncrypted: boolean; content: Uint8Array }[] = [];
  let trie = merkle.emptyTrie();
  const store = (m: { timestamp: string; isEncrypted: boolean; content: Uint8Array }) => {
    if (stored.some((s) => s.timestamp === m.timestamp)) return;
    stored.push(m);
    trie = merkle.prune(merkle.insert(trie, Timestamp.parse(m.timestamp)!));
  };
  const sent: Change[][] = [];
  const requests: string[] = [];
  const opened = new Set<string>();

  const server = createServer((req, res) => {
    const chunks: Buffer[] = [];
    req.on("data", (c: Buffer) => chunks.push(c));
    req.on("end", () => {
      const body = Buffer.concat(chunks);
      const path = req.url ?? "";
      requests.push(`${req.method} ${path}`);
      const json = (data: unknown, status = 200) => {
        res.writeHead(status, { "content-type": "application/json" });
        res.end(
          JSON.stringify(
            status === 200 ? { status: "ok", data } : { status: "error", ...(data as object) },
          ),
        );
      };
      if (path === "/account/login") {
        const { password } = JSON.parse(body.toString()) as { password: string };
        if (password !== PASSWORD) return json({ reason: "invalid-password" }, 400);
        opened.add(TOKEN);
        return json({ token: TOKEN });
      }
      const token = String(req.headers["x-actual-token"] ?? "");
      if (path === "/account/logout") {
        opened.delete(token || (JSON.parse(body.toString()) as { token: string }).token);
        return json({});
      }
      if (token !== KEY && !opened.has(token)) return json({ reason: "unauthorized" }, 401);
      const file = {
        deleted: 0,
        fileId: FILE,
        groupId: GROUP,
        name: "Made-up home",
        encryptKeyId: options.encrypted ? "key-1" : null,
      };
      if (path === "/sync/list-user-files")
        return json([file, { ...file, fileId: "old", name: "Old", deleted: 1 }]);
      if (path === "/sync/get-user-file-info") return json({ ...file, encryptMeta });
      if (path === "/sync/user-get-key") return json({ id: "key-1", salt, test: null });
      if (path === "/sync/download-user-file") {
        res.writeHead(200, { "content-type": "application/octet-stream" });
        return res.end(archive);
      }
      if (path === "/sync/sync") {
        const request = fromBinary(SyncRequestSchema, body);
        if (request.fileId !== FILE || request.groupId !== GROUP)
          return json({ reason: "file-not-found" }, 400);
        const back = stored.filter((m) => m.timestamp > request.since);
        if (request.messages.length) {
          sent.push(
            request.messages.map((m) => {
              const plain = m.isEncrypted ? open(m.content) : m.content;
              const c = fromBinary(MessageSchema, plain);
              return { dataset: c.dataset, row: c.row, column: c.column, value: cell(c.value) };
            }),
          );
          request.messages.forEach(store);
        }
        res.writeHead(200, { "content-type": "application/actual-sync" });
        return res.end(
          toBinary(
            SyncResponseSchema,
            create(SyncResponseSchema, {
              messages: back.map((m) => create(MessageEnvelopeSchema, m)),
              merkle: JSON.stringify(trie),
            }),
          ),
        );
      }
      return json({ reason: "not-found" }, 404);
    });
  });
  const open = (content: Uint8Array) => {
    const s = fromBinary(EncryptedDataSchema, content);
    const crypto = process.getBuiltinModule("node:crypto");
    const d = crypto.createDecipheriv("aes-256-gcm", key, s.iv);
    d.setAuthTag(s.authTag);
    return Buffer.concat([d.update(s.data), d.final()]);
  };
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));

  return {
    base: `http://127.0.0.1:${(server.address() as AddressInfo).port}`,
    requests,
    /** The changes of each call that sent some. */
    sent,
    opened,
    /** A change another device synced at this time. */
    sync(time: string, change: Change) {
      let content: Uint8Array = toBinary(
        MessageSchema,
        create(MessageSchema, { ...change, value: text(change.value) }),
      );
      if (options.encrypted)
        content = toBinary(EncryptedDataSchema, create(EncryptedDataSchema, seal(content)));
      store({
        timestamp: `${time}-0000-aaaaaaaaaaaaaaaa`,
        isEncrypted: Boolean(options.encrypted),
        content,
      });
    },
    close: () => new Promise<void>((done) => server.close(() => done())),
  };
}
