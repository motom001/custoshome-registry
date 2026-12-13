/*
 * The google_cast package of CustosHome: reads Cast devices in the home network (Chromecast, Android TV and
 * Google TV with Cast, Cast speakers) over the local Cast protocol, never through the cloud. Every tool kind "read".
 *
 * The Cast protocol: TLS on port 8009, each message a 4-byte length (big endian) and a protobuf CastMessage
 * (protocol version, source, destination, namespace, payload type, JSON payload). The package opens one TLS
 * snapshot (`net_tls` of @basis-app/packages) per question: it sends CONNECT and GET_STATUS to the receiver,
 * collects the answers and closes. For the media of a running app it asks that app's session the same way.
 * Cast devices make a new self-signed certificate every few days, so the snapshot accepts any certificate
 * ("certificate": "any"), which the runner allows only for addresses the admin confirmed.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"devices.list","input":{...},"preview":false,
 *    "settings":{"address":"https://192.168.1.40:8009","name":"Living room TV", ...}}
 * and gets {"text": "…", "data": {…}} through `result`.
 */
#define _GNU_SOURCE
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "json.h"

#define IMPORT(name) __attribute__((import_module("basis"), import_name(name)))
#define EXPORT(name) __attribute__((export_name(name)))

IMPORT("net_tls") int32_t basis_net_tls(const char *json, int32_t len, const char *body, int32_t body_len);
IMPORT("answer_length") int32_t basis_answer_length(void);
IMPORT("answer_read") int32_t basis_answer_read(char *to, int32_t max);
IMPORT("result") int32_t basis_result(const char *text, int32_t len);
IMPORT("log") int32_t basis_log(int32_t level, const char *text, int32_t len);

/* The result may hold at most 64,000 characters: text and data share it. */
#define PART_MAX 29000
#define DEVICES_MAX 3

/* ---- Text built piece by piece ---- */

typedef struct {
  char *s;
  size_t len, cap;
  int cut;
} Text;

static void put(Text *t, const char *s, size_t n) {
  if (t->cut) return;
  if (t->len + n > PART_MAX) {
    t->cut = 1;
    return;
  }
  if (t->len + n + 1 > t->cap) {
    size_t cap = t->cap ? t->cap * 2 : 1024;
    while (cap < t->len + n + 1) cap *= 2;
    char *s2 = realloc(t->s, cap);
    if (!s2) return;
    t->s = s2;
    t->cap = cap;
  }
  memcpy(t->s + t->len, s, n);
  t->len += n;
  t->s[t->len] = 0;
}

static void add(Text *t, const char *fmt, ...) {
  char small[512];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(small, sizeof small, fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if ((size_t)n < sizeof small) {
    put(t, small, (size_t)n);
    return;
  }
  char *big = malloc((size_t)n + 1);
  if (!big) return;
  va_start(ap, fmt);
  vsnprintf(big, (size_t)n + 1, fmt, ap);
  va_end(ap);
  put(t, big, (size_t)n);
}

/* A JSON string, escaped. */
static void jstr(Text *t, const char *s) {
  put(t, "\"", 1);
  for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
    if (*p == '"' || *p == '\\') {
      char e[2] = {'\\', (char)*p};
      put(t, e, 2);
    } else if (*p < 0x20) {
      add(t, "\\u%04x", *p);
    } else {
      put(t, (const char *)p, 1);
    }
  }
  put(t, "\"", 1);
}

/* A JSON string or null. */
static void jstr_or_null(Text *t, const char *s) {
  if (s) jstr(t, s);
  else put(t, "null", 4);
}

/* Sends {"text": text, "data": data}. */
static int32_t answer(Text *text, Text *data) {
  Text escaped = {0};
  jstr(&escaped, text->s ? text->s : "");
  if (escaped.cut || !escaped.s) return 1;
  int whole = data->s && !data->cut;
  size_t need = escaped.len + (whole ? data->len : 4) + 32;
  char *s = malloc(need);
  if (!s) return 1;
  int n = snprintf(s, need, "{\"text\":%s,\"data\":%s}", escaped.s, whole ? data->s : "null");
  basis_result(s, n);
  return 0;
}

