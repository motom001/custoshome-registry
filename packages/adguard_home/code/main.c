/*
 * The adguard_home package of CustosHome: reads AdGuard Home in the home network through its local HTTP API
 * (/control/…), never through a cloud. State, statistics, query log, filter lists, clients and rewrites; every tool
 * is kind "read" and only sends GET.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"stats.get","input":{...},"preview":false,
 *    "settings":{"address":"http://192.168.1.2:3000","username":"…","password":"…"}}
 * and gets {"text":"…","data":{…}} through `result`: the text for people and for clients that show only text, the
 * data (MCP structuredContent) complete on its own, with the fields AdGuard Home delivers: counts as numbers, times as
 * ISO 8601, durations in milliseconds (`_ms`), switches as true/false. A list that does not fit is cut by whole
 * entries and says so with "truncated" and "total". User name and password go as HTTP Basic sign-in; without them the
 * package asks without a sign-in (AdGuard Home without users).
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "json.h"

#define IMPORT(name) __attribute__((import_module("basis"), import_name(name)))
#define EXPORT(name) __attribute__((export_name(name)))

IMPORT("net") int32_t basis_net(const char *json, int32_t len, const char *body, int32_t body_len);
IMPORT("answer_length") int32_t basis_answer_length(void);
IMPORT("answer_read") int32_t basis_answer_read(char *to, int32_t max);
IMPORT("result") int32_t basis_result(const char *text, int32_t len);

#include "service.h"
#include "service_address.h"

IMPORT("log") int32_t basis_log(int32_t level, const char *text, int32_t len);

/* The result may hold at most 64,000 characters, text and data together. */
#define RESULT_MAX 63800
/* Entries of a list go into the data while it stays below this; the rest is for the text and the closing. */
#define DATA_BUDGET 48000

/* ---- Text built piece by piece ---- */

typedef struct {
  char *s;
  size_t len, cap;
  int cut;
} Text;

static void put(Text *t, const char *s, size_t n) {
  if (t->cut) return;
  if (t->len + n > RESULT_MAX) {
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
    } else if (*p == '\n') {
      put(t, "\\n", 2);
    } else if (*p < 0x20) {
      add(t, "\\u%04x", *p);
    } else {
      put(t, (const char *)p, 1);
    }
  }
  put(t, "\"", 1);
}

/* A value for a URL query: everything but letters, digits and -._~ percent-encoded. */
static void query_part(Text *t, const char *s) {
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    unsigned char c = *p;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
        c == '.' || c == '_' || c == '~')
      put(t, (const char *)p, 1);
    else
      add(t, "%%%02X", c);
  }
}

static void base64(Text *t, const char *s) {
  static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t n = strlen(s);
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)(unsigned char)s[i] << 16;
    if (i + 1 < n) v |= (uint32_t)(unsigned char)s[i + 1] << 8;
    if (i + 2 < n) v |= (uint32_t)(unsigned char)s[i + 2];
    char out[4] = {abc[(v >> 18) & 63], abc[(v >> 12) & 63], i + 1 < n ? abc[(v >> 6) & 63] : '=',
                   i + 2 < n ? abc[v & 63] : '='};
    put(t, out, 4);
  }
}

/* A number with thousands separated by commas. */
static void count_text(Text *t, double v) {
  char digits[32];
  snprintf(digits, sizeof digits, "%.0f", v < 0 ? 0 : v);
  size_t n = strlen(digits);
  for (size_t i = 0; i < n; i++) {
    if (i && (n - i) % 3 == 0) put(t, ",", 1);
    put(t, digits + i, 1);
  }
}

/* ---- The data: JSON built piece by piece, commas set by itself ---- */

typedef struct {
  Text t;
  int first[32];
  int depth;
} Json;

/* Where an entry of a list began, to take it back when it does not fit. */
typedef struct {
  size_t len;
  int depth, first;
} Mark;

static Json data;

static void sep(const char *key) {
  if (!data.first[data.depth]) put(&data.t, ",", 1);
  data.first[data.depth] = 0;
  if (key) {
    jstr(&data.t, key);
    put(&data.t, ":", 1);
  }
}

static void open_(const char *key, const char *bracket) {
  sep(key);
  put(&data.t, bracket, 1);
  if (data.depth < 31) data.first[++data.depth] = 1;
}

static void obj(const char *key) { open_(key, "{"); }
static void arr(const char *key) { open_(key, "["); }
static void end_obj(void) {
  put(&data.t, "}", 1);
  if (data.depth) data.depth--;
}
static void end_arr(void) {
  put(&data.t, "]", 1);
  if (data.depth) data.depth--;
}

static void d_str(const char *key, const char *v) {
  sep(key);
  if (v) jstr(&data.t, v);
  else put(&data.t, "null", 4);
}

/* A string, null if it is missing or empty. */
static void d_opt(const char *key, const char *v) { d_str(key, v && *v ? v : NULL); }

static void d_bool(const char *key, int v) {
  sep(key);
  put(&data.t, v ? "true" : "false", v ? 4 : 5);
}

static void d_null(const char *key) {
  sep(key);
  put(&data.t, "null", 4);
}

/* A number: whole numbers without a point, others with at most three decimals. */
static void d_num(const char *key, double v) {
  sep(key);
  if (v != v || v > 1e15 || v < -1e15) {
    put(&data.t, "null", 4);
    return;
  }
  long long whole = (long long)v;
  if ((double)whole == v) {
    add(&data.t, "%lld", whole);
    return;
  }
  char s[40];
  snprintf(s, sizeof s, "%.3f", v);
  size_t n = strlen(s);
  while (n && s[n - 1] == '0') s[--n] = 0;
  if (n && s[n - 1] == '.') s[--n] = 0;
  put(&data.t, s, n);
}

/* A member of the AdGuard answer as a number, null if it is missing. */
static void d_num_of(const char *key, const JValue *o, const char *name) {
  JValue *v = json_get(o, name);
  if (v && v->type == J_NUMBER) d_num(key, v->number);
  else d_null(key);
}

/* A member of the AdGuard answer as true/false, null if it is missing. */
static void d_bool_of(const char *key, const JValue *o, const char *name) {
  JValue *v = json_get(o, name);
  if (v && (v->type == J_TRUE || v->type == J_FALSE)) d_bool(key, v->type == J_TRUE);
  else d_null(key);
}

/* An array of the strings in an AdGuard array. */
static void d_strings(const char *key, const JValue *array) {
  arr(key);
  for (JValue *s = array && array->type == J_ARRAY ? array->child : NULL; s; s = s->next)
    if (s->type == J_STRING) d_str(NULL, s->string);
  end_arr();
}

static Mark mark(void) { return (Mark){data.t.len, data.depth, data.first[data.depth]}; }

/* Whether the entry since m fits; if not, it is taken back. */
static int fits(Mark m) {
  if (!data.t.cut && data.t.len <= DATA_BUDGET) return 1;
  data.t.cut = 0;
  data.t.len = m.len;
  if (data.t.s) data.t.s[m.len] = 0;
  data.depth = m.depth;
  data.first[m.depth] = m.first;
  return 0;
}

