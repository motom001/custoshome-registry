/*
 * The omada package of CustosHome: reads the network of a TP-Link Omada controller in the home network (software
 * controller or OC200/OC300) through its Open API, never through the cloud, and changes it where the person allows.
 *
 * Sign-in: an Open API application in client mode (client id and secret); the role "Viewer" lets every read tool
 * work, "Admin" the write tools too. The package asks the controller for an access token (client credentials) and
 * keeps it until shortly before it runs out.
 *
 * Read tools give the common answers in plain words; omada.api.find searches the description of the Open API that
 * the controller itself serves (/v3/api-docs), omada.api.get reads any of its GET endpoints. Write tools first run
 * with "preview": true and then only read and describe; the change comes with the second call after the person
 * confirmed. Secrets of the network (Wi-Fi passwords, VPN keys) are never shown.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"clients.list","input":{...},"preview":false,
 *    "settings":{"address":"https://192.168.1.10:8043","client_id":"…","client_secret":"…","omada_id":""}}
 * and gets plain text through `result`.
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
#include "service_affected.h"

IMPORT("log") int32_t basis_log(int32_t level, const char *text, int32_t len);
IMPORT("store_read") int32_t basis_store_read(const char *key, int32_t key_len);
IMPORT("store_write") int32_t basis_store_write(const char *key, int32_t key_len, const char *value, int32_t len);

/* The result may hold at most 64,000 characters; keep room for the closing line. */
#define RESULT_MAX 60000
/* Lists are read in pages of this size, at most PAGES_MAX pages. */
#define PAGE_SIZE 100
#define PAGES_MAX 10

/* ---- Text built piece by piece ---- */

typedef struct {
  char *s;
  size_t len, cap;
  size_t max; /* 0: RESULT_MAX */
  int cut;
} Text;

static void add(Text *t, const char *fmt, ...) {
  if (t->cut) return;
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if (t->len + (size_t)n > (t->max ? t->max : RESULT_MAX)) {
    t->cut = 1;
    return;
  }
  if (t->len + (size_t)n + 1 > t->cap) {
    size_t cap = t->cap ? t->cap * 2 : 4096;
    while (cap < t->len + (size_t)n + 1) cap *= 2;
    char *s = realloc(t->s, cap);
    if (!s) return;
    t->s = s;
    t->cap = cap;
  }
  va_start(ap, fmt);
  vsnprintf(t->s + t->len, (size_t)n + 1, fmt, ap);
  va_end(ap);
  t->len += (size_t)n;
}

/* A JSON string, escaped. */
static void jstr(Text *t, const char *s) {
  add(t, "\"");
  for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
    if (*p == '"' || *p == '\\') add(t, "\\%c", *p);
    else if (*p < 0x20) add(t, "\\u%04x", *p);
    else add(t, "%c", *p);
  }
  add(t, "\"");
}

static int32_t finish(Text *t) {
  if (t->cut) {
    static const char more[] = "\n… (shortened: more entries exist; narrow with site, query, device, hours or a page)";
    char *s = t->len + sizeof more <= t->cap ? t->s : realloc(t->s, t->len + sizeof more);
    if (s) {
      t->s = s;
      memcpy(t->s + t->len, more, sizeof more - 1);
      t->len += sizeof more - 1;
    }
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

/* ---- The Open API of the controller ---- */

static int contains(const char *hay, const char *needle);

static const char *address, *client_id, *client_secret, *omada_id;
static char token[300];
/* Why the last call failed, in plain words for the assistant, and the error code of the controller (0: none). */
static char problem[400];
static double last_code;

/* Calls <address><path>; the parsed answer, or NULL with `problem` set. */
static JValue *call(const char *method, const char *path, const char *body) {
  Text request = {.max = 4000};
  Text url = {.max = 1000};
  add(&url, "%s%s", address, path);
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"method\":\"%s\",\"headers\":{\"Content-Type\":\"application/json\"", method);
  if (*token) {
    Text auth = {.max = 400};
    add(&auth, "AccessToken=%s", token);
    add(&request, ",\"Authorization\":");
    jstr(&request, auth.s);
  }
  add(&request, "}}");
  if (request.cut) {
    snprintf(problem, sizeof problem, "The request got too long.");
    return NULL;
  }
  last_code = 0;
  problem[0] = 0;
  int32_t status = basis_net(request.s, (int32_t)request.len, body, body ? (int32_t)strlen(body) : 0);
  if (status == -2) {
    snprintf(problem, sizeof problem,
             "The certificate of the controller is not the trusted one. Check and trust it in the settings of the "
             "package.");
    return NULL;
  }
  if (status < 0) {
    snprintf(problem, sizeof problem, "The Omada controller cannot be reached at the address in the settings.");
    return NULL;
  }
  int32_t len = basis_answer_length();
  char *text = malloc((size_t)len + 1);
  if (!text) return NULL;
  size_t got = (size_t)basis_answer_read(text, len);
  text[got] = 0;
  JValue *answer = json_parse(text, got);
  if (status != 200 || !answer) {
    snprintf(problem, sizeof problem, "The Omada controller answered %d%s.", (int)status,
             status == 404 ? " (is the address the one of the controller, with its port?)" : "");
    return NULL;
  }
  double code = json_num(answer, "errorCode", 0);
  if (code != 0) {
    last_code = code;
    snprintf(problem, sizeof problem, "The Omada controller refused: %s (%.0f).", json_str(answer, "msg", "?"),
             code);
    return NULL;
  }
  return answer;
}

/* The kept token, one per connection of the package (several controllers, ADR 0004 of basis-app): "token", "token.<id>". */
static char token_key[64] = "token";

/* The access token: the kept one while it lasts, else a new one. */
static int sign_in(int fresh) {
  if (!fresh) {
    int32_t len = basis_store_read(token_key, (int32_t)strlen(token_key));
    if (len > 0 && len < 1000) {
      char kept[1000];
      size_t got = (size_t)basis_answer_read(kept, len);
      kept[got] = 0;
      JValue *k = json_parse(kept, got);
      const char *t = json_str(k, "token", NULL);
      if (t && json_num(k, "until", 0) > (double)time(NULL) &&
          !strcmp(json_str(k, "client", ""), client_id) && strlen(t) < sizeof token) {
        strcpy(token, t);
        return 1;
      }
    }
  }
  token[0] = 0;
  Text body = {.max = 2000};
  add(&body, "{\"omadacId\":");
  jstr(&body, omada_id);
  add(&body, ",\"client_id\":");
  jstr(&body, client_id);
  add(&body, ",\"client_secret\":");
  jstr(&body, client_secret);
  add(&body, "}");
  JValue *answer = call("POST", "/openapi/authorize/token?grant_type=client_credentials", body.s);
  if (!answer) {
    if (strstr(problem, "refused"))
      snprintf(problem, sizeof problem,
               "The Omada controller does not accept the client id and secret. Check them under Settings of the "
               "package.");
    return 0;
  }
  JValue *result = json_get(answer, "result");
  const char *t = json_str(result, "accessToken", NULL);
  if (!t || strlen(t) >= sizeof token) {
    snprintf(problem, sizeof problem, "The Omada controller gave no access token.");
    return 0;
  }
  strcpy(token, t);
  double lasts = json_num(result, "expiresIn", 7200);
  Text kept = {.max = 1000};
  add(&kept, "{\"token\":");
  jstr(&kept, token);
  add(&kept, ",\"until\":%.0f,\"client\":", (double)time(NULL) + lasts - 300);
  jstr(&kept, client_id);
  add(&kept, "}");
  if (!kept.cut) basis_store_write(token_key, (int32_t)strlen(token_key), kept.s, (int32_t)kept.len);
  return 1;
}

/* A GET with the token; signs in once more when the kept token is no longer accepted. */
static JValue *get(const char *path) {
  JValue *answer = call("GET", path, NULL);
  if (!answer && strstr(problem, "refused") && sign_in(1)) answer = call("GET", path, NULL);
  return answer;
}

/* Error codes of the Open API that mean the access token is no longer good. */
static int token_refused(double code) { return code <= -44110 && code >= -44119; }

/* A change (POST, PUT, PATCH, DELETE). Sent again only when the token was refused, so a change never runs twice. */
static JValue *send(const char *method, const char *path, const char *body) {
  JValue *answer = call(method, path, body ? body : "{}");
  if (!answer && token_refused(last_code) && sign_in(1)) answer = call(method, path, body ? body : "{}");
  if (!answer && last_code != 0 && (contains(problem, "permission") || contains(problem, "privilege") ||
                                    contains(problem, "forbidden") || contains(problem, "not allowed"))) {
    size_t n = strlen(problem);
    snprintf(problem + n, sizeof problem - n,
             " Changing needs an Open API application with the role Admin (or a role that may change this site).");
  }
  return answer;
}

/* All rows of a paged list, as one array (the first page's array, with the others chained on). */
/* How many rows the controller counted for the last list (it may hold more than the pages read). */
static double rows_total;

static JValue *get_all(const char *path) {
  JValue *all = NULL, *last = NULL;
  rows_total = 0;
  for (int page = 1; page <= PAGES_MAX; page++) {
    char p[600];
    snprintf(p, sizeof p, "%s%cpage=%d&pageSize=%d", path, strchr(path, '?') ? '&' : '?', page, PAGE_SIZE);
    JValue *answer = get(p);
    if (!answer) return all;
    JValue *result = json_get(answer, "result");
    JValue *data = json_get(result, "data");
    if (!data || data->type != J_ARRAY) return all;
    int rows = 0;
    for (JValue *r = data->child; r; r = r->next) rows++;
    if (!all) {
      all = data;
      for (last = data->child; last && last->next; last = last->next);
    } else if (data->child) {
      if (last) last->next = data->child;
      else all->child = data->child;
      for (last = data->child; last->next; last = last->next);
    }
    rows_total = json_num(result, "totalRows", 0);
    if (rows < PAGE_SIZE || page * PAGE_SIZE >= rows_total) break;
  }
  return all;
}

/* Ids and MAC addresses as the controller writes them; nothing else ever goes into a path. */
static int safe_part(const char *s) {
  if (!s || !*s || strlen(s) > 80) return 0;
  for (const char *p = s; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
          *p == '_'))
      return 0;
  return 1;
}

static int contains(const char *hay, const char *needle) {
  if (!needle || !*needle) return 1;
  if (!hay) return 0;
  size_t n = strlen(needle);
  for (const char *h = hay; *h; h++) {
    size_t i = 0;
    while (i < n && h[i]) {
      char a = h[i], b = needle[i];
      if (a >= 'A' && a <= 'Z') a += 32;
      if (b >= 'A' && b <= 'Z') b += 32;
      if (a != b) break;
      i++;
    }
    if (i == n) return 1;
  }
  return 0;
}

/* ---- Sites ---- */

static JValue *sites;

/* Loads the sites; with a filter only those whose name or id fits. */
static int load_sites(void) {
  char path[200];
  snprintf(path, sizeof path, "/openapi/v1/%s/sites", omada_id);
  sites = get_all(path);
  return sites != NULL;
}

static int site_fits(const JValue *s, const char *wanted) {
  if (!wanted || !*wanted) return 1;
  return !strcmp(json_str(s, "siteId", ""), wanted) || contains(json_str(s, "name", ""), wanted);
}

/* How many sites the filter leaves; 0 sets `problem`. */
static int count_sites(const char *wanted) {
  int n = 0;
  for (JValue *s = sites ? sites->child : NULL; s; s = s->next)
    if (site_fits(s, wanted) && safe_part(json_str(s, "siteId", ""))) n++;
  if (!n) snprintf(problem, sizeof problem, "No site of the controller fits.");
  return n;
}

#define EACH_SITE(s, wanted)                                    \
  for (JValue *s = sites ? sites->child : NULL; s; s = s->next) \
    if (site_fits(s, wanted) && safe_part(json_str(s, "siteId", "")))

/* ---- Words for figures ---- */

static void duration_text(Text *t, double seconds) {
  if (seconds < 0) return;
  long s = (long)seconds;
  if (s >= 86400) add(t, "%ldd %ldh", s / 86400, s % 86400 / 3600);
  else if (s >= 3600) add(t, "%ldh %ldmin", s / 3600, s % 3600 / 60);
  else add(t, "%ldmin", s / 60);
}

static void size_text(Text *t, double bytes) {
  const char *unit[] = {"B", "KB", "MB", "GB", "TB"};
  int u = 0;
  while (bytes >= 1000 && u < 4) {
    bytes /= 1000;
    u++;
  }
  add(t, u ? "%.1f %s" : "%.0f %s", bytes, unit[u]);
}

static void time_text(Text *t, double ms) {
  time_t s = (time_t)(ms / 1000);
  struct tm tm;
  gmtime_r(&s, &tm);
  add(t, "%04d-%02d-%02d %02d:%02d UTC", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
}

/* The state of a device as the Open API counts it. */
static const char *device_state(double status) {
  switch ((int)status) {
    case 0: return "disconnected";
    case 1: return "connected";
    case 2: return "pending";
    case 3: return "heartbeat missed";
    case 4: return "isolated";
    default: return "unknown";
  }
}

static const char *device_type(const char *type) {
  if (!strcmp(type, "ap")) return "access point";
  if (!strcmp(type, "switch")) return "switch";
  if (!strcmp(type, "gateway")) return "gateway";
  return type;
}

/* ---- Tools ---- */

static JValue *site_devices(const JValue *s) {
  char path[300];
  snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/devices", omada_id, json_str(s, "siteId", ""));
  return get_all(path);
}

static void wan_text(Text *t, const JValue *s, const JValue *gateway) {
  const char *mac = json_str(gateway, "mac", "");
  if (!safe_part(mac)) return;
  char path[300];
  snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/gateways/%s/wan-status", omada_id,
           json_str(s, "siteId", ""), mac);
  JValue *answer = get(path);
  JValue *ports = json_get(answer, "result");
  if (!ports || ports->type != J_ARRAY) {
    add(t, "  Internet: no WAN status from %s\n", json_str(gateway, "name", "the gateway"));
    return;
  }
  for (JValue *p = ports->child; p; p = p->next) {
    /* Ports without a link and without an address are spare ports; they say nothing about the internet. */
    int linked = json_num(p, "status", 0) == 1;
    const char *ip = json_str(p, "ip", "");
    if (!linked && !*ip) continue;
    int online = json_num(p, "internetState", json_num(p, "internetStatus", linked)) == 1;
    add(t, "  Internet over %s: %s", json_str(p, "name", json_str(p, "portDesc", "WAN")),
        online ? "online" : linked ? "link, but no internet" : "no link");
    if (*ip) add(t, ", IP %s", ip);
    const char *isp = json_str(p, "isp", "");
    if (*isp) add(t, ", %s", isp);
    if (json_get(p, "latency")) add(t, ", latency %.0f ms", json_num(p, "latency", 0));
    if (json_get(p, "loss")) add(t, ", loss %.1f%%", json_num(p, "loss", 0));
    if (json_get(p, "rxRate") || json_get(p, "txRate"))
      add(t, ", now down %.1f / up %.1f Mbit/s", json_num(p, "rxRate", 0) * 8 / 1e6,
          json_num(p, "txRate", 0) * 8 / 1e6);
    add(t, "\n");
  }
}

