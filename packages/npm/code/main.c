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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "kit.h"

/* The app keeps 64,000 characters of a result (KIT_RESULT_MAX); keep room for the closing line. */
#define ANSWER_MAX 60000

/* ---- Results ---- */

static int32_t finish(kit_text *t) {
  if (t->cut) {
    t->cut = 0;
    t->max = KIT_RESULT_MAX;
    kit_add(t, "\n… (shortened)");
  }
  kit_result(t->data);
  return 0;
}

/* Why the tool could not do its job: {"text": message, "failed": true} (ABI of @basis-app/packages). */
static int32_t say(const char *message) {
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_add(&t, "{\"text\":");
  kit_add_quoted(&t, message);
  kit_add(&t, ",\"failed\":true}");
  kit_result(t.data);
  return 0;
}

/* A good answer with nothing in it. */
static int32_t none(const char *message) {
  kit_result(message);
  return 0;
}

/* ---- Members of an object ---- */

static const char *json_str(const kit_json *object, const char *key, const char *otherwise) {
  return kit_json_text(kit_json_get(object, key), otherwise);
}

static double json_num(const kit_json *object, const char *key, double otherwise) {
  return kit_json_number(kit_json_get(object, key), otherwise);
}

static int on(const kit_json *object, const char *key) { return kit_json_bool(kit_json_get(object, key), 0); }

static int is_object(const kit_json *j) { return kit_json_kind_of(j) == KIT_JSON_OBJECT; }

/* The first entry of a list; NULL when it is empty or no list. */
static const kit_json *first_of(const kit_json *list) {
  return kit_json_kind_of(list) == KIT_JSON_LIST ? kit_json_first(list) : NULL;
}

static int count(const kit_json *list) {
  return kit_json_kind_of(list) == KIT_JSON_LIST ? (int)kit_json_count(list) : 0;
}

/* ---- The API of Nginx Proxy Manager ---- */

static const char *address;
static int address_length; /* without slashes at the end */
static const char *token;

/* A request to <address>/api<path>; the parsed answer, or NULL with *status set (-100: not JSON). */
static const kit_json *call_api(const char *method, const char *path, const char *body, int32_t *status) {
  kit_text url = kit_text_new(SIZE_MAX);
  kit_addf(&url, "%.*s/api%s", address_length, address, path);
  kit_text request = kit_text_new(SIZE_MAX);
  kit_add(&request, "{\"url\":");
  kit_add_quoted(&request, url.data);
  kit_addf(&request, ",\"method\":\"%s\",\"headers\":{\"Accept\":\"application/json\"", method);
  if (body) kit_add(&request, ",\"Content-Type\":\"application/json\"");
  if (token) {
    kit_text bearer = kit_text_new(SIZE_MAX);
    kit_addf(&bearer, "Bearer %s", token);
    kit_add(&request, ",\"Authorization\":");
    kit_add_quoted(&request, bearer.data);
  }
  kit_add(&request, "}}");
  *status = basis_net(request.data, request.len, body, body ? strlen(body) : 0);
  if (*status != 200) return NULL;
  const kit_json *answer = kit_answer_json();
  if (!answer) *status = -100;
  return answer;
}

static const kit_json *get(const char *path, int32_t *status) { return call_api("GET", path, NULL, status); }