static int32_t say(const char *message) {
  Text t = {0}, d = {0};
  add(&t, "%s", message);
  put(&d, "null", 4);
  return answer(&t, &d);
}

static int32_t fail(const char *message) {
  basis_log(2, message, (int32_t)strlen(message));
  return 1;
}

/* ---- Cast messages: 4-byte length and a protobuf CastMessage ---- */

#define NS_CONNECTION "urn:x-cast:com.google.cast.tp.connection"
#define NS_RECEIVER "urn:x-cast:com.google.cast.receiver"
#define NS_MEDIA "urn:x-cast:com.google.cast.media"
#define SENDER "sender-custoshome"

static void varint(Text *t, uint32_t v) {
  do {
    char b = (char)(v & 0x7f);
    v >>= 7;
    if (v) b = (char)(b | 0x80);
    put(t, &b, 1);
  } while (v);
}

static void field_string(Text *t, int number, const char *s) {
  varint(t, (uint32_t)(number << 3 | 2));
  varint(t, (uint32_t)strlen(s));
  put(t, s, strlen(s));
}

/* One framed CastMessage with a JSON payload (protocol version CASTV2_1_0, payload type STRING). */
static void cast_message(Text *out, const char *destination, const char *ns, const char *payload) {
  Text m = {0};
  varint(&m, 1 << 3 | 0); /* protocol_version */
  varint(&m, 0);
  field_string(&m, 2, SENDER);
  field_string(&m, 3, destination);
  field_string(&m, 4, ns);
  varint(&m, 5 << 3 | 0); /* payload_type */
  varint(&m, 0);
  field_string(&m, 6, payload);
  char head[4] = {(char)(m.len >> 24), (char)(m.len >> 16), (char)(m.len >> 8), (char)m.len};
  put(out, head, 4);
  put(out, m.s, m.len);
}

static int read_varint(const unsigned char *p, size_t n, size_t *at, uint64_t *v) {
  *v = 0;
  for (int shift = 0; shift < 64; shift += 7) {
    if (*at >= n) return 0;
    unsigned char b = p[(*at)++];
    *v |= (uint64_t)(b & 0x7f) << shift;
    if (!(b & 0x80)) return 1;
  }
  return 0;
}

/* The JSON payload of the first message in namespace ns whose "type" is type; NULL if none came. */
static JValue *find_payload(const unsigned char *p, size_t n, const char *ns, const char *type) {
  size_t at = 0;
  while (at + 4 <= n) {
    size_t len = (size_t)p[at] << 24 | (size_t)p[at + 1] << 16 | (size_t)p[at + 2] << 8 | p[at + 3];
    at += 4;
    if (len > n - at) return NULL;
    const unsigned char *m = p + at;
    size_t i = 0;
    const char *got_ns = NULL;
    size_t got_ns_len = 0;
    const char *payload = NULL;
    size_t payload_len = 0;
    while (i < len) {
      uint64_t key, v;
      if (!read_varint(m, len, &i, &key)) break;
      int wire = (int)(key & 7), number = (int)(key >> 3);
      if (wire == 0) {
        if (!read_varint(m, len, &i, &v)) break;
      } else if (wire == 2) {
        if (!read_varint(m, len, &i, &v) || v > len - i) break;
        if (number == 4) got_ns = (const char *)m + i, got_ns_len = (size_t)v;
        if (number == 6) payload = (const char *)m + i, payload_len = (size_t)v;
        i += (size_t)v;
      } else {
        break; /* CastMessage has no other wire types we need */
      }
    }
    at += len;
    if (!got_ns || !payload || got_ns_len != strlen(ns) || memcmp(got_ns, ns, got_ns_len)) continue;
    JValue *j = json_parse(payload, payload_len);
    if (j && !strcmp(json_str(j, "type", ""), type)) return j;
  }
  return NULL;
}

