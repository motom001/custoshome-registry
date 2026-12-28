/*
 * The network_discovery package of CustosHome: which devices of the home network announce themselves over mDNS
 * (Bonjour, Avahi) and which answer an SSDP search (UPnP), and, as a finder for the page "Found" (ADR 0002), what
 * they are. Every tool is kind "read"; nothing is changed anywhere.
 *
 * The package sends nothing itself. It asks CustosHome through `api` (right `network.listen`):
 *   POST /network/mdns  {"seconds"}           → {"services":[{"type","name","hostname","port","addresses","txt"}]}
 *   POST /network/ssdp  {"seconds","target"}  → {"devices":[{"st","usn","location","server","from","deviceType",…}]}
 * CustosHome keeps only answers from inside the package's fence (the setting "ranges", else its own networks), runs
 * one search at a time and logs counts only.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"mdns.list","input":{...},"settings":{"ranges":"…","seconds":3}}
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
    add(&t, "This CustosHome does not offer the network search yet. Update CustosHome to a newer version.");
  else if (status == 403)
    add(&t, "The package may not search the home network: %s. An admin confirms the right \"network.listen\" when "
            "installing or updating the package.",
        error ? error : "refused");
  else if (status == 423)
    add(&t, "The package is paused.");
  else if (status == 429)
    add(&t, "Not now: %s.", error ? error : "limit reached");
  else
    add(&t, "The search failed (%d): %s.", (int)status, error ? error : "no answer");
  return send_answer(&t, last_body && *last_body == '{' ? last_body : NULL, 1);
}

static int seconds = 3;

static int seconds_of(const JValue *in) {
  int s = (int)json_num(in, "seconds", seconds);
  return s < 1 ? 1 : s > 10 ? 10 : s;
}

static JValue *ask_mdns(int s, int32_t *status) {
  Text body = {0};
  add(&body, "{\"seconds\":%d}", s);
  return post("/network/mdns", body.s, status);
}

static JValue *ask_ssdp(int s, const char *target, int32_t *status) {
  Text body = {0};
  add(&body, "{\"seconds\":%d", s);
  if (target && *target) {
    add(&body, ",\"target\":");
    jstr(&body, target);
  }
  add(&body, "}");
  return post("/network/ssdp", body.s, status);
}

static void nothing_heard(Text *t) {
  add(t, "If devices are there but none answers: multicast does not leave a Docker bridge network. Run CustosHome "
         "with network_mode: host (or a macvlan network); the deploy guide of CustosHome says how.\n");
}

static const char *first_address(const JValue *x) {
  const JValue *list = json_get(x, "addresses");
  return list && list->child && list->child->type == J_STRING ? list->child->string : NULL;
}

/* "_hue._tcp" → "Hue bridge"; known types get a plain word. */
static const char *KNOWN[][2] = {
    {"_hue._tcp", "Hue bridge"},          {"_googlecast._tcp", "Chromecast or Cast device"},
    {"_ipp._tcp", "printer (IPP)"},       {"_ipps._tcp", "printer (IPP over TLS)"},
    {"_printer._tcp", "printer (LPD)"},   {"_pdl-datastream._tcp", "printer (raw)"},
    {"_homey._tcp", "Homey"},             {"_airplay._tcp", "AirPlay"},
    {"_raop._tcp", "AirPlay audio"},      {"_spotify-connect._tcp", "Spotify Connect"},
    {"_smb._tcp", "file sharing (SMB)"},  {"_afpovertcp._tcp", "file sharing (AFP)"},
    {"_nfs._tcp", "file sharing (NFS)"},  {"_ssh._tcp", "SSH"},
    {"_http._tcp", "web page"},           {"_https._tcp", "web page (HTTPS)"},
    {"_home-assistant._tcp", "Home Assistant"}, {"_hap._tcp", "HomeKit accessory"},
    {"_matter._tcp", "Matter device"},    {"_matterc._udp", "Matter device to pair"},
    {"_sonos._tcp", "Sonos"},             {"_esphomelib._tcp", "ESPHome"},
    {"_shelly._tcp", "Shelly"},           {"_mqtt._tcp", "MQTT broker"},
    {"_workstation._tcp", "computer"},    {"_device-info._tcp", "device information"},
    {"_scanner._tcp", "scanner"},         {"_uscan._tcp", "scanner (eSCL)"},
    {"_daap._tcp", "music library"},      {"_amzn-wplay._tcp", "Amazon Fire TV"},
};

