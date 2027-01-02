/*
 * MQTT over the connection of a call (net_open, net_send, net_receive of @basis-app/packages). Version 5 first,
 * because only there the broker says that it refused a message; 3.1.1 when it knows nothing newer.
 */
#include "mqtt.h"

/* How long to wait for the connection and for its answers. */
#define OPEN_MS 5000
#define ANSWER_MS 10000

connection broker;

static unsigned char *in; /* what came, from `at` on not read yet */
static size_t in_len, in_room, at;

double now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1000 + (double)t.tv_nsec / 1e6;
}

static void over(const char *why) {
  if (!broker.over) snprintf(broker.reason, sizeof broker.reason, "%s", why);
  broker.over = 1;
}

/* Says the same in a better way. */
static void over_again(const char *why) {
  broker.over = 0;
  over(why);
}

/* ---- Writing ---- */

typedef struct {
  unsigned char *s;
  size_t len, room;
  int failed;
} bytes;

static void put(bytes *b, const void *from, size_t n) {
  if (b->failed) return;
  if (b->len + n > b->room) {
    size_t room = (b->len + n) * 2 + 64;
    unsigned char *s = realloc(b->s, room);
    if (!s) {
      b->failed = 1;
      return;
    }
    b->s = s;
    b->room = room;
  }
  if (n) memcpy(b->s + b->len, from, n);
  b->len += n;
}
static void put1(bytes *b, unsigned v) { put(b, &(unsigned char){(unsigned char)v}, 1); }
static void put2(bytes *b, unsigned v) {
  put1(b, v >> 8);
  put1(b, v);
}
static void put_text(bytes *b, const char *s) {
  put2(b, (unsigned)strlen(s));
  put(b, s, strlen(s));
}
static void put_size(bytes *b, size_t n) {
  do {
    put1(b, (unsigned)(n & 127) | (n > 127 ? 128 : 0));
    n >>= 7;
  } while (n);
}

/* Sends one packet and frees its body. */
static int send_packet(int type, int flags, bytes *body) {
  bytes b = {0};
  put1(&b, (unsigned)(type << 4 | flags));
  put_size(&b, body->len);
  put(&b, body->s, body->len);
  int ok = !b.failed && !body->failed && !broker.over;
  if (ok && basis_net_send(b.s, b.len) != 0) {
    over("the connection broke");
    ok = 0;
  }
  free(b.s);
  free(body->s);
  return ok;
}

/* ---- Reading ---- */

static unsigned get2(const unsigned char *p) { return (unsigned)p[0] << 8 | p[1]; }

/* A size of MQTT (up to 4 bytes); its own length, 0 when more is needed, -1 when it is broken. */
static int get_size(const unsigned char *p, size_t n, size_t *value) {
  *value = 0;
  for (int i = 0; i < 4; i++) {
    if ((size_t)i >= n) return 0;
    *value |= (size_t)(p[i] & 127) << (7 * i);
    if (!(p[i] & 128)) return i + 1;
  }
  return -1;
}

typedef struct {
  int receive_max, max_qos, retain;
  double max_packet;
  char reason[200];
} properties;

/* Reads the properties of MQTT 5 at `p`; the bytes they take, or -1 when they are broken. */
static int get_properties(const unsigned char *p, size_t n, properties *out) {
  size_t size;
  int head = get_size(p, n, &size);
  if (head <= 0 || size > n - (size_t)head) return -1;
  const unsigned char *s = p + head, *end = s + size;
  while (s < end) {
    int id = *s++;
    size_t left = (size_t)(end - s), len;
    switch (id) {
      case 0x01: case 0x17: case 0x19: case 0x24: case 0x25: case 0x28: case 0x29: case 0x2A:
        len = 1;
        break;
      case 0x13: case 0x21: case 0x22: case 0x23:
        len = 2;
        break;
      case 0x02: case 0x11: case 0x18: case 0x27:
        len = 4;
        break;
      case 0x0B: {
        size_t ignored;
        int k = get_size(s, left, &ignored);
        if (k <= 0) return -1;
        len = (size_t)k;
        break;
      }
      case 0x26: /* two texts */
        if (left < 2 || left < 2u + get2(s) + 2u) return -1;
        len = 2 + get2(s);
        len += 2 + get2(s + len);
        break;
      case 0x03: case 0x08: case 0x09: case 0x12: case 0x15: case 0x16: case 0x1A: case 0x1C: case 0x1F:
        if (left < 2) return -1;
        len = 2 + get2(s);
        break;
      default:
        return -1;
    }
    if (len > left) return -1;
    if (out) {
      if (id == 0x21) out->receive_max = (int)get2(s);
      if (id == 0x24) out->max_qos = *s;
      if (id == 0x25) out->retain = *s;
      if (id == 0x27) out->max_packet = (double)get2(s) * 65536 + get2(s + 2);
      if (id == 0x1F) snprintf(out->reason, sizeof out->reason, "%.*s", (int)(len - 2), (const char *)s + 2);
    }
    s += len;
  }
  return head + (int)size;
}

