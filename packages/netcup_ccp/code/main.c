/*
 * The netcup_ccp package of CustosHome: reads your own netcup-ccp panel (github.com/motom001/netcup-ccp) in the home
 * network, with its read token (READ_TOKEN there). The panel talks to netcup's official APIs; this package only
 * asks the panel, never netcup itself, so netcup's keys stay in the panel. Every tool is kind "read".
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"dns.records","input":{"domain":"example.org"},"preview":false,
 *    "settings":{"address":"http://192.168.1.20:8080","read_token":"…"}}
 * and gets {"text": "…", "data": {…}} through `result`: the same content for the assistant and as data.
 *
 * Paths of the panel (all GET, the only ones its read token may use):
 *   /api/netcup-accounts, /api/container, /api/dns/<account>, /api/dns/<account>/<domain>[/status|/mail],
 *   /api/servers/<account>, /api/sites/<account>
 */
#include <ctype.h>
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

/* A number as JSON: whole numbers without decimals, others with up to 3 digits. */
static void jnum(Text *t, double v) {
  if (!isfinite(v)) put(t, "null", 4);
  else if (v == floor(v) && fabs(v) < 1e15) add(t, "%.0f", v);
  else add(t, "%.3g", v);
}

/* A JSON string or null. */
static void jstr_or_null(Text *t, const char *s) {
  if (s) jstr(t, s);
  else put(t, "null", 4);
}

/* A JSON array of the strings of an array value. */
static void jstrings(Text *t, const JValue *array) {
  put(t, "[", 1);
  int first = 1;
  for (const JValue *v = array ? array->child : NULL; v; v = v->next) {
    if (v->type != J_STRING) continue;
    if (!first) put(t, ",", 1);
    jstr(t, v->string);
    first = 0;
  }
  put(t, "]", 1);
}

/* Sends {"text": text, "data": data}. failed: the tool could not do its job, the text says why
 * ("failed": true, ABI of @basis-app/packages). */
static int32_t send_answer(Text *text, Text *data, int failed) {
  if (text->cut) {
    static const char more[] = "\n… (shortened: name an account, a domain, a type or a host)";
    text->cut = 0;
    text->max = PART_MAX + sizeof more;
    put(text, more, sizeof more - 1);
  }
  Text escaped = {.max = 2 * PART_MAX};
  jstr(&escaped, text->s ? text->s : "");
  if (escaped.cut || !escaped.s) return 1;
  int whole = data->s && !data->cut;
  size_t need = escaped.len + (whole ? data->len : 4) + 48;
  char *s = malloc(need);
  if (!s) return 1;
  int n = snprintf(s, need, "{\"text\":%s,\"data\":%s%s}", escaped.s, whole ? data->s : "null",
                   failed ? ",\"failed\":true" : "");
  basis_result(s, n);
  return 0;
}

static int32_t answer(Text *text, Text *data) { return send_answer(text, data, 0); }

/* Why the tool could not do its job, marked as failed. */
static int32_t say(const char *message) {
  Text t = {0}, d = {0};
  add(&t, "%s", message);
  put(&d, "null", 4);
  return send_answer(&t, &d, 1);
}

static int32_t fail(const char *message) {
  basis_log(2, message, (int32_t)strlen(message));
  return 1;
}

/* ---- The panel's API ---- */

static const char *address;
static const char *read_token;

/* The error key of an answer such as {"error":"error.rateLimited"}, or NULL. */
static char last_error[64];

/* GET <address><path> with the read token; the parsed answer, or NULL with *status set. */
static JValue *get(const char *path, int32_t *status) {
  Text request = {0}, url = {0}, bearer = {0};
  add(&url, "%s%s", address, path);
  add(&bearer, "Bearer %s", read_token);
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"method\":\"GET\",\"headers\":{\"Accept\":\"application/json\",\"Authorization\":");
  jstr(&request, bearer.s);
  add(&request, "}}");
  last_error[0] = 0;
  *status = basis_net(request.s, (int32_t)request.len, NULL, 0);
  int32_t len = *status >= 0 ? basis_answer_length() : 0;
  char *body = malloc((size_t)len + 1);
  if (!body) return NULL;
  size_t got = len > 0 ? (size_t)basis_answer_read(body, len) : 0;
  body[got] = 0;
  JValue *parsed = json_parse(body, got);
  if (*status == 200) return parsed;
  if (parsed) snprintf(last_error, sizeof last_error, "%s", json_str(parsed, "error", ""));
  return NULL;
}

