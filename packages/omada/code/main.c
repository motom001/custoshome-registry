/*
 * The omada package of CustosHome: reads the network of a TP-Link Omada controller in the home network (software
 * controller or OC200/OC300) through its Open API, never through the cloud. Every tool is kind "read".
 *
 * Sign-in: an Open API application in client mode with the role "Viewer" (client id and secret). The package asks
 * the controller for an access token (client credentials) and keeps it until shortly before it runs out.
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
    static const char more[] = "\n… (shortened: filter by site or name)";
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

static int32_t say(const char *message) {
  Text t = {0};
  add(&t, "%s", message);
  return finish(&t);
}

static int32_t fail(const char *message) {
  basis_log(2, message, (int32_t)strlen(message));
  return 1;
}

/* ---- The Open API of the controller ---- */

static const char *address, *client_id, *client_secret, *omada_id;
static char token[300];
/* Why the last call failed, in plain words for the assistant. */
static char problem[300];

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
    snprintf(problem, sizeof problem, "The Omada controller refused: %s (%.0f).", json_str(answer, "msg", "?"),
             code);
    return NULL;
  }
  return answer;
}

static const char TOKEN_KEY[] = "token";

/* The access token: the kept one while it lasts, else a new one. */
static int sign_in(int fresh) {
  if (!fresh) {
    int32_t len = basis_store_read(TOKEN_KEY, sizeof TOKEN_KEY - 1);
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
  if (!kept.cut) basis_store_write(TOKEN_KEY, sizeof TOKEN_KEY - 1, kept.s, (int32_t)kept.len);
  return 1;
}

/* A GET with the token; signs in once more when the kept token is no longer accepted. */
static JValue *get(const char *path) {
  JValue *answer = call("GET", path, NULL);
  if (!answer && strstr(problem, "refused") && sign_in(1)) answer = call("GET", path, NULL);
  return answer;
}

/* All rows of a paged list, as one array (the first page's array, with the others chained on). */
static JValue *get_all(const char *path) {
  JValue *all = NULL, *last = NULL;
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
    if (rows < PAGE_SIZE || page * PAGE_SIZE >= json_num(result, "totalRows", 0)) break;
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
  if (!count && !t.len) return say("No network device fits.");
  Text head = {0};
  add(&head, "%d network %s:\n", count, count == 1 ? "device" : "devices");
  add(&head, "%s", t.s ? t.s : "");
  head.cut |= t.cut;
  return finish(&head);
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
      if (query && !contains(name, query) && !contains(json_str(c, "hostName", ""), query) &&
          !contains(json_str(c, "ip", ""), query) && !contains(json_str(c, "mac", ""), query) &&
          !contains(json_str(c, "vendor", ""), query))
        continue;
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
  if (!count && !t.len) return say("No connected client fits.");
  Text head = {0};
  add(&head, "%d connected %s:\n", count, count == 1 ? "client" : "clients");
  add(&head, "%s", t.s ? t.s : "");
  head.cut |= t.cut;
  return finish(&head);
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

/* ---- ABI ---- */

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
  if (!find_omada_id())
    return say(*problem ? problem
                        : "The Omada controller did not name its id. Enter the Omada ID from Settings, Platform "
                          "Integration, Open API in the settings of the package.");
  if (!sign_in(0)) return say(problem);

  const char *tool = json_str(request, "tool", "");
  const JValue *in = json_get(request, "input");
  if (!strcmp(tool, "network.overview")) return network_overview(in);
  if (!strcmp(tool, "devices.list")) return devices_list(in);
  if (!strcmp(tool, "clients.list")) return clients_list(in);
  if (!strcmp(tool, "logs.list")) return logs_list(in);
  return fail("Unknown tool.");
}
