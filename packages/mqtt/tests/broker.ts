import { type AddressInfo, type Server, type Socket, createServer } from "node:net";

/**
 * A made-up MQTT broker for the tests: as much of MQTT 5 and 3.1.1 as the package uses, with users, rules, retained
 * messages and the faults a test asks for. Made-up data only.
 */
export interface Received {
  topic: string;
  payload: string;
  qos: number;
  retain: boolean;
}
export interface Options {
  /** Highest version: 5, or 4 for 3.1.1 only. */
  version: 4 | 5;
  user?: { name: string; password: string };
  /** Topics whose messages the broker's own rules refuse. */
  denied: string[];
  /** Filters nobody may subscribe to. */
  unreadable: string[];
  receiveMax?: number;
  maxPacket?: number;
  /** Ends the connection without an answer after so many messages, once. */
  breakAfter?: number;
  /** Sends retained messages before the SUBACK, as the standard allows. */
  early?: boolean;
  /** Takes the connection and says nothing. */
  silent?: boolean;
}

const u16 = (n: number) => Buffer.from([n >> 8, n & 255]);
const text = (s: string) => Buffer.concat([u16(Buffer.byteLength(s)), Buffer.from(s)]);
function packet(type: number, flags: number, ...parts: Uint8Array[]) {
  const body = Buffer.concat(parts);
  const size: number[] = [];
  let n = body.length;
  do {
    size.push((n & 127) | (n > 127 ? 128 : 0));
    n >>= 7;
  } while (n);
  return Buffer.concat([Buffer.from([(type << 4) | flags, ...size]), body]);
}
export const fits = (filter: string, topic: string) => {
  const f = filter.split("/");
  const t = topic.split("/");
  for (let i = 0; i < f.length; i++) {
    if (f[i] === "#") return true;
    if (i >= t.length || (f[i] !== "+" && f[i] !== t[i])) return false;
  }
  return f.length === t.length;
};

export class MadeUpBroker {
  options: Options = { version: 5, denied: [], unreadable: [] };
  retained = new Map<string, Buffer>();
  received: Received[] = [];
  clients: string[] = [];
  /** Packet types in the order they came. */
  types: number[] = [];
  /** Most messages that were on their way at once. */
  inFlight = 0;
  #server: Server;
  #open = new Map<Socket, { filters: string[]; version: number }>();