/* ---- Devices from the settings ---- */

typedef struct {
  int index; /* 1 … DEVICES_MAX */
  const char *name;
  char url[300]; /* tls://host:port */
  int ok;        /* address usable */
} Device;

static Device devices[DEVICES_MAX];
static int device_count;

/* https://host:port → tls://host:port; 0 if the address is not of that form. */
static int tls_url(const char *address, char *out, size_t cap) {
  if (strncmp(address, "https://", 8)) return 0;
  const char *host = address + 8;
  size_t n = strcspn(host, "/?#");
  if (!n || n > 250) return 0;
  const char *rest = host + n;
  if (*rest && strcmp(rest, "/")) return 0;
  /* The port is required: Cast listens on 8009. An IPv6 address stands in brackets. */
  const char *last = NULL;
  for (const char *p = host; p < host + n; p++)
    if (*p == ':') last = p;
  const char *bracket = memchr(host, ']', n);
  if (!last || (bracket && last < bracket)) return 0;
  for (const char *p = last + 1; p < host + n; p++)
    if (*p < '0' || *p > '9') return 0;
  if (last + 1 == host + n) return 0;
  snprintf(out, cap, "tls://%.*s", (int)n, host);
  return 1;
}

static void read_devices(const JValue *settings) {
  static const char *keys[DEVICES_MAX][2] = {{"address", "name"}, {"address_2", "name_2"}, {"address_3", "name_3"}};
  device_count = 0;
  for (int i = 0; i < DEVICES_MAX; i++) {
    const char *address = json_str(settings, keys[i][0], NULL);
    if (!address || !*address) continue;
    Device *d = &devices[device_count++];
    d->index = i + 1;
    const char *name = json_str(settings, keys[i][1], NULL);
    if (name && *name) {
      d->name = name;
    } else {
      char *fallback = malloc(24);
      snprintf(fallback, 24, "Cast device %d", i + 1);
      d->name = fallback;
    }
    d->ok = tls_url(address, d->url, sizeof d->url);
  }
}

/* ---- Status of one device ---- */

typedef struct {
  int reachable;
  int has_standby, standby;
  int has_active_input, active_input;
  double volume; /* 0–1, < 0 unknown */
  int muted;
  int idle; /* no app, or the idle screen (backdrop) */
  const char *app;
  const char *app_status;
  const char *transport;
  int has_media_ns;
  /* media of the running app */
  const char *player_state;
  const char *title, *subtitle, *artist, *series;
  double position, duration; /* seconds, < 0 unknown */
} Status;

/* One TLS snapshot: the bytes the device sent, or NULL (*status holds why). */
static unsigned char *snapshot(const Device *d, Text *body, int32_t *status, size_t *got) {
  Text request = {0};
  add(&request, "{\"url\":");
  jstr(&request, d->url);
  add(&request, ",\"certificate\":\"any\",\"quiet_ms\":250,\"max_ms\":4000}");
  *status = basis_net_tls(request.s, (int32_t)request.len, body->s, (int32_t)body->len);
  if (*status != 200) return NULL;
  int32_t len = basis_answer_length();
  unsigned char *bytes = malloc((size_t)len + 1);
  if (!bytes) return NULL;
  *got = (size_t)basis_answer_read((char *)bytes, len);
  return bytes;
}

static const char *copy_str(const JValue *o, const char *key) {
  const char *s = json_str(o, key, NULL);
  return s && *s ? s : NULL;
}