static int32_t explain(int32_t status) {
  if (status == 401)
    return say("The panel does not accept the read token (401). It must be the READ_TOKEN of netcup-ccp; check it "
               "under Settings of the package.");
  if (status == 403)
    return say("The panel refuses this with the read token (403). netcup-ccp needs a version with READ_TOKEN.");
  if (status == 404) return say("The panel does not know this (404).");
  if (status == 429 || !strcmp(last_error, "error.rateLimited"))
    return say("netcup's request limit is reached for this customer account; the panel waits a minute. Ask again "
               "later.");
  if (status == 502 || !strcmp(last_error, "error.netcup"))
    return say("The panel could not get an answer from netcup (502). Ask again later.");
  if (status == -2) return say("The address of the panel is not confirmed for this package.");
  if (status < 0) return say("The panel cannot be reached at the address in the settings.");
  char m[80];
  snprintf(m, sizeof m, "The panel answered %d.", (int)status);
  return say(m);
}

/* Appends s to t with every byte outside [A-Za-z0-9._~-] percent-encoded (an account id or domain in a path). */
static void path_part(Text *t, const char *s) {
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    if (isalnum(*p) || *p == '.' || *p == '_' || *p == '~' || *p == '-') put(t, (const char *)p, 1);
    else add(t, "%%%02X", *p);
  }
}

static int same(const char *a, const char *b) { return a && b && strcasecmp(a, b) == 0; }

/* Whether needle is part of hay, case ignored. */
static int contains(const char *hay, const char *needle) {
  if (!needle || !*needle) return 1;
  if (!hay) return 0;
  size_t n = strlen(needle);
  for (const char *p = hay; *p; p++)
    if (strncasecmp(p, needle, n) == 0) return 1;
  return 0;
}

static size_t count(const JValue *array) {
  size_t n = 0;
  for (const JValue *v = array ? array->child : NULL; v; v = v->next) n++;
  return n;
}

/* ---- Customer accounts ---- */

static JValue *accounts;

static int32_t load_accounts(void) {
  int32_t status;
  accounts = get("/api/netcup-accounts", &status);
  if (!accounts || accounts->type != J_ARRAY) return status == 200 ? 0 : status;
  return 200;
}

/* The account the input names by id or name; NULL when it names none (then all are meant). *bad when unknown. */
static const JValue *chosen_account(const JValue *in, int *bad) {
  *bad = 0;
  const char *want = json_str(in, "account", NULL);
  if (!want || !*want) return NULL;
  for (const JValue *a = accounts->child; a; a = a->next)
    if (same(json_str(a, "id", NULL), want) || same(json_str(a, "name", NULL), want)) return a;
  for (const JValue *a = accounts->child; a; a = a->next)
    if (contains(json_str(a, "name", NULL), want)) return a;
  *bad = 1;
  return NULL;
}

static const char *SOURCES[][2] = {{"env", "from the environment"}, {"stored", "set up in the panel"},
                                   {"demo", "demo data"}};

static const char *source_text(const char *source) {
  for (size_t i = 0; i < sizeof SOURCES / sizeof *SOURCES; i++)
    if (same(SOURCES[i][0], source)) return SOURCES[i][1];
  return source;
}

