/*
 * The npm package of CustosHome: reads Nginx Proxy Manager in the home network through its own API (/api/…), never
 * through a cloud. Proxy hosts, redirections, 404 hosts, streams, certificates and access lists; every tool is kind
 * "read". The only request that is not GET is the sign-in (POST /api/tokens) that gets a token for this call.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"hosts.list","input":{...},"preview":false,
 *    "settings":{"address":"http://192.168.1.3:81","email":"…","password":"…"}}
 * and gets plain text through `result`. Custom Nginx configuration of a host is never read out: it may hold secrets.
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

/* Why the tool could not do its job: {"text": text, "failed": true} (ABI of @basis-app/packages). */
static int32_t finish_failed(Text *t) {
  Text o = {0};
  add(&o, "{\"text\":");
  jstr(&o, t->s ? t->s : "");
  add(&o, ",\"failed\":true}");
  if (o.cut || !o.s) return finish(t);
  basis_result(o.s, (int32_t)o.len);
  return 0;
}

static int32_t say(const char *message) {
  Text t = {0};
  add(&t, "%s", message);
  return finish_failed(&t);
}

/* A good answer with nothing in it. */
static int32_t none(const char *message) {
  Text t = {0};
  add(&t, "%s", message);
  return finish(&t);
}

static int32_t fail(const char *message) {
  basis_log(2, message, (int32_t)strlen(message));
  return 1;
}


/* ---- The API of Nginx Proxy Manager ---- */

static const char *address;
static char *token;

/* A request to <address>/api<path>; the parsed answer, or NULL with *status set (-100: not JSON). */
static JValue *call_api(const char *method, const char *path, const char *body, int32_t *status) {
  Text url = {0};
  add(&url, "%s/api%s", address, path);
  Text request = {0};
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"method\":\"%s\",\"headers\":{\"Accept\":\"application/json\"", method);
  if (body) add(&request, ",\"Content-Type\":\"application/json\"");
  if (token) {
    Text bearer = {0};
    add(&bearer, "Bearer %s", token);
    add(&request, ",\"Authorization\":");
    jstr(&request, bearer.s);
  }
  add(&request, "}}");
  *status = basis_net(request.s, (int32_t)request.len, body, body ? (int32_t)strlen(body) : 0);
  if (*status != 200) return NULL;
  int32_t len = basis_answer_length();
  char *answer = malloc((size_t)len + 1);
  if (!answer) return NULL;
  size_t got = (size_t)basis_answer_read(answer, len);
  answer[got] = 0;
  JValue *v = json_parse(answer, got);
  if (!v) *status = -100;
  return v;
}

static JValue *get(const char *path, int32_t *status) { return call_api("GET", path, NULL, status); }

/* Signs in with e-mail and password; 0, or the status to explain (-3: the user needs a second factor). */
static int32_t sign_in(const char *email, const char *password) {
  Text body = {0};
  add(&body, "{\"identity\":");
  jstr(&body, email);
  add(&body, ",\"secret\":");
  jstr(&body, password);
  add(&body, "}");
  int32_t status;
  JValue *answer = call_api("POST", "/tokens", body.s, &status);
  if (!answer) return status;
  if (json_true(answer, "requires_2fa")) return -3;
  const char *t = json_str(answer, "token", NULL);
  if (!t || !*t) return -100;
  token = (char *)t;
  return 0;
}

static int32_t explain(int32_t status) {
  if (status == 400 || status == 401)
    return say("Nginx Proxy Manager does not accept the e-mail address or password (401). Check them under Settings "
               "of the package.");
  if (status == 403)
    return say("The user lacks the right to view this (403). Give it view rights as named in the README of the "
               "package.");
  if (status == -3)
    return say("The user has two-factor sign-in switched on. Use a user only for CustosHome without it, as the README "
               "of the package says.");
  if (status == 404) return say("Nginx Proxy Manager does not know this (404). Is the address the one of the admin "
                                "interface (port 81)?");
  if (status == -2)
    return say("The certificate of Nginx Proxy Manager changed. Check and trust it again under Settings of the "
               "package.");
  if (status == -100) return say("Nginx Proxy Manager sent an answer that is not JSON. Is the address right?");
  if (status < 0) return say("Nginx Proxy Manager cannot be reached at the address in the settings.");
  char m[80];
  snprintf(m, sizeof m, "Nginx Proxy Manager answered %d.", (int)status);
  return say(m);
}