static int32_t network_overview(const JValue *input) {
  const char *wanted = json_str(input, "site", NULL);
  if (!load_sites() || !count_sites(wanted)) return say(problem);
  Text t = {0};
  EACH_SITE(s, wanted) {
    const char *id = json_str(s, "siteId", "");
    add(&t, "Site %s\n", json_str(s, "name", "?"));
    char path[300];
    snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/dashboard/overview-diagram", omada_id, id);
    JValue *o = json_get(get(path), "result");
    if (o) {
      add(&t, "  Gateways: %.0f of %.0f connected; switches: %.0f of %.0f; access points: %.0f of %.0f\n",
          json_num(o, "connectedGatewayNum", 0), json_num(o, "totalGatewayNum", 0),
          json_num(o, "connectedSwitchNum", 0), json_num(o, "totalSwitchNum", 0), json_num(o, "connectedApNum", 0),
          json_num(o, "totalApNum", 0));
      add(&t, "  Clients: %.0f (%.0f wired, %.0f wireless, %.0f guests)\n", json_num(o, "totalClientNum", 0),
          json_num(o, "wiredClientNum", 0), json_num(o, "wirelessClientNum", 0), json_num(o, "guestNum", 0));
    }
    JValue *devices = site_devices(s);
    int gateways = 0;
    for (JValue *d = devices ? devices->child : NULL; d; d = d->next) {
      if (json_num(d, "status", 1) != 1)
        add(&t, "  Not connected: %s (%s), %s\n", json_str(d, "name", "?"), device_type(json_str(d, "type", "?")),
            device_state(json_num(d, "status", -1)));
      if (!strcmp(json_str(d, "type", ""), "gateway")) {
        gateways++;
        wan_text(&t, s, d);
      }
    }
    if (!gateways) add(&t, "  No gateway of Omada here; the internet line is not seen by the controller.\n");
  }
  return finish(&t);
}

static int32_t devices_list(const JValue *input) {
  const char *wanted = json_str(input, "site", NULL);
  const char *query = json_str(input, "query", NULL);
  if (!load_sites() || !count_sites(wanted)) return say(problem);
  Text t = {0};
  int count = 0;
  EACH_SITE(s, wanted) {
    JValue *devices = site_devices(s);
    if (!devices) {
      add(&t, "Site %s: %s\n", json_str(s, "name", "?"), problem);
      continue;
    }
    for (JValue *d = devices->child; d; d = d->next) {
      if (!contains(json_str(d, "name", ""), query) && !contains(json_str(d, "model", ""), query)) continue;
      count++;
      add(&t, "- %s (%s %s, site %s): %s", json_str(d, "name", "?"), device_type(json_str(d, "type", "?")),
          json_str(d, "model", "?"), json_str(s, "name", "?"), device_state(json_num(d, "status", -1)));
      const char *ip = json_str(d, "ip", "");
      if (*ip) add(&t, ", IP %s", ip);
      const char *up = json_str(d, "uptime", "");
      if (*up) add(&t, ", up %s", up);
      if (json_get(d, "cpuUtil")) add(&t, ", CPU %.0f%%", json_num(d, "cpuUtil", 0));
      if (json_get(d, "memUtil")) add(&t, ", memory %.0f%%", json_num(d, "memUtil", 0));
      const char *fw = json_str(d, "firmwareVersion", "");
      if (*fw) add(&t, ", firmware %s", fw);
      const char *uplink = json_str(d, "uplinkDeviceName", "");
      if (*uplink) add(&t, ", uplink %s", uplink);
      add(&t, "\n");
    }
  }
  if (!count && !t.len) return none("No network device fits.");
  Text head = {0};
  add(&head, "%d network %s:\n", count, count == 1 ? "device" : "devices");
  add(&head, "%s", t.s ? t.s : "");
  head.cut |= t.cut;
  return finish(&head);
}

/* Whether a client fits `query`: part of its name, host name, IP, MAC address, vendor, model or Wi-Fi network. */
static int client_fits(const JValue *c, const char *query) {
  static const char *const fields[] = {"name", "hostName", "ip", "mac", "vendor", "model", "ssid"};
  if (!query || !*query) return 1;
  for (size_t i = 0; i < sizeof fields / sizeof *fields; i++)
    if (contains(json_str(c, fields[i], ""), query)) return 1;
  return 0;
}

static int32_t clients_list(const JValue *input) {
  const char *wanted = json_str(input, "site", NULL);
  const char *query = json_str(input, "query", NULL);
  JValue *wireless_only = json_get(input, "wireless");
  if (!load_sites() || !count_sites(wanted)) return say(problem);
  Text t = {0};
  int count = 0;
  EACH_SITE(s, wanted) {
    char path[300];
    snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/clients", omada_id, json_str(s, "siteId", ""));
    JValue *clients = get_all(path);
    if (!clients) {
      add(&t, "Site %s: %s\n", json_str(s, "name", "?"), problem);
      continue;
    }
    for (JValue *c = clients->child; c; c = c->next) {
      const char *name = json_str(c, "name", json_str(c, "hostName", json_str(c, "mac", "?")));
      if (!client_fits(c, query)) continue;
      int wireless = json_true(c, "wireless");
      if (wireless_only && (wireless_only->type == J_TRUE) != wireless) continue;
      count++;
      add(&t, "- %s: %s", name, json_str(c, "ip", "no IP"));
      if (wireless) {
        add(&t, ", Wi-Fi %s at %s", json_str(c, "ssid", "?"), json_str(c, "apName", "?"));
        if (json_get(c, "signalLevel")) add(&t, ", signal %.0f%%", json_num(c, "signalLevel", 0));
        if (json_get(c, "rssi")) add(&t, " (%.0f dBm)", json_num(c, "rssi", 0));
      } else {
        const char *sw = json_str(c, "switchName", json_str(c, "gatewayName", ""));
        if (*sw) {
          add(&t, ", wired at %s", sw);
          if (json_get(c, "port")) add(&t, " port %.0f", json_num(c, "port", 0));
        } else {
          add(&t, ", wired");
        }
      }
      if (json_get(c, "uptime")) {
        add(&t, ", connected ");
        duration_text(&t, json_num(c, "uptime", -1));
      }
      if (json_get(c, "trafficDown") || json_get(c, "trafficUp")) {
        add(&t, ", down ");
        size_text(&t, json_num(c, "trafficDown", 0));
        add(&t, " up ");
        size_text(&t, json_num(c, "trafficUp", 0));
      }
      if (json_true(c, "guest")) add(&t, ", guest");
      if (json_true(c, "blocked")) add(&t, ", blocked");
      add(&t, "\n");
    }
  }
  if (!count && !t.len) return none("No connected client fits.");
  Text head = {0};
  add(&head, "%d connected %s:\n", count, count == 1 ? "client" : "clients");
  add(&head, "%s", t.s ? t.s : "");
  head.cut |= t.cut;
  return finish(&head);
}

/* Every connected client as a finding for CustosHome's page "Found" (ADR 0002): its MAC address, whose first three
 * bytes name the maker of its network card, and its IP address. Only a hint: a maker sells many kinds of devices. */
static int32_t discovery_findings(void) {
  if (!load_sites() || !count_sites(NULL)) return say(problem);
  Text f = {.max = 45000};
  int count = 0;
  EACH_SITE(s, NULL) {
    char path[300];
    snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/clients", omada_id, json_str(s, "siteId", ""));
    JValue *clients = get_all(path);
    if (!clients) continue;
    for (JValue *c = clients->child; c && count < 300; c = c->next) {
      const char *mac = json_str(c, "mac", NULL);
      if (!mac || !*mac) continue;
      const char *ip = json_str(c, "ip", "");
      char source[200];
      snprintf(source, sizeof source, "Omada client %s",
               json_str(c, "name", json_str(c, "hostName", mac)));
      add(&f, "%s{\"type\":\"mac\",\"value\":", count++ ? "," : "");
      jstr(&f, mac);
      if (*ip) {
        add(&f, ",\"host\":");
        jstr(&f, ip);
      }
      add(&f, ",\"source\":");
      jstr(&f, source);
      add(&f, "}");
    }
  }
  Text t = {0};
  add(&t, "{\"text\":\"%d connected %s with MAC address.\",\"data\":{\"findings\":[%s]}}", count,
      count == 1 ? "client" : "clients", f.cut || !f.s ? "" : f.s);
  basis_result(t.s, (int32_t)t.len);
  return 0;
}

static int32_t discovery_findings_tool(const JValue *input) {
  (void)input;
  return discovery_findings();
}

static int32_t logs_list(const JValue *input) {
  const char *wanted = json_str(input, "site", NULL);
  int events = !strcmp(json_str(input, "kind", "alerts"), "events");
  double hours = json_num(input, "hours", 24);
  if (hours < 1) hours = 1;
  if (hours > 720) hours = 720;
  if (!load_sites() || !count_sites(wanted)) return say(problem);
  double end = (double)time(NULL) * 1000, start = end - hours * 3600 * 1000;
  Text t = {0};
  int count = 0;
  EACH_SITE(s, wanted) {
    char path[400];
    snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/logs/%s?filters.timeStart=%.0f&filters.timeEnd=%.0f",
             omada_id, json_str(s, "siteId", ""), events ? "events" : "alerts", start, end);
    JValue *rows = get_all(path);
    if (!rows) {
      add(&t, "Site %s: %s\n", json_str(s, "name", "?"), problem);
      continue;
    }
    for (JValue *r = rows->child; r; r = r->next) {
      count++;
      add(&t, "- ");
      time_text(&t, json_num(r, "time", 0));
      const char *level = json_str(r, "level", "");
      if (*level) add(&t, " [%s]", level);
      add(&t, " %s\n", json_str(r, "content", json_str(r, "key", "?")));
    }
  }
  if (!count && !t.len) {
    Text none = {0};
    add(&none, "No %s in the last %.0f hours.", events ? "events" : "alerts", hours);
    return finish(&none);
  }
  Text head = {0};
  add(&head, "%d %s in the last %.0f hours:\n", count, events ? (count == 1 ? "event" : "events")
                                                              : (count == 1 ? "alert" : "alerts"), hours);
  add(&head, "%s", t.s ? t.s : "");
  head.cut |= t.cut;
  return finish(&head);
}

/* ---- Writing JSON, query strings, compact text of any answer ---- */

/* A parsed value written back as JSON (for the body of a change). */
static void jwrite(Text *t, const JValue *v) {
  if (!v) {
    add(t, "null");
    return;
  }
  switch (v->type) {
    case J_NULL: add(t, "null"); break;
    case J_FALSE: add(t, "false"); break;
    case J_TRUE: add(t, "true"); break;
    case J_NUMBER:
      if (v->number == (double)(long long)v->number && v->number > -1e15 && v->number < 1e15)
        add(t, "%lld", (long long)v->number);
      else add(t, "%.17g", v->number);
      break;
    case J_STRING: jstr(t, v->string); break;
    case J_ARRAY:
    case J_OBJECT:
      add(t, v->type == J_ARRAY ? "[" : "{");
      for (const JValue *c = v->child; c; c = c->next) {
        if (v->type == J_OBJECT) {
          jstr(t, c->key);
          add(t, ":");
        }
        jwrite(t, c);
        if (c->next) add(t, ",");
      }
      add(t, v->type == J_ARRAY ? "]" : "}");
      break;
  }
}

/* Percent-encodes a value for a query string. */
static void qenc(Text *t, const char *s) {
  for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
    if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
        *p == '_' || *p == '.' || *p == '~')
      add(t, "%c", *p);
    else add(t, "%%%02X", *p);
  }
}

static int same_text(const char *a, const char *b);

/* Whether a name ends with "key" or "keys" (networkKeys, s0_legacy_key); a public key is no secret. */
static int key_name(const char *key) {
  size_t n = strlen(key);
  if (n && (key[n - 1] == 's' || key[n - 1] == 'S')) n--;
  if (n < 3 || !((key[n - 3] | 32) == 'k' && (key[n - 2] | 32) == 'e' && (key[n - 1] | 32) == 'y')) return 0;
  return !contains(key, "publickey") && !contains(key, "public_key");
}

/* Keys whose values are secrets of the network (Wi-Fi passwords, VPN keys, RADIUS secrets, the provider's sign-in
 * data); never shown. */
static int secret_key(const char *key) {
  if (!key) return 0;
  static const char *words[] = {"password", "passwd", "pwd", "secret", "psk", "privatekey", "presharedkey",
                                "securitykey", "token", "passphrase", "wpakey", "sharedkey", "authkey",
                                "username", "credential", "networkkey", "community"};
  for (size_t i = 0; i < sizeof words / sizeof *words; i++)
    if (contains(key, words[i])) return 1;
  /* Sign-in data of the provider (PPPoE, L2TP, PPTP) and VPN users: names too. */
  return key_name(key) || same_text(key, "pin") || same_text(key, "user") || same_text(key, "account");
}