/* Asks the receiver, and the media session of a running app if it has one. */
static int32_t read_status(const Device *d, Status *s, int with_media) {
  memset(s, 0, sizeof *s);
  s->volume = -1;
  s->position = s->duration = -1;
  Text body = {0};
  cast_message(&body, "receiver-0", NS_CONNECTION, "{\"type\":\"CONNECT\"}");
  cast_message(&body, "receiver-0", NS_RECEIVER, "{\"type\":\"GET_STATUS\",\"requestId\":1}");
  int32_t status;
  size_t got = 0;
  unsigned char *bytes = snapshot(d, &body, &status, &got);
  if (!bytes) return status;
  JValue *rs = find_payload(bytes, got, NS_RECEIVER, "RECEIVER_STATUS");
  if (!rs) return -5;
  s->reachable = 1;
  JValue *st = json_get(rs, "status");
  if (json_get(st, "isStandBy")) s->has_standby = 1, s->standby = json_true(st, "isStandBy");
  if (json_get(st, "isActiveInput"))
    s->has_active_input = 1, s->active_input = json_true(st, "isActiveInput");
  JValue *vol = json_get(st, "volume");
  s->volume = json_num(vol, "level", -1);
  s->muted = json_true(vol, "muted");
  JValue *apps = json_get(st, "applications");
  JValue *app = apps ? apps->child : NULL;
  s->idle = !app || json_true(app, "isIdleScreen");
  if (app) {
    s->app = copy_str(app, "displayName");
    s->app_status = copy_str(app, "statusText");
    s->transport = copy_str(app, "transportId");
    for (JValue *ns = json_get(app, "namespaces") ? json_get(app, "namespaces")->child : NULL; ns; ns = ns->next)
      if (!strcmp(json_str(ns, "name", ""), NS_MEDIA)) s->has_media_ns = 1;
  }
  if (!with_media || s->idle || !s->has_media_ns || !s->transport) return 200;

  Text media = {0};
  cast_message(&media, s->transport, NS_CONNECTION, "{\"type\":\"CONNECT\"}");
  cast_message(&media, s->transport, NS_MEDIA, "{\"type\":\"GET_STATUS\",\"requestId\":2}");
  got = 0;
  bytes = snapshot(d, &media, &status, &got);
  if (!bytes) return 200; /* the receiver answered; the media stay unknown */
  JValue *ms = find_payload(bytes, got, NS_MEDIA, "MEDIA_STATUS");
  JValue *list = json_get(ms, "status");
  JValue *m = list ? list->child : NULL;
  if (!m) return 200;
  s->player_state = copy_str(m, "playerState");
  s->position = json_num(m, "currentTime", -1);
  JValue *info = json_get(m, "media");
  s->duration = json_num(info, "duration", -1);
  JValue *meta = json_get(info, "metadata");
  s->title = copy_str(meta, "title");
  s->subtitle = copy_str(meta, "subtitle");
  s->artist = copy_str(meta, "artist");
  if (!s->artist) s->artist = copy_str(meta, "albumArtist");
  s->series = copy_str(meta, "seriesTitle");
  return 200;
}

/* ---- Words ---- */

static const char *playback_state(const char *player_state) {
  if (!player_state) return NULL;
  if (!strcmp(player_state, "PLAYING")) return "playing";
  if (!strcmp(player_state, "PAUSED")) return "paused";
  if (!strcmp(player_state, "BUFFERING")) return "buffering";
  if (!strcmp(player_state, "IDLE")) return "not_playing";
  return NULL;
}

static void clock_text(Text *t, double seconds) {
  long s = (long)seconds;
  if (s >= 3600) add(t, "%ld:%02ld:%02ld", s / 3600, s / 60 % 60, s % 60);
  else add(t, "%ld:%02ld", s / 60, s % 60);
}

/* Is the device on? 1 on, 0 off, -1 unknown (only standby says it, and not every device tells). */
static int on_off(const Status *s) {
  if (!s->reachable) return -1;
  if (s->has_standby) return !s->standby;
  return -1;
}