/* ---- The answer ---- */

/* {"text": text, "data": data}; the text is cut at a line when both do not fit. failed: the tool could not do its
 * job, the text says why ("failed": true, ABI of @basis-app/packages). */
static int32_t send_answer(Text *text, int failed) {
  Text out = {0};
  put(&out, "{\"text\":", 8);
  size_t room = RESULT_MAX - data.t.len - 40;
  size_t start = out.len, last_line = 0;
  int shortened = text->cut;
  put(&out, "\"", 1);
  for (const unsigned char *p = (const unsigned char *)(text->s ? text->s : ""); *p; p++) {
    if (out.len - start > room) {
      shortened = 1;
      break;
    }
    if (*p == '\n') last_line = out.len;
    char one[2] = {(char)*p, 0};
    if (*p == '"' || *p == '\\' || *p == '\n' || *p < 0x20) {
      Text e = {0};
      jstr(&e, one);
      put(&out, e.s + 1, e.len - 2);
    } else {
      put(&out, one, 1);
    }
  }
  if (shortened) {
    if (last_line) out.len = last_line;
    static const char more[] = "\\n… (shortened, the data holds more)";
    out.cut = 0;
    put(&out, more, sizeof more - 1);
  }
  put(&out, "\",\"data\":", 9);
  put(&out, data.t.s ? data.t.s : "{}", data.t.s ? data.t.len : 2);
  if (failed) put(&out, ",\"failed\":true", 14);
  put(&out, "}", 1);
  basis_result(out.s ? out.s : "", (int32_t)out.len);
  return 0;
}

static int32_t answer(Text *text) { return send_answer(text, 0); }

/* A refusal or a problem: the message as text, and as data {"error": {"code", "status", "message"}}. */
static int32_t problem(const char *code, int32_t status, const char *message) {
  data = (Json){0};
  data.first[0] = 1;
  put(&data.t, "{", 1);
  data.first[++data.depth] = 1;
  obj("error");
  d_str("code", code);
  if (status > 0) d_num("status", status);
  else d_null("status");
  d_str("message", message);
  end_obj();
  end_obj();
  Text t = {0};
  add(&t, "%s", message);
  return send_answer(&t, 1);
}

/* Starts the data of a tool: an object, open. */
static void begin(void) {
  data = (Json){0};
  data.first[0] = 1;
  put(&data.t, "{", 1);
  data.first[++data.depth] = 1;
}

static int32_t done(Text *text) {
  while (data.depth > 0) {
    put(&data.t, "}", 1);
    data.depth--;
  }
  return answer(text);
}

static int32_t fail(const char *message) {
  basis_log(2, message, (int32_t)strlen(message));
  return 1;
}

/* ---- The HTTP API of AdGuard Home ---- */

static const char *address;
static const char *username;
static const char *password;

/* GET <address>/control<path>, signed in with Basic if a user name is set; the parsed answer, or NULL. */
static JValue *get(const char *path, int32_t *status) {
  Text url = {0};
  add(&url, "%s/control%s", address, path);
  Text request = {0};
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"method\":\"GET\",\"headers\":{");
  if (username && *username) {
    Text pair = {0}, basic = {0};
    add(&pair, "%s:%s", username, password ? password : "");
    add(&basic, "Basic ");
    base64(&basic, pair.s);
    add(&request, "\"Authorization\":");
    jstr(&request, basic.s);
  }
  add(&request, "}}");
  *status = basis_net(request.s, (int32_t)request.len, NULL, 0);
  if (*status != 200) return NULL;
  int32_t len = basis_answer_length();
  char *body = malloc((size_t)len + 1);
  if (!body) return NULL;
  size_t got = (size_t)basis_answer_read(body, len);
  body[got] = 0;
  JValue *v = json_parse(body, got);
  if (!v) *status = -100;
  return v;
}

static int32_t explain(int32_t status) {
  if (status == 401 || status == 403)
    return problem("unauthorized", status,
                   "AdGuard Home does not accept the user name or password (401). Check them under Settings of the "
                   "package.");
  if (status == 404)
    return problem("not_found", status, "This AdGuard Home does not know this (404). An update of AdGuard Home may help.");
  if (status == -2)
    return problem("certificate_changed", 0,
                   "The certificate of AdGuard Home changed. Check and trust it again under Settings of the package.");
  if (status == -100) return problem("not_json", 0, "AdGuard Home sent an answer that is not JSON. Is the address right?");
  if (status < 0) return problem("unreachable", 0, "AdGuard Home cannot be reached at the address in the settings.");
  char m[80];
  snprintf(m, sizeof m, "AdGuard Home answered %d.", (int)status);
  return problem("http_error", status, m);
}

static int on(const JValue *object, const char *key) { return json_true(object, key); }

static const char *on_off(int v) { return v ? "on" : "off"; }

/* "2026-12-13T10:15:02.123+01:00" → "2026-12-13 10:15:02" */
static void time_text(Text *t, const char *iso) {
  if (!iso || strlen(iso) < 19) {
    add(t, "?");
    return;
  }
  add(t, "%.10s %.8s", iso, iso + 11);
}

/* Milliseconds since 1970 → "2026-12-01T08:00:00Z" */
static void iso_of_ms(char *to, size_t n, double ms) {
  time_t sec = (time_t)(ms / 1000);
  struct tm tm;
  gmtime_r(&sec, &tm);
  snprintf(to, n, "%04d-%02d-%02dT%02d:%02d:%02dZ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
           tm.tm_min, tm.tm_sec);
}

static int count(const JValue *array) {
  int n = 0;
  for (JValue *v = array && array->type == J_ARRAY ? array->child : NULL; v; v = v->next) n++;
  return n;
}

/* ---- Names of clients: persistent clients by their ids (IP, subnet, MAC, ClientID), runtime clients by IP ---- */

typedef struct {
  const char *id, *name;
} ClientName;

static ClientName *names;
static int names_len;

static void load_names(void) {
  int32_t status;
  JValue *clients = get("/clients", &status);
  if (!clients) return;
  int cap = 0;
  JValue *persistent = json_get(clients, "clients");
  JValue *runtime = json_get(clients, "auto_clients");
  for (JValue *c = persistent ? persistent->child : NULL; c; c = c->next) cap += count(json_get(c, "ids"));
  cap += count(runtime);
  names = calloc((size_t)cap + 1, sizeof *names);
  if (!names) return;
  for (JValue *c = persistent ? persistent->child : NULL; c; c = c->next) {
    JValue *ids = json_get(c, "ids");
    for (JValue *id = ids && ids->type == J_ARRAY ? ids->child : NULL; id; id = id->next)
      if (id->type == J_STRING && names_len < cap)
        names[names_len++] = (ClientName){id->string, json_str(c, "name", "")};
  }
  for (JValue *c = runtime ? runtime->child : NULL; c; c = c->next)
    if (*json_str(c, "name", "") && names_len < cap)
      names[names_len++] = (ClientName){json_str(c, "ip", ""), json_str(c, "name", "")};
}