/* Signs in with e-mail and password; 0, or the status to explain (-3: the user needs a second factor). */
static int32_t sign_in(const char *email, const char *password) {
  kit_text body = kit_text_new(SIZE_MAX);
  kit_add(&body, "{\"identity\":");
  kit_add_quoted(&body, email);
  kit_add(&body, ",\"secret\":");
  kit_add_quoted(&body, password);
  kit_add(&body, "}");
  int32_t status;
  const kit_json *answer = call_api("POST", "/tokens", body.data, &status);
  if (!answer) return status;
  if (on(answer, "requires_2fa")) return -3;
  const char *t = json_str(answer, "token", NULL);
  if (!t || !*t) return -100;
  token = t;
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

static void domains_text(kit_text *t, const kit_json *object) {
  int first = 1;
  for (const kit_json *d = first_of(kit_json_get(object, "domain_names")); d; d = kit_json_next(d)) {
    const char *name = kit_json_text(d, NULL);
    if (!name) continue;
    kit_addf(t, first ? "%s" : ", %s", name);
    first = 0;
  }
  if (first) kit_add(t, "(no domain)");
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
static int domain_fits(const kit_json *object, const char *q, int exact) {
  for (const kit_json *d = first_of(kit_json_get(object, "domain_names")); d; d = kit_json_next(d)) {
    const char *name = kit_json_text(d, NULL);
    if (!name) continue;
    char *l = lower(name);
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
static void expiry_text(kit_text *t, const kit_json *cert) {
  const char *expires = json_str(cert, "expires_on", "");
  long long at = parse_time(expires);
  if (at < 0) {
    kit_add(t, "runs out ?");
    return;
  }
  long long days = (at - now()) / 86400;
  if (at < now()) kit_addf(t, "RAN OUT on %.10s", expires);
  else if (days < 30) kit_addf(t, "runs out %.10s, in %lld %s: SOON", expires, days, days == 1 ? "day" : "days");
  else kit_addf(t, "runs out %.10s, in %lld days", expires, days);
}

static const char *provider_text(const kit_json *cert) {
  const char *p = json_str(cert, "provider", "");
  return !strcmp(p, "letsencrypt") ? "Let's Encrypt" : !strcmp(p, "other") ? "own certificate" : p;
}

static const char *cert_name(const kit_json *cert) {
  const char *n = json_str(cert, "nice_name", "");
  if (*n) return n;
  return kit_json_text(kit_json_first(kit_json_get(cert, "domain_names")), "?");
}

/* "https forced, certificate X" / "http only" */
static void tls_text(kit_text *t, const kit_json *host) {
  const kit_json *cert = kit_json_get(host, "certificate");
  if (json_num(host, "certificate_id", 0) <= 0) {
    kit_add(t, "http only");
    return;
  }
  kit_addf(t, on(host, "ssl_forced") ? "https forced" : "https and http");
  if (is_object(cert)) kit_addf(t, " (certificate %s)", cert_name(cert));
}

static void state_text(kit_text *t, const kit_json *host) {
  if (!on(host, "enabled")) {
    kit_add(t, ", off");
    return;
  }
  const kit_json *meta = kit_json_get(host, "meta");
  if (kit_json_get(meta, "nginx_online") && !on(meta, "nginx_online")) kit_add(t, ", OFFLINE: Nginx refuses it");
}

/* ---- Tools ---- */

static const kit_json *proxies, *redirections, *deads, *streams, *certificates;

static int32_t load(int which) {
  int32_t status = 200;
  if ((which & 1) && !(proxies = get("/nginx/proxy-hosts?expand=certificate,access_list", &status))) return status;
  if ((which & 2) && !(redirections = get("/nginx/redirection-hosts?expand=certificate", &status))) return status;
  if ((which & 4) && !(deads = get("/nginx/dead-hosts?expand=certificate", &status))) return status;
  if ((which & 8) && !(streams = get("/nginx/streams", &status))) return status;
  if ((which & 16) && !(certificates = get("/nginx/certificates", &status))) return status;
  return 0;
}

static void proxy_line(kit_text *t, const kit_json *h) {
  kit_add(t, "- ");
  domains_text(t, h);
  kit_addf(t, ": proxy to %s://%s:%.0f, ", json_str(h, "forward_scheme", "http"), json_str(h, "forward_host", "?"),
      json_num(h, "forward_port", 0));
  tls_text(t, h);
  const kit_json *list = kit_json_get(h, "access_list");
  if (is_object(list)) kit_addf(t, ", access list %s", json_str(list, "name", "?"));
  state_text(t, h);
  kit_addf(t, " (id %.0f)\n", json_num(h, "id", 0));
}

/* The target of a redirection; scheme "auto" keeps the scheme of the request. */
static void target_text(kit_text *t, const kit_json *h) {
  const char *scheme = json_str(h, "forward_scheme", "auto");
  if (!strcmp(scheme, "auto")) kit_addf(t, "%s (same scheme)", json_str(h, "forward_domain_name", "?"));
  else kit_addf(t, "%s://%s", scheme, json_str(h, "forward_domain_name", "?"));
}

static void redirection_line(kit_text *t, const kit_json *h) {
  kit_add(t, "- ");
  domains_text(t, h);
  kit_addf(t, ": redirects (%.0f) to ", json_num(h, "forward_http_code", 301));
  target_text(t, h);
  kit_addf(t, "%s, ", on(h, "preserve_path") ? " keeping the path" : "");
  tls_text(t, h);
  state_text(t, h);
  kit_addf(t, " (id %.0f)\n", json_num(h, "id", 0));
}

static void dead_line(kit_text *t, const kit_json *h) {
  kit_add(t, "- ");
  domains_text(t, h);
  kit_add(t, ": answers 404, ");
  tls_text(t, h);
  state_text(t, h);
  kit_addf(t, " (id %.0f)\n", json_num(h, "id", 0));
}

static int host_fits(const kit_json *h, const char *q) {
  if (!q) return 1;
  if (domain_fits(h, q, 0)) return 1;
  const char *target = json_str(h, "forward_host", json_str(h, "forward_domain_name", ""));
  return strstr(lower(target), q) != NULL;
}

static int32_t hosts_list(const kit_json *input) {
  const char *kind = json_str(input, "kind", "all");
  const char *query = json_str(input, "query", "");
  char *q = *query ? lower(query) : NULL;
  int all = !strcmp(kind, "all");
  int which = all ? 7 : !strcmp(kind, "proxy") ? 1 : !strcmp(kind, "redirection") ? 2 : 4;
  int32_t status = load(which);
  if (status) return explain(status);
  kit_text lines = kit_text_new(ANSWER_MAX);
  int n = 0;
  const kit_json *groups[] = {proxies, redirections, deads};
  for (int g = 0; g < 3; g++) {
    if (!(which & (1 << g))) continue;
    for (const kit_json *h = first_of(groups[g]); h; h = kit_json_next(h)) {
      if (!host_fits(h, q)) continue;
      n++;
      if (g == 0) proxy_line(&lines, h);
      else if (g == 1) redirection_line(&lines, h);
      else dead_line(&lines, h);
    }
  }
  if (!n) return none(q ? "No host fits." : "No hosts.");
  kit_text t = kit_text_new(ANSWER_MAX);
  kit_addf(&t, "%d %s:\n", n, n == 1 ? "host" : "hosts");
  kit_add(&t, lines.data);
  t.cut |= lines.cut;
  return finish(&t);
}

static const kit_json *find_host(const kit_json *list, const char *q, double id) {
  for (const kit_json *h = first_of(list); h; h = kit_json_next(h))
    if ((id > 0 && json_num(h, "id", 0) == id) || (id <= 0 && domain_fits(h, q, 1))) return h;
  if (id > 0) return NULL;
  for (const kit_json *h = first_of(list); h; h = kit_json_next(h))
    if (domain_fits(h, q, 0)) return h;
  return NULL;
}

static void common_text(kit_text *t, const kit_json *h) {
  const kit_json *meta = kit_json_get(h, "meta");
  kit_addf(t, "State: %s", on(h, "enabled") ? "on" : "off");
  if (meta && kit_json_get(meta, "nginx_online"))
    kit_addf(t, on(meta, "nginx_online") ? ", Nginx online" : ", OFFLINE: Nginx refuses its configuration");
  kit_add(t, "\n");
  const char *err = json_str(meta, "nginx_err", "");
  if (*err) kit_addf(t, "Nginx error: %.300s\n", err);
  const kit_json *cert = kit_json_get(h, "certificate");
  if (is_object(cert)) {
    kit_addf(t, "Certificate: %s (%s), ", cert_name(cert), provider_text(cert));
    expiry_text(t, cert);
    kit_add(t, "\n");
    kit_addf(t, "HTTPS forced: %s; HTTP/2: %s; HSTS: %s%s\n", on(h, "ssl_forced") ? "yes" : "no",
        on(h, "http2_support") ? "yes" : "no", on(h, "hsts_enabled") ? "yes" : "no",
        on(h, "hsts_subdomains") ? " with subdomains" : "");
  } else {
    kit_add(t, "Certificate: none, http only\n");
  }
}

static void advanced_text(kit_text *t, const kit_json *h) {
  /* The custom configuration may hold passwords or tokens: only say that there is one. */
  if (*json_str(h, "advanced_config", "")) kit_add(t, "Custom Nginx configuration: yes (not shown)\n");
}

static int32_t hosts_get(const kit_json *input) {
  const char *host = json_str(input, "host", "");
  if (!*host) return say("Give a domain of the host or its id from hosts.list.");
  char *end = NULL;
  double id = strtod(host, &end);
  if (!end || *end || id <= 0) id = 0;
  char *q = lower(host);
  int32_t status = load(7);
  if (status) return explain(status);
  kit_text t = kit_text_new(ANSWER_MAX);
  const kit_json *h;
  if ((h = find_host(proxies, q, id))) {
    kit_add(&t, "Proxy host ");
    domains_text(&t, h);
    kit_addf(&t, " (id %.0f)\n", json_num(h, "id", 0));
    common_text(&t, h);
    kit_addf(&t, "Forwards to: %s://%s:%.0f\n", json_str(h, "forward_scheme", "http"), json_str(h, "forward_host", "?"),
        json_num(h, "forward_port", 0));
    kit_addf(&t, "Websockets: %s; block common exploits: %s; cache assets: %s\n",
        on(h, "allow_websocket_upgrade") ? "yes" : "no", on(h, "block_exploits") ? "yes" : "no",
        on(h, "caching_enabled") ? "yes" : "no");
    const kit_json *list = kit_json_get(h, "access_list");
    if (is_object(list)) kit_addf(&t, "Access list: %s\n", json_str(list, "name", "?"));
    else kit_add(&t, "Access list: none, open to everyone who reaches it\n");
    const kit_json *locations = kit_json_get(h, "locations");
    int n = count(locations);
    if (n) {
      kit_addf(&t, "Custom locations (%d):\n", n);
      for (const kit_json *l = kit_json_first(locations); l; l = kit_json_next(l))
        kit_addf(&t, "- %s → %s://%s:%.0f\n", json_str(l, "path", "?"), json_str(l, "forward_scheme", "http"),
            json_str(l, "forward_host", "?"), json_num(l, "forward_port", 0));
    }
    advanced_text(&t, h);
  } else if ((h = find_host(redirections, q, id))) {
    kit_add(&t, "Redirection host ");
    domains_text(&t, h);
    kit_addf(&t, " (id %.0f)\n", json_num(h, "id", 0));
    common_text(&t, h);
    kit_addf(&t, "Redirects with %.0f to ", json_num(h, "forward_http_code", 301));
    target_text(&t, h);
    kit_addf(&t, ", %s\n", on(h, "preserve_path") ? "keeping the path" : "without the path");
    advanced_text(&t, h);
  } else if ((h = find_host(deads, q, id))) {
    kit_add(&t, "404 host ");
    domains_text(&t, h);
    kit_addf(&t, " (id %.0f)\n", json_num(h, "id", 0));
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
  kit_text t = kit_text_new(ANSWER_MAX);
  kit_addf(&t, "%d %s:\n", n, n == 1 ? "stream" : "streams");
  for (const kit_json *s = kit_json_first(streams); s; s = kit_json_next(s)) {
    int tcp = on(s, "tcp_forwarding"), udp = on(s, "udp_forwarding");
    kit_addf(&t, "- port %.0f (%s) → %s:%.0f", json_num(s, "incoming_port", 0),
        tcp && udp ? "TCP and UDP" : tcp ? "TCP" : udp ? "UDP" : "nothing forwarded", json_str(s, "forwarding_host", "?"),
        json_num(s, "forwarding_port", 0));
    state_text(&t, s);
    kit_add(&t, "\n");
  }
  return finish(&t);
}

static int uses(const kit_json *list, double id) {
  int n = 0;
  for (const kit_json *h = first_of(list); h; h = kit_json_next(h))
    if (json_num(h, "certificate_id", 0) == id) n++;
  return n;
}

static int32_t certificates_list(void) {
  int32_t status = load(31);
  if (status) return explain(status);
  int n = count(certificates);
  if (!n) return none("No certificates.");
  /* Soonest to run out first. */
  const kit_json **sorted = calloc((size_t)n, sizeof *sorted);
  if (!sorted) return kit_fail(1, "Out of memory.");
  int k = 0;
  for (const kit_json *c = kit_json_first(certificates); c; c = kit_json_next(c)) {
    int i = k++;
    long long at = parse_time(json_str(c, "expires_on", ""));
    while (i > 0 && parse_time(json_str(sorted[i - 1], "expires_on", "")) > at) {
      sorted[i] = sorted[i - 1];
      i--;
    }
    sorted[i] = c;
  }
  kit_text t = kit_text_new(ANSWER_MAX);
  kit_addf(&t, "%d %s, soonest to run out first:\n", n, n == 1 ? "certificate" : "certificates");
  for (int i = 0; i < n; i++) {
    const kit_json *c = sorted[i];
    double id = json_num(c, "id", 0);
    kit_addf(&t, "- %s (%s; ", cert_name(c), provider_text(c));
    domains_text(&t, c);
    kit_add(&t, "): ");
    expiry_text(&t, c);
    int used = uses(proxies, id) + uses(redirections, id) + uses(deads, id) + uses(streams, id);
    if (used) kit_addf(&t, "; used by %d %s", used, used == 1 ? "host" : "hosts");
    else kit_add(&t, "; not used");
    kit_addf(&t, " (id %.0f)\n", id);
  }
  return finish(&t);
}

static int32_t access_lists_list(void) {
  int32_t status;
  const kit_json *lists = get("/nginx/access-lists?expand=items,clients", &status);
  if (!lists) return explain(status);
  int n = count(lists);
  if (!n) return none("No access lists: every proxy host is open to everyone who reaches it.");
  kit_text t = kit_text_new(ANSWER_MAX);
  kit_addf(&t, "%d access %s:\n", n, n == 1 ? "list" : "lists");
  for (const kit_json *l = kit_json_first(lists); l; l = kit_json_next(l)) {
    int users = count(kit_json_get(l, "items"));
    kit_addf(&t, "- %s: %d %s with password, ", json_str(l, "name", "?"), users, users == 1 ? "user" : "users");
    const kit_json *clients = kit_json_get(l, "clients");
    int rules = count(clients);
    if (rules) {
      kit_add(&t, "addresses");
      int first = 1;
      for (const kit_json *c = kit_json_first(clients); c; c = kit_json_next(c)) {
        kit_addf(&t, first ? " %s %s" : ", %s %s", json_str(c, "directive", "?"), json_str(c, "address", "?"));
        first = 0;
      }
    } else {
      kit_add(&t, "no address rules");
    }
    kit_addf(&t, "; %s must fit", on(l, "satisfy_any") ? "one of both" : "both");
    if (on(l, "pass_auth")) kit_add(&t, "; passes the sign-in on to the service");
    double used = json_num(l, "proxy_host_count", -1);
    if (used >= 0) kit_addf(&t, "; used by %.0f %s", used, used == 1 ? "host" : "hosts");
    kit_add(&t, "\n");
  }
  return finish(&t);
}

static void tally(kit_text *t, const char *what, const kit_json *list) {
  int n = count(list), off = 0, offline = 0;
  for (const kit_json *h = n ? kit_json_first(list) : NULL; h; h = kit_json_next(h)) {
    if (!on(h, "enabled")) off++;
    else {
      const kit_json *meta = kit_json_get(h, "meta");
      if (meta && kit_json_get(meta, "nginx_online") && !on(meta, "nginx_online")) offline++;
    }
  }
  kit_addf(t, "%s: %d", what, n);
  if (off) kit_addf(t, ", %d off", off);
  if (offline) kit_addf(t, ", %d OFFLINE", offline);
  kit_add(t, "\n");
}

static int32_t system_info(void) {
  int32_t status;
  const char *saved = token;
  token = NULL; /* the health answer needs no sign-in */
  const kit_json *health = get("/", &status);
  token = saved;
  if (!health) return explain(status);
  status = load(31);
  if (status) return explain(status);
  kit_text t = kit_text_new(ANSWER_MAX);
  const kit_json *v = kit_json_get(health, "version");
  kit_addf(&t, "Nginx Proxy Manager %.0f.%.0f.%.0f, %s.\n", json_num(v, "major", 0), json_num(v, "minor", 0),
      json_num(v, "revision", 0), strcmp(json_str(health, "status", ""), "OK") ? "not healthy" : "healthy");
  tally(&t, "Proxy hosts", proxies);
  tally(&t, "Redirections", redirections);
  tally(&t, "404 hosts", deads);
  tally(&t, "Streams", streams);
  int certs = count(certificates), soon = 0, past = 0;
  const kit_json *next = NULL;
  long long next_at = 0;
  for (const kit_json *c = certs ? kit_json_first(certificates) : NULL; c; c = kit_json_next(c)) {
    long long at = parse_time(json_str(c, "expires_on", ""));
    if (at < 0) continue;
    if (at < now()) past++;
    else if (at - now() < 30LL * 86400) soon++;
    if (at >= now() && (!next || at < next_at)) {
      next = c;
      next_at = at;
    }
  }
  kit_addf(&t, "Certificates: %d", certs);
  if (past) kit_addf(&t, ", %d RAN OUT", past);
  if (soon) kit_addf(&t, ", %d run out within 30 days", soon);
  kit_add(&t, "\n");
  if (next) {
    kit_addf(&t, "Next to run out: %s, ", cert_name(next));
    expiry_text(&t, next);
    kit_add(&t, "\n");
  }
  return finish(&t);
}

/* ---- ABI ---- */

/* The package reacts to no event of the app. */
KIT_EVENT(json, len) {
  (void)json;
  (void)len;
  return 0;
}

KIT_ACTION(json, len) {
  const kit_json *call = kit_json_read(json, len);
  if (!call) return kit_fail(1, "The call is not JSON.");
  if (strcmp(json_str(call, "action", ""), "tool") != 0) return kit_fail(1, "Unknown action.");
  const kit_json *settings = kit_json_get(call, "settings");
  address = json_str(settings, "address", NULL);
  const char *email = json_str(settings, "email", NULL);
  const char *password = json_str(settings, "password", NULL);
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of Nginx Proxy Manager is missing in the settings of the package.");
  if (!email || !*email || !password || !*password)
    return say("E-mail address and password of Nginx Proxy Manager are missing in the settings of the package.");
  address_length = (int)strlen(address);
  while (address_length && address[address_length - 1] == '/') address_length--;

  const char *tool = json_str(call, "tool", "");
  const kit_json *in = kit_json_get(call, "input");
  int32_t status = sign_in(email, password);
  if (status) return explain(status);
  if (!strcmp(tool, "hosts.list")) return hosts_list(in);
  if (!strcmp(tool, "hosts.get")) return hosts_get(in);
  if (!strcmp(tool, "streams.list")) return streams_list();
  if (!strcmp(tool, "certificates.list")) return certificates_list();
  if (!strcmp(tool, "access_lists.list")) return access_lists_list();
  if (!strcmp(tool, "system.info")) return system_info();
  return kit_fail(1, "Unknown tool.");
}
