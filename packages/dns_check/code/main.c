/*
 * The dns_check package of CustosHome: asks DNS servers in the home network (Pi-hole, AdGuard Home, the router,
 * Unbound …) what they answer for a name, compares several servers and tests whether ad blocking works. Every tool
 * is kind "read"; nothing is changed anywhere.
 *
 * The package sends no DNS packet itself. It asks CustosHome through `api` (right `network.dns`):
 *   POST /network/dns          {"name","type","server","transport","port"}
 *   POST /network/dns/compare  {"name","type","servers":[{"server","transport","port"}]}
 *   POST /network/adblock      {"server","transport","port","domains":[…]}
 * CustosHome asks only servers inside the package's fence (the setting "ranges", else its own networks, plus the
 * servers named in the setting "servers"), limits the lookups and logs every call.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"dns.query","input":{...},"settings":{"ranges":"…","servers":"…"}}
 * and gets {"text": "…", "data": {…}} through `result`: the same content for the assistant and as data.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"

#define IMPORT(name) __attribute__((import_module("basis"), import_name(name)))
#define EXPORT(name) __attribute__((export_name(name)))

IMPORT("api") int32_t basis_api(const char *json, int32_t len);
IMPORT("answer_length") int32_t basis_answer_length(void);
IMPORT("answer_read") int32_t basis_answer_read(char *to, int32_t max);
IMPORT("result") int32_t basis_result(const char *text, int32_t len);
IMPORT("log") int32_t basis_log(int32_t level, const char *text, int32_t len);

/* The result may hold at most 64,000 characters: text and data share it. */
#define PART_MAX 29000
#define SERVERS_MAX 10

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

/* Sends {"text": text, "data": data}; data is JSON text or NULL. failed: the tool could not do its job, the text
 * says why ("failed": true, ABI of @basis-app/packages). */
static int32_t send_answer(Text *text, const char *data, int failed) {
  if (text->cut) {
    static const char more[] = "\n… (shortened)";
    text->cut = 0;
    text->max = PART_MAX + sizeof more;
    put(text, more, sizeof more - 1);
  }
  Text escaped = {.max = 2 * PART_MAX};
  jstr(&escaped, text->s ? text->s : "");
  if (escaped.cut || !escaped.s) return 1;
  if (data && strlen(data) > PART_MAX) data = NULL;
  size_t need = escaped.len + (data ? strlen(data) : 4) + 48;
  char *s = malloc(need);
  if (!s) return 1;
  int n = snprintf(s, need, "{\"text\":%s,\"data\":%s%s}", escaped.s, data ? data : "null",
                   failed ? ",\"failed\":true" : "");
  basis_result(s, n);
  return 0;
}

static int32_t answer(Text *text, const char *data) { return send_answer(text, data, 0); }

/* Why the tool could not do its job, marked as failed. */
static int32_t say(const char *message) {
  Text t = {0};
  add(&t, "%s", message);
  return send_answer(&t, NULL, 1);
}

static int32_t fail(const char *message) {
  basis_log(2, message, (int32_t)strlen(message));
  return 1;
}

/* ---- The API of CustosHome ---- */

static char *last_body;

/* POST path with a JSON body; the status, the answer as text in last_body and parsed. */
static JValue *post(const char *path, const char *body, int32_t *status) {
  Text request = {0};
  add(&request, "{\"method\":\"POST\",\"path\":");
  jstr(&request, path);
  add(&request, ",\"body\":%s}", body);
  *status = basis_api(request.s, (int32_t)request.len);
  int32_t len = basis_answer_length();
  if (len < 0) len = 0;
  last_body = malloc((size_t)len + 1);
  if (!last_body) return NULL;
  size_t got = (size_t)basis_answer_read(last_body, len);
  last_body[got] = 0;
  return json_parse(last_body, got);
}

