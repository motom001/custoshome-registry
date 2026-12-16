/*
 * The network_scan package of CustosHome: which addresses of the home network answer, which ports of a host are
 * open, and what a web page calls itself. Every tool is kind "read"; it knocks and reads, it never signs in.
 *
 * The package sends nothing itself. It asks CustosHome through `api` (right `network.scan`):
 *   POST /network/ping   {"targets","ports"}  → {"checked","up":[{"address","how","ms"}]}
 *   POST /network/ports  {"host","ports"}     → {"address","ports":[{"port","state","ms"}]}
 *   POST /network/http   {"host","port","tls"} → {"status","title","server","location","poweredBy"}
 * CustosHome knocks only inside the package's ranges (the setting "ranges", else its own networks), at most 256
 * addresses and 100 ports a call, one scan at a time, and logs counts only.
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

/* Sends {"text": text, "data": data}; data is JSON text or NULL. */
static int32_t answer(Text *text, const char *data) {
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
  size_t need = escaped.len + (data ? strlen(data) : 4) + 32;
  char *s = malloc(need);
  if (!s) return 1;
  int n = snprintf(s, need, "{\"text\":%s,\"data\":%s}", escaped.s, data ? data : "null");
  basis_result(s, n);
  return 0;
}

static int32_t say(const char *message) {
  Text t = {0};
  add(&t, "%s", message);
  return answer(&t, NULL);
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
    add(&t, "This CustosHome does not offer the network scan yet. Update CustosHome to a newer version.");
  else if (status == 403 && json_get(a, "ranges")) {
    add(&t, "%s", !strcmp(json_str(a, "reason", ""), "unknown") ? "CustosHome cannot resolve this name."
                                                                  : "This lies outside the allowed ranges.");
    const JValue *outside = json_get(a, "outside");
    if (outside && outside->child) {
      add(&t, " Outside:");
      int i = 0;
      for (const JValue *x = outside->child; x; x = x->next)
        if (x->type == J_STRING) add(&t, "%s %s", i++ ? "," : "", x->string);
      add(&t, ".");
    }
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
    add(&t, " An admin can allow more private ranges in the settings of the package (\"Allowed ranges\").");
  } else if (status == 403)
    add(&t, "The package may not scan: %s. An admin confirms the right \"network.scan\" when installing or "
            "updating the package.",
        error ? error : "refused");
  else if (status == 400)
    add(&t, "Not a valid question: %s.", error ? error : "check the input");
  else if (status == 423)
    add(&t, "The package is paused.");
  else if (status == 429)
    add(&t, "Not now: %s.", error ? error : "limit reached");
  else
    add(&t, "The scan failed (%d): %s.", (int)status, error ? error : "no answer");
  return answer(&t, last_body && *last_body == '{' ? last_body : NULL);
}

static const char *settings_ranges;

static void ports_json(Text *body, const JValue *ports, int max) {
  if (!ports || !ports->child) return;
  add(body, ",\"ports\":[");
  int i = 0;
  for (const JValue *p = ports->child; p && i < max; p = p->next)
    if (p->type == J_NUMBER) add(body, "%s%.0f", i++ ? "," : "", p->number);
  add(body, "]");
}

static int32_t hosts_ping(const JValue *in) {
  const char *targets = json_str(in, "targets", NULL);
  if ((!targets || !*targets) && settings_ranges && *settings_ranges) targets = settings_ranges;
  if (!targets || !*targets)
    return say("Which addresses should be knocked on? Name them (targets), e.g. 192.168.1.0/24 or "
               "192.168.1.10-40.");
  Text body = {0};
  add(&body, "{\"targets\":");
  jstr(&body, targets);
  ports_json(&body, json_get(in, "ports"), 10);
  add(&body, "}");
  int32_t status;
  JValue *a = post("/network/ping", body.s, &status);
  if (status != 200 || !a) return explain(status, a);
  const JValue *up = json_get(a, "up");
  int n = 0;
  for (const JValue *h = up ? up->child : NULL; h; h = h->next) n++;
  Text t = {0};
  add(&t, "%d of %.0f %s answered (%.0f ms).\n", n, json_num(a, "checked", 0),
      json_num(a, "checked", 0) == 1 ? "address" : "addresses", json_num(a, "ms", 0));
  for (const JValue *h = up ? up->child : NULL; h; h = h->next)
    add(&t, "  %s: %s, %.0f ms\n", json_str(h, "address", "?"), json_str(h, "how", ""), json_num(h, "ms", 0));
  add(&t, "This is a TCP knock, not ICMP: a host that drops every connection stays unseen.\n");
  return answer(&t, last_body);
}