static int empty_value(const JValue *v) {
  if (!v || v->type == J_NULL) return 1;
  if (v->type == J_STRING) return !*v->string;
  if (v->type == J_ARRAY || v->type == J_OBJECT) return !v->child;
  return 0;
}

static int scalar(const JValue *v) { return v && v->type != J_ARRAY && v->type != J_OBJECT; }

static int scalar_array(const JValue *v) {
  if (!v || v->type != J_ARRAY) return 0;
  for (const JValue *c = v->child; c; c = c->next)
    if (!scalar(c)) return 0;
  return 1;
}

static void scalar_text(Text *t, const JValue *v) {
  switch (v->type) {
    case J_NULL: add(t, "-"); break;
    case J_FALSE: add(t, "no"); break;
    case J_TRUE: add(t, "yes"); break;
    case J_NUMBER:
      if (v->number == (double)(long long)v->number) add(t, "%lld", (long long)v->number);
      else add(t, "%.2f", v->number);
      break;
    case J_STRING: add(t, "%s", v->string); break;
    default: break;
  }
}

static void indent(Text *t, int n) { add(t, "%*s", n, ""); }

static void render_members(Text *t, const JValue *o, int ind, int depth, int inline_first);

/* The items of an array of objects, each starting with "- ". */
static void render_items(Text *t, const JValue *a, int ind, int depth) {
  for (const JValue *c = a->child; c; c = c->next) {
    indent(t, ind);
    add(t, "- ");
    if (scalar(c)) {
      scalar_text(t, c);
      add(t, "\n");
    } else if (c->type == J_OBJECT) {
      if (!c->child) add(t, "{}\n");
      else render_members(t, c, ind + 2, depth, 1);
    } else {
      add(t, "[…]\n");
    }
  }
}

/* The members of an object as "key: value" lines; empty ones are left out, secrets hidden. */
static void render_members(Text *t, const JValue *o, int ind, int depth, int inline_first) {
  int first = 1;
  for (const JValue *m = o->child; m; m = m->next) {
    if (empty_value(m)) continue;
    if (!(inline_first && first)) indent(t, ind);
    first = 0;
    add(t, "%s: ", m->key ? m->key : "?");
    if (secret_key(m->key)) {
      add(t, "(hidden)\n");
    } else if (scalar(m)) {
      scalar_text(t, m);
      add(t, "\n");
    } else if (scalar_array(m)) {
      for (const JValue *c = m->child; c; c = c->next) {
        scalar_text(t, c);
        if (c->next) add(t, ", ");
      }
      add(t, "\n");
    } else if (depth <= 0) {
      add(t, "…\n");
    } else if (m->type == J_ARRAY) {
      add(t, "\n");
      render_items(t, m, ind + 2, depth - 1);
    } else {
      add(t, "\n");
      render_members(t, m, ind + 2, depth - 1, 0);
    }
  }
  if (first && inline_first) add(t, "\n");
}

/* Any answer of the controller as compact text. */
static void render(Text *t, const JValue *v, int ind, int depth) {
  if (!v || empty_value(v)) {
    indent(t, ind);
    add(t, "(nothing)\n");
  } else if (scalar(v)) {
    indent(t, ind);
    scalar_text(t, v);
    add(t, "\n");
  } else if (scalar_array(v)) {
    indent(t, ind);
    for (const JValue *c = v->child; c; c = c->next) {
      scalar_text(t, c);
      if (c->next) add(t, ", ");
    }
    add(t, "\n");
  } else if (v->type == J_ARRAY) {
    render_items(t, v, ind, depth);
  } else {
    render_members(t, v, ind, depth, 0);
  }
}

/* The rows of a result: the result itself when it is an array, else its "data". */
static JValue *rows_of(JValue *result) {
  if (result && result->type == J_ARRAY) return result;
  JValue *data = json_get(result, "data");
  return data && data->type == J_ARRAY ? data : NULL;
}

/* ---- Finding sites, devices, clients and Wi-Fi networks by name ---- */

static const char *site_id(const JValue *s) { return json_str(s, "siteId", ""); }

/* One site: the one that fits, or the only one. NULL sets `problem`. */
static JValue *one_site(const char *wanted) {
  if (!load_sites() || !count_sites(wanted)) return NULL;
  JValue *found = NULL;
  int n = 0;
  EACH_SITE(s, wanted) {
    if (wanted && *wanted && !strcmp(site_id(s), wanted)) return s;
    found = s;
    n++;
  }
  if (n > 1) {
    snprintf(problem, sizeof problem, "Several sites fit; name one with site.");
    return NULL;
  }
  return found;
}

/* MAC addresses compare without separators and case. */
static void mac_plain(const char *s, char out[13]) {
  int n = 0;
  for (; s && *s && n < 13; s++) {
    char c = *s;
    if (c == ':' || c == '-' || c == '.') continue;
    if (c >= 'a' && c <= 'z') c -= 32;
    out[n++] = c;
  }
  out[n < 13 ? n : 12] = 0;
  if (n != 12) out[0] = 0;
  for (int i = 0; out[i]; i++)
    if (!((out[i] >= '0' && out[i] <= '9') || (out[i] >= 'A' && out[i] <= 'F'))) out[0] = 0;
}

static int mac_eq(const char *a, const char *b) {
  char x[13], y[13];
  mac_plain(a, x);
  mac_plain(b, y);
  return *x && !strcmp(x, y);
}

/* A MAC address as the Open API writes it: AA-BB-CC-DD-EE-FF; empty if it is none. */
static void mac_api(const char *s, char out[18]) {
  char p[13];
  mac_plain(s, p);
  out[0] = 0;
  if (!*p) return;
  snprintf(out, 18, "%c%c-%c%c-%c%c-%c%c-%c%c-%c%c", p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9],
           p[10], p[11]);
}

static int same_text(const char *a, const char *b) {
  if (!a || !b) return 0;
  for (; *a && *b; a++, b++) {
    char x = *a, y = *b;
    if (x >= 'A' && x <= 'Z') x += 32;
    if (y >= 'A' && y <= 'Z') y += 32;
    if (x != y) return 0;
  }
  return !*a && !*b;
}

/* The rows of `list` whose `fields` fit `query`: exactly (MAC, id or one of the names), or else as part of a name.
 * Sets *row and returns 1 for exactly one; else `problem` names the choices. */
typedef struct {
  JValue *row, *site;
} Found;

static int pick(Found *exact, int n_exact, Found *part, int n_part, Found *out, const char *what,
                const char *query) {
  if (n_exact == 1 || (n_exact == 0 && n_part == 1)) {
    *out = n_exact ? exact[0] : part[0];
    return 1;
  }
  Found *list = n_exact ? exact : part;
  int n = n_exact ? n_exact : n_part;
  if (!n) {
    snprintf(problem, sizeof problem, "No %s fits \"%s\".", what, query);
    return 0;
  }
  Text t = {.max = sizeof problem - 1};
  add(&t, "Several %ss fit \"%s\": ", what, query);
  for (int i = 0; i < n && i < 8; i++)
    add(&t, "%s%s (%s)", i ? ", " : "", json_str(list[i].row, "name", json_str(list[i].row, "hostName", "?")),
        json_str(list[i].row, "mac", json_str(list[i].row, "id", "?")));
  add(&t, ". Name one exactly or give its MAC address.");
  snprintf(problem, sizeof problem, "%s", t.s ? t.s : "Several fit.");
  return 0;
}

#define FOUND_MAX 32

/* A network device by name or MAC address. */
static int find_device(const char *wanted, const char *query, Found *out) {
  if (!query || !*query) {
    snprintf(problem, sizeof problem, "Name the network device (name or MAC address).");
    return 0;
  }
  if (!load_sites() || !count_sites(wanted)) return 0;
  Found exact[FOUND_MAX], part[FOUND_MAX];
  int ne = 0, np = 0;
  EACH_SITE(s, wanted) {
    JValue *devices = site_devices(s);
    for (JValue *d = devices ? devices->child : NULL; d; d = d->next) {
      if (mac_eq(json_str(d, "mac", ""), query) || same_text(json_str(d, "name", ""), query)) {
        if (ne < FOUND_MAX) exact[ne++] = (Found){d, s};
      } else if (contains(json_str(d, "name", ""), query) || contains(json_str(d, "model", ""), query)) {
        if (np < FOUND_MAX) part[np++] = (Found){d, s};
      }
    }
  }
  return pick(exact, ne, part, np, out, "network device", query);
}

static int client_fits_exactly(const JValue *c, const char *query) {
  return mac_eq(json_str(c, "mac", ""), query) || same_text(json_str(c, "name", ""), query) ||
         same_text(json_str(c, "hostName", ""), query) || !strcmp(json_str(c, "ip", ""), query);
}

/* A client by name, IP or MAC address: connected ones first, then the known ones that are offline now. */
static int find_client(const char *wanted, const char *query, Found *out) {
  if (!query || !*query) {
    snprintf(problem, sizeof problem, "Name the client (name, IP or MAC address).");
    return 0;
  }
  if (!load_sites() || !count_sites(wanted)) return 0;
  Found exact[FOUND_MAX], part[FOUND_MAX];
  int ne = 0, np = 0;
  for (int known = 0; known < 2 && !ne && !np; known++) {
    EACH_SITE(s, wanted) {
      char path[300];
      snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/%s", omada_id, site_id(s),
               known ? "insight/clients" : "clients");
      JValue *clients = get_all(path);
      for (JValue *c = clients ? clients->child : NULL; c; c = c->next) {
        if (client_fits_exactly(c, query)) {
          if (ne < FOUND_MAX) exact[ne++] = (Found){c, s};
        } else if (contains(json_str(c, "name", ""), query) || contains(json_str(c, "hostName", ""), query)) {
          if (np < FOUND_MAX) part[np++] = (Found){c, s};
        }
      }
    }
  }
  if (!ne && !np) {
    /* A MAC address the controller does not list (yet): use it as given, in the one site. */
    char mac[18];
    mac_api(query, mac);
    JValue *s = *mac ? one_site(wanted) : NULL;
    if (s) {
      JValue *row = json_parse("{}", 2);
      JValue *m = calloc(1, sizeof *m);
      if (row && m) {
        m->type = J_STRING;
        m->key = strdup("mac");
        m->string = strdup(mac);
        row->child = m;
        *out = (Found){row, s};
        return 1;
      }
    }
  }
  return pick(exact, ne, part, np, out, "client", query);
}

static const char *client_name(const JValue *c) {
  return json_str(c, "name", json_str(c, "hostName", json_str(c, "mac", "?")));
}

/* ---- More read tools ---- */

static int32_t sites_list(const JValue *input) {
  (void)input;
  if (!load_sites()) return say(problem);
  Text t = {0};
  int n = 0;
  for (JValue *s = sites ? sites->child : NULL; s; s = s->next) n++;
  add(&t, "%d %s:\n", n, n == 1 ? "site" : "sites");
  for (JValue *s = sites ? sites->child : NULL; s; s = s->next) {
    add(&t, "- %s (id %s)", json_str(s, "name", "?"), site_id(s));
    const char *v = json_str(s, "region", "");
    if (*v) add(&t, ", region %s", v);
    v = json_str(s, "timeZone", "");
    if (*v) add(&t, ", time zone %s", v);
    v = json_str(s, "scenario", "");
    if (*v) add(&t, ", scenario %s", v);
    if (json_true(s, "primary")) add(&t, ", default site");
    add(&t, "\n");
  }
  return finish(&t);
}

static const char *security_text(double security) {
  switch ((int)security) {
    case 0: return "open";
    case 2: return "WPA Enterprise";
    case 3: return "WPA Personal";
    case 4:
    case 5: return "PPSK";
    default: return "other security";
  }
}

static void bands_text(Text *t, double band) {
  int b = (int)band, any = 0;
  if (b & 1) add(t, "%s2.4", any++ ? "/" : "");
  if (b & 2) add(t, "%s5", any++ ? "/" : "");
  if (b & 4) add(t, "%s6", any++ ? "/" : "");
  if (any) add(t, " GHz");
}

/* Calls fn for every SSID of the sites that fit; stops when fn returns 1. */
typedef int (*SsidFn)(JValue *site, JValue *group, JValue *ssid, void *data);

static int each_ssid(const char *wanted, SsidFn fn, void *data, Text *errors) {
  EACH_SITE(s, wanted) {
    char path[300];
    snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/wireless-network/wlans", omada_id, site_id(s));
    JValue *groups = rows_of(json_get(get(path), "result"));
    if (!groups) {
      if (errors) add(errors, "Site %s: %s\n", json_str(s, "name", "?"), problem);
      continue;
    }
    for (JValue *g = groups->child; g; g = g->next) {
      const char *gid = json_str(g, "id", json_str(g, "wlanId", ""));
      if (!safe_part(gid)) continue;
      snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/wireless-network/wlans/%s/ssids", omada_id, site_id(s),
               gid);
      JValue *ssids = get_all(path);
      for (JValue *x = ssids ? ssids->child : NULL; x; x = x->next)
        if (fn(s, g, x, data)) return 1;
    }
  }
  return 0;
}

static int ssid_line(JValue *s, JValue *g, JValue *x, void *data) {
  Text *t = data;
  add(t, "- %s (site %s, WLAN group %s): ", json_str(x, "name", "?"), json_str(s, "name", "?"),
      json_str(g, "name", "?"));
  JValue *on = json_get(x, "enable");
  if (!on) on = json_get(x, "ssidEnable");
  if (on) add(t, "%s, ", on->type == J_TRUE ? "on" : "off");
  bands_text(t, json_num(x, "band", 0));
  add(t, ", %s", security_text(json_num(x, "security", -1)));
  if (json_get(x, "broadcast") && !json_true(x, "broadcast")) add(t, ", hidden");
  if (json_true(x, "guestNetEnable")) add(t, ", guest network");
  if (json_true(x, "vlanEnable")) add(t, ", VLAN %.0f", json_num(x, "vlanId", 0));
  add(t, ", id %s\n", json_str(x, "id", json_str(x, "ssidId", "?")));
  return 0;
}