/* "192.0.2.7" → its 32 bits; 0 if it is no IPv4 address. Stops at '/' or the end. */
static int ipv4(const char *s, uint32_t *out) {
  uint32_t v = 0;
  for (int part = 0; part < 4; part++) {
    if (*s < '0' || *s > '9') return 0;
    unsigned n = 0;
    while (*s >= '0' && *s <= '9') {
      n = n * 10 + (unsigned)(*s++ - '0');
      if (n > 255) return 0;
    }
    v = v << 8 | n;
    if (part < 3 && *s++ != '.') return 0;
  }
  if (*s && *s != '/') return 0;
  *out = v;
  return 1;
}

/* Whether ip lies in a subnet such as "192.0.2.0/24". */
static int in_subnet(const char *ip, const char *subnet) {
  const char *slash = strchr(subnet, '/');
  uint32_t a, net;
  if (!slash || !ipv4(ip, &a) || !ipv4(subnet, &net)) return 0;
  int bits = atoi(slash + 1);
  if (bits < 0 || bits > 32) return 0;
  uint32_t m = bits ? 0xFFFFFFFFu << (32 - bits) : 0;
  return (a & m) == (net & m);
}

static const char *name_of(const char *ip) {
  for (int i = 0; i < names_len; i++)
    if (!strcmp(names[i].id, ip) && *names[i].name) return names[i].name;
  for (int i = 0; i < names_len; i++)
    if (in_subnet(ip, names[i].id) && *names[i].name) return names[i].name;
  return NULL;
}

/* ---- Names of filter lists by id ---- */

static JValue *filtering;

static const char *list_name(double id) {
  const char *groups[] = {"filters", "whitelist_filters"};
  for (int g = 0; g < 2; g++) {
    JValue *lists = json_get(filtering, groups[g]);
    for (JValue *l = lists && lists->type == J_ARRAY ? lists->child : NULL; l; l = l->next)
      if (json_num(l, "id", -1) == id) return json_str(l, "name", NULL);
  }
  return NULL;
}

/* The rules that decided, with the list each comes from. */
static void rules_text(Text *t, const JValue *rules) {
  int first = 1;
  for (JValue *r = rules && rules->type == J_ARRAY ? rules->child : NULL; r; r = r->next) {
    const char *text = json_str(r, "text", "");
    if (!*text) continue;
    add(t, first ? " by rule " : ", rule ");
    jstr(t, text);
    double id = json_num(r, "filter_list_id", -1);
    if (id == 0) add(t, " (own rules)");
    else if (id > 0) {
      const char *list = list_name(id);
      if (list) add(t, " (list %s)", list);
      else add(t, " (list %.0f)", id);
    }
    first = 0;
  }
}

/* The same rules as data: [{"text", "list_id", "list"}]; list_id 0 and list "own rules" for the own rules. */
static void rules_data(const JValue *rules) {
  arr("rules");
  for (JValue *r = rules && rules->type == J_ARRAY ? rules->child : NULL; r; r = r->next) {
    const char *text = json_str(r, "text", "");
    if (!*text) continue;
    obj(NULL);
    d_str("text", text);
    double id = json_num(r, "filter_list_id", -1);
    if (id >= 0) {
      d_num("list_id", id);
      d_str("list", id == 0 ? "own rules" : list_name(id));
    }
    end_obj();
  }
  end_arr();
}

/* What AdGuard Home did with a query: in words, and as one word for the data. */
static const struct {
  const char *key, *text, *action;
} REASONS[] = {
    {"NotFilteredNotFound", "answered", "answered"},
    {"NotFilteredWhiteList", "allowed", "allowed"},
    {"NotFilteredError", "error while checking", "error"},
    {"FilteredBlackList", "blocked", "blocked"},
    {"FilteredSafeBrowsing", "blocked by safe browsing", "blocked"},
    {"FilteredParental", "blocked by parental control", "blocked"},
    {"FilteredInvalid", "blocked as invalid", "blocked"},
    {"FilteredSafeSearch", "changed by safe search", "safe_search"},
    {"FilteredBlockedService", "blocked as service", "blocked"},
    {"Rewrite", "rewritten", "rewritten"},
    {"RewriteEtcHosts", "rewritten by hosts file", "rewritten"},
    {"RewriteRule", "rewritten", "rewritten"},
};

static const char *reason_text(const char *reason) {
  for (size_t i = 0; i < sizeof REASONS / sizeof REASONS[0]; i++)
    if (!strcmp(REASONS[i].key, reason)) return REASONS[i].text;
  return reason;
}

static const char *reason_action(const char *reason) {
  for (size_t i = 0; i < sizeof REASONS / sizeof REASONS[0]; i++)
    if (!strcmp(REASONS[i].key, reason)) return REASONS[i].action;
  return "unknown";
}

/* "action", "reason" (AdGuard's word) and "reason_text" of a query or check. */
static void reason_data(const char *reason) {
  d_str("action", reason_action(reason));
  d_str("reason", reason);
  d_str("reason_text", reason_text(reason));
}

/* ---- Tools ---- */