/* ---- Helpers ---- */

static int on(const JValue *object, const char *key) { return json_true(object, key); }

static int count(const JValue *array) {
  int n = 0;
  for (JValue *v = array && array->type == J_ARRAY ? array->child : NULL; v; v = v->next) n++;
  return n;
}

static void domains_text(Text *t, const JValue *object) {
  JValue *names = json_get(object, "domain_names");
  int first = 1;
  for (JValue *d = names && names->type == J_ARRAY ? names->child : NULL; d; d = d->next) {
    if (d->type != J_STRING) continue;
    add(t, first ? "%s" : ", %s", d->string);
    first = 0;
  }
  if (first) add(t, "(no domain)");
}

/* Lower-case ASCII copy, for comparing names. */
static char *lower(const char *s) {
  size_t n = strlen(s);
  char *l = malloc(n + 1);
  if (!l) return (char *)s;
  for (size_t i = 0; i <= n; i++) l[i] = (s[i] >= 'A' && s[i] <= 'Z') ? (char)(s[i] + 32) : s[i];
  return l;
}

/* 1 if a domain of the object equals (exact) or contains q (lower case). */
static int domain_fits(const JValue *object, const char *q, int exact) {
  JValue *names = json_get(object, "domain_names");
  for (JValue *d = names && names->type == J_ARRAY ? names->child : NULL; d; d = d->next) {
    if (d->type != J_STRING) continue;
    char *l = lower(d->string);
    if (exact ? !strcmp(l, q) : strstr(l, q) != NULL) return 1;
  }
  return 0;
}

