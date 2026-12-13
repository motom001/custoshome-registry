/*
 * The xoro_satip package of CustosHome: reads a Xoro SAT>IP Server 8100 in the home network through the JSON its
 * own web interface asks for, never through a cloud. Every tool is kind "read".
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"tuners.list","input":{...},"preview":false,
 *    "settings":{"address":"http://192.168.1.60","username":"admin","password":"…"}}
 * and gets {"text": "…", "data": {…}} through `result`: the same content for the assistant and as data.
 *
 * The web interface has no documented API. It loads its status with POST /cgi-bin/index.cgi, body cmd=basic_info,
 * and gets JSON: server_info (firmware, hardware, name, frontends, clients, memory, uptime) and one entry per
 * frontend (playing, lock, client, frequency, polarisation, symbol rate, standard, modulation, level, quality,
 * PIDs). The package sends only that command and, when the server does not answer it, the login of the web
 * interface (POST /cgi-bin/login.cgi, cmd=login) once before asking again. Nothing else is ever posted. The Xoro
 * holds the login in a session cookie; the runner keeps it for the rest of the call (@basis-app/packages
 * 0.11.1-next.202612131622 or newer), the package never sees it. gmi.cgi, which answers without a login and can
 * reset the Xoro, is never called.
 * Level in dBm and quality in % are computed as the web interface does: (10 × sq − 3440) / 48 and ber × 20 / 3.
 */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"

#define IMPORT(name) __attribute__((import_module("basis"), import_name(name)))
#define EXPORT(name) __attribute__((export_name(name)))

IMPORT("net") int32_t basis_net(const char *json, int32_t len, const char *body, int32_t body_len);
IMPORT("answer_length") int32_t basis_answer_length(void);
IMPORT("answer_read") int32_t basis_answer_read(char *to, int32_t max);
IMPORT("result") int32_t basis_result(const char *text, int32_t len);
IMPORT("log") int32_t basis_log(int32_t level, const char *text, int32_t len);

/* The result may hold at most 64,000 characters: text and data share it. */
#define PART_MAX 29000

/* ---- Text built piece by piece ---- */

typedef struct {
  char *s;
  size_t len, cap;
  size_t max; /* 0: PART_MAX */
  int cut;
} Text;

static void put(Text *t, const char *s, size_t n) {
  if (t->cut) return;
  if (t->len + n > (t->max ? t->max : PART_MAX)) {
    t->cut = 1;
    return;
  }
  if (t->len + n + 1 > t->cap) {
    size_t cap = t->cap ? t->cap * 2 : 4096;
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

/* A number as JSON: whole numbers without decimals, others with up to 3. */
static void jnum(Text *t, double v) {
  if (!isfinite(v)) put(t, "null", 4);
  else if (v == floor(v) && fabs(v) < 1e15) add(t, "%.0f", v);
  else add(t, "%.3g", v);
}

/* Part of a query string: everything but unreserved characters percent-encoded. */
static void query_part(Text *t, const char *s) {
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
        *p == '_' || *p == '.' || *p == '~')
      put(t, (const char *)p, 1);
    else
      add(t, "%%%02X", *p);
  }
}

/* Sends {"text": text, "data": data}. */
static int32_t answer(Text *text, Text *data) {
  if (text->cut) {
    static const char more[] = "\n… (shortened)";
    text->cut = 0;
    text->max = PART_MAX + sizeof more;
    put(text, more, sizeof more - 1);
  }
  Text escaped = {.max = 2 * PART_MAX};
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

/* ---- The web interface of the Xoro ---- */

static const char *address;
static const char *username;
static const char *password;
static const char *proxy_auth; /* "Basic …" for a reverse proxy in front of the Xoro, or NULL */

static void base64(Text *t, const unsigned char *s, size_t n) {
  static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)s[i] << 16 | (i + 1 < n ? (uint32_t)s[i + 1] << 8 : 0) | (i + 2 < n ? s[i + 2] : 0);
    char o[4] = {abc[v >> 18 & 63], abc[v >> 12 & 63], i + 1 < n ? abc[v >> 6 & 63] : '=',
                 i + 2 < n ? abc[v & 63] : '='};
    put(t, o, 4);
  }
}

/* POST <address><path> with a form body; the status, the answer kept for read_answer. */
static int32_t post(const char *path, const char *body) {
  Text request = {0}, url = {0};
  add(&url, "%s%s", address, path);
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"method\":\"POST\",\"headers\":{\"Content-Type\":\"application/x-www-form-urlencoded; "
                "charset=UTF-8\",\"X-Requested-With\":\"XMLHttpRequest\"");
  if (proxy_auth) {
    add(&request, ",\"Authorization\":");
    jstr(&request, proxy_auth);
  }
  add(&request, "}}");
  return basis_net(request.s, (int32_t)request.len, body, (int32_t)strlen(body));
}