static int32_t wlans_list(const JValue *input) {
  const char *wanted = json_str(input, "site", NULL);
  if (!load_sites() || !count_sites(wanted)) return say(problem);
  Text t = {0};
  each_ssid(wanted, ssid_line, &t, &t);
  if (!t.len) return none("No Wi-Fi network (SSID) is set up.");
  return finish(&t);
}

static int32_t networks_list(const JValue *input) {
  const char *wanted = json_str(input, "site", NULL);
  if (!load_sites() || !count_sites(wanted)) return say(problem);
  Text t = {0};
  EACH_SITE(s, wanted) {
    char path[300];
    snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/lan-networks", omada_id, site_id(s));
    JValue *nets = get_all(path);
    if (!nets) {
      add(&t, "Site %s: %s\n", json_str(s, "name", "?"), problem);
      continue;
    }
    add(&t, "Site %s:\n", json_str(s, "name", "?"));
    for (JValue *n = nets->child; n; n = n->next) {
      add(&t, "- %s: ", json_str(n, "name", "?"));
      const char *vlans = json_str(n, "vlans", "");
      if (*vlans) add(&t, "VLANs %s", vlans);
      else add(&t, "VLAN %.0f", json_num(n, "vlan", 1));
      const char *subnet = json_str(n, "gatewaySubnet", "");
      if (*subnet) add(&t, ", subnet %s", subnet);
      JValue *dhcp = json_get(n, "dhcpSettingsVO");
      if (dhcp && json_get(dhcp, "enable")) add(&t, ", DHCP %s", json_true(dhcp, "enable") ? "on" : "off");
      const char *domain = json_str(n, "domain", "");
      if (*domain) add(&t, ", domain %s", domain);
      if (json_num(n, "application", 0) == 1) add(&t, ", switches only");
      if (json_true(n, "igmpSnoopEnable")) add(&t, ", IGMP snooping");
      if (json_true(n, "primary")) add(&t, ", default network");
      add(&t, ", id %s\n", json_str(n, "id", "?"));
    }
  }
  return finish(&t);
}

/* GET <site path>/<rest> and render it under a heading. */
static void section(Text *t, const char *heading, const JValue *s, const char *rest, int depth) {
  char path[400];
  snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/%s", omada_id, site_id(s), rest);
  JValue *answer = get(path);
  add(t, "%s:\n", heading);
  if (!answer) add(t, "  %s\n", problem);
  else render(t, json_get(answer, "result"), 2, depth);
}

static int32_t devices_get(const JValue *input) {
  Found f;
  if (!find_device(json_str(input, "site", NULL), json_str(input, "device", NULL), &f)) return say(problem);
  const char *mac = json_str(f.row, "mac", "");
  if (!safe_part(mac)) return say("The device has no usable MAC address.");
  const char *type = json_str(f.row, "type", "");
  Text t = {0};
  add(&t, "%s (%s, site %s)\n", json_str(f.row, "name", "?"), device_type(type), json_str(f.site, "name", "?"));
  render(&t, f.row, 2, 2);
  char rest[200];
  if (!strcmp(type, "ap")) {
    snprintf(rest, sizeof rest, "aps/%s", mac);
    section(&t, "Access point", f.site, rest, 2);
    snprintf(rest, sizeof rest, "aps/%s/radios", mac);
    section(&t, "Radios (wp2g, wp5g, wp6g: channel, width, power, utilisation)", f.site, rest, 2);
  } else if (!strcmp(type, "switch")) {
    snprintf(rest, sizeof rest, "switches/%s", mac);
    section(&t, "Switch", f.site, rest, 2);
  } else if (!strcmp(type, "gateway")) {
    snprintf(rest, sizeof rest, "gateways/%s", mac);
    section(&t, "Gateway", f.site, rest, 2);
    snprintf(rest, sizeof rest, "gateways/%s/wan-status", mac);
    section(&t, "WAN ports", f.site, rest, 2);
  }
  snprintf(rest, sizeof rest, "devices/%s/latest-firmware-info", mac);
  char path[400];
  snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/%s", omada_id, site_id(f.site), rest);
  JValue *fw = json_get(get(path), "result");
  if (fw) {
    const char *cur = json_str(fw, "curFwVer", ""), *last = json_str(fw, "lastFwVer", "");
    add(&t, "Firmware: %s", *cur ? cur : "?");
    if (*last && strcmp(cur, last)) add(&t, ", newer: %s", last);
    else add(&t, ", up to date");
    add(&t, "\n");
  }
  return finish(&t);
}

static const char *speed_text(double code) {
  switch ((int)code) {
    case 1: return "10 Mbit/s";
    case 2: return "100 Mbit/s";
    case 3: return "1 Gbit/s";
    case 4: return "10 Gbit/s";
    default: return NULL;
  }
}

static int32_t ports_list(const JValue *input) {
  const char *wanted = json_str(input, "site", NULL);
  const char *device = json_str(input, "device", NULL);
  double only = json_num(input, "port", 0);
  JValue *sw = NULL;
  if (device && *device) {
    Found f;
    if (!find_device(wanted, device, &f)) return say(problem);
    sw = f.row;
  } else if (!load_sites() || !count_sites(wanted)) {
    return say(problem);
  }
  Text t = {0};
  int count = 0;
  EACH_SITE(s, wanted) {
    char path[300];
    snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/switches/ports/overview", omada_id, site_id(s));
    JValue *ports = get_all(path);
    if (!ports) {
      add(&t, "Site %s: %s\n", json_str(s, "name", "?"), problem);
      continue;
    }
    snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/switches/ports/poe-info", omada_id, site_id(s));
    JValue *poe = get_all(path);
    for (JValue *p = ports->child; p; p = p->next) {
      if (sw && !mac_eq(json_str(p, "switchMac", ""), json_str(sw, "mac", ""))) continue;
      double port = json_num(p, "port", 0);
      if (only && port != only) continue;
      count++;
      add(&t, "- %s port %.0f", json_str(p, "switchName", "?"), port);
      const char *name = json_str(p, "portName", "");
      if (*name) add(&t, " (%s)", name);
      add(&t, ": ");
      JValue *st = json_get(p, "portStatus");
      if (json_true(p, "disable")) add(&t, "switched off");
      else if (json_num(st, "linkStatus", 0) == 1) {
        const char *sp = speed_text(json_num(st, "linkSpeed", 0));
        add(&t, "link up%s%s%s", sp ? " " : "", sp ? sp : "", json_num(st, "duplex", 2) == 1 ? " half duplex" : "");
      } else add(&t, "no link");
      if (json_true(p, "supportPoe")) {
        add(&t, ", PoE %s", json_num(p, "poe", 0) == 1 ? "on" : "off");
        for (JValue *q = poe ? poe->child : NULL; q; q = q->next)
          if (json_num(q, "port", -1) == port && mac_eq(json_str(q, "switchMac", ""), json_str(p, "switchMac", ""))) {
            if (json_num(q, "power", 0) > 0) add(&t, " %.1f W", json_num(q, "power", 0));
            const char *cls = json_str(q, "pdClass", "");
            if (*cls) add(&t, " (class %s)", cls);
          }
      }
      const char *profile = json_str(p, "profileName", "");
      if (*profile) add(&t, ", profile %s", profile);
      if (json_true(p, "profileOverrideEnable")) add(&t, " (overridden)");
      const char *op = json_str(p, "operation", "");
      if (*op && strcmp(op, "SWITCHING")) add(&t, ", %s", op);
      if (json_true(st, "stpDiscarding")) add(&t, ", STP blocks");
      if (json_get(st, "rx") || json_get(st, "tx")) {
        add(&t, ", received ");
        size_text(&t, json_num(st, "rx", 0));
        add(&t, " sent ");
        size_text(&t, json_num(st, "tx", 0));
      }
      add(&t, "\n");
    }
  }
  if (!count && !t.len) return none("No switch port fits.");
  Text head = {0};
  add(&head, "%d switch %s:\n%s", count, count == 1 ? "port" : "ports", t.s ? t.s : "");
  head.cut |= t.cut;
  return finish(&head);
}

static int32_t clients_get(const JValue *input) {
  Found f;
  if (!find_client(json_str(input, "site", NULL), json_str(input, "client", NULL), &f)) return say(problem);
  const char *mac = json_str(f.row, "mac", "");
  if (!safe_part(mac)) return say("The client has no usable MAC address.");
  char path[400];
  snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/clients/%s", omada_id, site_id(f.site), mac);
  JValue *answer = get(path);
  Text t = {0};
  add(&t, "%s (site %s)\n", client_name(f.row), json_str(f.site, "name", "?"));
  render(&t, answer ? json_get(answer, "result") : f.row, 2, 2);
  return finish(&t);
}

/* One line of the known clients. `now` is its row among the connected clients, or NULL when it is offline: the known
 * list gives a connected client the start of its connection as "lastSeen", which reads as if it were long gone. */
static void known_line(Text *t, const JValue *c, const JValue *now) {
  add(t, "- %s (%s)", client_name(c), json_str(c, "mac", "?"));
  const char *v = json_str(now, "ip", json_str(c, "ip", ""));
  if (*v) add(t, ", IP %s", v);
  v = json_str(c, "ssid", "");
  if (*v) add(t, ", Wi-Fi %s", v);
  else if (json_get(c, "wireless") && !json_true(c, "wireless")) add(t, ", wired");
  if (now) {
    add(t, ", online now");
    if (json_get(now, "uptime")) {
      add(t, ", connected ");
      duration_text(t, json_num(now, "uptime", -1));
    }
  } else if (json_get(c, "lastSeen")) {
    add(t, ", last seen ");
    time_text(t, json_num(c, "lastSeen", 0));
  }
  if (json_true(c, "guest")) add(t, ", guest");
  if (json_true(c, "block") || json_true(c, "blocked")) add(t, ", blocked");
  add(t, "\n");
}

static const JValue *row_with_mac(const JValue *rows, const char *mac) {
  for (const JValue *c = rows ? rows->child : NULL; c; c = c->next)
    if (*mac && mac_eq(json_str(c, "mac", ""), mac)) return c;
  return NULL;
}

static int32_t clients_known(const JValue *input) {
  const char *wanted = json_str(input, "site", NULL);
  const char *query = json_str(input, "query", NULL);
  double hours = json_num(input, "hours", 0);
  if (!load_sites() || !count_sites(wanted)) return say(problem);
  Text t = {0};
  int count = 0;
  double end = (double)time(NULL) * 1000;
  EACH_SITE(s, wanted) {
    Text path = {.max = 800};
    add(&path, "/openapi/v1/%s/sites/%s/insight/clients?sorts.lastSeen=desc", omada_id, site_id(s));
    if (hours > 0)
      add(&path, "&filters.timeStart=%.0f&filters.timeEnd=%.0f", end - (hours > 8760 ? 8760 : hours) * 3600e3,
          end);
    if (query && *query) {
      add(&path, "&searchKey=");
      qenc(&path, query);
    }
    JValue *rows = get_all(path.s);
    if (!rows) {
      add(&t, "Site %s: %s\n", json_str(s, "name", "?"), problem);
      continue;
    }
    char online_path[300];
    snprintf(online_path, sizeof online_path, "/openapi/v1/%s/sites/%s/clients", omada_id, site_id(s));
    JValue *online = get_all(online_path);
    if (!online)
      add(&t, "Site %s: who is online now cannot be read (%s), so \"last seen\" may be the start of a connection.\n",
          json_str(s, "name", "?"), problem);
    /* Connected clients the controller's own search leaves out: it knows neither IP address nor model, and the time
     * range goes by the start of the connection. */
    for (JValue *c = online ? online->child : NULL; c; c = c->next) {
      if (!client_fits(c, query) || row_with_mac(rows, json_str(c, "mac", ""))) continue;
      count++;
      known_line(&t, c, c);
    }
    for (JValue *c = rows->child; c; c = c->next) {
      count++;
      known_line(&t, c, row_with_mac(online, json_str(c, "mac", "")));
    }
  }
  if (!count && !t.len) return none("No known client fits.");
  Text head = {0};
  add(&head, "%d known %s (online and offline):\n%s", count, count == 1 ? "client" : "clients", t.s ? t.s : "");
  head.cut |= t.cut;
  return finish(&head);
}

/* Areas of settings and insights: a name for the assistant and the path below the site. */
typedef struct {
  const char *area, *heading, *path;
  int paged;
  int times; /* 0: none, 1: start and end in seconds, 2: in milliseconds */
} Area;

static const Area SETTINGS[] = {
    {"internet", "Internet (WAN ports and load balancing)", "internet", 0, 0},
    {"firewall", "Firewall", "firewall", 0, 0},
    {"gateway_acls", "Gateway ACL rules", "acls/osg-acls", 1, 0},
    {"switch_acls", "Switch ACL rules", "acls/osw-acls", 1, 0},
    {"ap_acls", "Access point ACL rules", "acls/eap-acls", 1, 0},
    {"port_forwardings", "Port forwardings", "nat/port-forwardings", 1, 0},
    {"one_to_one_nat", "One-to-one NAT", "nat/one-to-one-nat", 1, 0},
    {"static_routes", "Static routes", "routing/static-routings", 1, 0},
    {"policy_routes", "Policy routes", "routing/policy-routings", 1, 0},
    {"dhcp_reservations", "DHCP reservations", "setting/service/dhcp", 1, 0},
    {"dhcp_leases", "DHCP leases", "setting/service/dhcp/user-list", 1, 0},
    {"ddns", "Dynamic DNS", "setting/service/ddns", 1, 0},
    {"lan_dns", "LAN DNS entries", "setting/lan/dns", 1, 0},
    {"vpn", "VPN", "vpn", 0, 0},
    {"wireguard", "WireGuard", "vpn/wireguards", 1, 0},
    {"wireguard_peers", "WireGuard peers", "vpn/wireguard-peers", 1, 0},
    {"vpn_tunnels", "VPN tunnels now", "setting/vpn/stats/tunnel", 1, 0},
    {"port_profiles", "Switch port profiles", "lan-profiles", 1, 0},
    {"ap_groups", "Access point groups", "ap-groups", 1, 0},
    {"ip_groups", "IP and port groups", "profiles/groups", 0, 0},
    {"time_ranges", "Time ranges", "time-range-profiles", 0, 0},
    {"rate_limits", "Rate limit profiles", "rate-limit-profiles", 0, 0},
    {"radius", "RADIUS profiles", "profiles/radius", 0, 0},
    {"ntp", "NTP", "setting/ntp", 0, 0},
};

