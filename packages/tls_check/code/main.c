/*
 * The tls_check package of CustosHome: reads the certificates of services in the home network (the NAS, the
 * router, the reverse proxy, the mail server …) and says whether they are trusted, fit the name and how long they
 * last. Plain TLS, HTTPS, or STARTTLS for SMTP, IMAP, POP3, FTP and LDAP. Every tool is kind "read".
 *
 * The package opens no connection itself. It asks CustosHome through `api` (right `network.tls`):
 *   POST /network/tls  {"host","port","protocol"}
 * CustosHome reaches only hosts inside the package's fence (the setting "ranges", else its own networks, plus the
 * hosts named in the setting "hosts"), at most 30 a minute, and logs every check.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"certificate.check","input":{...},"settings":{"hosts":"…","ranges":"…","warn_days":21}}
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
#define HOSTS_MAX 10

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

/* A refused or failed call, said plainly, as one line about host. */
static void explain_line(Text *t, int32_t status, const JValue *a, const char *host) {
  const char *error = json_str(a, "error", NULL);
  if (status == 404 || status == 405)
    add(t, "This CustosHome does not offer certificate checks yet. Update CustosHome to a newer version.");
  else if (status == 403 && json_get(a, "ranges")) {
    add(t, "%s is %s.", host,
        !strcmp(json_str(a, "reason", ""), "unknown") ? "a name CustosHome cannot resolve"
                                                      : "outside the allowed ranges");
    add(t, " Allowed are private ranges:");
    const JValue *r = json_get(a, "ranges");
    int any = 0;
    for (const JValue *x = r ? r->child : NULL; x; x = x->next)
      if (x->type == J_STRING) add(t, "%s %s", any++ ? "," : "", x->string);
    if (!any) add(t, " none found");
    const char *from = json_str(a, "from", "");
    add(t, "%s.", !strcmp(from, "shared") ? " (named by another network package)"
                  : !strcmp(from, "own")  ? " (the networks CustosHome is in)"
                                          : "");
    const JValue *refused = json_get(a, "refused");
    for (const JValue *x = refused ? refused->child : NULL; x; x = x->next) {
      add(t, " Not taken: %s, %s", json_str(x, "range", "?"), json_str(x, "problem", "?"));
      const char *meant = json_str(x, "meant", NULL);
      if (meant) add(t, " (did you mean %s?)", meant);
      add(t, ".");
    }
    if (!json_get(a, "address") && strcmp(json_str(a, "reason", ""), "unknown"))
      add(t, " Behind a reverse proxy in the home network, name its address apart (address, or \"%s@<address>\" "
             "in the settings): the host is then sent as SNI.",
          host);
    add(t, " An admin can allow more ranges or name the host in the settings of the package "
           "(\"Allowed ranges\", \"Hosts\"; *.home.example names every host below it).");
  } else if (status == 403)
    add(t, "The package may not check certificates: %s. An admin confirms the right \"network.tls\" when "
           "installing or updating the package.",
        error ? error : "refused");
  else if (status == 423)
    add(t, "The package is paused.");
  else if (status == 429)
    add(t, "Too many checks: %s. Try again in a minute.", error ? error : "limit reached");
  else if (status == 502)
    add(t, "%s: no TLS connection, %s.", host, error ? error : "no answer");
  else
    add(t, "%s: the check failed (%d), %s.", host, (int)status, error ? error : "no answer");
}

/* ---- Targets ---- */

typedef struct {
  const char *host;
  const char *address;  /* NULL: the host's own address; else where to connect (a reverse proxy), host is the SNI */
  const char *protocol; /* NULL: the default of CustosHome (https) */
  int port;             /* 0: the usual port of the protocol */
} Target;

static const char *settings_hosts;
static int warn_days = 21;

static char *copy(const char *s, size_t n) {
  char *c = malloc(n + 1);
  if (!c) return NULL;
  memcpy(c, s, n);
  c[n] = 0;
  return c;
}

/* An entry like "smtp://mail.home.example:587", "nas.home.example:5001" or "[fd00::1]:443"; "name@address" connects
 * to the address and sends the name as SNI ("nas.home.example@192.168.1.2", a service behind a reverse proxy). */