/* A refused or failed call, said plainly. */
static int32_t explain(int32_t status, const JValue *a) {
  Text t = {0};
  const char *error = json_str(a, "error", NULL);
  if (status == 404 || status == 405)
    add(&t, "This CustosHome does not offer DNS checks yet. Update CustosHome to a newer version.");
  else if (status == 403 && json_get(a, "ranges")) {
    const char *server = json_str(a, "server", "The server");
    const char *reason = json_str(a, "reason", "");
    add(&t, "%s is %s.", server,
        !strcmp(reason, "unknown") ? "a name CustosHome cannot resolve" : "outside the allowed ranges");
    add(&t, " Allowed are private ranges:");
    const JValue *r = json_get(a, "ranges");
    int any = 0;
    for (const JValue *x = r ? r->child : NULL; x; x = x->next)
      if (x->type == J_STRING) add(&t, "%s %s", any++ ? "," : "", x->string);
    if (!any) add(&t, " none found");
    const char *from = json_str(a, "from", "");
    add(&t, "%s.", !strcmp(from, "shared") ? " (named by another network package)"
                   : !strcmp(from, "own")  ? " (the networks CustosHome is in)"
                                           : "");
    const JValue *refused = json_get(a, "refused");
    for (const JValue *x = refused ? refused->child : NULL; x; x = x->next) {
      add(&t, " Not taken: %s, %s", json_str(x, "range", "?"), json_str(x, "problem", "?"));
      const char *meant = json_str(x, "meant", NULL);
      if (meant) add(&t, " (did you mean %s?)", meant);
      add(&t, ".");
    }
    add(&t, " An admin can allow more ranges or name the server in the settings of the package "
            "(\"Allowed ranges\", \"DNS servers\").");
  } else if (status == 403)
    add(&t, "The package may not ask DNS servers: %s. An admin confirms the right \"network.dns\" when "
            "installing or updating the package.",
        error ? error : "refused");
  else if (status == 423)
    add(&t, "The package is paused.");
  else if (status == 429)
    add(&t, "Too many lookups: %s. Try again in a minute.", error ? error : "limit reached");
  else
    add(&t, "The check failed (%d): %s.", (int)status, error ? error : "no answer");
  return send_answer(&t, last_body && *last_body == '{' ? last_body : NULL, 1);
}

/* ---- Servers ---- */

typedef struct {
  const char *server;
  const char *transport;
  int port;
} Server;

static const char *settings_servers;

/* The transport a server name suggests: DoH for https:// URLs, DNS over TLS for tls://, TCP for tcp://, else UDP.
 * An http:// address (the web page of AdGuard Home or Pi-hole) is asked over UDP on port 53: CustosHome takes its
 * host and says so in the answer ("note"). */
static const char *guess_transport(const char *server) {
  if (!strncmp(server, "https://", 8)) return "doh";
  if (!strncmp(server, "tls://", 6)) return "dot";
  if (!strncmp(server, "tcp://", 6)) return "tcp";
  return "udp";
}

/* The servers of the setting "servers", at most max. */
static int configured(Server *out, int max) {
  if (!settings_servers) return 0;
  int n = 0;
  const char *p = settings_servers;
  while (*p && n < max) {
    while (*p == ' ' || *p == ',' || *p == ';' || *p == '\n' || *p == '\r' || *p == '\t') p++;
    const char *start = p;
    while (*p && *p != ' ' && *p != ',' && *p != ';' && *p != '\n' && *p != '\r' && *p != '\t') p++;
    if (p == start) break;
    size_t len = (size_t)(p - start);
    char *s = malloc(len + 1);
    if (!s) break;
    memcpy(s, start, len);
    s[len] = 0;
    out[n].server = s;
    out[n].transport = guess_transport(s);
    out[n].port = 0;
    n++;
  }
  return n;
}

/* One server from an input object with server, transport, port; 0 if none. */
static int server_of(const JValue *in, Server *out) {
  const char *server = json_str(in, "server", NULL);
  if (!server || !*server) return 0;
  out->server = server;
  out->transport = json_str(in, "transport", guess_transport(server));
  out->port = (int)json_num(in, "port", 0);
  return 1;
}

static void server_json(Text *t, const Server *s) {
  add(t, "{\"server\":");
  jstr(t, s->server);
  add(t, ",\"transport\":");
  jstr(t, s->transport);
  if (s->port > 0) add(t, ",\"port\":%d", s->port);
  add(t, "}");
}

/* The body of a single server: server, transport, port merged into an object being written. */
static void server_fields(Text *t, const Server *s) {
  add(t, "\"server\":");
  jstr(t, s->server);
  add(t, ",\"transport\":");
  jstr(t, s->transport);
  if (s->port > 0) add(t, ",\"port\":%d", s->port);
}

static const char *TRANSPORT_NAMES[][2] = {
    {"udp", "UDP"}, {"tcp", "TCP"}, {"dot", "DNS over TLS"}, {"doh", "DNS over HTTPS"}};