static const Area INSIGHTS[] = {
    {"dashboard", "Network overview", "dashboard/card/overview", 0, 0},
    {"wifi_summary", "Wi-Fi summary", "dashboard/wifi-summary", 0, 1},
    {"traffic", "Traffic over time", "dashboard/traffic-activities", 0, 1},
    {"traffic_distribution", "Traffic by kind", "dashboard/traffic-distribution", 0, 1},
    {"isp_load", "Load of the internet line", "dashboard/isp-load", 0, 1},
    {"channels", "Channels in use", "dashboard/channels", 0, 0},
    {"interference", "Strongest interference", "dashboard/top-interference", 0, 0},
    {"retries", "Retried and dropped Wi-Fi packets", "dashboard/retry-dropped-rate", 0, 1},
    {"top_aps", "Busiest access points", "dashboard/top-aps", 0, 1},
    {"active_clients", "Most active clients", "dashboard/active-clients", 0, 0},
    {"poe_usage", "PoE power used", "dashboard/poe-usage", 0, 0},
    {"switch_summary", "Switch summary", "dashboard/switch-summary", 0, 1},
    {"health", "Health of the network over time", "health/timeline", 0, 2},
    {"rogue_aps", "Foreign access points nearby", "insight/rogueaps", 1, 0},
    {"wids", "Wireless intrusion detection", "insight/wids", 1, 0},
    {"vpn_status", "VPN status", "setting/vpn/stats/tunnel", 1, 0},
};

static const Area *area_of(const Area *list, size_t n, const char *name) {
  for (size_t i = 0; i < n; i++)
    if (name && !strcmp(list[i].area, name)) return &list[i];
  return NULL;
}

static int32_t area_read(const JValue *input, const Area *list, size_t n) {
  const char *wanted = json_str(input, "site", NULL);
  const Area *a = area_of(list, n, json_str(input, "area", ""));
  if (!a) {
    Text t = {0};
    add(&t, "Name an area: ");
    for (size_t i = 0; i < n; i++) add(&t, "%s%s", i ? ", " : "", list[i].area);
    add(&t, ".");
    return finish(&t);
  }
  double hours = json_num(input, "hours", 24);
  if (hours < 1) hours = 1;
  if (hours > 720) hours = 720;
  if (!load_sites() || !count_sites(wanted)) return say(problem);
  double end = (double)time(NULL);
  Text t = {0};
  EACH_SITE(s, wanted) {
    char path[500];
    int n0 = snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/%s", omada_id, site_id(s), a->path);
    if (a->times == 1)
      snprintf(path + n0, sizeof path - (size_t)n0, "?start=%.0f&end=%.0f", end - hours * 3600, end);
    else if (a->times == 2)
      snprintf(path + n0, sizeof path - (size_t)n0, "?start=%.0f&end=%.0f", (end - hours * 3600) * 1000,
               end * 1000);
    add(&t, "Site %s, %s", json_str(s, "name", "?"), a->heading);
    if (a->times) add(&t, " (last %.0f hours)", hours);
    add(&t, ":\n");
    if (a->paged) {
      JValue *rows = get_all(path);
      int n = 0;
      for (JValue *r = rows ? rows->child : NULL; r; r = r->next) n++;
      if (!rows) add(&t, "  %s\n", problem);
      else {
        add(&t, "  %d %s", n, n == 1 ? "entry" : "entries");
        if (rows_total > n) add(&t, " of %.0f (more exist: read further pages with omada.api.read and query page)", rows_total);
        add(&t, "\n");
        render(&t, rows, 2, 4);
      }
    } else {
      JValue *answer = get(path);
      if (!answer) add(&t, "  %s\n", problem);
      else render(&t, json_get(answer, "result"), 2, 4);
    }
  }
  return finish(&t);
}

static int32_t settings_read(const JValue *input) {
  return area_read(input, SETTINGS, sizeof SETTINGS / sizeof *SETTINGS);
}

static int32_t insights_read(const JValue *input) {
  return area_read(input, INSIGHTS, sizeof INSIGHTS / sizeof *INSIGHTS);
}

static int32_t firmware_list(const JValue *input) {
  const char *wanted = json_str(input, "site", NULL);
  if (!load_sites() || !count_sites(wanted)) return say(problem);
  Text t = {0};
  int newer = 0, count = 0;
  EACH_SITE(s, wanted) {
    JValue *devices = site_devices(s);
    for (JValue *d = devices ? devices->child : NULL; d; d = d->next) {
      const char *mac = json_str(d, "mac", "");
      if (!safe_part(mac)) continue;
      count++;
      char path[400];
      snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/devices/%s/latest-firmware-info", omada_id, site_id(s),
               mac);
      JValue *fw = json_get(get(path), "result");
      const char *cur = json_str(fw, "curFwVer", json_str(d, "firmwareVersion", "?"));
      const char *last = json_str(fw, "lastFwVer", "");
      add(&t, "- %s (%s %s): %s", json_str(d, "name", "?"), device_type(json_str(d, "type", "?")),
          json_str(d, "model", "?"), cur);
      if (!fw) add(&t, ", newest version unknown (%s)", problem);
      else if (*last && strcmp(cur, last)) {
        newer++;
        add(&t, ", newer: %s", last);
        const char *log = json_str(fw, "fwReleaseLog", "");
        if (*log) {
          add(&t, "\n  Changes: ");
          int i = 0;
          for (const char *p = log; *p && i < 400; p++, i++) add(&t, "%c", *p == '\n' || *p == '\r' ? ' ' : *p);
          if (strlen(log) > 400) add(&t, "…");
        }
      } else add(&t, ", up to date");
      add(&t, "\n");
    }
  }
  if (!count) return none("No network device.");
  Text head = {0};
  add(&head, "%d of %d network devices have a newer firmware:\n%s", newer, count, t.s ? t.s : "");
  head.cut |= t.cut;
  return finish(&head);
}

/* ---- The whole Open API: find, read, change ---- */

static JValue *spec;

static JValue *ref_of(JValue *s) {
  for (int i = 0; s && i < 10; i++) {
    const char *ref = json_str(s, "$ref", NULL);
    if (!ref) return s;
    const char *name = strrchr(ref, '/');
    s = json_get(json_get(json_get(spec, "components"), "schemas"), name ? name + 1 : ref);
  }
  return s;
}

/* The fields of a schema as one line each, nested ones with a dot, at most `depth` deep. */
static void schema_fields(Text *t, JValue *s, int depth, const char *prefix, int ind, int *lines) {
  s = ref_of(s);
  if (!s || *lines > 60) return;
  JValue *items = json_get(s, "items");
  if (items) {
    char p[200];
    snprintf(p, sizeof p, "%s[]", prefix);
    schema_fields(t, items, depth, p, ind, lines);
    return;
  }
  JValue *all = json_get(s, "allOf");
  if (all && all->type == J_ARRAY) {
    for (JValue *a = all->child; a; a = a->next) schema_fields(t, a, depth, prefix, ind, lines);
    return;
  }
  JValue *props = json_get(s, "properties");
  if (!props || depth <= 0) return;
  JValue *required = json_get(s, "required");
  for (JValue *p = props->child; p && *lines <= 60; p = p->next) {
    JValue *v = ref_of(p);
    const char *type = json_str(v, "type", json_get(v, "properties") ? "object" : json_get(v, "items") ? "array" : "");
    int req = 0;
    for (JValue *r = required ? required->child : NULL; r; r = r->next)
      if (r->type == J_STRING && !strcmp(r->string, p->key)) req = 1;
    indent(t, ind);
    add(t, "%s%s%s: %s", prefix, p->key, req ? " (required)" : "", type);
    JValue *e = json_get(v, "enum");
    if (e && e->child) {
      add(t, " (");
      for (JValue *x = e->child; x; x = x->next) {
        scalar_text(t, x);
        if (x->next) add(t, "|");
      }
      add(t, ")");
    }
    const char *d = json_str(v, "description", json_str(p, "description", ""));
    if (*d) {
      add(t, " – ");
      int i = 0;
      for (const char *c = d; *c && i < 160; c++, i++) add(t, "%c", *c == '\n' || *c == '\r' ? ' ' : *c);
    }
    add(t, "\n");
    (*lines)++;
    if (depth > 1 && (json_get(v, "properties") || json_get(v, "items") || json_get(v, "allOf"))) {
      char np[200];
      snprintf(np, sizeof np, "%s%s.", prefix, p->key);
      schema_fields(t, p, depth - 1, np, ind, lines);
    }
  }
}

static int words_fit(const char *query, const char *a, const char *b, const char *c, const char *d) {
  char word[80];
  const char *q = query;
  while (*q) {
    while (*q == ' ') q++;
    size_t n = 0;
    while (q[n] && q[n] != ' ' && n < sizeof word - 1) n++;
    if (!n) break;
    memcpy(word, q, n);
    word[n] = 0;
    q += n;
    if (!contains(a, word) && !contains(b, word) && !contains(c, word) && !contains(d, word)) return 0;
  }
  return 1;
}

static void upper(Text *t, const char *s) {
  for (; *s; s++) add(t, "%c", *s >= 'a' && *s <= 'z' ? *s - 32 : *s);
}

static int32_t api_find(const JValue *input) {
  const char *query = json_str(input, "find", "");
  const char *only = json_str(input, "method", "");
  int details = json_true(input, "details");
  double limit = json_num(input, "limit", 25);
  if (limit < 1) limit = 1;
  if (limit > 60) limit = 60;
  spec = call("GET", "/v3/api-docs", NULL);
  JValue *paths = json_get(spec, "paths");
  if (!paths)
    return say("The controller does not describe its Open API (/v3/api-docs); it needs controller version 5.9 or "
               "newer.");
  int msp = contains(query, "msp"), templ = contains(query, "template");
  Found hits[60];
  const char *hit_method[60];
  int n = 0, total = 0;
  for (JValue *p = paths->child; p; p = p->next) {
    if ((!msp && contains(p->key, "/msp/")) || (!templ && contains(p->key, "sitetemplates"))) continue;
    for (JValue *op = p->child; op; op = op->next) {
      if (op->type != J_OBJECT) continue;
      if (*only && !same_text(op->key, only)) continue;
      JValue *tags = json_get(op, "tags");
      const char *tag = tags && tags->child && tags->child->type == J_STRING ? tags->child->string : "";
      if (!templ && contains(tag, "template")) continue;
      if (!words_fit(query, p->key, json_str(op, "summary", ""), tag, json_str(op, "operationId", ""))) continue;
      total++;
      if (n < (int)limit) {
        hits[n] = (Found){op, p};
        hit_method[n] = op->key;
        n++;
      }
    }
  }
  if (!total) return none("No endpoint of the Open API fits. Try fewer or other words (English, as in the API).");
  if (n <= 5) details = 1;
  Text t = {0};
  add(&t, "%d %s of the Open API fit%s:\n", total, total == 1 ? "endpoint" : "endpoints",
      total > n ? " (the first ones; narrow the words)" : "");
  for (int i = 0; i < n; i++) {
    JValue *op = hits[i].row;
    add(&t, "- ");
    upper(&t, hit_method[i]);
    add(&t, " %s – %s", hits[i].site->key, json_str(op, "summary", ""));
    JValue *tags = json_get(op, "tags");
    if (tags && tags->child && tags->child->type == J_STRING) add(&t, " [%s]", tags->child->string);
    add(&t, "\n");
    if (!details) continue;
    JValue *params = json_get(op, "parameters");
    for (JValue *q = params ? params->child : NULL; q; q = q->next) {
      const char *name = json_str(q, "name", "?");
      if (!strcmp(name, "omadacId") || !strcmp(name, "siteId")) continue;
      add(&t, "    %s %s%s: %s", json_str(q, "in", "?"), name, json_true(q, "required") ? " (required)" : "",
          json_str(ref_of(json_get(q, "schema")), "type", ""));
      const char *d = json_str(q, "description", "");
      if (*d) {
        add(&t, " – ");
        int k = 0;
        for (const char *c = d; *c && k < 120; c++, k++) add(&t, "%c", *c == '\n' || *c == '\r' ? ' ' : *c);
      }
      add(&t, "\n");
    }
    JValue *content = json_get(json_get(op, "requestBody"), "content");
    if (content && content->child) {
      add(&t, "    body:\n");
      int lines = 0;
      schema_fields(&t, json_get(content->child, "schema"), 2, "", 6, &lines);
    }
    JValue *ok = json_get(json_get(op, "responses"), "200");
    JValue *rc = json_get(ok, "content");
    if (rc && rc->child) {
      JValue *result = json_get(json_get(ref_of(json_get(rc->child, "schema")), "properties"), "result");
      if (result) {
        add(&t, "    result:\n");
        int lines = 0;
        schema_fields(&t, result, 2, "", 6, &lines);
      }
    }
  }
  add(&t, "Read with omada.api.read (path), change with omada.api.change; {omadacId} and {siteId} are filled in.\n");
  return finish(&t);
}

/* The path of a call of the whole API: only /openapi/v<n>/… with plain characters; {omadacId} and {siteId} filled
 * in, query parameters appended. NULL sets `problem`. */