const char *reason_text(int code) {
  switch (code) {
    case 0x81: case 0x82: return "it did not understand the request";
    case 0x80: case 0x83: return "it refused without a reason";
    case 0x84: return "it does not know this version of MQTT";
    case 0x85: return "it does not take the client id";
    case 0x86: return "user name or password is wrong";
    case 0x87: return "the MQTT user has no right to do this";
    case 0x88: return "it is not available right now";
    case 0x89: return "it is busy";
    case 0x8A: return "this client is banned";
    case 0x8B: return "it is shutting down";
    case 0x8D: return "it heard nothing for too long";
    case 0x8E: return "another client signed in with the same client id";
    case 0x8F: return "it does not take this topic filter";
    case 0x90: return "it does not take this topic";
    case 0x93: case 0x96: return "too many messages at once";
    case 0x95: return "the message is too large for it";
    case 0x97: return "a limit of the broker is reached";
    case 0x98: return "its administrator ended the connection";
    case 0x99: return "it does not take the format of the content";
    case 0x9A: return "it keeps no retained messages";
    case 0x9B: return "it does not offer this QoS";
    case 0x9C: case 0x9D: return "it says that another server is in charge";
    case 0x9F: return "too many connections in a short time";
    default: return "it refused";
  }
}

int broker_next(packet *p, int ms) {
  double until = now_ms() + ms;
  for (;;) {
    size_t have = in_len - at, size = 0;
    int head = have > 1 ? get_size(in + at + 1, have - 1, &size) : 0;
    if (head < 0) over("its answer is not MQTT");
    else if (head && have >= 1 + (size_t)head + size) {
      *p = (packet){in[at] >> 4, in[at] & 15, in + at + 1 + head, size};
      at += 1 + (size_t)head + size;
      if (p->type != DISCONNECT) return 1;
      int code = p->len ? p->body[0] : 0;
      properties more = {0};
      if (p->len > 1) get_properties(p->body + 1, p->len - 1, &more);
      char why[300];
      snprintf(why, sizeof why, "the broker ended the connection: %s%s%s%s", reason_text(code), *more.reason ? " (" : "",
               more.reason, *more.reason ? ")" : "");
      over(why);
    }
    if (broker.over) return -1;
    double left = until - now_ms();
    int32_t came = basis_net_receive(left > 0 ? (int32_t)(left > 30000 ? 30000 : left + 1) : 0);
    if (came < 0) {
      over(came == -3 ? "more than 10 MB came at once; choose a narrower topic" : "the broker closed the connection");
      return -1;
    }
    if (came == 0) {
      if (left <= 0) return 0;
      continue;
    }
    if (at) memmove(in, in + at, in_len - at);
    in_len -= at;
    at = 0;
    if (in_len + (size_t)came > in_room) {
      size_t room = (in_len + (size_t)came) * 2;
      unsigned char *s = realloc(in, room);
      if (!s) {
        over("out of memory");
        return -1;
      }
      in = s;
      in_room = room;
    }
    int32_t read = basis_answer_read(in + in_len, (size_t)came);
    in_len += read > 0 ? (size_t)read : 0;
  }
}

/* ---- Signing in ---- */

