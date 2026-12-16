/*
 * The adguard_home package of CustosHome: reads AdGuard Home in the home network through its local HTTP API
 * (/control/…), never through a cloud. State, statistics, query log, filter lists, clients and rewrites; every tool
 * is kind "read" and only sends GET.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"stats.get","input":{...},"preview":false,
 *    "settings":{"address":"http://192.168.1.2:3000","username":"…","password":"…"}}
 * and gets plain text through `result`. User name and password go as HTTP Basic sign-in; without them the package
 * asks without a sign-in (AdGuard Home without users).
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
IMPORT("log") int32_t basis_log(int32_t level, const char *text, int32_t len);

/* The result may hold at most 64,000 characters; keep room for the closing line. */
#define RESULT_MAX 60000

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

static int32_t finish(Text *t) {
  if (t->cut) {
    static const char more[] = "\n… (shortened)";
    t->cut = 0;
    t->len = t->len > RESULT_MAX - sizeof more ? RESULT_MAX - sizeof more : t->len;
    put(t, more, sizeof more - 1);
  }
  basis_result(t->s ? t->s : "", (int32_t)t->len);
  return 0;
}

static int32_t say(const char *message) {
  Text t = {0};
  add(&t, "%s", message);
  return finish(&t);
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
    return say("AdGuard Home does not accept the user name or password (401). Check them under Settings of the "
               "package.");
  if (status == 404) return say("This AdGuard Home does not know this (404). An update of AdGuard Home may help.");
  if (status == -2)
    return say("The certificate of AdGuard Home changed. Check and trust it again under Settings of the package.");
  if (status == -100) return say("AdGuard Home sent an answer that is not JSON. Is the address right?");
  if (status < 0) return say("AdGuard Home cannot be reached at the address in the settings.");
  char m[80];
  snprintf(m, sizeof m, "AdGuard Home answered %d.", (int)status);
  return say(m);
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

static int count(const JValue *array) {
  int n = 0;
  for (JValue *v = array && array->type == J_ARRAY ? array->child : NULL; v; v = v->next) n++;
  return n;
}

/* ---- Names of clients: persistent clients by their ids, runtime clients by IP ---- */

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

static const char *name_of(const char *ip) {
  for (int i = 0; i < names_len; i++)
    if (!strcmp(names[i].id, ip)) return names[i].name;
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

/* What AdGuard Home did with a query, in words; the rules follow after. */
static const char *reason_text(const char *reason) {
  static const struct {
    const char *key, *text;
  } R[] = {
      {"NotFilteredNotFound", "answered"},
      {"NotFilteredWhiteList", "allowed"},
      {"NotFilteredError", "error while checking"},
      {"FilteredBlackList", "blocked"},
      {"FilteredSafeBrowsing", "blocked by safe browsing"},
      {"FilteredParental", "blocked by parental control"},
      {"FilteredInvalid", "blocked as invalid"},
      {"FilteredSafeSearch", "changed by safe search"},
      {"FilteredBlockedService", "blocked as service"},
      {"Rewrite", "rewritten"},
      {"RewriteEtcHosts", "rewritten by hosts file"},
      {"RewriteRule", "rewritten"},
  };
  for (size_t i = 0; i < sizeof R / sizeof R[0]; i++)
    if (!strcmp(R[i].key, reason)) return R[i].text;
  return reason;
}

/* ---- Tools ---- */

static int32_t system_info(void) {
  int32_t status;
  JValue *s = get("/status", &status);
  if (!s) return explain(status);
  Text t = {0};
  add(&t, "AdGuard Home %s, %s, protection %s", json_str(s, "version", "?"),
      on(s, "running") ? "running" : "not running", on_off(on(s, "protection_enabled")));
  double paused = json_num(s, "protection_disabled_duration", 0);
  if (!on(s, "protection_enabled") && paused > 0)
    add(&t, " (paused for another %.0f minutes)", paused / 60000 + 0.5);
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
  double start = json_num(s, "start_time", 0);
  if (start > 0) {
    time_t sec = (time_t)(start / 1000);
    struct tm tm;
    gmtime_r(&sec, &tm);
    add(&t, "Running since %04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    struct timespec now;
    if (clock_gettime(CLOCK_REALTIME, &now) == 0 && now.tv_sec > sec)
      add(&t, " (%lld days)", (long long)((now.tv_sec - sec) / 86400));
    add(&t, ".\n");
  }
  filtering = get("/filtering/status", &status);
  if (filtering) {
    JValue *lists = json_get(filtering, "filters");
    int all = 0, active = 0;
    double rules = 0;
    for (JValue *l = lists && lists->type == J_ARRAY ? lists->child : NULL; l; l = l->next) {
      all++;
      if (on(l, "enabled")) {
        active++;
        rules += json_num(l, "rules_count", 0);
      }
    }
    add(&t, "Filtering %s: %d of %d blocklists on, ", on_off(on(filtering, "enabled")), active, all);
    count_text(&t, rules);
    add(&t, " rules, %d own rules.\n", count(json_get(filtering, "user_rules")));
  }
  JValue *sb = get("/safebrowsing/status", &status);
  JValue *pc = get("/parental/status", &status);
  JValue *ss = get("/safesearch/status", &status);
  add(&t, "Safe browsing %s, parental control %s, safe search %s.\n", sb ? on_off(on(sb, "enabled")) : "?",
      pc ? on_off(on(pc, "enabled")) : "?", ss ? on_off(on(ss, "enabled")) : "?");
  return finish(&t);
}

/* One list of the statistics: [{"example.org": 12}, …] */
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

static int32_t stats_get(void) {
  int32_t status;
  JValue *s = get("/stats", &status);
  if (!s) return explain(status);
  load_names();
  Text t = {0};
  int units = count(json_get(s, "dns_queries"));
  if (!strcmp(json_str(s, "time_units", "hours"), "days")) add(&t, "Last %d days: ", units ? units : 1);
  else add(&t, "Last 24 hours: ");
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
  add(&t, ". Average answer time %.0f ms.\n", json_num(s, "avg_processing_time", 0) * 1000);
  top_text(&t, "Most asked domains", json_get(s, "top_queried_domains"), 0, 0);
  top_text(&t, "Most blocked domains", json_get(s, "top_blocked_domains"), 0, 0);
  top_text(&t, "Most active clients", json_get(s, "top_clients"), 1, 0);
  top_text(&t, "Answers per upstream", json_get(s, "top_upstreams_responses"), 0, 0);
  top_text(&t, "Average time per upstream", json_get(s, "top_upstreams_avg_time"), 0, 1);
  return finish(&t);
}

static int32_t querylog_list(const JValue *input) {
  int limit = (int)json_num(input, "limit", 30);
  if (limit < 1) limit = 1;
  if (limit > 200) limit = 200;
  const char *search = json_str(input, "search", "");
  const char *which = json_str(input, "status", "all");
  const char *status_param = !strcmp(which, "blocked")       ? "blocked"
                             : !strcmp(which, "allowlisted") ? "whitelisted"
                             : !strcmp(which, "rewritten")   ? "rewritten"
                                                             : "all";
  Text path = {0};
  add(&path, "/querylog?limit=%d&response_status=%s", limit, status_param);
  if (*search) {
    if (strlen(search) > 120) return say("The search is too long.");
    add(&path, "&search=");
    query_part(&path, search);
  }
  int32_t status;
  JValue *log = get(path.s, &status);
  if (!log) return explain(status);
  filtering = get("/filtering/status", &status);
  JValue *data = json_get(log, "data");
  int n = count(data);
  Text t = {0};
  if (!n) {
    add(&t, *search || strcmp(status_param, "all") ? "No query fits." : "The query log is empty.");
    return finish(&t);
  }
  add(&t, "%d %s, newest first:\n", n, n == 1 ? "query" : "queries");
  for (JValue *q = data->child; q; q = q->next) {
    add(&t, "- ");
    time_text(&t, json_str(q, "time", NULL));
    const char *ip = json_str(q, "client", "?");
    const char *name = json_str(json_get(q, "client_info"), "name", "");
    if (*name) add(&t, " %s (%s)", name, ip);
    else add(&t, " %s", ip);
    JValue *question = json_get(q, "question");
    add(&t, " asked %s (%s): %s", json_str(question, "unicode_name", json_str(question, "name", "?")),
        json_str(question, "type", "?"), reason_text(json_str(q, "reason", "?")));
    const char *service = json_str(q, "service_name", "");
    if (*service) add(&t, " %s", service);
    rules_text(&t, json_get(q, "rules"));
    if (on(q, "cached")) add(&t, ", from cache");
    const char *elapsed = json_str(q, "elapsedMs", "");
    if (*elapsed) add(&t, ", %.0f ms", atof(elapsed));
    add(&t, "\n");
  }
  return finish(&t);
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
  if (!valid_domain(domain)) return say("Give a domain name such as example.org.");
  if (client && *client && !valid_client(client)) return say("Give the client as an IP address or ClientID.");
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
  return finish(&t);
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

static int32_t filters_list(void) {
  int32_t status;
  filtering = get("/filtering/status", &status);
  if (!filtering) return explain(status);
  Text t = {0};
  double interval = json_num(filtering, "interval", 0);
  add(&t, "Filtering %s", on_off(on(filtering, "enabled")));
  if (interval > 0) add(&t, ", lists updated every %.0f hours.\n", interval);
  else add(&t, ", lists are not updated by themselves.\n");
  lists_text(&t, "Blocklists", json_get(filtering, "filters"));
  lists_text(&t, "Allowlists", json_get(filtering, "whitelist_filters"));
  JValue *rules = json_get(filtering, "user_rules");
  int n = 0;
  for (JValue *r = rules && rules->type == J_ARRAY ? rules->child : NULL; r; r = r->next)
    if (r->type == J_STRING && *r->string && r->string[0] != '!' && r->string[0] != '#') n++;
  add(&t, "Own rules (%d):\n", n);
  for (JValue *r = rules && rules->type == J_ARRAY ? rules->child : NULL; r; r = r->next)
    if (r->type == J_STRING && *r->string && r->string[0] != '!' && r->string[0] != '#')
      add(&t, "- %s\n", r->string);
  /* Blocked services: /blocked_services/get since v0.107.37, before that /blocked_services/list. */
  JValue *services = get("/blocked_services/get", &status);
  JValue *ids = services ? json_get(services, "ids") : NULL;
  if (!services) {
    services = get("/blocked_services/list", &status);
    ids = services;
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
  return finish(&t);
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
  JValue *persistent = json_get(c, "clients");
  int n = count(persistent);
  add(&t, "%d %s set up:\n", n, n == 1 ? "client" : "clients");
  for (JValue *p = n ? persistent->child : NULL; p; p = p->next) {
    add(&t, "- %s: ", json_str(p, "name", "?"));
    strings_text(&t, json_get(p, "ids"));
    if (count(json_get(p, "tags"))) {
      add(&t, "; tags ");
      strings_text(&t, json_get(p, "tags"));
    }
    if (on(p, "use_global_settings")) add(&t, "; global settings");
    else
      add(&t, "; own settings: filtering %s, safe browsing %s, parental control %s",
          on_off(on(p, "filtering_enabled")), on_off(on(p, "safebrowsing_enabled")),
          on_off(on(p, "parental_enabled")));
    if (!on(p, "use_global_blocked_services") && count(json_get(p, "blocked_services"))) {
      add(&t, "; blocks ");
      strings_text(&t, json_get(p, "blocked_services"));
    }
    if (count(json_get(p, "upstreams"))) add(&t, "; own upstreams");
    if (on(p, "ignore_querylog")) add(&t, "; not in the query log");
    add(&t, "\n");
  }
  JValue *runtime = json_get(c, "auto_clients");
  int r = count(runtime);
  if (r) {
    add(&t, "%d more seen by AdGuard Home:\n", r);
    int shown = 0;
    for (JValue *a = runtime->child; a && shown < 200; a = a->next, shown++) {
      const char *name = json_str(a, "name", "");
      add(&t, "- %s", json_str(a, "ip", "?"));
      if (*name) add(&t, " %s", name);
      const char *source = json_str(a, "source", "");
      if (*source) add(&t, " (from %s)", source);
      add(&t, "\n");
    }
    if (r > shown) add(&t, "… and %d more\n", r - shown);
  }
  return finish(&t);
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
    const char *v = id->type == J_STRING ? id->string : "";
    int dots = 0, ok = *v != 0;
    for (const char *c = v; *c && ok; c++) {
      if (*c == '.') dots++;
      else if (*c < '0' || *c > '9') ok = 0;
    }
    if (ok && dots == 3) return v;
  }
  return NULL;
}

static void mac_finding(Text *f, int *n, const char *mac, const char *ip, const char *source) {
  if (!is_mac(mac) || *n >= 300) return;
  add(f, "%s{\"type\":\"mac\",\"value\":", (*n)++ ? "," : "");
  jstr(f, mac);
  if (ip && *ip) {
    add(f, ",\"host\":");
    jstr(f, ip);
  }
  add(f, ",\"source\":");
  jstr(f, source);
  add(f, "}");
}

/* MAC and IP addresses AdGuard Home knows, as findings for CustosHome's page "Found" (ADR 0002): the leases of its
 * DHCP server, if it serves one, and persistent clients set up with a MAC address. Only hints. */
static int32_t discovery_findings(void) {
  int32_t status;
  Text f = {0};
  int n = 0, leases = 0, clients = 0;
  JValue *dhcp = get("/dhcp/status", &status);
  const char *lists[] = {"leases", "static_leases"};
  for (int l = 0; dhcp && l < 2; l++) {
    JValue *list = json_get(dhcp, lists[l]);
    for (JValue *x = list && list->type == J_ARRAY ? list->child : NULL; x; x = x->next) {
      char source[200];
      snprintf(source, sizeof source, "AdGuard Home DHCP %s", json_str(x, "hostname", json_str(x, "ip", "")));
      int before = n;
      mac_finding(&f, &n, json_str(x, "mac", NULL), json_str(x, "ip", NULL), source);
      leases += n > before;
    }
  }
  JValue *c = get("/clients", &status);
  if (!c && !dhcp) return explain(status);
  JValue *persistent = c ? json_get(c, "clients") : NULL;
  for (JValue *p = persistent && persistent->type == J_ARRAY ? persistent->child : NULL; p; p = p->next) {
    JValue *ids = json_get(p, "ids");
    const char *ip = ipv4_of(ids);
    char source[200];
    snprintf(source, sizeof source, "AdGuard Home client %s", json_str(p, "name", "?"));
    for (JValue *id = ids && ids->type == J_ARRAY ? ids->child : NULL; id; id = id->next) {
      int before = n;
      mac_finding(&f, &n, id->type == J_STRING ? id->string : NULL, ip, source);
      clients += n > before;
    }
  }
  int dhcp_on = dhcp && on(dhcp, "enabled");
  Text t = {0};
  add(&t, "{\"text\":\"%d MAC %s: %d from DHCP leases, %d from clients set up.", n,
      n == 1 ? "address" : "addresses", leases, clients);
  // Without its own DHCP server AdGuard Home sees only IP addresses, and MAC addresses only of clients set up with one.
  if (!n)
    add(&t, " AdGuard Home knows MAC addresses only %s and from clients set up with a MAC address; "
            "the router (Omada, FRITZ!Box) gives them for every device.",
        dhcp_on ? "from its DHCP leases" : "when it serves DHCP itself, which it does not here,");
  add(&t, "\",\"data\":{\"findings\":[%s]}}", f.cut || !f.s ? "" : f.s);
  basis_result(t.s, (int32_t)t.len);
  return 0;
}

static int32_t rewrites_list(void) {
  int32_t status;
  JValue *list = get("/rewrite/list", &status);
  if (!list || list->type != J_ARRAY) return explain(status ? status : -100);
  int n = count(list);
  Text t = {0};
  if (!n) return say("No DNS rewrites.");
  add(&t, "%d DNS %s:\n", n, n == 1 ? "rewrite" : "rewrites");
  for (JValue *r = list->child; r; r = r->next) {
    add(&t, "- %s → %s", json_str(r, "domain", "?"), json_str(r, "answer", "?"));
    if (json_get(r, "enabled") && !on(r, "enabled")) add(&t, " (off)");
    add(&t, "\n");
  }
  return finish(&t);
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
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of AdGuard Home is missing in the settings of the package.");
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
  if (!strcmp(tool, "discovery.findings")) return discovery_findings();
  return fail("Unknown tool.");
}
