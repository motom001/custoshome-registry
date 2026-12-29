import { createHash } from "node:crypto";
import { createServer } from "node:http";
import type { AddressInfo, Socket } from "node:net";

/**
 * A made-up ESPHome Device Builder: the WebSocket `/ws` and `POST /api/mcp` with the commands the package uses, and
 * answers shaped like those of the real one (1.30.2 of ESPHome 2026.12.2). Made-up data only.
 */
export const USER = "sam";
export const PASSWORD = "made-up-password";
export const TOKEN = "made-up-session-token";

type Args = Record<string, unknown>;
type Device = Record<string, unknown> & { configuration: string };
class Refusal extends Error {
  constructor(
    readonly code: string,
    message: string,
  ) {
    super(message);
  }
}
const sha = (text: string) => createHash("sha256").update(text).digest("hex");

/** One text message as a WebSocket frame, unmasked as a server sends it. */
function frame(text: string) {
  const body = Buffer.from(text);
  const head = Buffer.alloc(10);
  head[0] = 0x81;
  head[1] = 127;
  head.writeBigUInt64BE(BigInt(body.length), 2);
  return Buffer.concat([head, body]);
}

/** The text messages in what a client sent so far, and the rest. */
function messages(data: Buffer): { texts: string[]; rest: Buffer; closed: boolean } {
  const texts: string[] = [];
  let closed = false;
  while (data.length >= 6) {
    let length = data[1]! & 127;
    let at = 2;
    if (length === 126) [length, at] = [data.readUInt16BE(2), 4];
    else if (length === 127) {
      if (data.length < 10) break;
      [length, at] = [Number(data.readBigUInt64BE(2)), 10];
    }
    if (data.length < at + 4 + length) break;
    const mask = data.subarray(at, at + 4);
    const body = Buffer.from(data.subarray(at + 4, at + 4 + length)).map(
      (b, i) => b ^ mask[i % 4]!,
    );
    if ((data[0]! & 15) === 1) texts.push(Buffer.from(body).toString());
    if ((data[0]! & 15) === 8) closed = true;
    data = data.subarray(at + 4 + length);
  }
  return { texts, rest: data, closed };
}

