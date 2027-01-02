/*
 * The netcup package of CustosHome. Its group `dns` reads the DNS records of a netcup customer account and sets the value of a
 * single one. netcup is moving its customers' domains to CloudDNS, and each system has an API of its own, so the
 * package asks which one a domain is on and takes the right way by itself:
 *
 * - The REST API (https://api.netcup.com/v1, OpenAPI at /v1/openapi.json; one API key) lists the domains and changes
 *   those on CloudDNS (`isDnsManaged`). Records live in revisions; the live ones are in the newest that is no draft. A
 *   changeset with `autoCommit` makes and commits a new one; `strict` refuses it as a whole when the record to delete
 *   is not there as it was read. netcup reads the key only from a header written "Authorization", takes at most 50
 *   entries per page, answers an empty list with 404, and gives nextPage 1 on the last page too, so lastPage decides.
 * - The legacy API (https://ccp.netcup.net/run/webservice/servers/endpoint.php?JSON; customer number, legacy API key,
 *   API password) changes the others until netcup ends it. A sign-in gives a session; a record is changed by its id,
 *   and there is one TTL for the whole zone.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kit.h"

#define API "https://api.netcup.com/v1"
#define LEGACY_API "https://ccp.netcup.net/run/webservice/servers/endpoint.php?JSON"
#define PER_PAGE 50
#define MAX_PAGES 40
/* A record without a TTL of its own gets this one (seconds). */
#define DEFAULT_TTL 3600
/* Text and data share the 64,000 characters of a result. */
#define PART_MAX 28000
#define NAME_MAX_LENGTH 253

static const char *const TYPES[] = {"A", "AAAA", "CNAME", NULL};

/* ---- Answers ---- */

static int32_t finish(kit_text *t, kit_text *data) {
  kit_end_cut(t, "\n… (shortened: name a domain, a type or a name)");
  kit_text r = kit_text_new(SIZE_MAX);
  kit_add(&r, "{\"text\":");
  kit_add_quoted(&r, t->data);
  kit_add(&r, ",\"data\":");
  kit_add(&r, data->cut ? "null" : data->data);
  kit_add(&r, "}");
  kit_result(r.data);
  return 0;
}

static char last_error[400]; /* what netcup said about the last refused request */
static int legacy_failed;    /* that request went to the legacy API */
/* Statuses of the package itself, below those of ABI.md. */
#define NO_LEGACY_KEYS (-100)
#define LEGACY_REFUSED (-101)

/* Why netcup did not do it. */
static void add_reason(kit_text *t, int32_t status) {
  if (status == NO_LEGACY_KEYS)
    kit_add(t, "This domain is not on netcup's CloudDNS yet, so it can only be reached through the legacy API. Enter "
               "customer number, legacy API key and API password in the settings of the package.");
  else if (status == LEGACY_REFUSED && !strstr(last_error, "requests per minute"))
    kit_addf(t, "netcup's legacy API refused: %s", last_error);
  else if (status == -2) kit_add(t, "CustosHome does not let the package reach netcup.");
  else if (status == 429 || strstr(last_error, "requests per minute"))
    kit_add(t, "netcup's limit of 180 requests per minute for the customer account is reached. Try again in a minute.");
  else if (status < 0) kit_add(t, "netcup cannot be reached right now.");
  else if (legacy_failed) kit_addf(t, "netcup's legacy API answered %d.", (int)status);
  else if (status == 401 || strstr(last_error, "authenticationError"))
    kit_add(t, "netcup does not accept the API key. It must be one from Master data, API, API keys in the CCP, not a "
               "legacy API key.");
  else kit_addf(t, "netcup answered %d. %s", (int)status, last_error);
}

static int32_t explain(int32_t status) {
  kit_text t = kit_text_new(2000);
  add_reason(&t, status);
  return kit_result_failed("%s", t.data);
}

/* ---- Names and values ---- */

static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static int same(const char *a, const char *b) {
  while (*a && low(*a) == low(*b)) a++, b++;
  return !*a && !*b;
}

/* A DNS name in lower case without the dot at the end: letters, digits, "-", "_", and "*" as the first label. */
static int read_name(const char *from, char to[NAME_MAX_LENGTH + 1]) {
  size_t n = strlen(from), label = 0, dots = 0;
  if (n && from[n - 1] == '.') n--;
  if (!n || n > NAME_MAX_LENGTH) return 0;
  for (size_t i = 0; i < n; i++) {
    char c = low(from[i]);
    if (c == '.') {
      if (!label || from[i - 1] == '-') return 0;
      label = 0;
      dots++;
    } else {
      int first = !label;
      if (c == '*' ? i || n < 2 || from[1] != '.'
                   : !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || (c == '-' && !first)))
        return 0;
      if (++label > 63) return 0;
    }
    to[i] = c;
  }
  to[n] = 0;
  return label && dots && to[n - 1] != '-';
}