static const char *transport_name(const char *t) {
  for (size_t i = 0; i < sizeof TRANSPORT_NAMES / sizeof *TRANSPORT_NAMES; i++)
    if (t && !strcmp(t, TRANSPORT_NAMES[i][0])) return TRANSPORT_NAMES[i][1];
  return t ? t : "?";
}

/* The records of one answer as "A 192.0.2.1, A 192.0.2.2", or "no records". */
static void records_line(Text *t, const JValue *answers) {
  int n = 0;
  for (const JValue *r = answers ? answers->child : NULL; r; r = r->next) {
    if (n == 12) {
      add(t, ", …");
      break;
    }
    add(t, "%s%s %s", n++ ? ", " : "", json_str(r, "type", "?"), json_str(r, "data", ""));
  }
  if (!n) add(t, "no records");
}

static int count(const JValue *list) {
  int n = 0;
  for (const JValue *x = list ? list->child : NULL; x; x = x->next) n++;
  return n;
}

/* ---- Tools ---- */

static int32_t no_server(void) {
  return say("Which DNS server should be asked? Name one (server), or let an admin enter the DNS servers of the "
             "home network in the settings of the package.");
}

static int32_t dns_query(const JValue *in) {
  const char *name = json_str(in, "name", NULL);
  if (!name || !*name) return say("Which name should be looked up? (name)");
  const char *type = json_str(in, "type", "A");
  Server s;
  if (!server_of(in, &s) && !configured(&s, 1)) return no_server();
  Text body = {0};
  add(&body, "{\"name\":");
  jstr(&body, name);
  add(&body, ",\"type\":");
  jstr(&body, type);
  add(&body, ",");
  server_fields(&body, &s);
  add(&body, "}");
  int32_t status;
  JValue *a = post("/network/dns", body.s, &status);
  if (status != 200 || !a) return explain(status, a);
  Text t = {0};
  const char *error = json_str(a, "error", NULL);
  const char *note = json_str(a, "note", NULL);
  if (note) add(&t, "Note: %s.\n", note);
  add(&t, "%s %s at %s (%s): ", name, type, s.server, transport_name(s.transport));
  if (error) {
    add(&t, "no answer, %s.", error);
    return send_answer(&t, last_body, 1);
  }
  const JValue *answers = json_get(a, "answers");
  add(&t, "%s, %d %s, %.0f ms", json_str(a, "rcode", "?"), count(answers), count(answers) == 1 ? "record" : "records",
      json_num(a, "ms", 0));
  if (json_true(a, "authenticated")) add(&t, ", DNSSEC checked by the server");
  add(&t, ".\n");
  for (const JValue *r = answers ? answers->child : NULL; r; r = r->next)
    add(&t, "  %s %s %s (TTL %.0f)\n", json_str(r, "name", ""), json_str(r, "type", "?"), json_str(r, "data", ""),
        json_num(r, "ttl", 0));
  return answer(&t, last_body);
}

/* The answer of one server as a key to compare: rcode and the sorted record data. */
static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static char *answer_key(const JValue *r) {
  const char *error = json_str(r, "error", NULL);
  if (error) return NULL;
  const JValue *answers = json_get(r, "answers");
  int n = count(answers);
  char **items = calloc((size_t)n + 1, sizeof *items);
  int i = 0;
  for (const JValue *x = answers ? answers->child : NULL; x; x = x->next) {
    Text one = {0};
    add(&one, "%s %s", json_str(x, "type", ""), json_str(x, "data", ""));
    items[i++] = one.s ? one.s : "";
  }
  qsort(items, (size_t)n, sizeof *items, cmp_str);
  Text key = {0};
  add(&key, "%s", json_str(r, "rcode", ""));
  for (i = 0; i < n; i++) add(&key, "|%s", items[i]);
  return key.s ? key.s : "";
}