static int32_t ports_check(const JValue *in) {
  const char *host = json_str(in, "host", NULL);
  if (!host || !*host) return say("Which host should be checked? (host)");
  Text body = {0};
  add(&body, "{\"host\":");
  jstr(&body, host);
  ports_json(&body, json_get(in, "ports"), 100);
  add(&body, "}");
  int32_t status;
  JValue *a = post("/network/ports", body.s, &status);
  if (status != 200 || !a) return explain(status, a);
  const JValue *ports = json_get(a, "ports");
  Text open = {0}, closed = {0}, filtered = {0};
  int no = 0, nc = 0, nf = 0;
  for (const JValue *p = ports ? ports->child : NULL; p; p = p->next) {
    const char *state = json_str(p, "state", "");
    double port = json_num(p, "port", 0);
    if (!strcmp(state, "open")) add(&open, "%s%.0f", no++ ? ", " : "", port);
    else if (!strcmp(state, "closed")) add(&closed, "%s%.0f", nc++ ? ", " : "", port);
    else add(&filtered, "%s%.0f", nf++ ? ", " : "", port);
  }
  Text t = {0};
  add(&t, "%s (%s): %.0f ports checked in %.0f ms.\n", host, json_str(a, "address", "?"), json_num(a, "checked", 0),
      json_num(a, "ms", 0));
  add(&t, "Open (%d): %s.\n", no, no ? open.s : "none");
  add(&t, "Closed (%d)%s%s.\n", nc, nc ? ": " : "", nc ? closed.s : "");
  if (nf) add(&t, "No answer or unreachable (%d): %s.\n", nf, filtered.s);
  return answer(&t, last_body);
}

static int32_t http_identify(const JValue *in) {
  const char *host = json_str(in, "host", NULL);
  if (!host || !*host) return say("Which host should be looked at? (host)");
  int tls = json_true(in, "tls");
  int port = (int)json_num(in, "port", 0);
  Text body = {0};
  add(&body, "{\"host\":");
  jstr(&body, host);
  if (port > 0) add(&body, ",\"port\":%d", port);
  if (tls) add(&body, ",\"tls\":true");
  add(&body, "}");
  int32_t status;
  JValue *a = post("/network/http", body.s, &status);
  if (status != 200 || !a) return explain(status, a);
  Text t = {0};
  add(&t, "%s://%s:%.0f: ", tls ? "https" : "http", host, json_num(a, "port", 0));
  double code = json_num(a, "status", 0);
  if (code > 0) add(&t, "status %.0f", code);
  else add(&t, "no HTTP answer");
  const char *title = json_str(a, "title", NULL), *server = json_str(a, "server", NULL);
  const char *location = json_str(a, "location", NULL), *by = json_str(a, "poweredBy", NULL);
  if (title) add(&t, ", title \"%s\"", title);
  if (server) add(&t, ", server %s", server);
  if (by) add(&t, ", powered by %s", by);
  if (location) add(&t, ", redirects to %s", location);
  add(&t, ".");
  return answer(&t, last_body);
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
  settings_ranges = json_str(json_get(call, "settings"), "ranges", NULL);
  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "hosts.ping")) return hosts_ping(in);
  if (!strcmp(tool, "ports.check")) return ports_check(in);
  if (!strcmp(tool, "http.identify")) return http_identify(in);
  return fail("Unknown tool.");
}