static int read_ipv4(const char *s, uint8_t out[4]) {
  for (int i = 0; i < 4; i++) {
    int v = 0, digits = 0;
    for (; *s >= '0' && *s <= '9'; s++) {
      if (digits && !v) return 0; /* a leading zero */
      v = v * 10 + *s - '0';
      if (++digits > 3) return 0;
    }
    if (!digits || v > 255 || *s != (i < 3 ? '.' : 0)) return 0;
    s++;
    out[i] = (uint8_t)v;
  }
  return 1;
}

static int read_ipv6(const char *s, uint8_t out[16]) {
  uint16_t groups[8];
  int n = 0, gap = -1;
  if (s[0] == ':') {
    if (s[1] != ':') return 0;
    gap = 0;
    s += 2;
  }
  while (*s) {
    unsigned v = 0;
    int digits = 0;
    for (;; s++) {
      char c = low(*s);
      if (c >= '0' && c <= '9') v = v * 16 + (unsigned)(c - '0');
      else if (c >= 'a' && c <= 'f') v = v * 16 + (unsigned)(c - 'a' + 10);
      else break;
      if (++digits > 4) return 0;
    }
    if (!digits || n == 8) return 0;
    groups[n++] = (uint16_t)v;
    if (!*s) break;
    if (*s++ != ':') return 0;
    if (*s == ':') {
      if (gap >= 0) return 0;
      gap = n;
      s++;
    } else if (!*s) return 0;
  }
  if (gap < 0 ? n != 8 : n > 7) return 0;
  memset(out, 0, 16);
  for (int i = 0; i < n; i++) {
    int at = gap >= 0 && i >= gap ? 8 - n + i : i;
    out[2 * at] = (uint8_t)(groups[i] >> 8);
    out[2 * at + 1] = (uint8_t)groups[i];
  }
  return 1;
}

/* The same target, however it is written. */
static int same_value(const char *type, const char *a, const char *b) {
  uint8_t x[16], y[16];
  if (!strcmp(type, "AAAA") && read_ipv6(a, x) && read_ipv6(b, y)) return !memcmp(x, y, 16);
  if (!strcmp(type, "CNAME")) {
    char p[NAME_MAX_LENGTH + 1], q[NAME_MAX_LENGTH + 1];
    if (read_name(a, p) && read_name(b, q)) return !strcmp(p, q);
  }
  return !strcmp(a, b);
}

/* What is wrong with a value, or NULL; `to` is the value as netcup gets it. */
static const char *value_problem(const char *type, const char *value, char to[NAME_MAX_LENGTH + 2]) {
  uint8_t ip[16];
  if (!strcmp(type, "A")) {
    if (!read_ipv4(value, ip)) return "An A record needs an IPv4 address such as 192.0.2.10.";
    /* What a router gives while it has no connection must never reach the DNS. */
    if (ip[0] == 0 || ip[0] == 127 || ip[0] >= 224) return "This IPv4 address belongs to no device that can be reached.";
  } else if (!strcmp(type, "AAAA")) {
    static const uint8_t none[15];
    if (!read_ipv6(value, ip)) return "An AAAA record needs an IPv6 address such as 2001:db8::10.";
    if ((!memcmp(ip, none, 15) && ip[15] < 2) || ip[0] == 0xff || (ip[0] == 0xfe && (ip[1] & 0xc0) == 0x80))
      return "This IPv6 address cannot be reached from the internet.";
  } else {
    if (!read_name(value, to) || *to == '*') return "A CNAME record needs a full name such as home.example.org.";
    strcat(to, ".");
    return NULL;
  }
  snprintf(to, NAME_MAX_LENGTH + 2, "%s", value);
  return NULL;
}

/* ---- The API ---- */

static char key[300];