static char *api_path(const JValue *input, int paged) {
  const char *path = json_str(input, "path", "");
  if (strncmp(path, "/openapi/v", 10) || strstr(path, "..") || strlen(path) > 400) {
    snprintf(problem, sizeof problem, "The path must start with /openapi/v1/, /openapi/v2/ or /openapi/v3/.");
    return NULL;
  }
  for (const char *p = path; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
          *p == '_' || *p == '/' || *p == '{' || *p == '}' || *p == '.')) {
      snprintf(problem, sizeof problem,
               "The path may hold only letters, digits, - _ . / and {placeholders}; put parameters into query.");
      return NULL;
    }
  Text t = {.max = 2000};
  const JValue *site = NULL;
  if (strstr(path, "{siteId}")) {
    site = one_site(json_str(input, "site", NULL));
    if (!site) return NULL;
  }
  for (const char *p = path; *p;) {
    if (!strncmp(p, "{omadacId}", 10)) {
      add(&t, "%s", omada_id);
      p += 10;
    } else if (!strncmp(p, "{siteId}", 8)) {
      add(&t, "%s", site_id(site));
      p += 8;
    } else if (*p == '{') {
      const char *end = strchr(p, '}');
      snprintf(problem, sizeof problem, "Fill in %.*s in the path first (omada.api.read with find names where it comes from).",
               end ? (int)(end - p + 1) : 20, p);
      return NULL;
    } else {
      add(&t, "%c", *p++);
    }
  }
  const JValue *query = json_get(input, "query");
  char sep = '?';
  int has_page = 0;
  for (const JValue *q = query && query->type == J_OBJECT ? query->child : NULL; q; q = q->next) {
    if (!scalar(q) || q->type == J_NULL) continue;
    if (!strcmp(q->key, "page")) has_page = 1;
    add(&t, "%c", sep);
    sep = '&';
    qenc(&t, q->key);
    add(&t, "=");
    if (q->type == J_STRING) qenc(&t, q->string);
    else if (q->type == J_TRUE || q->type == J_FALSE) add(&t, q->type == J_TRUE ? "true" : "false");
    else scalar_text(&t, q);
  }
  if (paged && !has_page) add(&t, "%cpage=1&pageSize=100", sep);
  if (t.cut) {
    snprintf(problem, sizeof problem, "The path got too long.");
    return NULL;
  }
  return t.s;
}

static int32_t api_get(const JValue *input) {
  char *path = api_path(input, 1);
  if (!path) return say(problem);
  JValue *answer = get(path);
  if (!answer) return say(problem);
  Text t = {0};
  add(&t, "GET %s\n", path);
  JValue *result = json_get(answer, "result");
  if (result && result->type == J_OBJECT && json_get(result, "totalRows"))
    add(&t, "(page %.0f, %.0f rows in all; ask for more with query page)\n", json_num(result, "currentPage", 1),
        json_num(result, "totalRows", 0));
  render(&t, result, 0, 8);
  return finish(&t);
}

static int preview_mode;
/* The action of omada.network.change. */
static const char *action_name = "";
static int action_is(const char *a) { return !strcmp(action_name, a); }

static int32_t api_change(const JValue *input) {
  const char *method = json_str(input, "method", "");
  if (strcmp(method, "POST") && strcmp(method, "PUT") && strcmp(method, "PATCH") && strcmp(method, "DELETE"))
    return say("method must be POST, PUT, PATCH or DELETE.");
  char *path = api_path(input, 0);
  if (!path) return say(problem);
  const JValue *body = json_get(input, "body");
  Text b = {.max = 50000};
  if (body) jwrite(&b, body);
  if (b.cut) return say("The body is too large.");
  Text t = {0};
  if (preview_mode) {
    add(&t, "Sends %s %s to the Omada controller", method, path);
    if (b.len) add(&t, " with:\n%s\n", b.s);
    else add(&t, ".\n");
    if (strcmp(method, "POST")) {
      JValue *now = get(path);
      if (now) {
        Text cur = {.max = 8000};
        render(&cur, json_get(now, "result"), 2, 4);
        add(&t, "Now:\n%s%s", cur.s ? cur.s : "", cur.cut ? "  …\n" : "");
      }
    }
    return finish(&t);
  }
  JValue *answer = send(method, path, b.len ? b.s : NULL);
  if (!answer) return say(problem);
  add(&t, "Done: %s %s.\n", method, path);
  JValue *result = json_get(answer, "result");
  if (!empty_value(result)) render(&t, result, 0, 6);
  return finish(&t);
}

/* ---- Write tools: each says first what it would do, and changes only after the person confirmed ---- */

/* The path below a site. */
static void site_path(char *out, size_t size, const JValue *site, const char *rest) {
  snprintf(out, size, "/openapi/v1/%s/sites/%s/%s", omada_id, site_id(site), rest);
}

static int32_t clients_block(const JValue *input) {
  Found f;
  if (!find_client(json_str(input, "site", NULL), json_str(input, "client", NULL), &f)) return say(problem);
  const char *mac = json_str(f.row, "mac", "");
  if (!safe_part(mac)) return say("The client has no usable MAC address.");
  int block = !action_is("client_unblock");
  Text t = {0};
  if (preview_mode) {
    add(&t, "%s %s (%s%s%s) at site %s.%s", block ? "Blocks" : "Unblocks", client_name(f.row), mac,
        *json_str(f.row, "ip", "") ? ", IP " : "", json_str(f.row, "ip", ""), json_str(f.site, "name", "?"),
        block ? " It loses its connection and cannot connect again until it is unblocked." : "");
    return finish(&t);
  }
  char rest[200], path[400];
  snprintf(rest, sizeof rest, "clients/%s/%s", mac, block ? "block" : "unblock");
  site_path(path, sizeof path, f.site, rest);
  if (!send("POST", path, NULL)) return say(problem);
  add(&t, "%s %s.", block ? "Blocked" : "Unblocked", client_name(f.row));
  return finish(&t);
}

static int32_t clients_rename(const JValue *input) {
  const char *name = json_str(input, "name", "");
  if (!*name || strlen(name) > 128) return say("Give the new name, 1 to 128 characters.");
  Found f;
  if (!find_client(json_str(input, "site", NULL), json_str(input, "client", NULL), &f)) return say(problem);
  const char *mac = json_str(f.row, "mac", "");
  if (!safe_part(mac)) return say("The client has no usable MAC address.");
  Text t = {0};
  if (preview_mode) {
    add(&t, "Renames the client %s (%s) at site %s to \"%s\" in the controller.", client_name(f.row), mac,
        json_str(f.site, "name", "?"), name);
    return finish(&t);
  }
  char rest[200], path[400];
  snprintf(rest, sizeof rest, "clients/%s/name", mac);
  site_path(path, sizeof path, f.site, rest);
  Text body = {.max = 1000};
  add(&body, "{\"name\":");
  jstr(&body, name);
  add(&body, "}");
  if (!send("PATCH", path, body.s)) return say(problem);
  add(&t, "Renamed %s to \"%s\".", mac, name);
  return finish(&t);
}

static int32_t clients_reconnect(const JValue *input) {
  Found f;
  if (!find_client(json_str(input, "site", NULL), json_str(input, "client", NULL), &f)) return say(problem);
  const char *mac = json_str(f.row, "mac", "");
  if (!safe_part(mac)) return say("The client has no usable MAC address.");
  Text t = {0};
  if (preview_mode) {
    add(&t, "Disconnects %s (%s) from the Wi-Fi once at site %s; it connects again by itself.", client_name(f.row),
        mac, json_str(f.site, "name", "?"));
    return finish(&t);
  }
  char rest[200], path[400];
  snprintf(rest, sizeof rest, "clients/%s/reconnect", mac);
  site_path(path, sizeof path, f.site, rest);
  if (!send("POST", path, NULL)) return say(problem);
  add(&t, "%s was asked to connect again.", client_name(f.row));
  return finish(&t);
}

static int32_t devices_reboot(const JValue *input) {
  Found f;
  if (!find_device(json_str(input, "site", NULL), json_str(input, "device", NULL), &f)) return say(problem);
  const char *mac = json_str(f.row, "mac", "");
  if (!safe_part(mac)) return say("The device has no usable MAC address.");
  const char *type = json_str(f.row, "type", "");
  Text t = {0};
  if (preview_mode) {
    add(&t, "Restarts %s (%s %s) at site %s. ", json_str(f.row, "name", "?"), device_type(type),
        json_str(f.row, "model", "?"), json_str(f.site, "name", "?"));
    if (!strcmp(type, "gateway")) add(&t, "The internet line and everything routed is down for a few minutes.");
    else if (!strcmp(type, "switch")) add(&t, "Everything behind the switch is offline for a few minutes, PoE devices too.");
    else add(&t, "Its Wi-Fi clients lose their connection for a few minutes.");
    return finish(&t);
  }
  char rest[200], path[400];
  snprintf(rest, sizeof rest, "devices/%s/reboot", mac);
  site_path(path, sizeof path, f.site, rest);
  if (!send("POST", path, NULL)) return say(problem);
  add(&t, "%s restarts now.", json_str(f.row, "name", "?"));
  return finish(&t);
}

static int32_t devices_locate(const JValue *input) {
  Found f;
  if (!find_device(json_str(input, "site", NULL), json_str(input, "device", NULL), &f)) return say(problem);
  const char *mac = json_str(f.row, "mac", "");
  if (!safe_part(mac)) return say("The device has no usable MAC address.");
  int on = !json_get(input, "on") || json_true(input, "on");
  Text t = {0};
  if (preview_mode) {
    add(&t, "%s the LED of %s at site %s.", on ? "Flashes" : "Stops flashing", json_str(f.row, "name", "?"),
        json_str(f.site, "name", "?"));
    return finish(&t);
  }
  char rest[200], path[400];
  snprintf(rest, sizeof rest, "devices/%s/locate", mac);
  site_path(path, sizeof path, f.site, rest);
  if (!send("POST", path, on ? "{\"locateEnable\":true}" : "{\"locateEnable\":false}")) return say(problem);
  add(&t, "The LED of %s %s.", json_str(f.row, "name", "?"), on ? "flashes now" : "is back to normal");
  return finish(&t);
}

static int32_t devices_upgrade(const JValue *input) {
  Found f;
  if (!find_device(json_str(input, "site", NULL), json_str(input, "device", NULL), &f)) return say(problem);
  const char *mac = json_str(f.row, "mac", "");
  if (!safe_part(mac)) return say("The device has no usable MAC address.");
  char rest[200], path[400];
  snprintf(rest, sizeof rest, "devices/%s/latest-firmware-info", mac);
  site_path(path, sizeof path, f.site, rest);
  JValue *fw = json_get(get(path), "result");
  const char *cur = json_str(fw, "curFwVer", json_str(f.row, "firmwareVersion", "?"));
  const char *last = json_str(fw, "lastFwVer", "");
  if (!*last || !strcmp(cur, last)) {
    Text t = {0};
    add(&t, "%s already has the newest firmware (%s).", json_str(f.row, "name", "?"), cur);
    return finish(&t);
  }
  Text t = {0};
  if (preview_mode) {
    add(&t, "Updates the firmware of %s (%s) at site %s from %s to %s. The device restarts and is offline for some "
            "minutes.",
        json_str(f.row, "name", "?"), json_str(f.row, "model", "?"), json_str(f.site, "name", "?"), cur, last);
    return finish(&t);
  }
  snprintf(rest, sizeof rest, "devices/%s/start-online-upgrade", mac);
  site_path(path, sizeof path, f.site, rest);
  if (!send("POST", path, NULL)) return say(problem);
  add(&t, "The update of %s to %s has started.", json_str(f.row, "name", "?"), last);
  return finish(&t);
}

typedef struct {
  const char *query;
  Found exact[FOUND_MAX], part[FOUND_MAX];
  int ne, np;
} SsidSearch;

static int ssid_search(JValue *s, JValue *g, JValue *x, void *data) {
  (void)g;
  SsidSearch *q = data;
  if (same_text(json_str(x, "name", ""), q->query) || !strcmp(json_str(x, "id", json_str(x, "ssidId", "")), q->query)) {
    if (q->ne < FOUND_MAX) q->exact[q->ne++] = (Found){x, s};
  } else if (contains(json_str(x, "name", ""), q->query)) {
    if (q->np < FOUND_MAX) q->part[q->np++] = (Found){x, s};
  }
  return 0;
}

static int32_t wlans_enable(const JValue *input) {
  const char *wanted = json_str(input, "site", NULL);
  const char *query = json_str(input, "wlan", "");
  if (!*query) return say("Name the Wi-Fi network (SSID) with wlan.");
  if (!load_sites() || !count_sites(wanted)) return say(problem);
  SsidSearch *q = calloc(1, sizeof *q);
  if (!q) return fail("Out of memory.");
  q->query = query;
  each_ssid(wanted, ssid_search, q, NULL);
  Found f;
  if (!pick(q->exact, q->ne, q->part, q->np, &f, "Wi-Fi network", query)) return say(problem);
  const char *id = json_str(f.row, "id", json_str(f.row, "ssidId", ""));
  if (!safe_part(id)) return say("The Wi-Fi network has no usable id.");
  int on = action_is("wlan_on");
  Text t = {0};
  if (preview_mode) {
    add(&t, "Switches the Wi-Fi network \"%s\" at site %s %s.%s", json_str(f.row, "name", "?"),
        json_str(f.site, "name", "?"), on ? "on" : "off",
        on ? "" : " Every device on it loses its Wi-Fi connection; one that is reached only over it can then not be "
                  "reached.");
    return finish(&t);
  }
  char rest[200], path[400];
  snprintf(rest, sizeof rest, "wireless-network/ssids/%s/enable", id);
  site_path(path, sizeof path, f.site, rest);
  if (!send("PATCH", path, on ? "{\"ssidEnable\":true}" : "{\"ssidEnable\":false}")) return say(problem);
  add(&t, "The Wi-Fi network \"%s\" is %s now.", json_str(f.row, "name", "?"), on ? "on" : "off");
  return finish(&t);
}