static void status_text(Text *t, const Device *d, const Status *s, int full) {
  add(t, "%s: ", d->name);
  if (!s->reachable) {
    add(t, "not reachable (off, asleep, or the address is wrong).\n");
    return;
  }
  int on = on_off(s);
  if (on == 0) add(t, "in standby");
  else if (s->idle) add(t, "no app running");
  else add(t, "%s", s->app ? s->app : "an app");
  if (!s->idle && s->app_status && full && (!s->app || strcmp(s->app_status, s->app)))
    add(t, " (%s)", s->app_status);
  const char *state = playback_state(s->player_state);
  if (!s->idle && state && strcmp(state, "not_playing")) add(t, ", %s", state);
  if (!s->idle && s->title) {
    add(t, ": %s", s->title);
    if (s->series) add(t, ", %s", s->series);
    else if (s->artist) add(t, ", %s", s->artist);
  }
  if (s->volume >= 0) add(t, "; volume %.0f %%%s", s->volume * 100, s->muted ? ", muted" : "");
  add(t, ".\n");
  if (!full) return;
  if (s->position >= 0 && !s->idle && s->player_state) {
    add(t, "Position ");
    clock_text(t, s->position);
    if (s->duration > 0) {
      add(t, " of ");
      clock_text(t, s->duration);
    }
    add(t, ".\n");
  }
  if (s->has_active_input) add(t, "Active input of the TV: %s.\n", s->active_input ? "yes" : "no");
  if (on < 0) add(t, "Whether the screen is on, this device does not tell.\n");
}

/* The device after the standard of CustosHome: kind, values after Matter, the rest under other. */
static void status_data(Text *t, const Device *d, const Status *s, int full) {
  add(t, "{\"id\":\"google_cast:%d\",\"name\":", d->index);
  jstr(t, d->name);
  add(t, ",\"room\":null,\"kind\":\"video_player\",\"reachable\":%s,\"values\":{", s->reachable ? "true" : "false");
  int first = 1;
#define SEP()                       \
  do {                              \
    if (!first) put(t, ",", 1);     \
    first = 0;                      \
  } while (0)
  int on = on_off(s);
  if (on >= 0) {
    SEP();
    add(t, "\"on_off\":{\"value\":%s}", on ? "true" : "false");
  }
  if (s->reachable && s->volume >= 0) {
    SEP();
    add(t, "\"level\":{\"value\":%.0f,\"unit\":\"%%\"}", s->volume * 100);
  }
  if (s->reachable) {
    SEP();
    put(t, "\"app\":{\"value\":", 15);
    jstr_or_null(t, s->idle ? NULL : s->app);
    put(t, "}", 1);
  }
  const char *state = s->idle ? NULL : playback_state(s->player_state);
  if (state) {
    SEP();
    add(t, "\"playback_state\":{\"value\":\"%s\"}", state);
  }
  put(t, "},\"other\":{", 11);
  first = 1;
  if (s->reachable) {
    SEP();
    add(t, "\"muted\":{\"value\":%s}", s->muted ? "true" : "false");
  }
  if (s->has_active_input) {
    SEP();
    add(t, "\"active_input\":{\"value\":%s}", s->active_input ? "true" : "false");
  }
  if (full && !s->idle) {
    if (s->app_status) {
      SEP();
      put(t, "\"app_status\":{\"value\":", 22);
      jstr(t, s->app_status);
      put(t, "}", 1);
    }
    const char *names[] = {"title", "subtitle", "artist", "series"};
    const char *values[] = {s->title, s->subtitle, s->artist, s->series};
    for (int i = 0; i < 4; i++) {
      if (!values[i]) continue;
      SEP();
      add(t, "\"%s\":{\"value\":", names[i]);
      jstr(t, values[i]);
      put(t, "}", 1);
    }
    if (s->position >= 0 && s->player_state) {
      SEP();
      add(t, "\"position\":{\"value\":%.0f,\"unit\":\"s\"}", s->position);
    }
    if (s->duration > 0) {
      SEP();
      add(t, "\"duration\":{\"value\":%.0f,\"unit\":\"s\"}", s->duration);
    }
  }
  put(t, "}}", 2);
#undef SEP
}

/* ---- Tools ---- */