  constructor() {
    this.#server = createServer((s) => this.#serve(s));
  }
  async start() {
    await new Promise<void>((done) => this.#server.listen(0, "127.0.0.1", done));
    return (this.#server.address() as AddressInfo).port;
  }
  async stop() {
    for (const s of this.#open.keys()) s.destroy();
    await new Promise<void>((done) => this.#server.close(() => done()));
  }
  get connected() {
    return this.#open.size;
  }
  get listening() {
    return [...this.#open.values()].some((c) => c.filters.length);
  }
  /** A device sends something. */
  emit(topic: string, payload: string | Buffer) {
    for (const [s, c] of this.#open)
      if (c.filters.some((f) => fits(f, topic)))
        s.write(this.#message(c.version, topic, payload, 0));
  }
  #message(version: number, topic: string, payload: string | Buffer, retain: number) {
    const properties = version === 5 ? [Buffer.from([0])] : [];
    return packet(3, retain, text(topic), ...properties, Buffer.from(payload));
  }

  #serve(s: Socket) {
    const o = this.options;
    const client = { filters: [] as string[], version: 5 };
    this.#open.set(s, client);
    s.on("error", () => {});
    s.on("close", () => this.#open.delete(s));
    let buf = Buffer.alloc(0);
    let waiting = 0;
    const second = new Map<number, Received>();
    const ack = (type: number, id: number, code: number, flags = 0) =>
      s.write(
        packet(
          type,
          flags,
          u16(id),
          client.version === 5 ? Buffer.from([code, 0]) : Buffer.alloc(0),
        ),
      );
    const handle = (type: number, flags: number, b: Buffer) => {
      this.types.push(type);
      if (type === 1) {
        client.version = b[6]!;
        if (client.version > o.version) return s.end(packet(2, 0, Buffer.from([0, 1])));
        let at = 10 + (client.version === 5 ? 1 : 0);
        const next = () => {
          const n = b.readUInt16BE(at);
          at += 2 + n;
          return b.subarray(at - n, at).toString();
        };
        this.clients.push(next());
        const name = b[7]! & 0x80 ? next() : "";
        const password = b[7]! & 0x40 ? next() : "";
        const five = client.version === 5;
        if (o.user && (name !== o.user.name || password !== o.user.password))
          return s.end(packet(2, 0, Buffer.from(five ? [0, 0x86, 0] : [0, 4])));
        const more = Buffer.concat([
          ...(o.receiveMax ? [Buffer.from([0x21]), u16(o.receiveMax)] : []),
          ...(o.maxPacket ? [Buffer.from([0x27, 0, 0]), u16(o.maxPacket)] : []),
          Buffer.from([0x12]),
          text("made-up"),
        ]);
        return s.write(
          packet(2, 0, Buffer.from([0, 0]), ...(five ? [Buffer.from([more.length]), more] : [])),
        );
      }
      if (type === 8) {
        let at = 2 + (client.version === 5 ? 1 + b[2]! : 0);
        const codes: number[] = [];
        const filters: string[] = [];
        while (at < b.length) {
          const n = b.readUInt16BE(at);
          const f = b.subarray(at + 2, at + 2 + n).toString();
          at += 3 + n;
          const no = o.unreadable.includes(f);
          codes.push(no ? (client.version === 5 ? 0x87 : 0x80) : 0);
          if (!no) filters.push(f);
        }
        client.filters.push(...filters);
        const suback = packet(
          9,
          0,
          b.subarray(0, 2),
          client.version === 5 ? Buffer.from([0]) : Buffer.alloc(0),
          Buffer.from(codes),
        );
        if (!o.early) s.write(suback);
        for (const f of filters)
          for (const [topic, payload] of this.retained)
            if (fits(f, topic)) s.write(this.#message(client.version, topic, payload, 1));
        if (o.early) s.write(suback);
        return;
      }
      if (type === 3) {
        const n = b.readUInt16BE(0);
        const topic = b.subarray(2, 2 + n).toString();
        const qos = (flags >> 1) & 3;
        let at = 2 + n;
        const id = qos ? b.readUInt16BE(at) : 0;
        if (qos) at += 2;
        if (client.version === 5) at += 1 + b[at]!;
        const m = { topic, payload: b.subarray(at).toString(), qos, retain: !!(flags & 1) };
        if (o.breakAfter !== undefined && this.received.length >= o.breakAfter) {
          o.breakAfter = undefined;
          return s.destroy();
        }
        const no = o.denied.includes(topic);
        const code = no ? 0x87 : 0;
        if (!no && qos < 2) this.#take(m);
        if (!no && qos === 2) second.set(id, m);
        if (!qos) return;
        this.inFlight = Math.max(this.inFlight, ++waiting);
        // Answers a little later, so that messages can pile up.
        setTimeout(() => {
          if (qos === 1 || no) waiting--;
          ack(qos === 1 ? 4 : 5, id, code);
        }, 5);
        return;
      }
      if (type === 6) {
        const id = b.readUInt16BE(0);
        const m = second.get(id);
        if (m) this.#take(m);
        second.delete(id);
        waiting--;
        return ack(7, id, 0);
      }
      if (type === 12) return s.write(packet(13, 0));
      if (type === 14) s.end();
    };
    s.on("data", (d) => {
      if (o.silent) return;
      buf = Buffer.concat([buf, d]);
      for (;;) {
        let size = 0;
        let head = 1;
        for (let shift = 0; ; shift += 7, head++) {
          if (head >= buf.length) return;
          size |= (buf[head]! & 127) << shift;
          if (!(buf[head]! & 128)) break;
        }
        head++;
        if (buf.length < head + size) return;
        const first = buf[0]!;
        const body = buf.subarray(head, head + size);
        buf = buf.subarray(head + size);
        handle(first >> 4, first & 15, body);
      }
    });
  }
  #take(m: Received) {
    this.received.push(m);
    if (m.retain && !m.payload) this.retained.delete(m.topic);
    else if (m.retain) this.retained.set(m.topic, Buffer.from(m.payload));
  }
}