static int32_t accounts_list(void) {
  int32_t status = load_accounts();
  if (status != 200) return explain(status);
  Text t = {0}, d = {0};
  size_t n = count(accounts);
  if (!n) return say("The panel has no customer account yet.");
  add(&t, "%zu customer account%s:\n", n, n == 1 ? "" : "s");
  add(&d, "{\"accounts\":[");
  for (const JValue *a = accounts->child; a; a = a->next) {
    size_t domains = count(json_get(a, "fixedDomains")) + count(json_get(a, "domains"));
    int rest = json_get(a, "restApiKey") && json_get(a, "restApiKey")->type == J_STRING;
    int legacy = json_get(a, "apiKey") && json_get(a, "apiKey")->type == J_STRING;
    int scp = json_true(a, "scp");
    const char *number = json_str(a, "customerNumber", "");
    add(&t, "- %s (id %s", json_str(a, "name", "?"), json_str(a, "id", "?"));
    if (*number) add(&t, ", customer number %s", number);
    add(&t, ", %s): ", source_text(json_str(a, "source", "")));
    add(&t, "%s%s%s", rest ? "REST API" : "", rest && legacy ? " and " : "", legacy ? "legacy API" : "");
    if (!rest && !legacy) add(&t, "no API key");
    add(&t, ", servers %s", scp ? "connected" : "not connected");
    if (domains) add(&t, ", %zu domain%s named in the panel", domains, domains == 1 ? "" : "s");
    add(&t, "\n");
    add(&d, "%s{\"id\":", a == accounts->child ? "" : ",");
    jstr(&d, json_str(a, "id", ""));
    add(&d, ",\"name\":");
    jstr(&d, json_str(a, "name", ""));
    add(&d, ",\"customer_number\":");
    jstr_or_null(&d, *number ? number : NULL);
    add(&d, ",\"source\":");
    jstr(&d, json_str(a, "source", ""));
    add(&d, ",\"rest_api\":%s,\"legacy_api\":%s,\"servers_connected\":%s}", rest ? "true" : "false",
        legacy ? "true" : "false", scp ? "true" : "false");
  }
  add(&d, "]}");
  return answer(&t, &d);
}

/* The domains of one account; NULL with *status on an error. */
static JValue *domains_of(const JValue *account, int32_t *status) {
  Text path = {0};
  add(&path, "/api/dns/");
  path_part(&path, json_str(account, "id", ""));
  JValue *answer = get(path.s, status);
  JValue *domains = answer ? json_get(answer, "domains") : NULL;
  return domains && domains->type == J_ARRAY ? domains : NULL;
}

static int32_t domains_list(const JValue *in) {
  int32_t status = load_accounts();
  if (status != 200) return explain(status);
  int bad;
  const JValue *only = chosen_account(in, &bad);
  if (bad) return say("No customer account with that id or name. accounts.list shows them.");
  Text t = {0}, d = {0};
  add(&d, "{\"accounts\":[");
  size_t total = 0;
  int first = 1;
  for (const JValue *a = accounts->child; a; a = a->next) {
    if (only && a != only) continue;
    JValue *domains = domains_of(a, &status);
    add(&t, "%s (%s): ", json_str(a, "name", "?"), json_str(a, "id", "?"));
    add(&d, "%s{\"id\":", first ? "" : ",");
    first = 0;
    jstr(&d, json_str(a, "id", ""));
    add(&d, ",\"domains\":");
    if (!domains) {
      add(&t, "domains cannot be read (the panel answered %d)\n", (int)status);
      add(&d, "null}");
      continue;
    }
    size_t n = count(domains);
    total += n;
    if (!n) add(&t, "no domains\n");
    else {
      add(&t, "%zu domain%s\n", n, n == 1 ? "" : "s");
      for (const JValue *v = domains->child; v; v = v->next)
        if (v->type == J_STRING) add(&t, "- %s\n", v->string);
    }
    jstrings(&d, domains);
    add(&d, "}");
  }
  add(&d, "],\"total\":%zu}", total);
  return answer(&t, &d);
}

/* ---- DNS ---- */

/* A domain name as the panel takes it: letters, digits, dots and hyphens, at most 253 characters. */
static int domain_ok(const char *s) {
  size_t n = s ? strlen(s) : 0;
  if (n < 3 || n > 253 || !strchr(s, '.')) return 0;
  for (const char *p = s; *p; p++)
    if (!isalnum((unsigned char)*p) && *p != '.' && *p != '-') return 0;
  return 1;
}

/* Finds the account holding a domain (the named one, or the first that lists it). */
static const JValue *account_of(const JValue *in, const char *domain, int32_t *status, const char **why) {
  *why = NULL;
  *status = load_accounts();
  if (*status != 200) return NULL;
  int bad;
  const JValue *only = chosen_account(in, &bad);
  if (bad) {
    *why = "No customer account with that id or name. accounts.list shows them.";
    return NULL;
  }
  for (const JValue *a = accounts->child; a; a = a->next) {
    if (only && a != only) continue;
    int32_t s;
    JValue *domains = domains_of(a, &s);
    for (const JValue *v = domains ? domains->child : NULL; v; v = v->next)
      if (v->type == J_STRING && same(v->string, domain)) return a;
  }
  *why = only ? "That customer account has no such domain. domains.list shows the domains."
              : "No customer account has that domain. domains.list shows the domains.";
  return NULL;
}