static int parse_entry(const char *entry, size_t len, Target *out) {
  const char *p = entry, *end = entry + len;
  out->protocol = NULL;
  out->address = NULL;
  out->port = 0;
  for (const char *q = end; q > p; q--)
    if (q[-1] == '@') {
      if (q < end) out->address = copy(q, (size_t)(end - q));
      end = q - 1;
      break;
    }
  const char *scheme = NULL;
  for (const char *q = p; q + 2 < end; q++)
    if (q[0] == ':' && q[1] == '/' && q[2] == '/') {
      scheme = q;
      break;
    }
  if (scheme) {
    out->protocol = copy(p, (size_t)(scheme - p));
    p = scheme + 3;
  }
  const char *slash = p;
  while (slash < end && *slash != '/') slash++;
  end = slash;
  if (p < end && *p == '[') {
    const char *close = p;
    while (close < end && *close != ']') close++;
    if (close == end) return 0;
    out->host = copy(p + 1, (size_t)(close - p - 1));
    if (close + 1 < end && close[1] == ':') out->port = atoi(close + 2);
  } else {
    const char *colon = NULL;
    int colons = 0;
    for (const char *q = p; q < end; q++)
      if (*q == ':') {
        colon = q;
        colons++;
      }
    if (colons == 1) {
      out->host = copy(p, (size_t)(colon - p));
      out->port = atoi(colon + 1);
    } else
      out->host = copy(p, (size_t)(end - p));
  }
  return out->host && *out->host;
}

/* The hosts of the setting "hosts", at most max. */
static int configured(Target *out, int max) {
  if (!settings_hosts) return 0;
  int n = 0;
  const char *p = settings_hosts;
  while (*p && n < max) {
    while (*p == ' ' || *p == ',' || *p == ';' || *p == '\n' || *p == '\r' || *p == '\t') p++;
    const char *start = p;
    while (*p && *p != ' ' && *p != ',' && *p != ';' && *p != '\n' && *p != '\r' && *p != '\t') p++;
    if (p == start) break;
    if (parse_entry(start, (size_t)(p - start), &out[n])) n++;
  }
  return n;
}

static int target_of(const JValue *in, Target *out) {
  const char *host = json_str(in, "host", NULL);
  if (!host || !*host) return 0;
  if (!parse_entry(host, strlen(host), out)) return 0;
  const char *protocol = json_str(in, "protocol", NULL);
  if (protocol) out->protocol = protocol;
  const char *address = json_str(in, "address", NULL);
  if (address && *address) out->address = address;
  int port = (int)json_num(in, "port", 0);
  if (port > 0) out->port = port;
  return 1;
}

/* ---- Checking ---- */

/* Asks CustosHome about one target; the answer in *a, the status returned. */
static int32_t check(const Target *x, JValue **a) {
  Text body = {0};
  add(&body, "{\"host\":");
  jstr(&body, x->host);
  if (x->address) {
    add(&body, ",\"address\":");
    jstr(&body, x->address);
  }
  if (x->protocol) {
    add(&body, ",\"protocol\":");
    jstr(&body, x->protocol);
  }
  if (x->port > 0) add(&body, ",\"port\":%d", x->port);
  add(&body, "}");
  int32_t status;
  *a = post("/network/tls", body.s, &status);
  return status;
}

/* "expires in 12 days", "expired 3 days ago", "expires today". */
static void days_phrase(Text *t, int days) {
  if (days > 1) add(t, "valid for %d more days", days);
  else if (days == 1) add(t, "valid for 1 more day");
  else if (days == 0) add(t, "ends today");
  else if (days == -1) add(t, "ended yesterday");
  else add(t, "ended %d days ago", -days);
}

/* The verdict: 2 bad, 1 warning, 0 fine. */
static int verdict(const JValue *a) {
  int days = (int)json_num(a, "daysLeft", 0);
  if (days < 0 || !json_true(a, "nameFits")) return 2;
  if (!json_true(a, "trusted") || days <= warn_days) return 1;
  return 0;
}

static const char *trust_reason(const char *code) {
  if (!code) return "not trusted";
  if (!strcmp(code, "DEPTH_ZERO_SELF_SIGNED_CERT")) return "self-signed";
  if (!strcmp(code, "SELF_SIGNED_CERT_IN_CHAIN")) return "signed by an own root (private CA)";
  if (!strcmp(code, "UNABLE_TO_GET_ISSUER_CERT_LOCALLY") || !strcmp(code, "UNABLE_TO_VERIFY_LEAF_SIGNATURE"))
    return "chain incomplete or unknown issuer";
  if (!strcmp(code, "CERT_HAS_EXPIRED")) return "expired";
  return code;
}

/* One line: "nas.home.example:443 (https): fine, valid for 80 more days, until 2027-03-05." */
static void summary_line(Text *t, const JValue *a, const char *host, const char *via) {
  int days = (int)json_num(a, "daysLeft", 0);
  const char *protocol = json_str(a, "protocol", "https");
  add(t, "%s:%.0f (%s", host, json_num(a, "port", 0), protocol);
  if (via) add(t, " via %s", via);
  add(t, "): ");
  int v = verdict(a);
  add(t, v == 2 ? "PROBLEM" : v == 1 ? "attention" : "fine");
  add(t, ", ");
  days_phrase(t, days);
  const char *to = json_str(a, "validTo", NULL);
  if (to) add(t, " (until %.10s)", to);
  if (!json_true(a, "nameFits")) add(t, ", not for this name");
  if (!json_true(a, "trusted")) add(t, ", %s", trust_reason(json_str(a, "trustError", NULL)));
  add(t, ".");
}