static int32_t explain_address(const Device *d) {
  char m[300];
  snprintf(m, sizeof m,
           "The address of %s is not of the form https://<IP address>:8009. Correct it under Settings of the package.",
           d->name);
  return say(m);
}

/* Refused by CustosHome (-2): not a question of the device; says so and returns 1. Anything else: 0. */
static int check_refused(int32_t code, const Device *d) {
  if (code != -2) return 0;
  char m[300];
  snprintf(m, sizeof m, "CustosHome refuses the connection to %s: confirm its address under Settings of the package.",
           d->name);
  say(m);
  return 1;
}

static int32_t devices_list(const JValue *in) {
  const char *query = json_str(in, "query", NULL);
  Text t = {0}, d = {0};
  put(&d, "{\"devices\":[", 12);
  int shown = 0;
  for (int i = 0; i < device_count; i++) {
    Device *dev = &devices[i];
    if (query && *query && !strcasestr(dev->name, query)) continue;
    if (!dev->ok) return explain_address(dev);
    Status s;
    int32_t code = read_status(dev, &s, 1);
    if (check_refused(code, dev)) return 0;
    status_text(&t, dev, &s, 0);
    if (shown++) put(&d, ",", 1);
    status_data(&d, dev, &s, 0);
  }
  put(&d, "]}", 2);
  if (!shown) add(&t, "No Cast device fits.\n");
  return answer(&t, &d);
}

static int32_t devices_get(const JValue *in) {
  const char *which = json_str(in, "device", "");
  Device *dev = NULL;
  for (int i = 0; i < device_count && !dev; i++) {
    char id[24];
    snprintf(id, sizeof id, "google_cast:%d", devices[i].index);
    if (!strcmp(which, id) || !strcasecmp(which, devices[i].name)) dev = &devices[i];
  }
  for (int i = 0; i < device_count && !dev; i++)
    if (*which && strcasestr(devices[i].name, which)) dev = &devices[i];
  if (!dev) return say("No Cast device has this id or name. devices.list shows them.");
  if (!dev->ok) return explain_address(dev);
  Status s;
  int32_t code = read_status(dev, &s, 1);
  if (check_refused(code, dev)) return 0;
  Text t = {0}, d = {0};
  status_text(&t, dev, &s, 1);
  status_data(&d, dev, &s, 1);
  return answer(&t, &d);
}

static int32_t system_info(void) {
  Text t = {0}, d = {0};
  int reachable = 0;
  for (int i = 0; i < device_count; i++) {
    Status s;
    memset(&s, 0, sizeof s);
    if (devices[i].ok) {
      int32_t code = read_status(&devices[i], &s, 0);
      if (check_refused(code, &devices[i])) return 0;
    }
    if (s.reachable) reachable++;
  }
  add(&t, "Google Cast, local protocol on port 8009. Devices: %d, %d of them reachable.\n", device_count, reachable);
  add(&d, "{\"system\":\"Google Cast\",\"reachable\":%s,\"devices\":%d,\"unreachable\":%d}",
      reachable ? "true" : "false", device_count, device_count - reachable);
  return answer(&t, &d);
}

/* ---- ABI ---- */

EXPORT("buffer") void *buffer(int32_t len) { return malloc((size_t)len + 1); }

/* The package reacts to no event of the app. */
EXPORT("event") int32_t event(char *input, int32_t len) {
  (void)input;
  (void)len;
  return 0;
}

EXPORT("action") int32_t action(char *input, int32_t len) {
  JValue *call = json_parse(input, (size_t)len);
  if (!call) return fail("The call is not JSON.");
  if (strcmp(json_str(call, "action", ""), "tool") != 0) return fail("Unknown action.");
  read_devices(json_get(call, "settings"));
  if (!device_count) return say("No Cast device is set up: enter its address under Settings of the package.");

  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "devices.list")) return devices_list(in);
  if (!strcmp(tool, "devices.get")) return devices_get(in);
  if (!strcmp(tool, "system.info")) return system_info();
  return fail("Unknown tool.");
}