/* GET /api/dns/<account>/<domain><suffix> for the domain of the input; NULL after an answer was sent. */
static JValue *zone_call(const JValue *in, const char *suffix, const JValue **account, char *domain, int32_t *sent) {
  const char *given = json_str(in, "domain", "");
  size_t n = strlen(given);
  if (n > 253) n = 253;
  for (size_t i = 0; i < n; i++) domain[i] = (char)tolower((unsigned char)given[i]);
  domain[n] = 0;
  while (n && domain[n - 1] == '.') domain[--n] = 0;
  if (!domain_ok(domain)) {
    *sent = say("That is not a domain name such as example.org.");
    return NULL;
  }
  int32_t status;
  const char *why;
  *account = account_of(in, domain, &status, &why);
  if (!*account) {
    *sent = why ? say(why) : explain(status);
    return NULL;
  }
  Text path = {0};
  add(&path, "/api/dns/");
  path_part(&path, json_str(*account, "id", ""));
  add(&path, "/");
  path_part(&path, domain);
  add(&path, "%s", suffix);
  JValue *answer = get(path.s, &status);
  if (!answer) {
    *sent = status == 400 && !strcmp(last_error, "error.keys")
                ? say("The customer account has no API key that can read this domain's DNS.")
                : explain(status);
    return NULL;
  }
  return answer;
}

static const char *api_text(const char *api) {
  if (same(api, "rest")) return "REST API (CloudDNS)";
  if (same(api, "ccp")) return "legacy CCP API";
  if (same(api, "demo")) return "demo data";
  return "netcup";
}

static int32_t dns_records(const JValue *in) {
  const JValue *account;
  char domain[256];
  int32_t sent = 0;
  JValue *zone_answer = zone_call(in, "", &account, domain, &sent);
  if (!zone_answer) return sent;
  const JValue *zone = json_get(zone_answer, "zone");
  const JValue *records = json_get(zone_answer, "records");
  const char *type = json_str(in, "type", NULL);
  const char *host = json_str(in, "host", NULL);
  const char *ttl = json_str(zone, "ttl", "");
  Text t = {0}, d = {0};
  add(&t, "%s (account %s), from the %s: TTL %s s, serial %s, DNSSEC %s.\n", domain, json_str(account, "name", "?"),
      api_text(json_str(zone, "api", "")), *ttl ? ttl : "?", json_str(zone, "serial", "?"),
      json_true(zone, "dnssec") ? "on" : "off");
  add(&d, "{\"domain\":");
  jstr(&d, domain);
  add(&d, ",\"account\":");
  jstr(&d, json_str(account, "id", ""));
  add(&d, ",\"api\":");
  jstr(&d, json_str(zone, "api", ""));
  add(&d, ",\"ttl\":");
  jstr(&d, ttl);
  add(&d, ",\"serial\":");
  jstr(&d, json_str(zone, "serial", ""));
  add(&d, ",\"dnssec\":%s,\"records\":[", json_true(zone, "dnssec") ? "true" : "false");
  size_t shown = 0, all = 0;
  for (const JValue *r = records ? records->child : NULL; r; r = r->next) {
    all++;
    const char *h = json_str(r, "hostname", "@");
    if (type && *type && !same(json_str(r, "type", ""), type)) continue;
    if (host && *host && !same(h, host)) continue;
    const char *prio = json_str(r, "priority", "");
    const char *rttl = json_str(r, "ttl", "");
    const char *state = json_str(r, "state", "");
    add(&t, "- %s %s ", h, json_str(r, "type", "?"));
    if (*prio && strcmp(prio, "0")) add(&t, "%s ", prio);
    add(&t, "%s", json_str(r, "destination", ""));
    if (*rttl) add(&t, " (TTL %s s)", rttl);
    if (*state && !same(state, "yes") && !same(state, "active")) add(&t, " [%s]", state);
    add(&t, "\n");
    add(&d, "%s{\"host\":", shown ? "," : "");
    jstr(&d, h);
    add(&d, ",\"type\":");
    jstr(&d, json_str(r, "type", ""));
    add(&d, ",\"priority\":");
    jstr_or_null(&d, *prio ? prio : NULL);
    add(&d, ",\"value\":");
    jstr(&d, json_str(r, "destination", ""));
    add(&d, ",\"ttl\":");
    jstr_or_null(&d, *rttl ? rttl : NULL);
    add(&d, ",\"state\":");
    jstr(&d, state);
    add(&d, "}");
    shown++;
  }
  add(&d, "]}");
  if (!shown) add(&t, all ? "No record fits.\n" : "The zone has no records.\n");
  else if (shown < all) add(&t, "(%zu of %zu records)\n", shown, all);
  return answer(&t, &d);
}