/* A switch and one of its ports from the input. */
static int switch_port(const JValue *input, Found *f, int *port) {
  if (!find_device(json_str(input, "site", NULL), json_str(input, "device", NULL), f)) return 0;
  if (strcmp(json_str(f->row, "type", ""), "switch")) {
    snprintf(problem, sizeof problem, "%s is no switch.", json_str(f->row, "name", "?"));
    return 0;
  }
  if (!safe_part(json_str(f->row, "mac", ""))) {
    snprintf(problem, sizeof problem, "The switch has no usable MAC address.");
    return 0;
  }
  double p = json_num(input, "port", 0);
  if (p < 1 || p > 512 || p != (double)(int)p) {
    snprintf(problem, sizeof problem, "Give the port number of the switch.");
    return 0;
  }
  *port = (int)p;
  return 1;
}

/* The id of a port profile by name or id. */
static const char *profile_id(const JValue *site, const char *wanted) {
  char path[400];
  site_path(path, sizeof path, site, "lan-profiles");
  JValue *profiles = get_all(path);
  for (JValue *p = profiles ? profiles->child : NULL; p; p = p->next)
    if (same_text(json_str(p, "name", ""), wanted) || !strcmp(json_str(p, "id", ""), wanted))
      return json_str(p, "id", NULL);
  Text t = {.max = sizeof problem - 1};
  add(&t, "No port profile is called \"%s\". There are: ", wanted);
  for (JValue *p = profiles ? profiles->child : NULL; p; p = p->next)
    add(&t, "%s%s", json_str(p, "name", "?"), p->next ? ", " : ".");
  snprintf(problem, sizeof problem, "%s", t.s ? t.s : "No such port profile.");
  return NULL;
}

static int32_t ports_set(const JValue *input) {
  Found f;
  int port;
  if (!switch_port(input, &f, &port)) return say(problem);
  JValue *enabled = json_get(input, "enabled"), *poe = json_get(input, "poe");
  const char *profile = json_str(input, "profile", NULL);
  const char *name = json_str(input, "name", NULL);
  if (!enabled && !poe && !profile && !name) return say("Say what to change: enabled, poe, profile or name.");
  if (name && strlen(name) > 64) return say("The port name may have at most 64 characters.");
  const char *pid = NULL;
  if (profile && !(pid = profile_id(f.site, profile))) return say(problem);
  if (pid && !safe_part(pid)) return say("The port profile has no usable id.");
  const char *mac = json_str(f.row, "mac", "");
  Text t = {0};
  if (preview_mode) {
    add(&t, "Changes port %d of %s at site %s:", port, json_str(f.row, "name", "?"), json_str(f.site, "name", "?"));
    if (enabled) add(&t, " %s the port%s;", json_true(input, "enabled") ? "switches on" : "switches off",
                     json_true(input, "enabled") ? "" : " (whatever is plugged in loses its connection)");
    if (poe) add(&t, " PoE %s%s;", json_true(input, "poe") ? "on" : "off",
                 json_true(input, "poe") ? "" : " (a device powered over the cable goes off)");
    if (profile) add(&t, " port profile %s;", profile);
    if (name) add(&t, " name \"%s\";", name);
    if (t.len && t.s[t.len - 1] == ';') t.s[--t.len] = 0;
    add(&t, ".");
    return finish(&t);
  }
  char rest[300], path[500];
  if (name) {
    snprintf(rest, sizeof rest, "switches/%s/ports/%d/name", mac, port);
    site_path(path, sizeof path, f.site, rest);
    Text body = {.max = 400};
    add(&body, "{\"name\":");
    jstr(&body, name);
    add(&body, "}");
    if (!send("PUT", path, body.s)) return say(problem);
    add(&t, "Name set. ");
  }
  if (profile) {
    snprintf(rest, sizeof rest, "switches/%s/ports/%d/profile", mac, port);
    site_path(path, sizeof path, f.site, rest);
    Text body = {.max = 400};
    add(&body, "{\"profileId\":");
    jstr(&body, pid);
    add(&body, "}");
    if (!send("PUT", path, body.s)) return say(problem);
    add(&t, "Profile set. ");
  }
  if (poe) {
    snprintf(rest, sizeof rest, "switches/%s/ports/%d/poe-mode", mac, port);
    site_path(path, sizeof path, f.site, rest);
    if (!send("PUT", path, json_true(input, "poe") ? "{\"poeMode\":1}" : "{\"poeMode\":0}")) return say(problem);
    add(&t, "PoE %s. ", json_true(input, "poe") ? "on" : "off");
  }
  if (enabled) {
    snprintf(rest, sizeof rest, "switches/%s/ports/%d/status", mac, port);
    site_path(path, sizeof path, f.site, rest);
    if (!send("PUT", path, json_true(input, "enabled") ? "{\"status\":1}" : "{\"status\":0}")) return say(problem);
    add(&t, "Port %s. ", json_true(input, "enabled") ? "on" : "off");
  }
  add(&t, "(port %d of %s)", port, json_str(f.row, "name", "?"));
  return finish(&t);
}

static int32_t ports_power_cycle(const JValue *input) {
  Found f;
  int port;
  if (!switch_port(input, &f, &port)) return say(problem);
  Text t = {0};
  if (preview_mode) {
    add(&t, "Switches PoE of port %d of %s at site %s off and on again; the device powered over that cable restarts.",
        port, json_str(f.row, "name", "?"), json_str(f.site, "name", "?"));
    return finish(&t);
  }
  char rest[300], path[500], body[40];
  snprintf(rest, sizeof rest, "switches/%s/multi-ports/poe-recovery", json_str(f.row, "mac", ""));
  site_path(path, sizeof path, f.site, rest);
  snprintf(body, sizeof body, "{\"ports\":[%d]}", port);
  if (!send("POST", path, body)) return say(problem);
  add(&t, "PoE of port %d of %s was switched off and on again.", port, json_str(f.row, "name", "?"));
  return finish(&t);
}

/* ---- Few tools, each for a whole area: the assistant asks for each tool once, so they stay few ---- */

static int32_t devices_tool(const JValue *input) {
  const char *device = json_str(input, "device", "");
  return *device ? devices_get(input) : devices_list(input);
}

static int32_t clients_tool(const JValue *input) {
  if (*json_str(input, "client", "")) return clients_get(input);
  if (json_true(input, "known")) return clients_known(input);
  return clients_list(input);
}

static int32_t network_read(const JValue *input) {
  const char *area = json_str(input, "area", "");
  if (!strcmp(area, "sites")) return sites_list(input);
  if (!strcmp(area, "wlans")) return wlans_list(input);
  if (!strcmp(area, "networks")) return networks_list(input);
  if (!strcmp(area, "ports")) return ports_list(input);
  if (!strcmp(area, "firmware")) return firmware_list(input);
  if (area_of(INSIGHTS, sizeof INSIGHTS / sizeof *INSIGHTS, area)) return insights_read(input);
  if (area_of(SETTINGS, sizeof SETTINGS / sizeof *SETTINGS, area)) return settings_read(input);
  Text t = {0};
  add(&t, "Name an area: sites, wlans, networks, ports, firmware");
  for (size_t i = 0; i < sizeof SETTINGS / sizeof *SETTINGS; i++) add(&t, ", %s", SETTINGS[i].area);
  for (size_t i = 0; i < sizeof INSIGHTS / sizeof *INSIGHTS; i++) add(&t, ", %s", INSIGHTS[i].area);
  add(&t, ".");
  return finish(&t);
}

static int32_t api_read(const JValue *input) {
  if (*json_str(input, "path", "")) return api_get(input);
  if (*json_str(input, "find", "")) return api_find(input);
  return say("Give find (words to search the endpoints) or path (an endpoint to read).");
}

static int32_t network_change(const JValue *input) {
  action_name = json_str(input, "action", "");
  static const struct {
    const char *action;
    int32_t (*run)(const JValue *);
  } ACTIONS[] = {
      {"client_block", clients_block},     {"client_unblock", clients_block},
      {"client_rename", clients_rename},   {"client_reconnect", clients_reconnect},
      {"device_reboot", devices_reboot},   {"device_locate", devices_locate},
      {"device_upgrade", devices_upgrade}, {"wlan_on", wlans_enable},
      {"wlan_off", wlans_enable},          {"port_set", ports_set},
      {"port_power_cycle", ports_power_cycle},
  };
  for (size_t i = 0; i < sizeof ACTIONS / sizeof *ACTIONS; i++)
    if (action_is(ACTIONS[i].action)) return ACTIONS[i].run(input);
  return say("Unknown action.");
}

/* ---- ABI ---- */

/* ---- How the network is doing (service 1, ADR 0004 of CustosHome) ---- */

#define CONTROLLER "omada:controller"
/* The newest firmware is one question per device; more than this many would take too long. */
#define FIRMWARE_MAX 60
/* So are the Wi-Fi networks of an access point; those of further ones stay unknown. */
#define AP_NETWORKS_MAX 60

/* The controller as the one item when it cannot be read; why is in `problem`. */
static int32_t service_unreadable(const char *question) {
  service_begin_at(question, service_browser(address));
  if (strcmp(question, "items")) return service_send(1);
  ServiceItem it = service_item(CONTROLLER, "Omada Controller", "app");
  if (contains(problem, "certificate")) service_because(&it, "unknown", "certificate_changed", NULL);
  else if (contains(problem, "cannot be reached")) service_because(&it, "down", "not_reachable", NULL);
  else if (contains(problem, "does not accept") || contains(problem, "refused"))
    service_because(&it, "unknown", "access_denied", NULL);
  else service_because(&it, "unknown", "answer_unusable", NULL);
  service_put(&it);
  return service_send(1);
}

static int several_sites(void) { return sites && sites->child && sites->child->next; }

/* A name, with its site when there are several. */
static void named(char *to, size_t size, const char *name, const JValue *site) {
  if (several_sites()) snprintf(to, size, "%s (%s)", name, json_str(site, "name", "?"));
  else snprintf(to, size, "%s", name);
}

/* Reads a path once per call, as one answer or as all rows of a list: the sensors may be written in several rounds
 * (service_fit). */
static JValue *once(const char *path, JValue *(*read)(const char *)) {
  static struct Kept {
    const char *path;
    JValue *answer;
    struct Kept *next;
  } *kept;
  for (struct Kept *k = kept; k; k = k->next)
    if (!strcmp(k->path, path)) return k->answer;
  JValue *answer = read(path);
  struct Kept *k = malloc(sizeof *k);
  if (!k) return answer;
  *k = (struct Kept){strdup(path), answer, kept};
  if (k->path) kept = k;
  return answer;
}

/* The WAN ports of a gateway, or NULL. */
static JValue *wan_ports(const JValue *site, const JValue *gateway) {
  const char *mac = json_str(gateway, "mac", "");
  if (strcmp(json_str(gateway, "type", ""), "gateway") || !safe_part(mac)) return NULL;
  char path[300];
  snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/gateways/%s/wan-status", omada_id, site_id(site), mac);
  JValue *ports = json_get(once(path, get), "result");
  return ports && ports->type == J_ARRAY ? ports->child : NULL;
}

/* Is this port an internet line? A port in the mode WAN is one even without its cable; where the controller names no
 * mode, a port without link and address is a spare one. */
static int is_line(const JValue *p) {
  if (json_get(p, "mode")) return json_num(p, "mode", 1) == 0;
  return json_num(p, "status", 0) == 1 || *json_str(p, "ip", "");
}

static void line_id(char *to, size_t size, const JValue *gateway, const JValue *p) {
  const char *name = json_str(p, "name", json_str(p, "portDesc", "WAN"));
  if (json_get(p, "port")) snprintf(to, size, "omada:wan/%s/%.0f", json_str(gateway, "mac", ""), json_num(p, "port", 0));
  else snprintf(to, size, "omada:wan/%s/%s", json_str(gateway, "mac", ""), name);
}

static int line_online(const JValue *p) {
  int linked = json_num(p, "status", 0) == 1;
  return linked && json_num(p, "internetState", json_num(p, "internetStatus", linked)) == 1;
}

static int32_t service_items(const JValue *input) {
  (void)input;
  if (!load_sites()) return service_unreadable("items");
  JValue *info = json_get(call("GET", "/api/info", NULL), "result");
  service_begin_at("items", service_browser(address));
  ServiceItem controller = service_item(CONTROLLER, "Omada Controller", "app");
  controller.version = json_str(info, "controllerVer", NULL);
  int asked = 0;
  Text unread = {.max = 150};
  EACH_SITE(s, NULL) {
    JValue *devices = site_devices(s);
    if (!devices) add(&unread, "%s%s", unread.len ? ", " : "", json_str(s, "name", "?"));
    for (JValue *d = devices ? devices->child : NULL; d; d = d->next) {
      const char *mac = json_str(d, "mac", "");
      if (!safe_part(mac)) continue;
      char id[120], name[200], path[400];
      snprintf(id, sizeof id, "omada:%s", mac);
      named(name, sizeof name, json_str(d, "name", mac), s);
      ServiceItem it = service_item(id, name, "device");
      switch ((int)json_num(d, "status", -1)) {
        case 1: break;
        case 0: service_because(&it, "down", "disconnected", NULL); break;
        case 2: service_because(&it, "unknown", "pending", NULL); break;
        case 3: service_because(&it, "degraded", "heartbeat_missed", NULL); break;
        case 4: service_because(&it, "degraded", "isolated", NULL); break;
        default: service_because(&it, "unknown", "answer_unusable", NULL);
      }
      it.version = json_str(d, "firmwareVersion", NULL);
      if (asked++ < FIRMWARE_MAX) {
        snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/devices/%s/latest-firmware-info", omada_id, site_id(s),
                 mac);
        JValue *fw = json_get(get(path), "result");
        const char *now = json_str(fw, "curFwVer", ""), *last = json_str(fw, "lastFwVer", "");
        if (!*now && *last && it.version) now = it.version;
        /* Without a newer firmware the controller leaves lastFwVer out; an answer without any version says nothing. */
        if (*now) {
          it.reported = 1;
          it.update = *last && strcmp(now, last) != 0;
          if (it.update) it.newest = last;
        }
      }
      service_put(&it);
      for (JValue *p = wan_ports(s, d); p; p = p->next) {
        if (!is_line(p)) continue;
        char text[120];
        line_id(id, sizeof id, d, p);
        snprintf(text, sizeof text, "Internet %s", json_str(p, "name", json_str(p, "portDesc", "WAN")));
        named(name, sizeof name, text, s);
        ServiceItem line = service_item(id, name, "other");
        if (json_num(p, "status", 0) != 1) service_because(&line, "down", "no_link", NULL);
        else if (!line_online(p)) service_because(&line, "down", "internet_down", NULL);
        service_put(&line);
      }
    }
  }
  if (unread.len) service_because(&controller, "unknown", "answer_unusable", unread.s);
  service_put(&controller);
  return service_send(0);
}