static int32_t system_info(void) {
  int32_t status;
  JValue *s = get("/status", &status);
  if (!s) return explain(status);
  Text t = {0};
  begin();
  d_str("version", json_str(s, "version", NULL));
  d_bool("running", on(s, "running"));
  add(&t, "AdGuard Home %s, %s, protection %s", json_str(s, "version", "?"),
      on(s, "running") ? "running" : "not running", on_off(on(s, "protection_enabled")));
  double paused = json_num(s, "protection_disabled_duration", 0);
  obj("protection");
  d_bool("enabled", on(s, "protection_enabled"));
  if (!on(s, "protection_enabled") && paused > 0) {
    add(&t, " (paused for another %.0f minutes)", paused / 60000 + 0.5);
    d_num("paused_for_ms", paused);
  }
  end_obj();
  add(&t, ".\nDNS on ");
  JValue *addrs = json_get(s, "dns_addresses");
  int first = 1;
  for (JValue *a = addrs && addrs->type == J_ARRAY ? addrs->child : NULL; a; a = a->next) {
    if (a->type != J_STRING) continue;
    add(&t, first ? "%s" : ", %s", a->string);
    first = 0;
  }
  if (first) add(&t, "all addresses");
  add(&t, ", port %.0f.\n", json_num(s, "dns_port", 53));
  obj("dns");
  d_strings("addresses", addrs);
  d_num_of("port", s, "dns_port");
  end_obj();
  d_num_of("http_port", s, "http_port");
  d_bool_of("dhcp_available", s, "dhcp_available");
  double start = json_num(s, "start_time", 0);
  if (start > 0) {
    char iso[32];
    iso_of_ms(iso, sizeof iso, start);
    d_str("started_at", iso);
    add(&t, "Running since %.10s", iso);
    struct timespec now;
    time_t sec = (time_t)(start / 1000);
    if (clock_gettime(CLOCK_REALTIME, &now) == 0 && now.tv_sec > sec) {
      long long days = (long long)((now.tv_sec - sec) / 86400);
      add(&t, " (%lld days)", days);
      d_num("running_days", (double)days);
    }
    add(&t, ".\n");
  }
  filtering = get("/filtering/status", &status);
  if (filtering) {
    const char *groups[] = {"filters", "whitelist_filters"};
    int all[2] = {0}, active[2] = {0};
    double rules = 0;
    for (int g = 0; g < 2; g++) {
      JValue *lists = json_get(filtering, groups[g]);
      for (JValue *l = lists && lists->type == J_ARRAY ? lists->child : NULL; l; l = l->next) {
        all[g]++;
        if (on(l, "enabled")) {
          active[g]++;
          if (g == 0) rules += json_num(l, "rules_count", 0);
        }
      }
    }
    int own = 0;
    JValue *user_rules = json_get(filtering, "user_rules");
    for (JValue *r = user_rules && user_rules->type == J_ARRAY ? user_rules->child : NULL; r; r = r->next)
      if (r->type == J_STRING && *r->string && r->string[0] != '!' && r->string[0] != '#') own++;
    add(&t, "Filtering %s: %d of %d blocklists on, ", on_off(on(filtering, "enabled")), active[0], all[0]);
    count_text(&t, rules);
    add(&t, " rules, %d own rules.\n", own);
    obj("filtering");
    d_bool("enabled", on(filtering, "enabled"));
    d_num("blocklists", all[0]);
    d_num("blocklists_on", active[0]);
    d_num("blocklist_rules", rules);
    d_num("allowlists", all[1]);
    d_num("allowlists_on", active[1]);
    d_num("own_rules", own);
    d_num_of("update_interval_hours", filtering, "interval");
    end_obj();
  } else {
    d_null("filtering");
  }
  JValue *sb = get("/safebrowsing/status", &status);
  JValue *pc = get("/parental/status", &status);
  JValue *ss = get("/safesearch/status", &status);
  add(&t, "Safe browsing %s, parental control %s, safe search %s.\n", sb ? on_off(on(sb, "enabled")) : "?",
      pc ? on_off(on(pc, "enabled")) : "?", ss ? on_off(on(ss, "enabled")) : "?");
  if (sb) d_bool("safe_browsing", on(sb, "enabled"));
  else d_null("safe_browsing");
  if (pc) d_bool("parental_control", on(pc, "enabled"));
  else d_null("parental_control");
  if (ss) d_bool("safe_search", on(ss, "enabled"));
  else d_null("safe_search");
  return done(&t);
}

/* One list of the statistics: [{"example.org": 12}, …] as text, the first ten. */
static void top_text(Text *t, const char *title, const JValue *list, int clients, int ms) {
  if (!list || list->type != J_ARRAY || !list->child) return;
  add(t, "%s:\n", title);
  int n = 0;
  for (JValue *e = list->child; e && n < 10; e = e->next, n++) {
    JValue *kv = e->type == J_OBJECT ? e->child : NULL;
    if (!kv || !kv->key) continue;
    const char *name = clients ? name_of(kv->key) : NULL;
    if (name && *name) add(t, "- %s (%s): ", name, kv->key);
    else add(t, "- %s: ", kv->key);
    if (ms) add(t, "%.0f ms\n", kv->number * 1000);
    else {
      count_text(t, kv->number);
      add(t, "\n");
    }
  }
}

/* The same list as data, all entries: [{"<what>": "example.org", "queries": 12}], clients with their name. */
static void top_data(const char *key, const char *what, const JValue *list, int clients) {
  arr(key);
  for (JValue *e = list && list->type == J_ARRAY ? list->child : NULL; e; e = e->next) {
    JValue *kv = e->type == J_OBJECT ? e->child : NULL;
    if (!kv || !kv->key) continue;
    Mark m = mark();
    obj(NULL);
    d_str(what, kv->key);
    if (clients) d_str("name", name_of(kv->key));
    d_num("queries", kv->number);
    end_obj();
    if (!fits(m)) break;
  }
  end_arr();
}

/* A number per hour or day, oldest first. */
static void series_data(const char *key, const JValue *list) {
  arr(key);
  for (JValue *v = list && list->type == J_ARRAY ? list->child : NULL; v; v = v->next)
    if (v->type == J_NUMBER) d_num(NULL, v->number);
  end_arr();
}

static int32_t stats_get(void) {
  int32_t status;
  JValue *s = get("/stats", &status);
  if (!s) return explain(status);
  load_names();
  Text t = {0};
  begin();
  int units = count(json_get(s, "dns_queries"));
  int days = !strcmp(json_str(s, "time_units", "hours"), "days");
  if (days) add(&t, "Last %d days: ", units ? units : 1);
  else add(&t, "Last 24 hours: ");
  obj("period");
  d_str("unit", days ? "days" : "hours");
  d_num("length", days ? (units ? units : 1) : 24);
  end_obj();
  double total = json_num(s, "num_dns_queries", 0), blocked = json_num(s, "num_blocked_filtering", 0);
  count_text(&t, total);
  add(&t, " queries, ");
  count_text(&t, blocked);
  add(&t, " blocked by filters (%.1f%%)", total > 0 ? 100 * blocked / total : 0);
  double sb = json_num(s, "num_replaced_safebrowsing", 0), pc = json_num(s, "num_replaced_parental", 0),
         ss = json_num(s, "num_replaced_safesearch", 0);
  if (sb > 0) add(&t, ", %.0f by safe browsing", sb);
  if (pc > 0) add(&t, ", %.0f by parental control", pc);
  if (ss > 0) add(&t, ", %.0f changed by safe search", ss);
  double avg = json_num(s, "avg_processing_time", 0) * 1000;
  add(&t, ". Average answer time %.0f ms.\n", avg);
  d_num("queries", total);
  obj("blocked");
  d_num("filters", blocked);
  d_num("safe_browsing", sb);
  d_num("parental_control", pc);
  end_obj();
  d_num("safe_search_changed", ss);
  d_num("blocked_percent", total > 0 ? (double)(long long)(1000 * blocked / total + 0.5) / 10 : 0);
  d_num("avg_answer_ms", avg);
  top_text(&t, "Most asked domains", json_get(s, "top_queried_domains"), 0, 0);
  top_text(&t, "Most blocked domains", json_get(s, "top_blocked_domains"), 0, 0);
  top_text(&t, "Most active clients", json_get(s, "top_clients"), 1, 0);
  top_text(&t, "Answers per upstream", json_get(s, "top_upstreams_responses"), 0, 0);
  top_text(&t, "Average time per upstream", json_get(s, "top_upstreams_avg_time"), 0, 1);
  top_data("top_queried_domains", "domain", json_get(s, "top_queried_domains"), 0);
  top_data("top_blocked_domains", "domain", json_get(s, "top_blocked_domains"), 0);
  top_data("top_clients", "client", json_get(s, "top_clients"), 1);
  /* Upstreams: answers and average time joined by the upstream. */
  JValue *answers = json_get(s, "top_upstreams_responses"), *times = json_get(s, "top_upstreams_avg_time");
  arr("upstreams");
  for (JValue *e = answers && answers->type == J_ARRAY ? answers->child : NULL; e; e = e->next) {
    JValue *kv = e->type == J_OBJECT ? e->child : NULL;
    if (!kv || !kv->key) continue;
    Mark m = mark();
    obj(NULL);
    d_str("upstream", kv->key);
    d_num("answers", kv->number);
    int found = 0;
    for (JValue *x = times && times->type == J_ARRAY ? times->child : NULL; x && !found; x = x->next) {
      JValue *tv = x->type == J_OBJECT ? x->child : NULL;
      if (tv && tv->key && !strcmp(tv->key, kv->key)) {
        d_num("avg_ms", tv->number * 1000);
        found = 1;
      }
    }
    if (!found) d_null("avg_ms");
    end_obj();
    if (!fits(m)) break;
  }
  end_arr();
  Mark m = mark();
  obj("series");
  series_data("queries", json_get(s, "dns_queries"));
  series_data("blocked_filters", json_get(s, "blocked_filtering"));
  series_data("blocked_safe_browsing", json_get(s, "replaced_safebrowsing"));
  series_data("blocked_parental_control", json_get(s, "replaced_parental"));
  end_obj();
  fits(m);
  return done(&t);
}