static const char *STAGES[][2] = {{"queued", "queued at netcup"},
                                  {"saved", "saved at netcup, not on its name servers yet"},
                                  {"nameservers", "on netcup's name servers, not seen worldwide yet"},
                                  {"global", "seen worldwide"}};

static const char *stage_text(const char *stage) {
  for (size_t i = 0; i < sizeof STAGES / sizeof *STAGES; i++)
    if (same(STAGES[i][0], stage)) return STAGES[i][1];
  return stage;
}

static int32_t dns_status(const JValue *in) {
  const JValue *account;
  char domain[256];
  int32_t sent = 0;
  JValue *status = zone_call(in, "/status", &account, domain, &sent);
  if (!status) return sent;
  const JValue *sets = json_get(status, "sets");
  const char *changed_at = json_str(status, "changedAt", NULL);
  const char *latest = json_str(status, "latestEverywhere", NULL);
  size_t stages[4] = {0}, unchecked = 0;
  for (const JValue *s = sets ? sets->child : NULL; s; s = s->next) {
    if (json_get(s, "checked") && !json_true(s, "checked")) {
      unchecked++;
      continue;
    }
    for (size_t i = 0; i < 4; i++)
      if (same(json_str(s, "stage", ""), STAGES[i][0])) stages[i]++;
  }
  Text t = {0}, d = {0};
  add(&t, "Publication of %s, checked %s: %zu record set%s seen worldwide", domain, json_str(status, "checkedAt", "?"),
      stages[3], stages[3] == 1 ? "" : "s");
  if (stages[2]) add(&t, ", %zu only on netcup's name servers", stages[2]);
  if (stages[1]) add(&t, ", %zu saved at netcup but not on its name servers", stages[1]);
  if (stages[0]) add(&t, ", %zu queued", stages[0]);
  if (unchecked) add(&t, ", %zu of a type not checked", unchecked);
  add(&t, ".\n");
  if (changed_at) add(&t, "Last change from the panel: %s; in every cache at the latest %s.\n", changed_at,
                      latest ? latest : "?");
  add(&t, "Name servers:");
  for (const JValue *n = json_get(status, "nameservers") ? json_get(status, "nameservers")->child : NULL; n;
       n = n->next) {
    const JValue *serial = json_get(n, "serial");
    add(&t, " %s (serial ", json_str(n, "name", "?"));
    if (serial && serial->type == J_NUMBER) add(&t, "%.0f)", serial->number);
    else add(&t, "no answer)");
  }
  add(&t, "; netcup's serial %s.\n", json_str(status, "serial", "?"));
  add(&d, "{\"domain\":");
  jstr(&d, domain);
  add(&d, ",\"checked_at\":");
  jstr(&d, json_str(status, "checkedAt", ""));
  add(&d, ",\"changed_at\":");
  jstr_or_null(&d, changed_at);
  add(&d, ",\"latest_everywhere\":");
  jstr_or_null(&d, latest);
  add(&d, ",\"sets\":[");
  int first = 1;
  for (const JValue *s = sets ? sets->child : NULL; s; s = s->next) {
    int checked = !json_get(s, "checked") || json_true(s, "checked");
    const char *stage = json_str(s, "stage", "");
    /* The text names the sets not seen worldwide yet and those of the last change; the data holds all. */
    if (checked && (!same(stage, "global") || json_true(s, "changed"))) {
      add(&t, "- %s %s: %s%s\n", json_str(s, "hostname", "@"), json_str(s, "type", "?"), stage_text(stage),
          json_true(s, "changed") ? " (changed last)" : "");
    }
    add(&d, "%s{\"host\":", first ? "" : ",");
    first = 0;
    jstr(&d, json_str(s, "hostname", ""));
    add(&d, ",\"type\":");
    jstr(&d, json_str(s, "type", ""));
    add(&d, ",\"expected\":");
    jstrings(&d, json_get(s, "expected"));
    add(&d, ",\"stage\":");
    jstr_or_null(&d, checked ? stage : NULL);
    add(&d, ",\"changed\":%s}", json_true(s, "changed") ? "true" : "false");
  }
  add(&d, "]}");
  return answer(&t, &d);
}