/* One try; 1, 0 with broker.reason, or -1 when an older version may work. */
static int sign_in(int version) {
  broker = (connection){.version = version, .receive_max = 65535, .max_qos = 2, .retain = 1};
  in_len = at = 0;
  kit_text request = kit_text_new(1000);
  kit_add(&request, "{\"url\":");
  kit_text url = kit_text_new(400);
  kit_addf(&url, "%s://%s", set.tls ? "tls" : "tcp", set.host);
  kit_add_quoted(&request, url.data);
  kit_addf(&request, ",\"max_ms\":%d}", OPEN_MS);
  int32_t status = basis_net_open(request.data, request.len);
  kit_text_free(&url);
  kit_text_free(&request);
  if (status != 200) {
    char *why = kit_answer(NULL), text[260];
    const char *detail = why ? why : "";
    if (!strncmp(detail, "network error: ", 15)) detail += 15;
    /* Node names the reason; for a person the way out counts. */
    int certificate = strstr(detail, "self-signed") || strstr(detail, "certificate");
    snprintf(text, sizeof text, "%.150s%s", *detail ? detail : "no connection",
             certificate && status == -4 ? ". An admin can check and trust it in the settings of the connection" : "");
    free(why);
    over(text);
    return 0;
  }
  bytes b = {0};
  put_text(&b, "MQTT");
  put1(&b, (unsigned)version);
  put1(&b, 0x02u | (*set.user ? 0x80u : 0) | (*set.password ? 0x40u : 0)); /* a clean session */
  put2(&b, 90); /* keep-alive; listening pings more often */
  if (version == 5) put_size(&b, 0);
  put_text(&b, set.client);
  if (*set.user) put_text(&b, set.user);
  if (*set.password) put_text(&b, set.password);
  packet p;
  int got = send_packet(CONNECT, 0, &b) ? broker_next(&p, ANSWER_MS) : -1;
  if (got == 0) {
    over("it does not answer as an MQTT broker");
    return 0;
  }
  if (got < 0) {
    /* Some old brokers hang up on a version they do not know. */
    if (version == 5) return -1;
    if (!set.tls) over_again("the broker closed the connection without an answer; if this port wants TLS, the address "
                             "begins with https://");
    return 0;
  }
  if (p.type != CONNACK || p.len < 2) {
    over("its answer is not MQTT");
    return 0;
  }
  int code = p.body[1];
  if (version == 5 && (code == 0x84 || code == 1)) return -1;
  properties more = {.receive_max = 65535, .max_qos = 2, .retain = 1};
  if (version == 5 && p.len > 2) get_properties(p.body + 2, p.len - 2, &more);
  if (code) {
    broker.refused = 1;
    static const int OLD[] = {0, 0x84, 0x85, 0x88, 0x86, 0x87};
    if (code == 0x87 || code == 5) {
      over("the broker does not let this user in (user name, password or its rules)");
      return 0;
    }
    char why[300];
    snprintf(why, sizeof why, "the broker refused the sign-in: %s%s%s%s", reason_text(code < 6 ? OLD[code] : code),
             *more.reason ? " (" : "", more.reason, *more.reason ? ")" : "");
    over(why);
    return 0;
  }
  broker.receive_max = more.receive_max ? more.receive_max : 1;
  broker.max_qos = more.max_qos;
  broker.retain = more.retain;
  broker.max_packet = more.max_packet;
  return 1;
}

int broker_open(void) {
  int r = sign_in(5);
  if (r < 0) r = sign_in(4);
  return r > 0;
}

void broker_close(void) {
  bytes none = {0};
  if (!broker.over) send_packet(DISCONNECT, 0, &none);
  broker.over = 1;
}

int broker_ping(void) {
  bytes none = {0};
  return send_packet(PINGREQ, 0, &none);
}

/* ---- Messages ---- */

int broker_subscribe(const char *const *filters, size_t count) {
  bytes b = {0};
  put2(&b, 1);
  if (broker.version == 5) put_size(&b, 0);
  for (size_t i = 0; i < count; i++) {
    put_text(&b, filters[i]);
    put1(&b, 0); /* QoS 0: nothing to acknowledge; the broker sends the retained messages first */
  }
  return send_packet(SUBSCRIBE, 2, &b);
}

int broker_subscribed(const packet *p, const char *const *filters, size_t count) {
  size_t codes = 2;
  if (broker.version == 5) {
    int k = p->len > 2 ? get_properties(p->body + 2, p->len - 2, NULL) : -1;
    codes += k > 0 ? (size_t)k : 1;
  }
  for (size_t i = 0; i < count; i++) {
    int code = codes + i < p->len ? p->body[codes + i] : 0x80;
    if (code < 0x80) continue;
    snprintf(broker.reason, sizeof broker.reason, "the broker does not let this user read %.120s: %s", filters[i],
             reason_text(code));
    return 0;
  }
  return 1;
}

size_t publish_size(const char *topic, size_t len, int qos) {
  return 5 + 2 + strlen(topic) + (qos ? 2 : 0) + 1 + len;
}

int broker_publish(const char *topic, const char *payload, size_t len, int qos, int retain, unsigned id) {
  bytes b = {0};
  put_text(&b, topic);
  if (qos) put2(&b, id);
  if (broker.version == 5) put_size(&b, 0);
  put(&b, payload, len);
  return send_packet(PUBLISH, qos << 1 | (retain ? 1 : 0), &b);
}

int broker_release(unsigned id) {
  bytes b = {0};
  put2(&b, id);
  return send_packet(PUBREL, 2, &b);
}

int read_publish(const packet *p, char **topic, const char **payload, size_t *len) {
  if (p->len < 2) return 0;
  size_t n = get2(p->body), pos = 2 + n;
  if (pos > p->len || memchr(p->body + 2, 0, n)) return 0;
  if (p->flags & 6) pos += 2; /* a QoS that was not asked for still has its id */
  if (broker.version == 5) {
    if (pos >= p->len) return 0;
    int k = get_properties(p->body + pos, p->len - pos, NULL);
    if (k < 0) return 0;
    pos += (size_t)k;
  }
  if (pos > p->len) return 0;
  *topic = strndup((const char *)p->body + 2, n);
  *payload = (const char *)p->body + pos;
  *len = p->len - pos;
  return *topic != NULL;
}

unsigned ack_of(const packet *p, int *code) {
  *code = p->len > 2 ? p->body[2] : 0;
  return p->len >= 2 ? get2(p->body) : 0;
}