/* Days from 1970-01-01 to a civil date (Howard Hinnant's algorithm). */
static long long days_from_civil(int y, int m, int d) {
  y -= m <= 2;
  long long era = (y >= 0 ? y : y - 399) / 400;
  long long yoe = y - era * 400;
  long long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

/* "2027-01-20 04:34:18" or "2027-01-20T04:34:18.000Z" → seconds since 1970, or -1. */
static long long parse_time(const char *s) {
  int y, mo, d, h = 0, mi = 0, se = 0;
  if (!s || sscanf(s, "%4d-%2d-%2d", &y, &mo, &d) != 3) return -1;
  if (strlen(s) >= 19) sscanf(s + 11, "%2d:%2d:%2d", &h, &mi, &se);
  return days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se;
}

static long long now(void) {
  struct timespec ts;
  return clock_gettime(CLOCK_REALTIME, &ts) == 0 ? (long long)ts.tv_sec : 0;
}

/* "runs out 2027-01-20, in 38 days" with a warning when it is soon or past. */
static void expiry_text(Text *t, const JValue *cert) {
  const char *expires = json_str(cert, "expires_on", "");
  long long at = parse_time(expires);
  if (at < 0) {
    add(t, "runs out ?");
    return;
  }
  long long days = (at - now()) / 86400;
  if (at < now()) add(t, "RAN OUT on %.10s", expires);
  else if (days < 30) add(t, "runs out %.10s, in %lld %s: SOON", expires, days, days == 1 ? "day" : "days");
  else add(t, "runs out %.10s, in %lld days", expires, days);
}

static const char *provider_text(const JValue *cert) {
  const char *p = json_str(cert, "provider", "");
  return !strcmp(p, "letsencrypt") ? "Let's Encrypt" : !strcmp(p, "other") ? "own certificate" : p;
}

static const char *cert_name(const JValue *cert) {
  const char *n = json_str(cert, "nice_name", "");
  if (*n) return n;
  JValue *names = json_get(cert, "domain_names");
  return names && names->child && names->child->type == J_STRING ? names->child->string : "?";
}

/* "https forced, certificate X" / "http only" */
static void tls_text(Text *t, const JValue *host) {
  JValue *cert = json_get(host, "certificate");
  if (json_num(host, "certificate_id", 0) <= 0) {
    add(t, "http only");
    return;
  }
  add(t, on(host, "ssl_forced") ? "https forced" : "https and http");
  if (cert && cert->type == J_OBJECT) add(t, " (certificate %s)", cert_name(cert));
}

static void state_text(Text *t, const JValue *host) {
  if (!on(host, "enabled")) {
    add(t, ", off");
    return;
  }
  JValue *meta = json_get(host, "meta");
  if (meta && json_get(meta, "nginx_online") && !on(meta, "nginx_online")) add(t, ", OFFLINE: Nginx refuses it");
}

/* ---- Tools ---- */

static JValue *proxies, *redirections, *deads, *streams, *certificates;

static int32_t load(int which) {
  int32_t status = 200;
  if ((which & 1) && !(proxies = get("/nginx/proxy-hosts?expand=certificate,access_list", &status))) return status;
  if ((which & 2) && !(redirections = get("/nginx/redirection-hosts?expand=certificate", &status))) return status;
  if ((which & 4) && !(deads = get("/nginx/dead-hosts?expand=certificate", &status))) return status;
  if ((which & 8) && !(streams = get("/nginx/streams", &status))) return status;
  if ((which & 16) && !(certificates = get("/nginx/certificates", &status))) return status;
  return 0;
}

static void proxy_line(Text *t, const JValue *h) {
  add(t, "- ");
  domains_text(t, h);
  add(t, ": proxy to %s://%s:%.0f, ", json_str(h, "forward_scheme", "http"), json_str(h, "forward_host", "?"),
      json_num(h, "forward_port", 0));
  tls_text(t, h);
  JValue *list = json_get(h, "access_list");
  if (list && list->type == J_OBJECT) add(t, ", access list %s", json_str(list, "name", "?"));
  state_text(t, h);
  add(t, " (id %.0f)\n", json_num(h, "id", 0));
}

/* The target of a redirection; scheme "auto" keeps the scheme of the request. */
static void target_text(Text *t, const JValue *h) {
  const char *scheme = json_str(h, "forward_scheme", "auto");
  if (!strcmp(scheme, "auto")) add(t, "%s (same scheme)", json_str(h, "forward_domain_name", "?"));
  else add(t, "%s://%s", scheme, json_str(h, "forward_domain_name", "?"));
}

static void redirection_line(Text *t, const JValue *h) {
  add(t, "- ");
  domains_text(t, h);
  add(t, ": redirects (%.0f) to ", json_num(h, "forward_http_code", 301));
  target_text(t, h);
  add(t, "%s, ", on(h, "preserve_path") ? " keeping the path" : "");
  tls_text(t, h);
  state_text(t, h);
  add(t, " (id %.0f)\n", json_num(h, "id", 0));
}

static void dead_line(Text *t, const JValue *h) {
  add(t, "- ");
  domains_text(t, h);
  add(t, ": answers 404, ");
  tls_text(t, h);
  state_text(t, h);
  add(t, " (id %.0f)\n", json_num(h, "id", 0));
}

static int host_fits(const JValue *h, const char *q) {
  if (!q) return 1;
  if (domain_fits(h, q, 0)) return 1;
  const char *target = json_str(h, "forward_host", json_str(h, "forward_domain_name", ""));
  return strstr(lower(target), q) != NULL;
}

static int32_t hosts_list(const JValue *input) {
  const char *kind = json_str(input, "kind", "all");
  const char *query = json_str(input, "query", "");
  char *q = *query ? lower(query) : NULL;
  int all = !strcmp(kind, "all");
  int which = all ? 7 : !strcmp(kind, "proxy") ? 1 : !strcmp(kind, "redirection") ? 2 : 4;
  int32_t status = load(which);
  if (status) return explain(status);
  Text lines = {0};
  int n = 0;
  JValue *groups[] = {proxies, redirections, deads};
  for (int g = 0; g < 3; g++) {
    if (!(which & (1 << g)) || !groups[g] || groups[g]->type != J_ARRAY) continue;
    for (JValue *h = groups[g]->child; h; h = h->next) {
      if (!host_fits(h, q)) continue;
      n++;
      if (g == 0) proxy_line(&lines, h);
      else if (g == 1) redirection_line(&lines, h);
      else dead_line(&lines, h);
    }
  }
  if (!n) return none(q ? "No host fits." : "No hosts.");
  Text t = {0};
  add(&t, "%d %s:\n", n, n == 1 ? "host" : "hosts");
  put(&t, lines.s, lines.len);
  t.cut |= lines.cut;
  return finish(&t);
}

static const JValue *find_host(const JValue *list, const char *q, double id) {
  for (JValue *h = list && list->type == J_ARRAY ? list->child : NULL; h; h = h->next)
    if ((id > 0 && json_num(h, "id", 0) == id) || (id <= 0 && domain_fits(h, q, 1))) return h;
  if (id > 0) return NULL;
  for (JValue *h = list && list->type == J_ARRAY ? list->child : NULL; h; h = h->next)
    if (domain_fits(h, q, 0)) return h;
  return NULL;
}

static void common_text(Text *t, const JValue *h) {
  JValue *meta = json_get(h, "meta");
  add(t, "State: %s", on(h, "enabled") ? "on" : "off");
  if (meta && json_get(meta, "nginx_online"))
    add(t, on(meta, "nginx_online") ? ", Nginx online" : ", OFFLINE: Nginx refuses its configuration");
  add(t, "\n");
  const char *err = json_str(meta, "nginx_err", "");
  if (*err) add(t, "Nginx error: %.300s\n", err);
  JValue *cert = json_get(h, "certificate");
  if (cert && cert->type == J_OBJECT) {
    add(t, "Certificate: %s (%s), ", cert_name(cert), provider_text(cert));
    expiry_text(t, cert);
    add(t, "\n");
    add(t, "HTTPS forced: %s; HTTP/2: %s; HSTS: %s%s\n", on(h, "ssl_forced") ? "yes" : "no",
        on(h, "http2_support") ? "yes" : "no", on(h, "hsts_enabled") ? "yes" : "no",
        on(h, "hsts_subdomains") ? " with subdomains" : "");
  } else {
    add(t, "Certificate: none, http only\n");
  }
}

static void advanced_text(Text *t, const JValue *h) {
  /* The custom configuration may hold passwords or tokens: only say that there is one. */
  if (*json_str(h, "advanced_config", "")) add(t, "Custom Nginx configuration: yes (not shown)\n");
}

static int32_t hosts_get(const JValue *input) {
  const char *host = json_str(input, "host", "");
  if (!*host) return say("Give a domain of the host or its id from hosts.list.");
  char *end = NULL;
  double id = strtod(host, &end);
  if (!end || *end || id <= 0) id = 0;
  char *q = lower(host);
  int32_t status = load(7);
  if (status) return explain(status);
  Text t = {0};
  const JValue *h;
  if ((h = find_host(proxies, q, id))) {
    add(&t, "Proxy host ");
    domains_text(&t, h);
    add(&t, " (id %.0f)\n", json_num(h, "id", 0));
    common_text(&t, h);
    add(&t, "Forwards to: %s://%s:%.0f\n", json_str(h, "forward_scheme", "http"), json_str(h, "forward_host", "?"),
        json_num(h, "forward_port", 0));
    add(&t, "Websockets: %s; block common exploits: %s; cache assets: %s\n",
        on(h, "allow_websocket_upgrade") ? "yes" : "no", on(h, "block_exploits") ? "yes" : "no",
        on(h, "caching_enabled") ? "yes" : "no");
    JValue *list = json_get(h, "access_list");
    if (list && list->type == J_OBJECT) add(&t, "Access list: %s\n", json_str(list, "name", "?"));
    else add(&t, "Access list: none, open to everyone who reaches it\n");
    JValue *locations = json_get(h, "locations");
    int n = count(locations);
    if (n) {
      add(&t, "Custom locations (%d):\n", n);
      for (JValue *l = locations->child; l; l = l->next)
        add(&t, "- %s → %s://%s:%.0f\n", json_str(l, "path", "?"), json_str(l, "forward_scheme", "http"),
            json_str(l, "forward_host", "?"), json_num(l, "forward_port", 0));
    }
    advanced_text(&t, h);
  } else if ((h = find_host(redirections, q, id))) {
    add(&t, "Redirection host ");
    domains_text(&t, h);
    add(&t, " (id %.0f)\n", json_num(h, "id", 0));
    common_text(&t, h);
    add(&t, "Redirects with %.0f to ", json_num(h, "forward_http_code", 301));
    target_text(&t, h);
    add(&t, ", %s\n", on(h, "preserve_path") ? "keeping the path" : "without the path");
    advanced_text(&t, h);
  } else if ((h = find_host(deads, q, id))) {
    add(&t, "404 host ");
    domains_text(&t, h);
    add(&t, " (id %.0f)\n", json_num(h, "id", 0));
    common_text(&t, h);
    advanced_text(&t, h);
  } else {
    return say("No host with that domain or id. hosts.list shows them.");
  }
  return finish(&t);
}

static int32_t streams_list(void) {
  int32_t status = load(8);
  if (status) return explain(status);
  int n = count(streams);
  if (!n) return none("No streams.");
  Text t = {0};
  add(&t, "%d %s:\n", n, n == 1 ? "stream" : "streams");
  for (JValue *s = streams->child; s; s = s->next) {
    int tcp = on(s, "tcp_forwarding"), udp = on(s, "udp_forwarding");
    add(&t, "- port %.0f (%s) → %s:%.0f", json_num(s, "incoming_port", 0),
        tcp && udp ? "TCP and UDP" : tcp ? "TCP" : udp ? "UDP" : "nothing forwarded", json_str(s, "forwarding_host", "?"),
        json_num(s, "forwarding_port", 0));
    state_text(&t, s);
    add(&t, "\n");
  }
  return finish(&t);
}

static int uses(const JValue *list, double id) {
  int n = 0;
  for (JValue *h = list && list->type == J_ARRAY ? list->child : NULL; h; h = h->next)
    if (json_num(h, "certificate_id", 0) == id) n++;
  return n;
}

static int32_t certificates_list(void) {
  int32_t status = load(31);
  if (status) return explain(status);
  int n = count(certificates);
  if (!n) return none("No certificates.");
  /* Soonest to run out first. */
  JValue **sorted = calloc((size_t)n, sizeof *sorted);
  if (!sorted) return fail("Out of memory.");
  int k = 0;
  for (JValue *c = certificates->child; c; c = c->next) {
    int i = k++;
    long long at = parse_time(json_str(c, "expires_on", ""));
    while (i > 0 && parse_time(json_str(sorted[i - 1], "expires_on", "")) > at) {
      sorted[i] = sorted[i - 1];
      i--;
    }
    sorted[i] = c;
  }
  Text t = {0};
  add(&t, "%d %s, soonest to run out first:\n", n, n == 1 ? "certificate" : "certificates");
  for (int i = 0; i < n; i++) {
    JValue *c = sorted[i];
    double id = json_num(c, "id", 0);
    add(&t, "- %s (%s; ", cert_name(c), provider_text(c));
    domains_text(&t, c);
    add(&t, "): ");
    expiry_text(&t, c);
    int used = uses(proxies, id) + uses(redirections, id) + uses(deads, id) + uses(streams, id);
    add(&t, used ? "; used by %d %s" : "; not used", used, used == 1 ? "host" : "hosts");
    add(&t, " (id %.0f)\n", id);
  }
  return finish(&t);
}

static int32_t access_lists_list(void) {
  int32_t status;
  JValue *lists = get("/nginx/access-lists?expand=items,clients", &status);
  if (!lists) return explain(status);
  int n = count(lists);
  if (!n) return none("No access lists: every proxy host is open to everyone who reaches it.");
  Text t = {0};
  add(&t, "%d access %s:\n", n, n == 1 ? "list" : "lists");
  for (JValue *l = lists->child; l; l = l->next) {
    int users = count(json_get(l, "items"));
    add(&t, "- %s: %d %s with password, ", json_str(l, "name", "?"), users, users == 1 ? "user" : "users");
    JValue *clients = json_get(l, "clients");
    int rules = count(clients);
    if (rules) {
      add(&t, "addresses");
      int first = 1;
      for (JValue *c = clients->child; c; c = c->next) {
        add(&t, first ? " %s %s" : ", %s %s", json_str(c, "directive", "?"), json_str(c, "address", "?"));
        first = 0;
      }
    } else {
      add(&t, "no address rules");
    }
    add(&t, "; %s must fit", on(l, "satisfy_any") ? "one of both" : "both");
    if (on(l, "pass_auth")) add(&t, "; passes the sign-in on to the service");
    double used = json_num(l, "proxy_host_count", -1);
    if (used >= 0) add(&t, "; used by %.0f %s", used, used == 1 ? "host" : "hosts");
    add(&t, "\n");
  }
  return finish(&t);
}

static void tally(Text *t, const char *what, const JValue *list) {
  int n = count(list), off = 0, offline = 0;
  for (JValue *h = n ? list->child : NULL; h; h = h->next) {
    if (!on(h, "enabled")) off++;
    else {
      JValue *meta = json_get(h, "meta");
      if (meta && json_get(meta, "nginx_online") && !on(meta, "nginx_online")) offline++;
    }
  }
  add(t, "%s: %d", what, n);
  if (off) add(t, ", %d off", off);
  if (offline) add(t, ", %d OFFLINE", offline);
  add(t, "\n");
}

static int32_t system_info(void) {
  int32_t status;
  char *saved = token;
  token = NULL; /* the health answer needs no sign-in */
  JValue *health = get("/", &status);
  token = saved;
  if (!health) return explain(status);
  status = load(31);
  if (status) return explain(status);
  Text t = {0};
  JValue *v = json_get(health, "version");
  add(&t, "Nginx Proxy Manager %.0f.%.0f.%.0f, %s.\n", json_num(v, "major", 0), json_num(v, "minor", 0),
      json_num(v, "revision", 0), strcmp(json_str(health, "status", ""), "OK") ? "not healthy" : "healthy");
  tally(&t, "Proxy hosts", proxies);
  tally(&t, "Redirections", redirections);
  tally(&t, "404 hosts", deads);
  tally(&t, "Streams", streams);
  int certs = count(certificates), soon = 0, past = 0;
  const JValue *next = NULL;
  long long next_at = 0;
  for (JValue *c = certs ? certificates->child : NULL; c; c = c->next) {
    long long at = parse_time(json_str(c, "expires_on", ""));
    if (at < 0) continue;
    if (at < now()) past++;
    else if (at - now() < 30LL * 86400) soon++;
    if (at >= now() && (!next || at < next_at)) {
      next = c;
      next_at = at;
    }
  }
  add(&t, "Certificates: %d", certs);
  if (past) add(&t, ", %d RAN OUT", past);
  if (soon) add(&t, ", %d run out within 30 days", soon);
  add(&t, "\n");
  if (next) {
    add(&t, "Next to run out: %s, ", cert_name(next));
    expiry_text(&t, next);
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
  const char *email = json_str(settings, "email", NULL);
  const char *password = json_str(settings, "password", NULL);
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of Nginx Proxy Manager is missing in the settings of the package.");
  if (!email || !*email || !password || !*password)
    return say("E-mail address and password of Nginx Proxy Manager are missing in the settings of the package.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;

  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  int32_t status = sign_in(email, password);
  if (status) return explain(status);
  if (!strcmp(tool, "hosts.list")) return hosts_list(in);
  if (!strcmp(tool, "hosts.get")) return hosts_get(in);
  if (!strcmp(tool, "streams.list")) return streams_list();
  if (!strcmp(tool, "certificates.list")) return certificates_list();
  if (!strcmp(tool, "access_lists.list")) return access_lists_list();
  if (!strcmp(tool, "system.info")) return system_info();
  return fail("Unknown tool.");
}