/* `result` and `meta` of the answer are in the document returned; NULL when it failed. */
static kit_json *api(const char *method, const char *path, const char *body, int32_t *status) {
  kit_text request = kit_text_new(SIZE_MAX);
  kit_addf(&request, "{\"url\":\"" API "%s\",\"method\":\"%s\",\"headers\":{\"Accept\":\"application/json\",", path, method);
  if (body) kit_add(&request, "\"Content-Type\":\"application/json\",");
  kit_addf(&request, "\"Authorization\":\"Bearer %s\"}}", key);
  *status = basis_net(request.data, request.len, body, body ? strlen(body) : 0);
  kit_text_free(&request);
  last_error[0] = 0;
  legacy_failed = 0;
  if (*status < 0) return NULL;
  kit_json *answer = kit_answer_json();
  if (*status >= 200 && *status < 300 && kit_bool_of(answer, "success", 0)) return answer;
  kit_text why = kit_text_new(sizeof last_error - 1);
  const kit_json *errors = kit_json_get(answer, "errors");
  if (kit_json_kind_of(errors) == KIT_JSON_LIST)
    for (const kit_json *e = kit_json_first(errors); e; e = kit_json_next(e))
      kit_addf(&why, "%s%s: %s", why.len ? "; " : "", kit_text_of(e, "code", "error"), kit_text_of(e, "message", ""));
  snprintf(last_error, sizeof last_error, "%s", why.data);
  kit_text_free(&why);
  kit_json_free(answer);
  return NULL;
}

/* ---- The legacy API ---- */

static const char *customer, *legacy_key, *legacy_password;
static char session[200];

/* `param` is the inside of a JSON object, or empty. The `responsedata`, or NULL when it failed. */
static const kit_json *legacy_call(const char *action, const char *param, int32_t *status) {
  kit_text body = kit_text_new(SIZE_MAX), request = kit_text_new(SIZE_MAX);
  kit_addf(&body, "{\"action\":\"%s\",\"param\":{\"customernumber\":", action);
  kit_add_quoted(&body, customer);
  kit_add(&body, ",\"apikey\":");
  kit_add_quoted(&body, legacy_key);
  kit_add(&body, *session ? ",\"apisessionid\":" : ",\"apipassword\":");
  kit_add_quoted(&body, *session ? session : legacy_password);
  kit_add(&body, param);
  kit_add(&body, "}}");
  kit_add(&request, "{\"url\":\"" LEGACY_API "\",\"method\":\"POST\",\"headers\":{\"Accept\":\"application/json\","
                    "\"Content-Type\":\"application/json\"}}");
  *status = basis_net(request.data, request.len, body.data, body.len);
  kit_text_free(&body);
  kit_text_free(&request);
  last_error[0] = 0;
  legacy_failed = 1;
  if (*status < 200 || *status >= 300) return NULL;
  const kit_json *answer = kit_answer_json();
  if (!strcmp(kit_text_of(answer, "status", ""), "success")) return kit_json_get(answer, "responsedata");
  const char *message = kit_text_of(answer, "longmessage", "");
  snprintf(last_error, sizeof last_error, "%s", *message ? message : kit_text_of(answer, "shortmessage", "no reason given"));
  *status = LEGACY_REFUSED;
  return NULL;
}

/* Signs in once per call of the package. 0, or the status that failed. */
static int32_t legacy_sign_in(void) {
  if (*session) return 0;
  if (!*customer || !*legacy_key || !*legacy_password) return NO_LEGACY_KEYS;
  int32_t status;
  const char *id = kit_text_of(legacy_call("login", "", &status), "apisessionid", "");
  if (!*id) {
    if (status >= 200) {
      status = LEGACY_REFUSED;
      snprintf(last_error, sizeof last_error, "it gave no session");
    }
    return status;
  }
  snprintf(session, sizeof session, "%s", id);
  return 0;
}

/* Ends the session, whatever became of the call. */
static void legacy_sign_out(void) {
  int32_t status;
  if (*session) legacy_call("logout", "", &status);
  *session = 0;
}

typedef void (*each_fn)(const kit_json *entry, void *context);

/* Every page of a list. 0, or the status that failed. The entries live on: a call is short. */
static int32_t pages(const char *path, each_fn each, void *context) {
  for (int page = 1; page <= MAX_PAGES; page++) {
    char p[300];
    snprintf(p, sizeof p, "%s?page=%d&perPage=%d", path, page, PER_PAGE);
    int32_t status;
    const kit_json *answer = api("GET", p, NULL, &status);
    if (!answer && status == 404 && strstr(last_error, "resourceDoesNotExist")) return 0;
    if (!answer) return status;
    const kit_json *list = kit_json_get(answer, "result");
    if (kit_json_kind_of(list) != KIT_JSON_LIST) return 0;
    for (const kit_json *e = kit_json_first(list); e; e = kit_json_next(e)) each(e, context);
    double last = kit_number_of(kit_json_get(kit_json_get(answer, "meta"), "pagination"), "lastPage", -1);
    if (last >= 0 ? page >= last : kit_json_count(list) < PER_PAGE) return 0;
  }
  return 0;
}