/* The devices of one type that are not connected. With all of them connected there is none, whatever their list says
 * a moment later. The Open API does not tell the page of a device. */
static void affected_network_devices(const JValue *devices, const char *type, int missing, const JValue *site) {
  service_affected_begin();
  for (JValue *d = missing ? devices->child : NULL; d; d = d->next) {
    int status = (int)json_num(d, "status", -1);
    const char *mac = json_str(d, "mac", "");
    if (strcmp(json_str(d, "type", ""), type) || status == 1 || status == 2 || !safe_part(mac)) continue;
    char id[120];
    snprintf(id, sizeof id, "omada:%s", mac);
    service_affect(id, json_str(d, "name", mac), json_str(site, "name", NULL), NULL, NULL);
  }
  service_affected_end();
}

/* All rows of a list, or NULL when some are missing: a count over a part would be too low. */
static JValue *get_whole(const char *path) {
  JValue *all = get_all(path);
  double n = 0;
  for (JValue *r = all ? all->child : NULL; r; r = r->next) n++;
  return n < rows_total ? NULL : all;
}

/* Is a Wi-Fi network switched on? 1 or 0; -1: the controller does not say. */
static int network_on(const JValue *x) {
  const JValue *on = json_get(x, "ssidEnable");
  if (!on) on = json_get(x, "enable");
  return !on ? -1 : on->type == J_TRUE;
}

/* How many clients are connected to this access point; -1: unknown. */
static int ap_clients(const JValue *site, const JValue *ap) {
  char path[300];
  snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/clients", omada_id, site_id(site));
  JValue *clients = once(path, get_whole);
  if (!clients) return -1;
  int n = 0;
  for (JValue *c = clients->child; c; c = c->next) {
    if (!json_true(c, "wireless")) continue;
    const char *mac = json_str(c, "apMac", "");
    n += *mac ? mac_eq(mac, json_str(ap, "mac", "")) : !strcmp(json_str(c, "apName", ""), json_str(ap, "name", "?"));
  }
  return n;
}

/* How many Wi-Fi networks this access point sends; -1: unknown. Its own list says what is switched on for it, also
 * for a network that is switched off for the whole site, so both have to say "on". */
static int ap_networks(const JValue *site, const JValue *ap) {
  char path[400];
  snprintf(path, sizeof path, "/openapi/v2/%s/sites/%s/wireless-network/ssids", omada_id, site_id(site));
  JValue *all = once(path, get_whole);
  if (!all) return -1;
  snprintf(path, sizeof path, "/openapi/v2/%s/sites/%s/aps/%s/override", omada_id, site_id(site),
           json_str(ap, "mac", ""));
  JValue *own = json_get(json_get(once(path, get), "result"), "ssidOverrides");
  if (!own || own->type != J_ARRAY) return -1;
  int n = 0;
  for (JValue *x = own->child; x; x = x->next) {
    const char *id = json_str(x, "ssidId", "");
    for (JValue *a = all->child; a; a = a->next) {
      if (strcmp(json_str(a, "id", json_str(a, "ssidId", "?")), id)) continue;
      int here = network_on(x), site_wide = network_on(a);
      if (here < 0 || site_wide < 0) return -1;
      n += here && site_wide;
      break;
    }
  }
  return n;
}

/* Two sensors per access point, unknown for one that is not connected. They come last: in a very large network those
 * that no longer fit into the answer are left out, and no other sensor is lost. */
static void put_access_points(void) {
  int asked = 0;
  EACH_SITE(s, NULL) {
    char path[300];
    snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/devices", omada_id, site_id(s));
    JValue *devices = once(path, get_all);
    for (JValue *d = devices ? devices->child : NULL; d; d = d->next) {
      const char *mac = json_str(d, "mac", ""), *ap = json_str(d, "name", mac);
      if (strcmp(json_str(d, "type", ""), "ap") || !safe_part(mac)) continue;
      size_t len = service_out.len;
      int count = service_out.count;
      int connected = json_num(d, "status", -1) == 1;
      int clients = connected ? ap_clients(s, d) : -1;
      int networks = connected && asked++ < AP_NETWORKS_MAX ? ap_networks(s, d) : -1;
      char item[120], id[150], text[300], name[400], de[400];
      snprintf(item, sizeof item, "omada:%s", mac);
      snprintf(id, sizeof id, "%s/clients", item);
      snprintf(text, sizeof text, "Connected clients of %s", ap);
      named(name, sizeof name, text, s);
      snprintf(text, sizeof text, "Verbundene Clients von %s", ap);
      named(de, sizeof de, text, s);
      service_number(id, item, name, de, clients >= 0, clients, NULL, NULL);
      snprintf(id, sizeof id, "%s/wifi_networks", item);
      snprintf(text, sizeof text, "Wi-Fi networks %s sends", ap);
      named(name, sizeof name, text, s);
      snprintf(text, sizeof text, "WLANs, die %s sendet", ap);
      named(de, sizeof de, text, s);
      service_number(id, item, name, de, networks >= 0, networks, NULL, NULL);
      /* 200: room for the end of the answer. */
      if (service_out.cut || service_out.len + 200 > SERVICE_MAX) {
        service_out.len = len;
        service_out.s[len] = 0;
        service_out.count = count;
        service_out.cut = 0;
        return;
      }
    }
  }
}

static void put_sensors(void) {
  service_begin_at("sensors", service_browser(address));
  EACH_SITE(s, NULL) {
    char path[300], id[200], name[200], de[200];
    snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/dashboard/overview-diagram", omada_id, site_id(s));
    JValue *o = json_get(once(path, get), "result");
    snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/devices", omada_id, site_id(s));
    JValue *devices = once(path, get_all);
    static const struct {
      const char *key, *field, *name, *de, *all, *type;
    } COUNTS[] = {
        {"clients", "totalClientNum", "Connected clients", "Verbundene Clients", NULL, NULL},
        {"clients_wired", "wiredClientNum", "Wired clients", "Clients am Kabel", NULL, NULL},
        {"clients_wifi", "wirelessClientNum", "Wi-Fi clients", "Clients im WLAN", NULL, NULL},
        {"guests", "guestNum", "Guests", "Gäste", NULL, NULL},
        {"gateways", "connectedGatewayNum", "Connected gateways", "Verbundene Gateways", "totalGatewayNum",
         "gateway"},
        {"switches", "connectedSwitchNum", "Connected switches", "Verbundene Switches", "totalSwitchNum",
         "switch"},
        {"access_points", "connectedApNum", "Connected access points", "Verbundene Access Points", "totalApNum",
         "ap"},
    };
    for (size_t i = 0; i < sizeof COUNTS / sizeof *COUNTS; i++) {
      char normal[40];
      snprintf(id, sizeof id, "omada:%s/%s", site_id(s), COUNTS[i].key);
      named(name, sizeof name, COUNTS[i].name, s);
      named(de, sizeof de, COUNTS[i].de, s);
      int limit = COUNTS[i].all && json_get(o, COUNTS[i].all);
      if (limit) snprintf(normal, sizeof normal, "{\"min\":%.0f}", json_num(o, COUNTS[i].all, 0));
      service_number(id, CONTROLLER, name, de, json_get(o, COUNTS[i].field) != NULL, json_num(o, COUNTS[i].field, 0),
                     NULL, limit ? normal : NULL);
      if (limit && devices && json_get(o, COUNTS[i].field))
        affected_network_devices(devices, COUNTS[i].type,
                                 json_num(o, COUNTS[i].field, 0) < json_num(o, COUNTS[i].all, 0), s);
    }
    for (JValue *d = devices ? devices->child : NULL; d; d = d->next)
      for (JValue *p = wan_ports(s, d); p; p = p->next) {
        if (!is_line(p)) continue;
        char line[120], text[150];
        const char *port = json_str(p, "name", json_str(p, "portDesc", "WAN"));
        line_id(line, sizeof line, d, p);
        snprintf(id, sizeof id, "%s/online", line);
        snprintf(text, sizeof text, "Internet %s online", port);
        named(name, sizeof name, text, s);
        service_flag(id, line, name, name, line_online(p), 1);
        snprintf(id, sizeof id, "%s/latency", line);
        snprintf(text, sizeof text, "Latency of %s", port);
        named(name, sizeof name, text, s);
        snprintf(text, sizeof text, "Latenz von %s", port);
        named(de, sizeof de, text, s);
        service_number(id, line, name, de, json_get(p, "latency") != NULL, json_num(p, "latency", 0), "ms", NULL);
        snprintf(id, sizeof id, "%s/loss", line);
        snprintf(text, sizeof text, "Packet loss of %s", port);
        named(name, sizeof name, text, s);
        snprintf(text, sizeof text, "Paketverlust von %s", port);
        named(de, sizeof de, text, s);
        service_number(id, line, name, de, json_get(p, "loss") != NULL, json_num(p, "loss", 0), "%", NULL);
      }
  }
  if (!service_out.cut) put_access_points();
}

static int32_t service_sensors(const JValue *input) {
  (void)input;
  if (!load_sites()) return service_unreadable("sensors");
  service_fit(put_sensors);
  return service_send(0);
}

/* The clients of the site at hand, for service_ssid. */
static JValue *wifi_clients;
static const JValue *wifi_site;

/* One Wi-Fi network with how many clients it has now. */
static int service_ssid(JValue *s, JValue *g, JValue *x, void *data) {
  (void)g;
  (void)data;
  if (s != wifi_site) {
    char path[300];
    snprintf(path, sizeof path, "/openapi/v1/%s/sites/%s/clients", omada_id, site_id(s));
    wifi_clients = get_all(path);
    wifi_site = s;
  }
  const char *ssid = json_str(x, "name", "?");
  int n = 0;
  for (JValue *c = wifi_clients ? wifi_clients->child : NULL; c; c = c->next)
    n += json_true(c, "wireless") && !strcmp(json_str(c, "ssid", ""), ssid);
  char id[200], text[150], name[200], de[200];
  snprintf(id, sizeof id, "omada:%s/wifi/%s", site_id(s), json_str(x, "id", json_str(x, "ssidId", ssid)));
  snprintf(text, sizeof text, "Clients in %s", ssid);
  named(name, sizeof name, text, s);
  snprintf(text, sizeof text, "Clients im WLAN %s", ssid);
  named(de, sizeof de, text, s);
  service_number(id, CONTROLLER, name, de, wifi_clients != NULL, n, NULL, NULL);
  return 0;
}

static int32_t service_wifi(const JValue *input) {
  (void)input;
  if (!load_sites()) return service_unreadable("sensors");
  service_begin_at("sensors", service_browser(address));
  each_ssid(NULL, service_ssid, NULL, NULL);
  return service_send(0);
}

EXPORT("buffer") void *buffer(int32_t len) { return malloc((size_t)len + 1); }

/* The package reacts to no event of the app. */
EXPORT("event") int32_t event(char *input, int32_t len) {
  (void)input;
  (void)len;
  return 0;
}

/* The id of the controller: from the settings, or as the controller names it under /api/info. */
static int find_omada_id(void) {
  if (omada_id && *omada_id) return safe_part(omada_id);
  JValue *info = call("GET", "/api/info", NULL);
  const char *id = json_str(json_get(info, "result"), "omadacId", NULL);
  if (!id || !safe_part(id)) return 0;
  omada_id = id;
  return 1;
}

EXPORT("action") int32_t action(char *input, int32_t len) {
  JValue *request = json_parse(input, (size_t)len);
  if (!request) return fail("The call is not JSON.");
  if (strcmp(json_str(request, "action", ""), "tool") != 0) return fail("Unknown action.");
  JValue *settings = json_get(request, "settings");
  const char *instance = json_str(json_get(request, "instance"), "id", "default");
  if (strcmp(instance, "default") && strlen(instance) < 40) snprintf(token_key, sizeof token_key, "token.%s", instance);
  address = json_str(settings, "address", NULL);
  client_id = json_str(settings, "client_id", "");
  client_secret = json_str(settings, "client_secret", "");
  omada_id = json_str(settings, "omada_id", "");
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of the Omada controller is missing in the settings of the package.");
  if (!*client_id || !*client_secret)
    return say("Client id and client secret of the Omada controller are missing in the settings of the package.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;
  const char *tool = json_str(request, "tool", "");
  const char *question = !strcmp(tool, "service.items") ? "items" : !strncmp(tool, "service.", 8) ? "sensors" : NULL;
  int known = find_omada_id();
  if (question && (!known || !sign_in(0))) return service_unreadable(question);
  if (!known)
    return say(*problem ? problem
                        : "The Omada controller did not name its id. Enter the Omada ID from Settings, Platform "
                          "Integration, Open API in the settings of the package.");
  if (!question && !sign_in(0)) return say(problem);

  const JValue *in = json_get(request, "input");
  preview_mode = json_true(request, "preview");
  static const struct {
    const char *name;
    int32_t (*run)(const JValue *);
  } TOOLS[] = {
      {"network.overview", network_overview}, {"devices.list", devices_tool},
      {"clients.list", clients_tool},         {"logs.list", logs_list},
      {"network.read", network_read},         {"api.read", api_read},
      {"network.change", network_change},     {"api.change", api_change},
      {"discovery.findings", discovery_findings_tool},
      {"service.items", service_items},       {"service.sensors", service_sensors},
      {"service.wifi", service_wifi},
  };
  for (size_t i = 0; i < sizeof TOOLS / sizeof *TOOLS; i++)
    if (!strcmp(tool, TOOLS[i].name)) return TOOLS[i].run(in);
  return fail("Unknown tool.");
}