static JValue *read_answer(void) {
  int32_t len = basis_answer_length();
  char *body = malloc((size_t)len + 1);
  if (!body) return NULL;
  size_t got = (size_t)basis_answer_read(body, len);
  body[got] = 0;
  return json_parse(body, got);
}

/* The status JSON, or NULL with *status set: 0 if the server keeps answering without it (not logged in). */
static JValue *basic_info(int32_t *status) {
  for (int attempt = 0; attempt < 2; attempt++) {
    *status = post("/cgi-bin/index.cgi", "cmd=basic_info");
    if (*status != 200) return NULL;
    JValue *info = read_answer();
    if (info && !strcmp(json_str(info, "status", "1"), "0") && json_get(info, "server_info")) return info;
    if (attempt || !username || !*username) break;
    Text login = {0};
    add(&login, "cmd=login&username=");
    query_part(&login, username);
    add(&login, "&password=");
    query_part(&login, password ? password : "");
    *status = post("/cgi-bin/login.cgi", login.s);
    if (*status != 200) return NULL;
  }
  *status = 0;
  return NULL;
}

static int32_t explain(int32_t status) {
  if (status == 0)
    return say("The Xoro does not hand out its status. Check user name and password of the web interface in the "
               "settings of the package; if they are right, see the README of the package.");
  if (status == 401)
    return say("The address asks for a login of its own (401), usually a reverse proxy in front of the Xoro. Set "
               "the user and password of the proxy in the settings of the package, or use the local address.");
  if (status == 403) return say("The Xoro or a proxy in front of it refuses the package (403).");
  if (status == 404) return say("The Xoro does not know this (404). Is the address the one of its web interface?");
  if (status < 0) return say("The Xoro cannot be reached at the address in the settings.");
  char m[80];
  snprintf(m, sizeof m, "The Xoro answered %d.", (int)status);
  return say(m);
}

/* A number the Xoro sends as text ("0.00", "12"), or fallback. */
static double num(const JValue *o, const char *key, double fallback) {
  JValue *v = json_get(o, key);
  if (!v) return fallback;
  if (v->type == J_NUMBER) return v->number;
  if (v->type == J_STRING && v->string[0]) {
    char *end;
    double x = strtod(v->string, &end);
    if (end != v->string) return x;
  }
  return fallback;
}

/* A text the Xoro sends, NULL for "none", "" or missing. */
static const char *text_of(const JValue *o, const char *key) {
  const char *s = json_str(o, key, NULL);
  return s && *s && strcmp(s, "none") ? s : NULL;
}

static int yes(const JValue *o, const char *key) { return !strcmp(json_str(o, key, "no"), "yes"); }

static void null_or_str(Text *d, const char *s) {
  if (s) jstr(d, s);
  else put(d, "null", 4);
}

/* ---- Tools ---- */