export async function esphomeServer(
  files: Record<string, string>,
  devices: Device[],
  options: { password?: boolean } = {},
) {
  const yaml = new Map(Object.entries(files));
  /** Every command and tool that was asked for, reading and writing. */
  const asked: { name: string; args: Args }[] = [];
  const tokens = new Set<string>();
  const jobs: Record<string, unknown>[] = [];
  const archived: Device[] = [];
  const versions = [
    {
      sha: `abc1234${"0".repeat(33)}`,
      short_sha: "abc1234",
      timestamp: 1767225600,
      message: "Edit lamp.yaml",
    },
  ];
  const text = (args: Args) => {
    const found = yaml.get(String(args.configuration));
    if (found === undefined)
      throw new Refusal("not_found", `File not found: ${args.configuration}`);
    return found;
  };
  const job = (configuration: string, more: object = {}) => {
    const made = {
      job_id: `job${jobs.length + 1}`,
      configuration,
      job_type: "compile",
      status: "queued",
      created_at: `2026-12-29T10:0${jobs.length}:00.000000+00:00`,
      completed_at: null,
      progress: null,
      depends_on: "",
      is_deferred_install: false,
      error: null,
      ...more,
    };
    jobs.push(made);
    return made;
  };
  const commands: Record<string, (args: Args) => unknown> = {
    "devices/list": () => ({
      configured: devices,
      importable: [{ name: "new-plug-a1b2c3", friendly_name: "New plug", ignored: false }],
    }),
    "devices/get_config": text,
    "devices/create": (a) => {
      const configuration = `${a.name}.yaml`;
      yaml.set(configuration, String(a.file_content ?? "esphome:\n"));
      return { configuration, warning: null };
    },
    "devices/archive": (a) => {
      archived.push(
        devices.splice(
          devices.findIndex((d) => d.configuration === a.configuration),
          1,
        )[0]!,
      );
      return null;
    },
    "devices/unarchive": () => null,
    "devices/list_archived": () => archived,
    "devices/edit_friendly_name": (a) => ({ configuration: a.configuration, rewritten: true }),
    "yaml/search": (a) =>
      [...yaml]
        .filter(([, t]) => t.toLowerCase().includes(String(a.query).toLowerCase()))
        .map(([configuration]) => ({ configuration, matches: [], total_matches: 1 })),
    "version_history/list_versions": () => versions,
    "version_history/get_version": (a) => ({ content: `# old\n${text(a)}` }),
    "version_history/get_diff": () => ({
      diff: 'diff --git a/lamp.yaml b/lamp.yaml\n--- a/lamp.yaml\n+++ b/lamp.yaml\n@@ -1,4 +1,4 @@\n wifi:\n-  password: "made-up-old"\n+  password: "made-up-wifi"\n-  power_save_mode: light\n+  power_save_mode: none\n',
    }),
    "version_history/restore": (a) => ({ configuration: a.configuration, content: "" }),
    "editor/validate_yaml": (a) => ({
      yaml_errors: [],
      validation_errors: String(a.content).includes("D99")
        ? [
            {
              range: { start_line: 4 },
              message: "Cannot resolve pin name 'D99' for board d1_mini.",
            },
          ]
        : [],
    }),
    "firmware/get_jobs": () => jobs,
    "firmware/install_bulk": (a) =>
      (a.configurations as string[]).map((c) => {
        const offline =
          (devices.find((d) => d.configuration === c)!.runtime_state as Args).state === "offline";
        const head = job(c, { is_deferred_install: offline });
        if (!offline) job(c, { job_type: "upload", depends_on: head.job_id });
        return head;
      }),
    "firmware/compile_bulk": (a) => (a.configurations as string[]).map((c) => job(c)),
    "firmware/clean": (a) => job(String(a.configuration), { job_type: "clean" }),
    "firmware/clear_queued_update": () => null,
    "config/get_secrets": () => ["wifi_password", "wifi_ssid"],
    "boards/get_boards": () => ({
      total: 1,
      boards: [
        {
          id: "d1_mini",
          name: "Wemos D1 Mini",
          description: "Compact",
          esphome: { platform: "esp8266" },
        },
      ],
    }),
    "boards/get_board": (a) => {
      if (a.board_id !== "d1_mini") throw new Refusal("not_found", `Unknown board: ${a.board_id}`);
      return { id: "d1_mini", name: "Wemos D1 Mini" };
    },
    "components/get_component_bodies": (a) =>
      (a.component_ids as string[])[0] === "sensor.dht"
        ? {
            "sensor.dht": {
              name: "DHT Sensor",
              description: "Temperature and humidity",
              docs_url: "https://esphome.io/components/sensor/dht/",
              config_entries: [
                { key: "pin", type: "pin", required: true, description: "The pin" },
                {
                  key: "model",
                  type: "string",
                  default_value: "auto",
                  options: [{ value: "DHT11" }, { value: "DHT22" }],
                },
                {
                  key: "temperature",
                  type: "nested",
                  config_entries: [{ key: "name", type: "string" }],
                },
                { key: "setup_priority", type: "float", advanced: true },
              ],
            },
          }
        : {},
  };
  const tools: Record<string, (args: Args) => unknown> = {
    get_config: (a) => ({ yaml: text(a), sha256: sha(text(a)) }),
    edit_config: (a) => {
      let now = text(a);
      if (a.expected_hash !== sha(now))
        throw new Refusal("precondition_failed", "the file changed");
      for (const e of a.edits as { old_text: string; new_text: string }[]) {
        if (now.split(e.old_text).length !== 2)
          throw new Refusal("precondition_failed", "not once");
        now = now.replace(e.old_text, () => e.new_text);
      }
      yaml.set(String(a.configuration), now);
      return { sha256: sha(now) };
    },
    validate_config: (a) => ({
      success: !text(a).includes("D99"),
      output: text(a).includes("D99")
        ? ["Failed config", "  password: made-up-leak", "  Cannot resolve pin name 'D99'"]
        : ["wifi:", "WARNING something is deprecated", "INFO Configuration is valid!"],
    }),
    get_logs: (a) =>
      a.configuration === "lamp.yaml"
        ? {
            device_lines: 9,
            matched: 2,
            output: ["[I][app:1]: hello", "[W][wifi:2]: weak"],
            connection: [],
          }
        : { device_lines: 0, matched: 0, output: [], connection: ["ERROR Can't connect"] },
    get_job: (a) => {
      const found = jobs.find((j) => j.job_id === a.job_id);
      if (!found) throw new Refusal("not_found", `Job not found: ${a.job_id}`);
      return { ...found, output: ["Compiling", "Linking"] };
    },
    cancel_job: (a) => ({ job_id: a.job_id, status: "cancelled" }),
  };
  const sockets = new Set<Socket>();
  const server = createServer((req, res) => {
    let body = "";
    req.on("data", (d) => (body += d));
    req.on("end", () => {
      const basic = `Basic ${Buffer.from(`${USER}:${PASSWORD}`).toString("base64")}`;
      if (options.password && req.headers.authorization !== basic) {
        res.writeHead(401).end("Authentication required");
        return;
      }
      if (req.url !== "/api/mcp" || req.method !== "POST") {
        res.writeHead(404).end();
        return;
      }
      const { name, arguments: args } = JSON.parse(body).params as {
        name: string;
        arguments: Args;
      };
      asked.push({ name, args });
      let result: object;
      try {
        result = {
          content: [{ type: "text", text: JSON.stringify(tools[name]!(args)) }],
          isError: false,
        };
      } catch (e) {
        const r = e as Refusal;
        result = { content: [{ type: "text", text: `${r.code}: ${r.message}` }], isError: true };
      }
      res.writeHead(200, { "content-type": "application/json" });
      res.end(JSON.stringify({ jsonrpc: "2.0", id: 1, result }));
    });
  });
  server.on("connection", (s) => {
    sockets.add(s);
    s.on("close", () => sockets.delete(s));
  });
  server.on("upgrade", (req, socket: Socket) => {
    const accept = createHash("sha1")
      .update(`${req.headers["sec-websocket-key"]}258EAFA5-E914-47DA-95CA-C5AB0DC85B11`)
      .digest("base64");
    socket.write(
      `HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${accept}\r\n\r\n`,
    );
    const token = (req.headers.authorization ?? "").replace("Bearer ", "");
    const trusted = !options.password || tokens.has(token);
    socket.write(
      frame(
        JSON.stringify({
          server_version: "1.30.2",
          esphome_version: "2026.12.2",
          requires_auth: !trusted,
        }),
      ),
    );
    let data: Buffer = Buffer.alloc(0);
    socket.on("error", () => {});
    socket.on("data", (more) => {
      const got = messages(Buffer.concat([data, more]));
      data = got.rest;
      for (const m of got.texts) {
        const { command, message_id, args } = JSON.parse(m) as {
          command: string;
          message_id: string;
          args: Args;
        };
        const send = (o: object) => socket.write(frame(JSON.stringify({ message_id, ...o })));
        asked.push({ name: command, args: command === "auth/login" ? {} : args });
        if (command === "auth/login") {
          if (args.username !== USER || args.password !== PASSWORD) {
            send({ error_code: "not_authenticated", details: "Invalid credentials" });
            continue;
          }
          tokens.add(TOKEN);
          send({ result: { token: TOKEN, expires_at: 1 } });
        } else if (!trusted)
          send({ error_code: "not_authenticated", details: "Authentication required" });
        else if (command === "auth/logout") {
          tokens.delete(token);
          send({ result: { logged_out: true } });
        } else if (!commands[command]) send({ error_code: "unknown_command", details: command });
        else
          try {
            send({ result: commands[command](args) ?? null });
          } catch (e) {
            send({ error_code: (e as Refusal).code, details: (e as Refusal).message });
          }
      }
      if (got.closed) socket.end();
    });
  });
  await new Promise<void>((ok) => server.listen(0, "127.0.0.1", ok));
  return {
    base: `http://127.0.0.1:${(server.address() as AddressInfo).port}`,
    asked,
    tokens,
    jobs,
    yaml,
    close: () =>
      new Promise<void>((ok) => {
        for (const s of sockets) s.destroy();
        server.close(() => ok());
      }),
  };
}