static const char *CHECKS[][2] = {{"mx", "MX"}, {"spf", "SPF"}, {"dkim", "DKIM"}, {"dmarc", "DMARC"},
                                  {"dnssec", "DNSSEC"}};
static const char *TONES[][2] = {{"good", "fine"}, {"info", "note"}, {"warn", "warning"}, {"bad", "problem"},
                                 {"muted", "not checked"}};

static const char *name_of(const char *table[][2], size_t n, const char *key) {
  for (size_t i = 0; i < n; i++)
    if (same(table[i][0], key)) return table[i][1];
  return key;
}

static int32_t mail_check(const JValue *in) {
  const JValue *account;
  char domain[256];
  int32_t sent = 0;
  JValue *check = zone_call(in, "/mail", &account, domain, &sent);
  if (!check) return sent;
  Text t = {0}, d = {0};
  add(&t, "Mail settings of %s as other mail servers see them (resolver %s, %s):\n", domain,
      json_str(check, "resolver", "?"), json_str(check, "checkedAt", "?"));
  add(&d, "{\"domain\":");
  jstr(&d, domain);
  add(&d, ",\"checked_at\":");
  jstr(&d, json_str(check, "checkedAt", ""));
  add(&d, ",\"findings\":[");
  const JValue *findings = json_get(check, "findings");
  for (const JValue *f = findings ? findings->child : NULL; f; f = f->next) {
    const char *c = json_str(f, "check", "?");
    const char *tone = json_str(f, "tone", "?");
    add(&t, "- %s: %s (%s)", name_of(CHECKS, 5, c), name_of(TONES, 5, tone), json_str(f, "key", ""));
    const JValue *values = json_get(f, "values");
    int i = 0;
    for (const JValue *v = values ? values->child : NULL; v && i < 5; v = v->next, i++)
      if (v->type == J_STRING) add(&t, "%s%s", i ? "; " : ": ", v->string);
    add(&t, "\n");
    add(&d, "%s{\"check\":", f == findings->child ? "" : ",");
    jstr(&d, c);
    add(&d, ",\"tone\":");
    jstr(&d, tone);
    add(&d, ",\"key\":");
    jstr(&d, json_str(f, "key", ""));
    add(&d, ",\"values\":");
    jstrings(&d, values);
    add(&d, "}");
  }
  add(&d, "]}");
  return answer(&t, &d);
}

/* ---- Servers ---- */

static void ips(Text *t, const JValue *list) {
  int i = 0;
  for (const JValue *v = list ? list->child : NULL; v; v = v->next)
    if (v->type == J_STRING) add(t, "%s%s", i++ ? ", " : "", v->string);
}