typedef struct {
  const kit_json **items;
  size_t count, room;
} entries;

static void keep(const kit_json *entry, void *context) {
  entries *all = context;
  if (all->count == all->room) {
    size_t room = all->room ? all->room * 2 : 64;
    const kit_json **more = realloc(all->items, room * sizeof *more);
    if (!more) return;
    all->items = more;
    all->room = room;
  }
  all->items[all->count++] = entry;
}

/* ---- Domains and their live records ---- */

typedef struct {
  char name[NAME_MAX_LENGTH + 1];
  long id;
  int cloud;
  long ttl; /* the legacy API has one for the whole zone; 0: unknown, or each record has its own */
} domain;

static int read_domain(const kit_json *e, domain *d) {
  d->ttl = 0;
  d->id = (long)kit_number_of(e, "id", 0);
  d->cloud = kit_bool_of(e, "isDnsManaged", 0);
  return d->id > 0 && read_name(kit_text_of(e, "fqdn", ""), d->name);
}

/* The domain a full name belongs to: the longest that is the name or its end. 0: none. */
static int domain_of(const entries *domains, const char *name, domain *found) {
  size_t best = 0, n = strlen(name);
  for (size_t i = 0; i < domains->count; i++) {
    domain d;
    if (!read_domain(domains->items[i], &d)) continue;
    size_t m = strlen(d.name);
    if (m <= best || m > n || strcmp(name + n - m, d.name) || (m < n && name[n - m - 1] != '.')) continue;
    best = m;
    *found = d;
  }
  return best > 0;
}

/* States of a revision that does not hold the live records (yet). */
static int is_live(const char *state) {
  static const char *const words[] = {"draft", "open", "uncommit", "discard", "delet", "fail", "reject", "cancel", NULL};
  for (; *state; state++)
    for (const char *const *w = words; *w; w++) {
      size_t i = 0;
      while ((*w)[i] && low(state[i]) == (*w)[i]) i++;
      if (!(*w)[i]) return 0;
    }
  return 1;
}

/* The fields of a record, as either API names them. */
static const char *record_name(const kit_json *r) { return kit_text_of(r, "name", kit_text_of(r, "hostname", "")); }
static const char *record_value(const kit_json *r) { return kit_text_of(r, "rdata", kit_text_of(r, "destination", "")); }
static long record_ttl(const kit_json *r, const domain *d) { return d->cloud ? (long)kit_number_of(r, "ttl", 0) : d->ttl; }

static int32_t load_legacy_records(domain *d, entries *records) {
  int32_t status = legacy_sign_in();
  if (status) return status;
  char param[NAME_MAX_LENGTH + 30];
  snprintf(param, sizeof param, ",\"domainname\":\"%s\"", d->name);
  const kit_json *zone = legacy_call("infoDnsZone", param, &status);
  if (!zone) return status;
  const kit_json *ttl = kit_json_get(zone, "ttl"); /* text, as netcup sends it, or a number */
  d->ttl = (long)kit_json_number(ttl, (double)atol(kit_json_text(ttl, "0")));
  const kit_json *answer = legacy_call("infoDnsRecords", param, &status);
  if (!answer) return status;
  const kit_json *list = kit_json_get(answer, "dnsrecords");
  if (kit_json_kind_of(list) == KIT_JSON_LIST)
    for (const kit_json *e = kit_json_first(list); e; e = kit_json_next(e)) keep(e, records);
  return 0;
}