static const char *known(const char *type) {
  for (size_t i = 0; i < sizeof KNOWN / sizeof *KNOWN; i++)
    if (!strcmp(type, KNOWN[i][0])) return KNOWN[i][1];
  return NULL;
}

static int32_t mdns_list(const JValue *in) {
  int s = seconds_of(in);
  const char *only = json_str(in, "type", NULL);
  int32_t status;
  JValue *a = ask_mdns(s, &status);
  if (status != 200 || !a) return explain(status, a);
  const JValue *services = json_get(a, "services");
  Text lines = {0};
  int n = 0, types = 0;
  const char *last_type = "";
  for (const JValue *x = services ? services->child : NULL; x; x = x->next) {
    const char *type = json_str(x, "type", "?");
    if (only && strcmp(type, only)) continue;
    if (strcmp(type, last_type)) {
      types++;
      const char *word = known(type);
      add(&lines, "%s%s%s%s:\n", type, word ? " (" : "", word ? word : "", word ? ")" : "");
      last_type = type;
    }
    const char *name = json_str(x, "name", "");
    if (!*name) {
      add(&lines, "  (no instance named)\n");
      continue;
    }
    n++;
    const char *address = first_address(x);
    double port = json_num(x, "port", 0);
    add(&lines, "  %s", name);
    if (address) add(&lines, " at %s", address);
    if (port > 0) add(&lines, ":%.0f", port);
    const char *host = json_str(x, "hostname", NULL);
    if (host) add(&lines, " (%s)", host);
    const JValue *txt = json_get(x, "txt");
    int shown = 0;
    for (const JValue *k = txt ? txt->child : NULL; k && shown < 6; k = k->next)
      if (k->type == J_STRING && *k->string && strlen(k->string) <= 60) {
        add(&lines, "%s%s=%s", shown++ ? ", " : "; ", k->key, k->string);
      }
    add(&lines, "\n");
  }
  Text t = {0};
  add(&t, "mDNS, %d s: %d %s of %d %s.\n", s, n, n == 1 ? "service" : "services", types,
      types == 1 ? "type" : "types");
  if (lines.s) put(&t, lines.s, lines.len);
  if (!types) nothing_heard(&t);
  return answer(&t, last_body);
}

static int32_t ssdp_list(const JValue *in) {
  int s = seconds_of(in);
  int32_t status;
  JValue *a = ask_ssdp(s, json_str(in, "target", NULL), &status);
  if (status != 200 || !a) return explain(status, a);
  const JValue *devices = json_get(a, "devices");
  Text lines = {0};
  int n = 0;
  const char *last_from = "";
  for (const JValue *x = devices ? devices->child : NULL; x; x = x->next) {
    const char *from = json_str(x, "from", "?");
    if (strcmp(from, last_from)) {
      add(&lines, "%s:\n", from);
      last_from = from;
    }
    n++;
    const char *type = json_str(x, "deviceType", NULL), *name = json_str(x, "friendlyName", NULL);
    const char *maker = json_str(x, "manufacturer", NULL), *model = json_str(x, "modelName", NULL);
    add(&lines, "  %s", json_str(x, "st", "?"));
    if (name) add(&lines, ", \"%s\"", name);
    if (maker || model) add(&lines, ", %s%s%s", maker ? maker : "", maker && model ? " " : "", model ? model : "");
    if (type && strcmp(type, json_str(x, "st", ""))) add(&lines, ", device %s", type);
    const char *server = json_str(x, "server", NULL);
    if (server && !name) add(&lines, ", server %s", server);
    add(&lines, "\n");
  }
  Text t = {0};
  add(&t, "SSDP, %d s: %d %s.\n", s, n, n == 1 ? "answer" : "answers");
  if (lines.s) put(&t, lines.s, lines.len);
  if (!n) nothing_heard(&t);
  return answer(&t, last_body);
}