static int32_t servers_list(const JValue *in) {
  int32_t status = load_accounts();
  if (status != 200) return explain(status);
  int bad;
  const JValue *only = chosen_account(in, &bad);
  if (bad) return say("No customer account with that id or name. accounts.list shows them.");
  const char *query = json_str(in, "query", NULL);
  Text t = {0}, d = {0};
  add(&d, "{\"servers\":[");
  size_t total = 0, running = 0;
  int any = 0;
  for (const JValue *a = accounts->child; a; a = a->next) {
    if (only && a != only) continue;
    if (!json_true(a, "scp") && !same(json_str(a, "source", ""), "demo")) {
      add(&t, "%s: not connected to netcup's Server Control Panel (connect it in the panel).\n",
          json_str(a, "name", "?"));
      continue;
    }
    Text path = {0};
    add(&path, "/api/servers/");
    path_part(&path, json_str(a, "id", ""));
    JValue *answer = get(path.s, &status);
    if (!answer) {
      add(&t, "%s: servers cannot be read (the panel answered %d).\n", json_str(a, "name", "?"), (int)status);
      continue;
    }
    for (const JValue *s = json_get(answer, "servers") ? json_get(answer, "servers")->child : NULL; s; s = s->next) {
      const char *nick = json_str(s, "nickname", "");
      const char *name = json_str(s, "name", "?");
      if (query && *query && !contains(nick, query) && !contains(name, query) &&
          !contains(json_str(s, "hostname", ""), query))
        continue;
      total++;
      const char *state = json_str(s, "state", "unknown");
      if (same(state, "running")) running++;
      double up = json_num(s, "uptimeSeconds", -1);
      add(&t, "- %s%s%s%s (%s, %s): %s", *nick ? nick : name, *nick ? " (" : "", *nick ? name : "", *nick ? ")" : "",
          json_str(s, "product", "?"), json_str(a, "name", "?"), state);
      if (up >= 0) add(&t, " for %.0f days", floor(up / 86400));
      add(&t, "; %.0f cores, %.0f GiB memory, %.0f GiB disk; ", json_num(s, "cores", 0), json_num(s, "memoryGiB", 0),
          json_num(s, "diskGiB", 0));
      ips(&t, json_get(s, "ipv4"));
      if (json_true(s, "rescue")) add(&t, "; rescue system on");
      if (json_true(s, "throttled")) add(&t, "; network slowed down by netcup");
      if (json_true(s, "disabled")) add(&t, "; disabled");
      add(&t, "\n");
      add(&d, "%s{\"account\":", any ? "," : "");
      any = 1;
      jstr(&d, json_str(a, "id", ""));
      add(&d, ",\"name\":");
      jstr(&d, name);
      add(&d, ",\"nickname\":");
      jstr(&d, nick);
      add(&d, ",\"hostname\":");
      jstr(&d, json_str(s, "hostname", ""));
      add(&d, ",\"state\":");
      jstr(&d, state);
      add(&d, ",\"product\":");
      jstr(&d, json_str(s, "product", ""));
      add(&d, ",\"location\":");
      jstr(&d, json_str(s, "location", ""));
      add(&d, ",\"ipv4\":");
      jstrings(&d, json_get(s, "ipv4"));
      add(&d, ",\"ipv6\":");
      jstrings(&d, json_get(s, "ipv6"));
      add(&d, ",\"cores\":");
      jnum(&d, json_num(s, "cores", 0));
      add(&d, ",\"memory_gib\":");
      jnum(&d, json_num(s, "memoryGiB", 0));
      add(&d, ",\"disk_gib\":");
      jnum(&d, json_num(s, "diskGiB", 0));
      add(&d, ",\"uptime_seconds\":");
      jnum(&d, up >= 0 ? up : NAN);
      add(&d, ",\"rescue\":%s,\"throttled\":%s}", json_true(s, "rescue") ? "true" : "false",
          json_true(s, "throttled") ? "true" : "false");
    }
  }
  add(&d, "],\"running\":%zu}", running);
  Text head = {0};
  if (total) add(&head, "%zu server%s, %zu running:\n", total, total == 1 ? "" : "s", running);
  else add(&head, "No server%s.\n", query && *query ? " fits" : "");
  if (t.s) put(&head, t.s, t.len);
  return answer(&head, &d);
}

/* ---- Websites ---- */