/* Answer records of a query: [{"type", "value", "ttl"}]. */
static void answer_data(const char *key, const JValue *list) {
  arr(key);
  for (JValue *a = list && list->type == J_ARRAY ? list->child : NULL; a; a = a->next) {
    obj(NULL);
    d_str("type", json_str(a, "type", NULL));
    d_str("value", json_str(a, "value", NULL));
    d_num_of("ttl", a, "ttl");
    end_obj();
  }
  end_arr();
}

/* The filters of the query log: the reasons AdGuard Home gives a query (`reason`, since 0.107.77), and the name of the
 * same filter in older versions (`response_status`), which leave out a `reason` they do not know. */
typedef struct {
  const char *name, *old;
  const char *reasons[4];
} LogFilter;

static const LogFilter LOG_FILTERS[] = {
    {"blocked", "blocked", {"FilteredBlackList", "FilteredBlockedService"}},
    {"allowlisted", "whitelisted", {"NotFilteredWhiteList"}},
    {"rewritten", "rewritten", {"Rewrite", "RewriteEtcHosts", "RewriteRule"}},
};

static int fits_filter(const LogFilter *f, const char *reason) {
  for (int i = 0; f->reasons[i]; i++)
    if (!strcmp(f->reasons[i], reason)) return 1;
  return 0;
}

static JValue *querylog_get(int limit, const char *search, const LogFilter *filter, int old, int32_t *status) {
  Text path = {0};
  add(&path, "/querylog?limit=%d", limit);
  if (filter && old) add(&path, "&response_status=%s", filter->old);
  for (int i = 0; filter && !old && filter->reasons[i]; i++) add(&path, "&reason=%s", filter->reasons[i]);
  if (*search) {
    add(&path, "&search=");
    query_part(&path, search);
  }
  return get(path.s, status);
}

static int32_t querylog_list(const JValue *input) {
  int limit = (int)json_num(input, "limit", 30);
  if (limit < 1) limit = 1;
  if (limit > 200) limit = 200;
  const char *search = json_str(input, "search", "");
  const char *which = json_str(input, "status", "all");
  const LogFilter *filter = NULL;
  for (size_t i = 0; i < sizeof LOG_FILTERS / sizeof *LOG_FILTERS; i++)
    if (!strcmp(which, LOG_FILTERS[i].name)) filter = &LOG_FILTERS[i];
  if (strlen(search) > 120) return problem("invalid_input", 0, "The search is too long.");
  int32_t status;
  JValue *log = querylog_get(limit, search, filter, 0, &status);
  if (!log) return explain(status);
  /* A row that does not fit: this version does not know `reason` and sent everything. */
  JValue *first = filter ? json_get(log, "data") : NULL;
  for (JValue *q = first && first->type == J_ARRAY ? first->child : NULL; q; q = q->next)
    if (!fits_filter(filter, json_str(q, "reason", ""))) {
      log = querylog_get(limit, search, filter, 1, &status);
      if (!log) return explain(status);
      break;
    }
  filtering = get("/filtering/status", &status);
  JValue *list = json_get(log, "data");
  int n = count(list);
  Text t = {0};
  begin();
  d_opt("oldest", json_str(log, "oldest", NULL));
  if (!n) add(&t, *search || filter ? "No query fits." : "The query log is empty.");
  else add(&t, "%d %s, newest first:\n", n, n == 1 ? "query" : "queries");
  int shown = 0;
  arr("queries");
  for (JValue *q = n ? list->child : NULL; q; q = q->next) {
    const char *ip = json_str(q, "client", "?");
    JValue *info = json_get(q, "client_info");
    const char *name = json_str(info, "name", "");
    JValue *question = json_get(q, "question");
    const char *qname = json_str(question, "unicode_name", json_str(question, "name", "?"));
    const char *reason = json_str(q, "reason", "?");
    const char *service = json_str(q, "service_name", "");
    const char *elapsed = json_str(q, "elapsedMs", "");

    add(&t, "- ");
    time_text(&t, json_str(q, "time", NULL));
    if (*name) add(&t, " %s (%s)", name, ip);
    else add(&t, " %s", ip);
    add(&t, " asked %s (%s): %s", qname, json_str(question, "type", "?"), reason_text(reason));
    if (*service) add(&t, " %s", service);
    rules_text(&t, json_get(q, "rules"));
    if (on(q, "cached")) add(&t, ", from cache");
    if (*elapsed) add(&t, ", %.0f ms", atof(elapsed));
    add(&t, "\n");

    Mark m = mark();
    obj(NULL);
    d_str("time", json_str(q, "time", NULL));
    obj("client");
    d_str("ip", ip);
    d_str("name", *name ? name : NULL);
    d_opt("client_id", json_str(q, "client_id", NULL));
    const char *proto = json_str(q, "client_proto", "");
    d_str("protocol", *proto ? proto : "dns");
    JValue *whois = json_get(info, "whois");
    if (whois && whois->type == J_OBJECT && whois->child) {
      obj("whois");
      d_opt("country", json_str(whois, "country", NULL));
      d_opt("city", json_str(whois, "city", NULL));
      d_opt("orgname", json_str(whois, "orgname", NULL));
      end_obj();
    }
    end_obj();
    obj("question");
    d_str("name", json_str(question, "name", NULL));
    if (strcmp(qname, json_str(question, "name", ""))) d_str("unicode_name", qname);
    d_str("type", json_str(question, "type", NULL));
    d_str("class", json_str(question, "class", NULL));
    end_obj();
    reason_data(reason);
    d_opt("service", service);
    rules_data(json_get(q, "rules"));
    d_opt("status", json_str(q, "status", NULL));
    answer_data("answer", json_get(q, "answer"));
    if (count(json_get(q, "original_answer"))) answer_data("original_answer", json_get(q, "original_answer"));
    d_opt("upstream", json_str(q, "upstream", NULL));
    d_bool("cached", on(q, "cached"));
    d_bool("dnssec", on(q, "answer_dnssec"));
    d_opt("ecs", json_str(q, "ecs", NULL));
    if (*elapsed) d_num("elapsed_ms", atof(elapsed));
    else d_null("elapsed_ms");
    end_obj();
    if (!fits(m)) break;
    shown++;
  }
  end_arr();
  d_num("count", shown);
  if (shown < n) {
    d_bool("truncated", 1);
    d_num("total", n);
  }
  obj("filter");
  d_str("search", *search ? search : NULL);
  d_str("status", strcmp(which, "blocked") && strcmp(which, "allowlisted") && strcmp(which, "rewritten") ? "all" : which);
  d_num("limit", limit);
  end_obj();
  return done(&t);
}