static int32_t certificate_check(const JValue *in) {
  Target x;
  if (!target_of(in, &x))
    return say("Which service should be checked? Name its host (host), e.g. nas.home.example or "
               "smtp://mail.home.example:587.");
  JValue *a;
  int32_t status = check(&x, &a);
  Text t = {0};
  if (status != 200 || !a) {
    explain_line(&t, status, a, x.host);
    return send_answer(&t, last_body && *last_body == '{' ? last_body : NULL, 1);
  }
  summary_line(&t, a, x.host, x.address);
  add(&t, "\n");
  const JValue *names = json_get(a, "names");
  if (names && names->child) {
    add(&t, "Names: ");
    int i = 0;
    for (const JValue *n = names->child; n; n = n->next) {
      if (i == 20) {
        add(&t, ", …");
        break;
      }
      if (n->type == J_STRING) add(&t, "%s%s", i++ ? ", " : "", n->string);
    }
    add(&t, ".\n");
  }
  add(&t, "Valid from %.10s to %.10s.", json_str(a, "validFrom", "?"), json_str(a, "validTo", "?"));
  const char *version = json_str(a, "tlsVersion", NULL), *cipher = json_str(a, "cipher", NULL);
  if (version) add(&t, " %s%s%s.", version, cipher ? ", " : "", cipher ? cipher : "");
  add(&t, " %.0f ms.\n", json_num(a, "ms", 0));
  const JValue *chain = json_get(a, "chain");
  int i = 0;
  for (const JValue *c = chain ? chain->child : NULL; c; c = c->next, i++)
    add(&t, "%s %s, issued by %s, until %.10s\n", i ? "  then" : "Chain:", json_str(c, "subject", "?"),
        json_str(c, "issuer", "?"), json_str(c, "validTo", "?"));
  return answer(&t, last_body);
}

static int32_t certificates_check(const JValue *in) {
  Target targets[HOSTS_MAX];
  int n = 0;
  const JValue *list = json_get(in, "hosts");
  for (const JValue *h = list ? list->child : NULL; h && n < HOSTS_MAX; h = h->next)
    if (h->type == J_STRING && parse_entry(h->string, strlen(h->string), &targets[n])) n++;
  if (!n) n = configured(targets, HOSTS_MAX);
  if (!n)
    return say("Which services should be checked? Name them (hosts), or let an admin enter the hosts of the home "
               "network in the settings of the package.");
  Text lines[3] = {{0}, {0}, {0}}; /* fine, attention, problem */
  Text data = {.max = PART_MAX};
  int counts[3] = {0, 0, 0}, failed = 0;
  add(&data, "{\"warnDays\":%d,\"results\":[", warn_days);
  for (int i = 0; i < n; i++) {
    JValue *a;
    int32_t status = check(&targets[i], &a);
    if (i) add(&data, ",");
    add(&data, "{\"host\":");
    jstr(&data, targets[i].host);
    add(&data, ",\"status\":%d,\"answer\":%s}", (int)status, last_body && *last_body == '{' ? last_body : "null");
    if (status != 200 || !a) {
      failed++;
      explain_line(&lines[2], status, a, targets[i].host);
      add(&lines[2], "\n");
      if (status == 404 || status == 405 || status == 429) break;
      continue;
    }
    int v = verdict(a);
    counts[v]++;
    add(&lines[v], "  ");
    summary_line(&lines[v], a, targets[i].host, targets[i].address);
    add(&lines[v], "\n");
  }
  add(&data, "]}");
  Text t = {0};
  add(&t, "%d %s checked: %d fine, %d need attention, %d with a problem", n, n == 1 ? "service" : "services",
      counts[0], counts[1], counts[2]);
  if (failed) add(&t, ", %d not reachable", failed);
  add(&t, ". Attention means: not trusted, or ending within %d days.\n", warn_days);
  for (int v = 2; v >= 0; v--)
    if (lines[v].s) put(&t, lines[v].s, lines[v].len);
  return send_answer(&t, data.cut ? NULL : data.s, failed && !(counts[0] + counts[1] + counts[2]));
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
  const JValue *settings = json_get(call, "settings");
  settings_hosts = json_str(settings, "hosts", NULL);
  warn_days = (int)json_num(settings, "warn_days", 21);
  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "certificate.check")) return certificate_check(in);
  if (!strcmp(tool, "certificates.check")) return certificates_check(in);
  return fail("Unknown tool.");
}