static int32_t sites_list(const JValue *in) {
  int32_t status = load_accounts();
  if (status != 200) return explain(status);
  int bad;
  const JValue *only = chosen_account(in, &bad);
  if (bad) return say("No customer account with that id or name. accounts.list shows them.");
  Text t = {0}, d = {0};
  add(&d, "{\"sites\":[");
  size_t total = 0, red = 0, yellow = 0;
  int any = 0;
  for (const JValue *a = accounts->child; a; a = a->next) {
    if (only && a != only) continue;
    Text path = {0};
    add(&path, "/api/sites/");
    path_part(&path, json_str(a, "id", ""));
    JValue *answer = get(path.s, &status);
    if (!answer) {
      add(&t, "%s: websites cannot be read (the panel answered %d).\n", json_str(a, "name", "?"), (int)status);
      continue;
    }
    for (const JValue *r = json_get(answer, "results") ? json_get(answer, "results")->child : NULL; r; r = r->next) {
      total++;
      const char *tone = json_str(r, "tone", "");
      if (same(tone, "bad")) red++;
      if (same(tone, "warn")) yellow++;
      const JValue *code = json_get(r, "status");
      const JValue *tls = json_get(r, "tls");
      const JValue *days = json_get(r, "daysLeft");
      add(&t, "- %s (%s): %s", json_str(r, "url", "?"), json_str(a, "name", "?"),
          same(tone, "bad") ? "problem" : same(tone, "warn") ? "warning" : "fine");
      if (code && code->type == J_NUMBER) add(&t, ", HTTP %.0f in %.0f ms", code->number, json_num(r, "ms", 0));
      else add(&t, ", no answer (%s)", json_str(r, "error", "?"));
      if (tls && tls->type == J_OBJECT) {
        add(&t, ", certificate until %.10s", json_str(tls, "validTo", "?"));
        if (days && days->type == J_NUMBER) add(&t, " (%.0f days left)", days->number);
        const char *problem = json_str(tls, "problem", NULL);
        if (problem) add(&t, ", not trusted: %s", problem);
      }
      add(&t, ", since %s\n", json_str(r, "since", "?"));
      add(&d, "%s{\"account\":", any ? "," : "");
      any = 1;
      jstr(&d, json_str(a, "id", ""));
      add(&d, ",\"url\":");
      jstr(&d, json_str(r, "url", ""));
      add(&d, ",\"tone\":");
      jstr(&d, tone);
      add(&d, ",\"status\":");
      jnum(&d, code && code->type == J_NUMBER ? code->number : NAN);
      add(&d, ",\"certificate_until\":");
      jstr_or_null(&d, tls && tls->type == J_OBJECT ? json_str(tls, "validTo", NULL) : NULL);
      add(&d, ",\"days_left\":");
      jnum(&d, days && days->type == J_NUMBER ? days->number : NAN);
      add(&d, ",\"checked_at\":");
      jstr(&d, json_str(r, "checkedAt", ""));
      add(&d, "}");
    }
  }
  add(&d, "]}");
  Text head = {0};
  if (total) add(&head, "%zu website%s, %zu with a problem, %zu with a warning:\n", total, total == 1 ? "" : "s", red,
                 yellow);
  else add(&head, "No website is watched. Add them in the panel under Checks.\n");
  if (t.s) put(&head, t.s, t.len);
  return answer(&head, &d);
}

/* ---- System ---- */

static int32_t system_info(void) {
  int32_t status;
  JValue *c = get("/api/container", &status);
  if (!c) return explain(status);
  Text t = {0}, d = {0};
  const char *version = json_str(c, "version", "?");
  const char *data_dir = json_str(c, "dataDir", NULL);
  const JValue *problem = json_get(c, "dataDirProblem");
  int from_env = (int)json_num(c, "accountsFromEnv", 0), stored = (int)json_num(c, "accountsStored", 0);
  add(&t, "netcup-ccp %s, reachable%s.\n", version, json_true(c, "demo") ? ", with demo data" : "");
  add(&t, "Customer accounts: %d from the environment, %d set up in the panel.\n", from_env, stored);
  add(&t, "Sign-in: %s.\n", json_true(c, "loginRequired") ? "on" : "off (the panel is open)");
  if (problem && problem->type == J_OBJECT)
    add(&t, "Data folder %s cannot be used (%s): the panel runs ephemeral.\n", json_str(problem, "dir", "?"),
        json_str(problem, "code", "?"));
  else add(&t, "Data: %s.\n", data_dir ? data_dir : "kept in memory only (ephemeral)");
  add(&d, "{\"system\":\"netcup-ccp\",\"version\":");
  jstr(&d, version);
  add(&d, ",\"reachable\":true,\"demo\":%s,\"sign_in\":%s,\"accounts_from_env\":%d,\"accounts_stored\":%d,"
          "\"persistent\":%s}",
      json_true(c, "demo") ? "true" : "false", json_true(c, "loginRequired") ? "true" : "false", from_env, stored,
      data_dir ? "true" : "false");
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
  read_token = json_str(settings, "read_token", NULL);
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of the panel is missing in the settings of the package.");
  if (!read_token || !*read_token) return say("The read token is missing in the settings of the package.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;

  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "accounts.list")) return accounts_list();
  if (!strcmp(tool, "domains.list")) return domains_list(in);
  if (!strcmp(tool, "dns.records")) return dns_records(in);
  if (!strcmp(tool, "dns.status")) return dns_status(in);
  if (!strcmp(tool, "mail.check")) return mail_check(in);
  if (!strcmp(tool, "servers.list")) return servers_list(in);
  if (!strcmp(tool, "sites.list")) return sites_list(in);
  if (!strcmp(tool, "system.info")) return system_info();
  return fail("Unknown tool.");
}