static int32_t dns_compare(const JValue *in) {
  const char *name = json_str(in, "name", NULL);
  if (!name || !*name) return say("Which name should be looked up? (name)");
  const char *type = json_str(in, "type", "A");
  Server servers[SERVERS_MAX];
  int n = 0;
  const JValue *list = json_get(in, "servers");
  for (const JValue *x = list ? list->child : NULL; x && n < SERVERS_MAX; x = x->next) {
    if (x->type == J_STRING && *x->string) {
      servers[n].server = x->string;
      servers[n].transport = guess_transport(x->string);
      servers[n].port = 0;
      n++;
    } else if (x->type == J_OBJECT && server_of(x, &servers[n]))
      n++;
  }
  if (!n) n = configured(servers, SERVERS_MAX);
  if (n < 2)
    return say("Comparing needs at least two DNS servers: name them (servers), or let an admin enter them in the "
               "settings of the package.");
  Text body = {0};
  add(&body, "{\"name\":");
  jstr(&body, name);
  add(&body, ",\"type\":");
  jstr(&body, type);
  add(&body, ",\"servers\":[");
  for (int i = 0; i < n; i++) {
    if (i) add(&body, ",");
    server_json(&body, &servers[i]);
  }
  add(&body, "]}");
  int32_t status;
  JValue *a = post("/network/dns/compare", body.s, &status);
  if (status != 200 || !a) return explain(status, a);
  const JValue *results = json_get(a, "results");
  Text lines = {0};
  char *first = NULL;
  int same = 1, answered = 0;
  for (const JValue *r = results ? results->child : NULL; r; r = r->next) {
    add(&lines, "  %s (%s): ", json_str(r, "server", "?"), transport_name(json_str(r, "transport", NULL)));
    const char *error = json_str(r, "error", NULL);
    if (error) {
      add(&lines, "no answer, %s\n", error);
      continue;
    }
    add(&lines, "%s, ", json_str(r, "rcode", "?"));
    records_line(&lines, json_get(r, "answers"));
    add(&lines, ", %.0f ms\n", json_num(r, "ms", 0));
    char *key = answer_key(r);
    if (!answered++) first = key;
    else if (first && key && strcmp(first, key)) same = 0;
  }
  Text t = {0};
  add(&t, "%s %s at %d servers: ", name, type, n);
  if (answered < 2) add(&t, "fewer than two answered.\n");
  else if (same && answered == n) add(&t, "all give the same answer.\n");
  else if (same) add(&t, "those that answered agree.\n");
  else add(&t, "the answers differ.\n");
  if (lines.s) put(&t, lines.s, lines.len);
  return send_answer(&t, last_body, !answered);
}

static int32_t adblock_test(const JValue *in) {
  Server s;
  if (!server_of(in, &s) && !configured(&s, 1)) return no_server();
  Text body = {0};
  add(&body, "{");
  server_fields(&body, &s);
  const JValue *domains = json_get(in, "domains");
  if (domains && domains->child) {
    add(&body, ",\"domains\":[");
    int i = 0;
    for (const JValue *d = domains->child; d && i < 50; d = d->next)
      if (d->type == J_STRING) {
        if (i++) add(&body, ",");
        jstr(&body, d->string);
      }
    add(&body, "]");
  }
  add(&body, "}");
  int32_t status;
  JValue *a = post("/network/adblock", body.s, &status);
  if (status != 200 || !a) return explain(status, a);
  int blocked = (int)json_num(a, "blocked", 0), of = (int)json_num(a, "of", 0);
  Text t = {0};
  add(&t, "Ad blocking at %s (%s): %d of %d test domains blocked", s.server, transport_name(s.transport), blocked,
      of);
  add(&t, blocked == of ? ", it works.\n" : blocked == 0 ? ", it does not block.\n" : ".\n");
  const JValue *results = json_get(a, "results");
  int answered = 0;
  for (const JValue *r = results ? results->child : NULL; r; r = r->next) {
    const char *error = json_str(r, "error", NULL);
    if (!error) answered++;
    const char *how = json_str(r, "blocked", NULL);
    add(&t, "  %s: ", json_str(r, "name", "?"));
    if (error) add(&t, "no answer, %s\n", error);
    else if (how) add(&t, "blocked (%s)\n", how);
    else {
      add(&t, "not blocked (");
      records_line(&t, json_get(r, "answers"));
      add(&t, ")\n");
    }
  }
  return send_answer(&t, last_body, !answered);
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
  settings_servers = json_str(json_get(call, "settings"), "servers", NULL);
  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "dns.query")) return dns_query(in);
  if (!strcmp(tool, "dns.compare")) return dns_compare(in);
  if (!strcmp(tool, "adblock.test")) return adblock_test(in);
  return fail("Unknown tool.");
}