/* A domain name: letters, digits, '-', '.', '_' and non-ASCII (IDN), at most 253 characters. */
static int valid_domain(const char *s) {
  size_t n = s ? strlen(s) : 0;
  if (n == 0 || n > 253 || s[0] == '.' || s[0] == '-') return 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
          c == '_' || c >= 0x80))
      return 0;
  }
  return 1;
}

/* An IP address or a ClientID: letters, digits, '.', ':', '-'. */
static int valid_client(const char *s) {
  size_t n = s ? strlen(s) : 0;
  if (n == 0 || n > 64) return 0;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
          c == ':'))
      return 0;
  }
  return 1;
}

static int32_t domains_check(const JValue *input) {
  const char *domain = json_str(input, "domain", NULL);
  const char *client = json_str(input, "client", NULL);
  if (!valid_domain(domain)) return problem("invalid_input", 0, "Give a domain name such as example.org.");
  if (client && *client && !valid_client(client))
    return problem("invalid_input", 0, "Give the client as an IP address or ClientID.");
  Text path = {0};
  add(&path, "/filtering/check_host?name=");
  query_part(&path, domain);
  if (client && *client) {
    add(&path, "&client=");
    query_part(&path, client);
  }
  int32_t status;
  JValue *r = get(path.s, &status);
  if (!r) return explain(status);
  filtering = get("/filtering/status", &status);
  Text t = {0};
  begin();
  const char *reason = json_str(r, "reason", "");
  add(&t, "%s", domain);
  if (client && *client) add(&t, " for %s", client);
  if (!strcmp(reason, "NotFilteredNotFound")) add(&t, " is not blocked: no rule applies");
  else add(&t, " is %s", reason_text(reason));
  const char *service = json_str(r, "service_name", "");
  if (*service) add(&t, " (%s)", service);
  rules_text(&t, json_get(r, "rules"));
  const char *cname = json_str(r, "cname", "");
  if (*cname) add(&t, ", to %s", cname);
  JValue *ips = json_get(r, "ip_addrs");
  int first = 1;
  for (JValue *ip = ips && ips->type == J_ARRAY ? ips->child : NULL; ip; ip = ip->next) {
    if (ip->type != J_STRING) continue;
    add(&t, first ? ", to %s" : ", %s", ip->string);
    first = 0;
  }
  add(&t, ".\n");
  d_str("domain", domain);
  d_str("client", client && *client ? client : NULL);
  d_bool("blocked", !strcmp(reason_action(reason), "blocked"));
  reason_data(reason);
  d_opt("service", service);
  rules_data(json_get(r, "rules"));
  d_opt("cname", cname);
  d_strings("ips", ips);
  return done(&t);
}

/* The address of a list without user, password, query and fragment: they may carry a key. */
static void d_url(const char *key, const char *url) {
  if (!url || !*url) {
    d_null(key);
    return;
  }
  Text u = {0};
  const char *scheme = strstr(url, "://");
  const char *host = scheme ? scheme + 3 : url;
  if (scheme) put(&u, url, (size_t)(host - url));
  const char *end = host + strcspn(host, "/?#");
  const char *at = memchr(host, '@', (size_t)(end - host));
  if (at) host = at + 1;
  put(&u, host, strcspn(host, "?#"));
  d_str(key, u.s);
}

static void lists_text(Text *t, const char *title, const JValue *lists) {
  int n = count(lists), active = 0;
  for (JValue *l = n ? lists->child : NULL; l; l = l->next) active += on(l, "enabled");
  add(t, "%s (%d, %d on):\n", title, n, active);
  if (!n) add(t, "- none\n");
  for (JValue *l = n ? lists->child : NULL; l; l = l->next) {
    add(t, "- %s: %s, ", json_str(l, "name", "?"), on_off(on(l, "enabled")));
    count_text(t, json_num(l, "rules_count", 0));
    add(t, " rules");
    const char *updated = json_str(l, "last_updated", "");
    if (strlen(updated) >= 10) add(t, ", updated %.10s", updated);
    add(t, " (id %.0f)\n", json_num(l, "id", 0));
  }
}

static void lists_data(const char *key, const JValue *lists) {
  arr(key);
  for (JValue *l = lists && lists->type == J_ARRAY ? lists->child : NULL; l; l = l->next) {
    obj(NULL);
    d_num_of("id", l, "id");
    d_str("name", json_str(l, "name", NULL));
    d_bool("enabled", on(l, "enabled"));
    d_num_of("rules", l, "rules_count");
    d_str("updated_at", *json_str(l, "last_updated", "") ? json_str(l, "last_updated", NULL) : NULL);
    d_url("url", json_str(l, "url", NULL));
    end_obj();
  }
  end_arr();
}

static int own_rule(const JValue *r) {
  return r->type == J_STRING && *r->string && r->string[0] != '!' && r->string[0] != '#';
}

static int32_t filters_list(void) {
  int32_t status;
  filtering = get("/filtering/status", &status);
  if (!filtering) return explain(status);
  Text t = {0};
  begin();
  double interval = json_num(filtering, "interval", 0);
  add(&t, "Filtering %s", on_off(on(filtering, "enabled")));
  if (interval > 0) add(&t, ", lists updated every %.0f hours.\n", interval);
  else add(&t, ", lists are not updated by themselves.\n");
  d_bool("enabled", on(filtering, "enabled"));
  if (interval > 0) d_num("update_interval_hours", interval);
  else d_null("update_interval_hours");
  lists_text(&t, "Blocklists", json_get(filtering, "filters"));
  lists_text(&t, "Allowlists", json_get(filtering, "whitelist_filters"));
  lists_data("blocklists", json_get(filtering, "filters"));
  lists_data("allowlists", json_get(filtering, "whitelist_filters"));
  JValue *rules = json_get(filtering, "user_rules");
  int n = 0;
  for (JValue *r = rules && rules->type == J_ARRAY ? rules->child : NULL; r; r = r->next) n += own_rule(r);
  add(&t, "Own rules (%d):\n", n);
  /* Blocked services: /blocked_services/get since v0.107.37, before that /blocked_services/list. */
  JValue *services = get("/blocked_services/get", &status);
  JValue *ids = services ? json_get(services, "ids") : NULL;
  if (!services) {
    services = get("/blocked_services/list", &status);
    ids = services;
  }
  if (ids && ids->type == J_ARRAY) d_strings("blocked_services", ids);
  else d_null("blocked_services");
  int shown = 0;
  arr("own_rules");
  for (JValue *r = rules && rules->type == J_ARRAY ? rules->child : NULL; r; r = r->next) {
    if (!own_rule(r)) continue;
    add(&t, "- %s\n", r->string);
    Mark m = mark();
    d_str(NULL, r->string);
    if (!fits(m)) break;
    shown++;
  }
  end_arr();
  if (shown < n) {
    d_bool("own_rules_truncated", 1);
    d_num("own_rules_total", n);
  }
  if (ids && ids->type == J_ARRAY) {
    add(&t, "Blocked services:");
    int first = 1;
    for (JValue *s = ids->child; s; s = s->next) {
      if (s->type != J_STRING) continue;
      add(&t, first ? " %s" : ", %s", s->string);
      first = 0;
    }
    add(&t, first ? " none\n" : "\n");
  }
  return done(&t);
}