static int32_t tuners_list(const JValue *input) {
  int all = json_true(input, "all");
  int32_t status;
  JValue *info = basic_info(&status);
  if (!info) return explain(status);
  JValue *frontends = json_get(info, "frontends");
  Text t = {0}, d = {0}, lines = {0};
  int count = 0, busy = 0, shown = 0;
  add(&d, "{\"tuners\":[");
  for (JValue *f = frontends ? frontends->child : NULL; f; f = f->next) {
    JValue *fe = json_get(f, "frontend");
    if (!fe) continue;
    count++;
    int playing = yes(fe, "playing"), locked = yes(fe, "ls");
    busy += playing;
    double sq = num(fe, "sq", 0), ber = num(fe, "ber", 0), fq = num(fe, "fq", 0), sr = num(fe, "sr", 0);
    const char *pol = text_of(fe, "pol"), *rs = text_of(fe, "rs"), *mod = text_of(fe, "mod");
    const char *client = text_of(fe, "ip"), *mode = text_of(fe, "tm"), *pids = text_of(fe, "pids");
    add(&d, count > 1 ? ",{\"number\":%d" : "{\"number\":%d", count);
    add(&d, ",\"playing\":%s,\"locked\":%s,\"mode\":", playing ? "true" : "false", locked ? "true" : "false");
    null_or_str(&d, mode);
    add(&d, ",\"client\":");
    null_or_str(&d, client);
    add(&d, ",\"frequency_mhz\":");
    if (fq > 0) jnum(&d, fq);
    else put(&d, "null", 4);
    add(&d, ",\"polarisation\":");
    null_or_str(&d, pol);
    add(&d, ",\"symbol_rate\":");
    if (sr > 0) jnum(&d, sr);
    else put(&d, "null", 4);
    add(&d, ",\"standard\":");
    null_or_str(&d, rs);
    add(&d, ",\"modulation\":");
    null_or_str(&d, mod);
    add(&d, ",\"level_dbm\":");
    if (sq > 0) jnum(&d, round((10 * sq - 3440) / 48 * 100) / 100);
    else put(&d, "null", 4);
    add(&d, ",\"quality\":");
    if (ber > 0) jnum(&d, round(ber * 20 / 3));
    else put(&d, "null", 4);
    add(&d, ",\"pids\":");
    null_or_str(&d, pids);
    add(&d, "}");
    if (!all && !playing) continue;
    shown++;
    add(&lines, "- Tuner %d: ", count);
    if (!playing) {
      add(&lines, "idle\n");
      continue;
    }
    add(&lines, "%s", locked ? "playing" : "playing, no lock");
    if (client) add(&lines, " for %s", client);
    if (mode) add(&lines, " (%s)", mode);
    if (fq > 0) {
      add(&lines, ", %.0f", fq);
      if (pol) add(&lines, " %c", pol[0] >= 'a' && pol[0] <= 'z' ? pol[0] - 32 : pol[0]);
      if (sr > 0) add(&lines, " %.0f", sr);
    }
    if (rs) add(&lines, ", %s", rs);
    if (mod) add(&lines, "/%s", mod);
    if (sq > 0) add(&lines, ", level %.1f dBm", (10 * sq - 3440) / 48);
    else add(&lines, ", no signal");
    if (ber > 0) add(&lines, ", quality %.0f%%", ber * 20 / 3);
    if (pids) add(&lines, ", PIDs %s", pids);
    add(&lines, "\n");
  }
  add(&d, "]}");
  add(&t, "%d %s, %d in use", count, count == 1 ? "tuner" : "tuners", busy);
  add(&t, shown ? ":\n" : ".");
  if (lines.s) put(&t, lines.s, lines.len);
  if (lines.cut) t.cut = 1;
  return answer(&t, &d);
}

static int32_t system_info(void) {
  int32_t status;
  JValue *info = basic_info(&status);
  if (!info) return explain(status);
  JValue *s = json_get(info, "server_info");
  int count = 0, busy = 0;
  JValue *frontends = json_get(info, "frontends");
  for (JValue *f = frontends ? frontends->child : NULL; f; f = f->next) {
    count++;
    busy += yes(json_get(f, "frontend"), "playing");
  }
  const char *name = text_of(s, "sfn");
  const char *firmware = text_of(s, "fwv"), *hardware = text_of(s, "hwv"), *uptime = text_of(s, "upt");
  double clients = num(s, "nca", 0), memory = num(s, "mem", -1);
  Text t = {0}, d = {0};
  add(&t, "Xoro SAT>IP Server 8100%s%s%s, firmware %s, hardware %s, reachable.\n", name ? " \"" : "",
      name ? name : "", name ? "\"" : "", firmware ? firmware : "?", hardware ? hardware : "?");
  add(&t, "Tuners: %d, %d in use. Clients: %.0f.\n", count, busy, clients);
  if (memory >= 0) add(&t, "Memory used: %.0f%%.\n", memory);
  if (uptime) add(&t, "Running for %s.\n", uptime);
  add(&d, "{\"system\":\"Xoro SAT>IP Server 8100\",\"name\":");
  null_or_str(&d, name);
  add(&d, ",\"firmware\":");
  null_or_str(&d, firmware);
  add(&d, ",\"hardware\":");
  null_or_str(&d, hardware);
  add(&d, ",\"reachable\":true,\"tuners\":%d,\"tuners_in_use\":%d,\"clients\":", count, busy);
  jnum(&d, clients);
  add(&d, ",\"memory_percent\":");
  if (memory >= 0) jnum(&d, memory);
  else put(&d, "null", 4);
  add(&d, ",\"uptime\":");
  null_or_str(&d, uptime);
  add(&d, "}");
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
  JValue *settings = json_get(call, "settings");
  address = json_str(settings, "address", NULL);
  username = json_str(settings, "username", NULL);
  password = json_str(settings, "password", NULL);
  const char *proxy_user = json_str(settings, "proxy_username", NULL);
  proxy_auth = NULL;
  if (proxy_user && *proxy_user) {
    Text pair = {0}, header = {0};
    add(&pair, "%s:%s", proxy_user, json_str(settings, "proxy_password", ""));
    add(&header, "Basic ");
    base64(&header, (const unsigned char *)pair.s, pair.len);
    proxy_auth = header.s;
  }
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of the Xoro is missing in the settings of the package.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;

  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "tuners.list")) return tuners_list(in);
  if (!strcmp(tool, "system.info")) return system_info();
  return fail("Unknown tool.");
}