/* The port of an http://host:port/… address, or 0. */
static int port_of(const char *url) {
  if (!url) return 0;
  const char *p = strstr(url, "://");
  if (!p) return 0;
  p += 3;
  if (*p == '[') {
    p = strchr(p, ']');
    if (!p) return 0;
    p++;
  } else
    while (*p && *p != ':' && *p != '/') p++;
  return *p == ':' ? atoi(p + 1) : 0;
}

static void finding(Text *d, int *n, const char *type, const char *value, const char *host, int port,
                    const char *source) {
  if (!value || !*value || *n >= 400) return;
  add(d, "%s{\"type\":", (*n)++ ? "," : "");
  jstr(d, type);
  add(d, ",\"value\":");
  jstr(d, value);
  if (host && *host) {
    add(d, ",\"host\":");
    jstr(d, host);
  }
  if (port > 0) add(d, ",\"port\":%d", port);
  add(d, ",\"source\":");
  jstr(d, source);
  add(d, "}");
}

static int32_t findings(void) {
  int32_t ms_status, ss_status;
  JValue *m = ask_mdns(seconds, &ms_status);
  Text d = {.max = PART_MAX};
  int n = 0, mdns = 0, ssdp = 0;
  add(&d, "{\"findings\":[");
  if (ms_status == 200 && m) {
    const JValue *services = json_get(m, "services");
    for (const JValue *x = services ? services->child : NULL; x; x = x->next) {
      const char *name = json_str(x, "name", "");
      if (!*name) continue;
      Text source = {0};
      add(&source, "mDNS %s", name);
      finding(&d, &n, "mdns", json_str(x, "type", NULL), first_address(x), (int)json_num(x, "port", 0),
              source.s);
      mdns++;
    }
  }
  JValue *s = ask_ssdp(seconds, NULL, &ss_status);
  if (ss_status == 200 && s) {
    const JValue *devices = json_get(s, "devices");
    for (const JValue *x = devices ? devices->child : NULL; x; x = x->next) {
      const char *from = json_str(x, "from", NULL), *st = json_str(x, "st", NULL);
      const char *type = json_str(x, "deviceType", NULL), *name = json_str(x, "friendlyName", NULL);
      int port = port_of(json_str(x, "location", NULL));
      Text source = {0};
      add(&source, "SSDP %s", name ? name : json_str(x, "server", from ? from : "?"));
      if (type) finding(&d, &n, "ssdp", type, from, port, source.s);
      if (st && !strncmp(st, "urn:", 4) && (!type || strcmp(st, type)))
        finding(&d, &n, "ssdp", st, from, port, source.s);
      ssdp++;
    }
  }
  add(&d, "]}");
  Text t = {0};
  add(&t, "%d %s: %d mDNS services, %d SSDP answers.", n, n == 1 ? "finding" : "findings", mdns, ssdp);
  if (ms_status != 200) add(&t, " mDNS: %d.", (int)ms_status);
  if (ss_status != 200) add(&t, " SSDP: %d.", (int)ss_status);
  if (ms_status != 200 && ss_status != 200) return explain(ms_status, m);
  return answer(&t, d.cut ? "{\"findings\":[]}" : d.s);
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
  seconds = (int)json_num(settings, "seconds", 3);
  if (seconds < 1 || seconds > 10) seconds = 3;
  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "mdns.list")) return mdns_list(in);
  if (!strcmp(tool, "ssdp.list")) return ssdp_list(in);
  if (!strcmp(tool, "discovery.findings")) return findings();
  return fail("Unknown tool.");
}