static void strings_text(Text *t, const JValue *array) {
  int first = 1;
  for (JValue *s = array && array->type == J_ARRAY ? array->child : NULL; s; s = s->next) {
    if (s->type != J_STRING) continue;
    add(t, first ? "%s" : ", %s", s->string);
    first = 0;
  }
  if (first) add(t, "–");
}

static int32_t clients_list(void) {
  int32_t status;
  JValue *c = get("/clients", &status);
  if (!c) return explain(status);
  Text t = {0};
  begin();
  JValue *persistent = json_get(c, "clients");
  int n = count(persistent);
  add(&t, "%d %s set up:\n", n, n == 1 ? "client" : "clients");
  arr("clients");
  for (JValue *p = n ? persistent->child : NULL; p; p = p->next) {
    add(&t, "- %s: ", json_str(p, "name", "?"));
    strings_text(&t, json_get(p, "ids"));
    if (count(json_get(p, "tags"))) {
      add(&t, "; tags ");
      strings_text(&t, json_get(p, "tags"));
    }
    int global = on(p, "use_global_settings");
    if (global) add(&t, "; global settings");
    else
      add(&t, "; own settings: filtering %s, safe browsing %s, parental control %s",
          on_off(on(p, "filtering_enabled")), on_off(on(p, "safebrowsing_enabled")),
          on_off(on(p, "parental_enabled")));
    int global_services = on(p, "use_global_blocked_services");
    if (!global_services && count(json_get(p, "blocked_services"))) {
      add(&t, "; blocks ");
      strings_text(&t, json_get(p, "blocked_services"));
    }
    int upstreams = count(json_get(p, "upstreams"));
    if (upstreams) add(&t, "; own upstreams");
    if (on(p, "ignore_querylog")) add(&t, "; not in the query log");
    add(&t, "\n");

    Mark m = mark();
    obj(NULL);
    d_str("name", json_str(p, "name", NULL));
    d_strings("ids", json_get(p, "ids"));
    d_strings("tags", json_get(p, "tags"));
    d_bool("use_global_settings", global);
    if (!global) {
      obj("settings");
      d_bool("filtering", on(p, "filtering_enabled"));
      d_bool("safe_browsing", on(p, "safebrowsing_enabled"));
      d_bool("parental_control", on(p, "parental_enabled"));
      JValue *safe = json_get(p, "safe_search");
      d_bool("safe_search", safe && safe->type == J_OBJECT ? on(safe, "enabled") : on(p, "safesearch_enabled"));
      end_obj();
    }
    d_bool("use_global_blocked_services", global_services);
    if (global_services) d_null("blocked_services");
    else d_strings("blocked_services", json_get(p, "blocked_services"));
    /* Only how many: an upstream address may carry a ClientID or key. */
    d_num("own_upstreams", upstreams);
    d_bool("ignore_querylog", on(p, "ignore_querylog"));
    d_bool("ignore_statistics", on(p, "ignore_statistics"));
    end_obj();
    if (!fits(m)) {
      d_bool("clients_truncated", 1);
      break;
    }
  }
  end_arr();
  JValue *runtime = json_get(c, "auto_clients");
  int r = count(runtime);
  int shown = 0, kept = 0;
  if (r) add(&t, "%d more seen by AdGuard Home:\n", r);
  arr("seen");
  for (JValue *a = r ? runtime->child : NULL; a; a = a->next) {
    const char *name = json_str(a, "name", "");
    const char *source = json_str(a, "source", "");
    if (shown < 200) {
      add(&t, "- %s", json_str(a, "ip", "?"));
      if (*name) add(&t, " %s", name);
      if (*source) add(&t, " (from %s)", source);
      add(&t, "\n");
      shown++;
    }
    Mark m = mark();
    obj(NULL);
    d_str("ip", json_str(a, "ip", NULL));
    d_str("name", *name ? name : NULL);
    d_str("source", *source ? source : NULL);
    JValue *whois = json_get(a, "whois_info");
    if (whois && whois->type == J_OBJECT && whois->child) {
      obj("whois");
      d_opt("country", json_str(whois, "country", NULL));
      d_opt("city", json_str(whois, "city", NULL));
      d_opt("orgname", json_str(whois, "orgname", NULL));
      end_obj();
    }
    end_obj();
    if (!fits(m)) break;
    kept++;
  }
  end_arr();
  if (r > shown) add(&t, "… and %d more\n", r - shown);
  if (kept < r) {
    d_bool("seen_truncated", 1);
    d_num("seen_total", r);
  }
  return done(&t);
}

/* "aa:bb:cc:dd:ee:ff" or with dashes. */
static int is_mac(const char *s) {
  if (!s || strlen(s) != 17) return 0;
  for (int i = 0; i < 17; i++) {
    char c = s[i];
    if (i % 3 == 2) {
      if (c != ':' && c != '-') return 0;
    } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
      return 0;
  }
  return 1;
}

/* An IPv4 address among the ids of a persistent client, or NULL. */
static const char *ipv4_of(const JValue *ids) {
  for (const JValue *id = ids && ids->type == J_ARRAY ? ids->child : NULL; id; id = id->next) {
    uint32_t v;
    if (id->type == J_STRING && !strchr(id->string, '/') && ipv4(id->string, &v)) return id->string;
  }
  return NULL;
}

static void mac_finding(int *n, const char *mac, const char *ip, const char *source) {
  if (!is_mac(mac) || *n >= 300) return;
  Mark m = mark();
  obj(NULL);
  d_str("type", "mac");
  d_str("value", mac);
  if (ip && *ip) d_str("host", ip);
  d_str("source", source);
  end_obj();
  if (fits(m)) (*n)++;
}

/* MAC and IP addresses AdGuard Home knows, as findings for CustosHome's page "Found" (ADR 0002): the leases of its
 * DHCP server, if it serves one, and persistent clients set up with a MAC address. Only hints. */