static int32_t load_records(domain *d, entries *records) {
  if (!d->cloud) return load_legacy_records(d, records);
  entries revisions = {0};
  char path[200];
  snprintf(path, sizeof path, "/domain/%ld/dns/revision", d->id);
  int32_t status = pages(path, keep, &revisions);
  if (status) return status;
  const kit_json *newest = NULL;
  for (size_t i = 0; i < revisions.count; i++) {
    const kit_json *r = revisions.items[i];
    if (is_live(kit_text_of(r, "state", "")) &&
        (!newest || strcmp(kit_text_of(r, "createdAt", ""), kit_text_of(newest, "createdAt", "")) > 0))
      newest = r;
  }
  const char *id = kit_text_of(newest, "identifier", "");
  if (!*id || strlen(id) > 80 || strspn(id, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != strlen(id))
    return 0;
  snprintf(path, sizeof path, "/domain/%ld/dns/revision/%s/record", d->id, id);
  return pages(path, keep, records);
}

/* The full name of a record: "@" is the domain, "www" a name below it. */
static void full_name(const char *name, const domain *d, kit_text *to) {
  size_t n = strlen(name), m = strlen(d->name);
  if (n && name[n - 1] == '.') n--;
  if (!n || !strcmp(name, "@")) kit_add(to, d->name);
  else if (n >= m && !strncmp(name + n - m, d->name, m) && (n == m || name[n - m - 1] == '.')) kit_add_bytes(to, name, n);
  else {
    kit_add_bytes(to, name, n);
    kit_addf(to, ".%s", d->name);
  }
}

static int32_t load_domains(entries *domains) { return pages("/domain", keep, domains); }

/* ---- Which records may be changed ---- */

static const char *allowed; /* the setting: one "A home.example.org" per line, or "*" for every record */

static const char *known_type(const char *word) {
  for (const char *const *t = TYPES; *t; t++)
    if (same(word, *t)) return *t;
  return NULL;
}

/* 1: the record may be changed. 0: not. -1: an entry cannot be read; it stands in `bad`. */
static int may_change(const char *type, const char *name, char bad[300]) {
  int found = 0;
  for (const char *s = allowed; *s;) {
    size_t n = strcspn(s, "\r\n,;");
    char line[300], entry[NAME_MAX_LENGTH + 1];
    snprintf(line, sizeof line, "%.*s", (int)n, s);
    memcpy(bad, line, sizeof line);
    s += n;
    s += strspn(s, "\r\n,;");
    char *rest = NULL, *kind = strtok_r(line, " \t", &rest), *of = strtok_r(NULL, " \t", &rest);
    if (!kind) continue;
    if (!strcmp(kind, "*") && !of) {
      found = 1;
      continue;
    }
    const char *t = known_type(kind);
    if (!t || !of || strtok_r(NULL, " \t", &rest) || !read_name(of, entry)) return -1;
    found |= !strcmp(t, type) && !strcmp(entry, name);
  }
  return found;
}

/* ---- Tools ---- */

static int32_t domains_list(void) {
  entries domains = {0};
  int32_t status = load_domains(&domains);
  if (status) return explain(status);
  kit_text t = kit_text_new(PART_MAX), d = kit_text_new(PART_MAX);
  kit_add(&d, "{\"domains\":[");
  int n = 0, cloud = 0;
  for (size_t i = 0; i < domains.count; i++) {
    domain one;
    if (!read_domain(domains.items[i], &one)) continue;
    kit_addf(&t, "- %s: %s\n", one.name, one.cloud ? "CloudDNS (REST API)" : "older name servers (legacy API)");
    kit_addf(&d, "%s{\"domain\":\"%s\",\"cloud_dns\":%s}", n++ ? "," : "", one.name, one.cloud ? "true" : "false");
    cloud += one.cloud;
  }
  kit_add(&d, "]}");
  kit_text all = kit_text_new(PART_MAX);
  kit_addf(&all, "%d %s, %d on CloudDNS\n", n, n == 1 ? "domain" : "domains", cloud);
  kit_add(&all, t.data);
  return finish(&all, &d);
}

static int32_t records_list(const kit_json *in) {
  char name[NAME_MAX_LENGTH + 1], bad[300];
  const char *type = kit_text_of(in, "type", ""), *query = kit_text_of(in, "query", "");
  if (!read_name(kit_text_of(in, "domain", ""), name)) return kit_result_failed("Give a domain such as example.org.");
  entries domains = {0}, records = {0};
  int32_t status = load_domains(&domains);
  if (status) return explain(status);
  domain d;
  if (!domain_of(&domains, name, &d) || strcmp(d.name, name))
    return kit_result_failed("The customer account has no domain %s. domains.list shows them.", name);
  if ((status = load_records(&d, &records))) return explain(status);
  kit_text t = kit_text_new(PART_MAX), data = kit_text_new(PART_MAX);
  kit_addf(&data, "{\"domain\":\"%s\",\"records\":[", d.name);
  int n = 0;
  for (size_t i = 0; i < records.count; i++) {
    const kit_json *r = records.items[i];
    const char *kind = kit_text_of(r, "type", ""), *value = record_value(r);
    kit_text full = kit_text_new(600);
    full_name(record_name(r), &d, &full);
    if ((*type && !same(type, kind)) || (*query && !strstr(full.data, query) && !strstr(value, query))) continue;
    const char *t_ = known_type(kind);
    char norm[NAME_MAX_LENGTH + 1];
    int open = t_ && !kit_bool_of(r, "immutable", 0) && read_name(full.data, norm) && may_change(t_, norm, bad) == 1;
    long ttl = record_ttl(r, &d);
    kit_addf(&t, "- %s %s: %s", kind, full.data, value);
    if (ttl > 0) kit_addf(&t, " (TTL %ld)", ttl);
    kit_add(&t, open ? ", may be changed\n" : "\n");
    kit_add(&data, n++ ? ",{\"name\":" : "{\"name\":");
    kit_add_quoted(&data, full.data);
    kit_add(&data, ",\"type\":");
    kit_add_quoted(&data, kind);
    kit_add(&data, ",\"value\":");
    kit_add_quoted(&data, value);
    if (ttl > 0) kit_addf(&data, ",\"ttl\":%ld", ttl);
    else kit_add(&data, ",\"ttl\":null");
    kit_addf(&data, ",\"may_change\":%s}", open ? "true" : "false");
    kit_text_free(&full);
  }
  kit_add(&data, "]}");
  kit_text all = kit_text_new(PART_MAX);
  kit_addf(&all, "%s: %d %s\n", d.name, n, n == 1 ? "record" : "records");
  kit_add(&all, t.data);
  return finish(&all, &data);
}

static void add_input(kit_text *t, const char *name, const char *type, const char *value, long ttl) {
  kit_add(t, "[{\"name\":");
  kit_add_quoted(t, name);
  kit_addf(t, ",\"type\":\"%s\",\"rdata\":", type);
  kit_add_quoted(t, value);
  kit_addf(t, ",\"ttl\":%ld}]", ttl);
}

static int change_cloud(const domain *d, const kit_json *record, const char *type, const char *value, long old_ttl, long ttl,
                        int32_t *status) {
  kit_text body = kit_text_new(SIZE_MAX);
  char path[100];
  const char *name = record_name(record);
  kit_add(&body, "{\"autoCommit\":true,\"strict\":true,\"create\":");
  add_input(&body, name, type, value, ttl);
  kit_add(&body, ",\"delete\":");
  add_input(&body, name, type, record_value(record), old_ttl);
  kit_add(&body, "}");
  snprintf(path, sizeof path, "/domain/%ld/changeset", d->id);
  return api("POST", path, body.data, status) != NULL;
}

/* Only the one record goes out; the others of the zone stay as they are. */
static int change_legacy(const domain *d, const kit_json *record, const char *type, const char *value, int32_t *status) {
  kit_text param = kit_text_new(SIZE_MAX), id = kit_text_new(100);
  const kit_json *given = kit_json_get(record, "id");
  if (kit_json_kind_of(given) == KIT_JSON_TEXT) kit_add(&id, kit_json_text(given, ""));
  else if (kit_json_kind_of(given) == KIT_JSON_NUMBER) kit_add_json(&id, given);
  if (!id.len) { /* without an id netcup would add a second record */
    *status = LEGACY_REFUSED;
    snprintf(last_error, sizeof last_error, "the record has no id");
    return 0;
  }
  kit_addf(&param, ",\"domainname\":\"%s\",\"dnsrecordset\":{\"dnsrecords\":[{\"id\":", d->name);
  kit_add_quoted(&param, id.data);
  kit_add(&param, ",\"hostname\":");
  kit_add_quoted(&param, record_name(record));
  kit_addf(&param, ",\"type\":\"%s\",\"priority\":\"\",\"destination\":", type);
  kit_add_quoted(&param, value);
  kit_add(&param, ",\"deleterecord\":false}]}");
  legacy_call("updateDnsRecords", param.data, status);
  return *status >= 200 && *status < 300;
}

static int32_t records_set(const kit_json *in, int preview) {
  char name[NAME_MAX_LENGTH + 1], value[NAME_MAX_LENGTH + 2], bad[300];
  const char *type = known_type(kit_text_of(in, "type", "A"));
  if (!type) return kit_result_failed("Only A, AAAA and CNAME records can be changed.");
  if (!read_name(kit_text_of(in, "name", ""), name))
    return kit_result_failed("Give the full name of the record, such as home.example.org.");
  const char *problem = value_problem(type, kit_text_of(in, "value", ""), value);
  if (problem) return kit_result_failed("%s Nothing was changed.", problem);
  int may = may_change(type, name, bad);
  if (may < 0)
    return kit_result_failed("The setting \"Records that may be changed\" has an entry that is not like \"A "
                             "home.example.org\": %s", bad);
  if (!may)
    return kit_result_failed("The settings of the package do not allow changing %s %s. An admin can add it under "
                             "\"Records that may be changed\".", type, name);

  entries domains = {0}, records = {0};
  int32_t status = load_domains(&domains);
  if (status) return explain(status);
  domain d;
  if (!domain_of(&domains, name, &d)) return kit_result_failed("The customer account has no domain for %s.", name);
  if ((status = load_records(&d, &records))) return explain(status);
  const kit_json *record = NULL;
  int count = 0;
  for (size_t i = 0; i < records.count; i++) {
    char norm[NAME_MAX_LENGTH + 1];
    kit_text full = kit_text_new(600);
    full_name(record_name(records.items[i]), &d, &full);
    if (same(kit_text_of(records.items[i], "type", ""), type) && read_name(full.data, norm) && !strcmp(norm, name)) {
      record = records.items[i];
      count++;
    }
    kit_text_free(&full);
  }
  if (!count)
    return kit_result_failed("There is no %s record %s yet. Create it once in the CCP of netcup; this package only changes "
                             "records that are there.", type, name);
  if (count > 1)
    return kit_result_failed("There are %d %s records %s, so it is not clear which one is meant. Nothing was changed.",
                             count, type, name);
  if (kit_bool_of(record, "immutable", 0))
    return kit_result_failed("netcup does not let anybody change %s %s.", type, name);

  const char *before = record_value(record);
  long old_ttl = record_ttl(record, &d);
  if (old_ttl <= 0) old_ttl = DEFAULT_TTL;
  long ttl = (long)kit_number_of(in, "ttl", (double)old_ttl);
  if (!d.cloud && ttl != old_ttl)
    return kit_result_failed("%s is not on CloudDNS yet and has one TTL for all its records (%ld seconds). It can only be "
                             "changed in the CCP of netcup; leave ttl out. Nothing was changed.", d.name, old_ttl);
  int changed = !same_value(type, before, value) || ttl != old_ttl;
  kit_text t = kit_text_new(PART_MAX), data = kit_text_new(PART_MAX);
  if (!changed) kit_addf(&t, "%s %s is %s already (TTL %ld). Nothing to change.", type, name, before, old_ttl);
  else {
    kit_addf(&t, "%s %s %s from %s to %s", preview ? "Would change" : "Changed", type, name, before, value);
    if (ttl != old_ttl) kit_addf(&t, ", TTL from %ld to %ld seconds.", old_ttl, ttl);
    else kit_addf(&t, " (TTL %ld).", ttl);
    kit_addf(&t, " Others may still see the old value for up to %ld seconds after netcup's name servers have the new one.",
             old_ttl);
  }
  if (changed && !preview && !(d.cloud ? change_cloud(&d, record, type, value, old_ttl, ttl, &status)
                                       : change_legacy(&d, record, type, value, &status))) {
    kit_text why = kit_text_new(2000);
    add_reason(&why, status);
    return kit_result_failed((status < 0 && status > NO_LEGACY_KEYS) || status >= 500
                                 ? "It is not known whether netcup took the change: %s The same call again is safe, it looks "
                                   "first."
                                 : "netcup did not take the change: %s", why.data);
  }
  kit_addf(&data, "{\"changed\":%s,\"domain\":\"%s\",\"name\":\"%s\",\"type\":\"%s\",\"value\":",
           changed ? "true" : "false", d.name, name, type);
  kit_add_quoted(&data, changed ? value : before);
  kit_add(&data, ",\"previous\":");
  kit_add_quoted(&data, before);
  kit_addf(&data, ",\"ttl\":%ld,\"api\":\"%s\"}", ttl, d.cloud ? "rest" : "legacy");
  return finish(&t, &data);
}

/* ---- The records to choose from in the settings (action "lookup") ---- */

static int32_t lookup_failed(const char *text, const char *de) {
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_add(&t, "{\"failed\":true,\"text\":");
  kit_add_quoted(&t, text);
  kit_add(&t, ",\"de\":{\"text\":");
  kit_add_quoted(&t, de);
  kit_add(&t, "}}");
  kit_result(t.data);
  return 0;
}

static int32_t lookup_trouble(int32_t status) {
  if (status == LEGACY_REFUSED)
    return lookup_failed("netcup's legacy API refuses. Check customer number, legacy API key and API password.",
                         "Die Legacy-API von netcup lehnt ab. Prüf Kundennummer, Legacy-API-Key und API-Passwort.");
  if (status == 401 || strstr(last_error, "authenticationError"))
    return lookup_failed("netcup does not accept the API key. A legacy API key does not work here.",
                         "netcup nimmt den API-Schlüssel nicht an. Ein Legacy-API-Key funktioniert hier nicht.");
  return lookup_failed("netcup did not answer as expected. Try again in a minute.",
                       "netcup hat nicht wie erwartet geantwortet. Versuch es in einer Minute noch einmal.");
}

static int32_t lookup_records(void) {
  entries domains = {0};
  int32_t status = load_domains(&domains);
  if (status) return lookup_trouble(status);
  kit_text t = kit_text_new(SIZE_MAX);
  int n = 0, more = 0, others = 0;
  kit_add(&t, "{\"columns\":[{\"name\":\"Name\"},"
              "{\"name\":\"Type\",\"de\":{\"name\":\"Art\"},\"filter\":true,\"tags\":true},"
              "{\"name\":\"Domain\",\"filter\":true},"
              "{\"name\":\"Points to\",\"de\":{\"name\":\"Zeigt auf\"}}],\"entries\":[");
  for (size_t i = 0; i < domains.count && !more; i++) {
    domain d;
    if (!read_domain(domains.items[i], &d)) continue;
    entries records = {0};
    status = load_records(&d, &records);
    if (status == NO_LEGACY_KEYS) {
      others++;
      continue;
    }
    if (status) return lookup_trouble(status);
    for (size_t j = 0; j < records.count; j++) {
      const kit_json *r = records.items[j];
      const char *type = known_type(kit_text_of(r, "type", ""));
      char name[NAME_MAX_LENGTH + 1];
      kit_text full = kit_text_new(600);
      full_name(record_name(r), &d, &full);
      int good = type && !kit_bool_of(r, "immutable", 0) && read_name(full.data, name);
      kit_text_free(&full);
      if (!good) continue;
      if (t.len > KIT_RESULT_MAX - 3000) {
        more = 1;
        break;
      }
      kit_addf(&t, "%s{\"value\":\"%s %s\",\"note\":", n++ ? "," : "", type, name);
      kit_add_quoted(&t, record_value(r));
      kit_addf(&t, ",\"cells\":[\"%s\",\"%s\",", name, type);
      kit_add_quoted(&t, d.name);
      kit_add(&t, ",");
      kit_add_quoted(&t, record_value(r));
      kit_add(&t, "]}");
    }
  }
  kit_addf(&t, "],\"more\":%s", more ? "true" : "false");
  if (others)
    kit_addf(&t, ",\"hint\":\"Domains that are not on CloudDNS yet are missing here (%d): they need customer "
                 "number, legacy API key and API password.\",\"de\":{\"hint\":\"Domains, die noch nicht auf CloudDNS liegen, fehlen hier (%d): "
                 "Für sie braucht es Kundennummer, Legacy-API-Key und API-Passwort.\"}", others, others);
  kit_add(&t, "}");
  kit_result(t.data);
  return 0;
}

/* ---- ABI ---- */

KIT_EVENT(json, len) {
  (void)json;
  (void)len;
  return 0;
}

/* The key without what copying brings along: only visible ASCII. 0: it cannot be one. */
static int read_key(const char *from) {
  size_t n = 0;
  for (; *from; from++) {
    if (*from <= 0x20 || *from > 0x7e) continue;
    if (*from == '"' || *from == '\\' || n == sizeof key - 1) return 0;
    key[n++] = *from;
  }
  key[n] = 0;
  return n > 0;
}

static int32_t run(const char *tool, const kit_json *in, int preview) {
  if (!strcmp(tool, "domains.list")) return domains_list();
  if (!strcmp(tool, "dns.list")) return records_list(in);
  if (!strcmp(tool, "dns.set")) return records_set(in, preview);
  return kit_fail(1, "Unknown tool.");
}

KIT_ACTION(json, len) {
  const kit_json *call = kit_json_read(json, len);
  if (!call) return kit_fail(1, "The call is not JSON.");
  const char *action = kit_text_of(call, "action", ""), *tool = kit_text_of(call, "tool", "");
  const kit_json *settings = kit_json_get(call, "settings"), *in = kit_json_get(call, "input");
  int ready = read_key(kit_text_of(settings, "api_key", ""));
  allowed = kit_text_of(settings, "changeable", "");
  customer = kit_text_of(settings, "customer_number", "");
  legacy_key = kit_text_of(settings, "legacy_api_key", "");
  legacy_password = kit_text_of(settings, "api_password", "");
  int lookup = !strcmp(action, "lookup");
  if (lookup && strcmp(kit_text_of(call, "setting", ""), "changeable")) return kit_fail(1, "Unknown setting.");
  if (!lookup && strcmp(action, "tool")) return kit_fail(1, "Unknown action.");
  if (!ready)
    return lookup ? lookup_failed("Enter the API key first.", "Trag zuerst den API-Schlüssel ein.")
                  : kit_result_failed("The API key of netcup is missing in the settings of the package.");
  int32_t code = lookup ? lookup_records() : run(tool, in, kit_bool_of(call, "preview", 0));
  legacy_sign_out();
  return code;
}