static int32_t discovery_findings(void) {
  int32_t status;
  int n = 0, leases = 0, clients = 0;
  JValue *dhcp = get("/dhcp/status", &status);
  JValue *c = get("/clients", &status);
  if (!c && !dhcp) return explain(status);
  begin();
  arr("findings");
  const char *lists[] = {"leases", "static_leases"};
  for (int l = 0; dhcp && l < 2; l++) {
    JValue *list = json_get(dhcp, lists[l]);
    for (JValue *x = list && list->type == J_ARRAY ? list->child : NULL; x; x = x->next) {
      char source[200];
      snprintf(source, sizeof source, "AdGuard Home DHCP %s", json_str(x, "hostname", json_str(x, "ip", "")));
      int before = n;
      mac_finding(&n, json_str(x, "mac", NULL), json_str(x, "ip", NULL), source);
      leases += n > before;
    }
  }
  JValue *persistent = c ? json_get(c, "clients") : NULL;
  for (JValue *p = persistent && persistent->type == J_ARRAY ? persistent->child : NULL; p; p = p->next) {
    JValue *ids = json_get(p, "ids");
    const char *ip = ipv4_of(ids);
    char source[200];
    snprintf(source, sizeof source, "AdGuard Home client %s", json_str(p, "name", "?"));
    for (JValue *id = ids && ids->type == J_ARRAY ? ids->child : NULL; id; id = id->next) {
      int before = n;
      mac_finding(&n, id->type == J_STRING ? id->string : NULL, ip, source);
      clients += n > before;
    }
  }
  end_arr();
  int dhcp_on = dhcp && on(dhcp, "enabled");
  Text t = {0};
  add(&t, "%d MAC %s: %d from DHCP leases, %d from clients set up.", n, n == 1 ? "address" : "addresses", leases,
      clients);
  /* Without its own DHCP server AdGuard Home knows MAC addresses only of clients set up with one. */
  if (!n)
    add(&t, " AdGuard Home knows MAC addresses only %s and from clients set up with a MAC address; "
            "the router (Omada, FRITZ!Box) gives them for every device.",
        dhcp_on ? "from its DHCP leases" : "when it serves DHCP itself, which it does not here,");
  return done(&t);
}

/* What kind of answer a rewrite gives: an IPv4 address, an IPv6 address, a name, or keep the upstream's. */
static const char *rewrite_type(const char *answer) {
  uint32_t v;
  if (!strcmp(answer, "A") || !strcmp(answer, "AAAA")) return "keep";
  if (ipv4(answer, &v)) return "A";
  if (strchr(answer, ':')) return "AAAA";
  return "CNAME";
}

static int32_t rewrites_list(void) {
  int32_t status;
  JValue *list = get("/rewrite/list", &status);
  if (!list || list->type != J_ARRAY) return explain(status != 200 ? status : -100);
  int n = count(list);
  Text t = {0};
  begin();
  if (!n) add(&t, "No DNS rewrites.");
  else add(&t, "%d DNS %s:\n", n, n == 1 ? "rewrite" : "rewrites");
  int kept = 0;
  arr("rewrites");
  for (JValue *r = list->child; r; r = r->next) {
    const char *answer_ = json_str(r, "answer", "?");
    int enabled = !json_get(r, "enabled") || on(r, "enabled");
    add(&t, "- %s → %s", json_str(r, "domain", "?"), answer_);
    if (!enabled) add(&t, " (off)");
    add(&t, "\n");
    Mark m = mark();
    obj(NULL);
    d_str("domain", json_str(r, "domain", NULL));
    d_str("answer", json_str(r, "answer", NULL));
    d_str("type", rewrite_type(answer_));
    d_bool("enabled", enabled);
    end_obj();
    if (!fits(m)) break;
    kept++;
  }
  end_arr();
  if (kept < n) {
    d_bool("truncated", 1);
    d_num("total", n);
  }
  return done(&t);
}

/* ---- ABI ---- */

/* ---- How AdGuard Home is doing (service 1, ADR 0004 of CustosHome) ---- */

#define SERVER "adguard_home:server"

static int32_t service_unreadable(const char *question, int32_t status) {
  service_begin_at(question, service_browser(address));
  if (strcmp(question, "items")) return service_send(1);
  ServiceItem it = service_item(SERVER, "AdGuard Home", "app");
  char detail[40];
  snprintf(detail, sizeof detail, "HTTP %d", (int)status);
  if (status == 401 || status == 403) service_because(&it, "unknown", "access_denied", NULL);
  else if (status == -2) service_because(&it, "unknown", "certificate_changed", NULL);
  else if (status == -100) service_because(&it, "unknown", "answer_unusable", NULL);
  else if (status < 0) service_because(&it, "down", "not_reachable", NULL);
  else service_because(&it, "unknown", "answer_unusable", detail);
  service_put(&it);
  return service_send(1);
}

static int32_t service_items(void) {
  int32_t status;
  JValue *s = get("/status", &status);
  if (!s) return service_unreadable("items", status);
  service_begin_at("items", service_browser(address));
  ServiceItem it = service_item(SERVER, "AdGuard Home", "app");
  it.version = json_str(s, "version", NULL);
  it.github = "AdguardTeam/AdGuardHome";
  if (!json_get(s, "running")) service_because(&it, "unknown", "answer_unusable", NULL);
  else if (!on(s, "running")) service_because(&it, "down", "not_running", NULL);
  else if (!on(s, "protection_enabled")) {
    char detail[60] = "";
    double paused = json_num(s, "protection_disabled_duration", 0);
    if (paused > 0) snprintf(detail, sizeof detail, "for another %.0f minutes", paused / 60000 + 0.5);
    service_because(&it, "degraded", "protection_off", detail);
  }
  service_put(&it);
  return service_send(0);
}

static int32_t service_sensors(void) {
  int32_t status;
  JValue *s = get("/stats", &status);
  if (!s) return service_unreadable("sensors", status);
  double total = json_num(s, "num_dns_queries", 0), blocked = json_num(s, "num_blocked_filtering", 0);
  service_begin_at("sensors", service_browser(address));
  service_number("adguard_home:queries", SERVER, "DNS queries in the time of the statistics",
                 "DNS-Anfragen im Zeitraum der Statistik", json_get(s, "num_dns_queries") != NULL, total, NULL, NULL);
  service_number("adguard_home:blocked", SERVER, "Share of blocked queries", "Anteil geblockter Anfragen", total > 0,
                 total > 0 ? 100 * blocked / total : 0, "%", NULL);
  service_number("adguard_home:answer_time", SERVER, "Average time of an answer", "Mittlere Antwortzeit",
                 json_get(s, "avg_processing_time") != NULL, json_num(s, "avg_processing_time", 0) * 1000, "ms", NULL);
  return service_send(0);
}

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
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return problem("not_set_up", 0, "The address of AdGuard Home is missing in the settings of the package.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;

  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "system.info")) return system_info();
  if (!strcmp(tool, "stats.get")) return stats_get();
  if (!strcmp(tool, "querylog.list")) return querylog_list(in);
  if (!strcmp(tool, "domains.check")) return domains_check(in);
  if (!strcmp(tool, "filters.list")) return filters_list();
  if (!strcmp(tool, "clients.list")) return clients_list();
  if (!strcmp(tool, "rewrites.list")) return rewrites_list();
  if (!strcmp(tool, "service.items")) return service_items();
  if (!strcmp(tool, "service.sensors")) return service_sensors();
  if (!strcmp(tool, "discovery.findings")) return discovery_findings();
  return fail("Unknown tool.");
}
