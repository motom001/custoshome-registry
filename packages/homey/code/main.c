/*
 * The homey package of CustosHome: reads and, where the person allows it, changes a Homey Pro or Homey Self-Hosted
 * Server in the home network through its local Web API, with an API key, never through the cloud.
 *
 * Level 1 of the smart home tools of CustosHome (docs/smart-home-tools.md there): rooms, devices, automations,
 * scenes, history and system. homey.home.read reads the rest (variables, users, Insights logs, flow cards, folders,
 * tokens, apps, any GET path of the Web API). Write tools (devices.control, home.change, flows.change, api.change)
 * first run with "preview": true and then only read and say what would change, before and after; the change comes
 * with the second call after the person confirmed. Secrets (keys, passwords, tokens) and e-mail addresses are never
 * shown.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"devices.list","input":{...},"preview":false,
 *    "settings":{"address":"http://192.168.1.30","api_key":"…"}}
 * and gets {"text": "…", "data": {…}} through `result`: the same content for the assistant and as data.
 *
 * Kinds of device and values follow Matter (device types, clusters); what has no place there stays under "other"
 * with Homey's own name.
 */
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

__attribute__((format(printf, 2, 3))) static void add(Text *t, const char *fmt, ...) {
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

/* A number as JSON: whole numbers without decimals, others with up to 3. */
static void jnum(Text *t, double v) {
  if (!isfinite(v)) put(t, "null", 4);
  else if (v == floor(v) && fabs(v) < 1e15) add(t, "%.0f", v);
  else add(t, "%.3g", v);
}

/* Sends {"text": text, "data": data}. failed: the tool could not do its job, the text says why
 * ("failed": true, ABI of @basis-app/packages). */
static int32_t send_answer(Text *text, Text *data, int failed) {
  if (text->cut) {
    static const char more[] = "\n… (shortened: filter by room, kind or name)";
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

/* ---- The local Web API of Homey ---- */

static const char *address;
static const char *api_key;

/* Why the last request failed, in plain words (empty: it did not fail). */
static char problem[400];

static void explain_into(int32_t status, const char *detail) {
  if (status == 401)
    snprintf(problem, sizeof problem, "Homey does not accept the API key (401). Check it under Settings of the package.");
  else if (status == 403)
    snprintf(problem, sizeof problem,
             "The API key of Homey lacks the right for this (403). Give it the rights named in the README of the "
             "package.");
  else if (status == 404)
    snprintf(problem, sizeof problem, "Homey does not know this (404)%s%s.", detail ? ": " : "", detail ? detail : "");
  else if (status < 0)
    snprintf(problem, sizeof problem, "Homey cannot be reached at the address in the settings.");
  else
    snprintf(problem, sizeof problem, "Homey answered %d%s%s.", (int)status, detail ? ": " : "", detail ? detail : "");
}

static JValue NOTHING = {.type = J_NULL};

/* <method> <address><path> with the API key and an optional JSON body; the parsed answer (NOTHING for an empty one),
 * or NULL with `problem` set and *status the HTTP status. */
static JValue *request(const char *method, const char *path, const char *body, int32_t *status) {
  Text req = {.max = 4000};
  Text url = {.max = 2000};
  add(&url, "%s%s", address, path);
  add(&req, "{\"url\":");
  jstr(&req, url.s);
  add(&req, ",\"method\":\"%s\",\"headers\":{\"Authorization\":", method);
  Text bearer = {0};
  add(&bearer, "Bearer %s", api_key);
  jstr(&req, bearer.s);
  if (body) add(&req, ",\"Content-Type\":\"application/json\"");
  add(&req, "}}");
  problem[0] = 0;
  if (req.cut) {
    snprintf(problem, sizeof problem, "The request got too long.");
    *status = 0;
    return NULL;
  }
  *status = basis_net(req.s, (int32_t)req.len, body, body ? (int32_t)strlen(body) : 0);
  JValue *parsed = NULL;
  if (*status >= 0) {
    int32_t len = basis_answer_length();
    char *text = malloc((size_t)len + 1);
    if (!text) return NULL;
    size_t got = (size_t)basis_answer_read(text, len);
    text[got] = 0;
    parsed = got ? json_parse(text, got) : &NOTHING;
  }
  if (*status >= 200 && *status < 300) return parsed ? parsed : &NOTHING;
  const char *detail = NULL;
  if (parsed && parsed->type == J_OBJECT) {
    detail = json_str(parsed, "error_description", NULL);
    if (!detail) detail = json_str(parsed, "message", NULL);
    if (!detail) detail = json_str(parsed, "error", NULL);
  } else if (parsed && parsed->type == J_STRING) {
    detail = parsed->string;
  }
  explain_into(*status, detail);
  return NULL;
}

/* GET <address><path>; the parsed answer, or NULL with *status set. */
static JValue *get(const char *path, int32_t *status) {
  JValue *v = request("GET", path, NULL, status);
  return v == &NOTHING ? NULL : v;
}

static int32_t explain(int32_t status) {
  if (!*problem) explain_into(status, NULL);
  return say(problem);
}

/* ---- Kinds and values after Matter ---- */

typedef struct {
  const char *homey; /* capability */
  const char *name;  /* standard value */
  const char *unit;  /* NULL: yes/no or text */
  double factor;     /* Homey 0–1 → % */
} ValueMap;

static const ValueMap VALUES[] = {
    {"onoff", "on_off", NULL, 1},
    {"dim", "level", "%", 100},
    {"light_hue", "hue", "°", 360},
    {"light_saturation", "saturation", "%", 100},
    {"measure_temperature", "temperature", "°C", 1},
    {"target_temperature", "target_temperature", "°C", 1},
    {"thermostat_mode", "thermostat_mode", NULL, 1},
    {"measure_humidity", "humidity", "%", 1},
    {"measure_luminance", "illuminance", "lx", 1},
    {"alarm_motion", "occupancy", NULL, 1},
    {"alarm_contact", "contact_open", NULL, 1},
    {"alarm_water", "water_leak", NULL, 1},
    {"alarm_smoke", "smoke", NULL, 1},
    {"alarm_co", "co", NULL, 1},
    {"measure_co2", "co2", "ppm", 1},
    {"measure_pm25", "pm25", "µg/m³", 1},
    {"windowcoverings_set", "position", "%", 100},
    {"locked", "locked", NULL, 1},
    {"measure_power", "power", "W", 1},
    {"meter_power", "energy", "kWh", 1},
    {"measure_battery", "battery", "%", 1},
};
#define VALUE_COUNT (sizeof VALUES / sizeof VALUES[0])

static const ValueMap *value_of(const char *capability) {
  for (size_t i = 0; i < VALUE_COUNT; i++)
    if (!strcmp(VALUES[i].homey, capability)) return &VALUES[i];
  return NULL;
}

static const ValueMap *value_named(const char *name) {
  for (size_t i = 0; i < VALUE_COUNT; i++)
    if (!strcmp(VALUES[i].name, name)) return &VALUES[i];
  return NULL;
}

static int has(const JValue *device, const char *capability) {
  JValue *caps = json_get(device, "capabilitiesObj");
  return json_get(caps, capability) != NULL;
}

static int any_of(const char *s, const char *const *list) {
  for (; *list; list++)
    if (!strcmp(s, *list)) return 1;
  return 0;
}

/* The kind of a device: the first row of the table in smart-home-tools.md that fits. */
static const char *kind_of(const JValue *d) {
  const char *c = json_str(d, "class", "other");
  if (!strcmp(c, "light")) return has(d, "light_hue") ? "color_light" : has(d, "dim") ? "dimmable_light" : "light";
  if (!strcmp(c, "socket")) return "plug";
  static const char *const switches[] = {"button", "remote", NULL};
  if (any_of(c, switches)) return "switch";
  static const char *const thermostats[] = {"thermostat", "heater", NULL};
  if (any_of(c, thermostats)) return "thermostat";
  static const char *const covers[] = {"windowcoverings", "blinds", "curtain", "sunshade", "garagedoor", NULL};
  if (any_of(c, covers)) return "window_covering";
  if (!strcmp(c, "lock")) return "door_lock";
  if (!strcmp(c, "fan")) return "fan";
  if (!strcmp(c, "airpurifier")) return "air_purifier";
  if (!strcmp(c, "vacuumcleaner")) return "robot_vacuum";
  static const char *const speakers[] = {"speaker", "tv", "amplifier", NULL};
  if (any_of(c, speakers)) return "speaker";
  if (has(d, "alarm_smoke") || has(d, "alarm_co")) return "smoke_alarm";
  if (has(d, "alarm_water")) return "water_leak_detector";
  if (has(d, "alarm_contact")) return "contact_sensor";
  if (has(d, "alarm_motion")) return "occupancy_sensor";
  if (has(d, "measure_co2") || has(d, "measure_pm25")) return "air_quality_sensor";
  if (has(d, "measure_temperature")) return "temperature_sensor";
  if (has(d, "measure_humidity")) return "humidity_sensor";
  if (has(d, "meter_power") || has(d, "measure_power")) return "energy_meter";
  return "other";
}

/* The value that says most about a device of this kind, as a capability. */
static const char *main_capability(const JValue *d, const char *kind) {
  static const char *const order[] = {"onoff", "alarm_contact", "alarm_motion", "alarm_water", "alarm_smoke",
                                      "locked", "windowcoverings_set", "target_temperature",
                                      "measure_temperature", "measure_humidity", "measure_co2",
                                      "measure_power", NULL};
  (void)kind;
  for (const char *const *c = order; *c; c++)
    if (has(d, *c)) return *c;
  return NULL;
}

/* A value in its standard unit, as text. */
static void value_text(Text *t, const ValueMap *m, const JValue *v) {
  if (!v || v->type == J_NULL) {
    add(t, "unknown");
    return;
  }
  if (v->type == J_TRUE || v->type == J_FALSE) {
    int yes = v->type == J_TRUE;
    if (!strcmp(m->name, "on_off")) add(t, yes ? "on" : "off");
    else if (!strcmp(m->name, "contact_open")) add(t, yes ? "open" : "closed");
    else if (!strcmp(m->name, "locked")) add(t, yes ? "locked" : "unlocked");
    else add(t, yes ? "yes" : "no");
    return;
  }
  if (v->type == J_NUMBER) {
    double x = v->number * m->factor;
    add(t, x == floor(x) ? "%.0f" : "%.1f", x);
    if (m->unit) add(t, m->unit[0] == '%' || m->unit[0] == '\xc2' ? "%s" : " %s", m->unit);
    return;
  }
  if (v->type == J_STRING) add(t, "%s", v->string);
}

static void value_json(Text *t, const ValueMap *m, const JValue *v) {
  if (!v || v->type == J_NULL) put(t, "null", 4);
  else if (v->type == J_TRUE) put(t, "true", 4);
  else if (v->type == J_FALSE) put(t, "false", 5);
  else if (v->type == J_NUMBER) jnum(t, v->number * (m ? m->factor : 1));
  else if (v->type == J_STRING) jstr(t, v->string);
  else put(t, "null", 4);
}

/* ---- Rooms, devices ---- */

static JValue *zones;

static const char *zone_name(const char *id) {
  JValue *z = json_get(zones, id ? id : "");
  return z ? json_str(z, "name", "?") : "no room";
}

/* "Kitchen" or "Kitchen (Ground floor)" for a zone inside another. */
static void room_text(Text *t, const char *id) {
  JValue *z = json_get(zones, id ? id : "");
  if (!z) {
    add(t, "no room");
    return;
  }
  add(t, "%s", json_str(z, "name", "?"));
  const char *parent = json_str(z, "parent", NULL);
  JValue *p = parent ? json_get(zones, parent) : NULL;
  if (p && json_str(p, "parent", NULL)) add(t, " (%s)", json_str(p, "name", "?"));
}

static int contains(const char *hay, const char *needle) {
  if (!needle || !*needle) return 1;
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

/* A room filter matches the room's name or the name of the floor it is on. */
static int in_room(const JValue *d, const char *room) {
  if (!room || !*room) return 1;
  const char *zone = json_str(d, "zone", NULL);
  JValue *z = json_get(zones, zone ? zone : "");
  while (z) {
    if (contains(json_str(z, "name", ""), room)) return 1;
    const char *parent = json_str(z, "parent", NULL);
    z = parent ? json_get(zones, parent) : NULL;
  }
  return 0;
}

static JValue *load_devices(int32_t *status) {
  zones = get("/api/manager/zones/zone", status);
  if (!zones) return NULL;
  return get("/api/manager/devices/device", status);
}

static void device_json(Text *d, const JValue *dev, int full) {
  add(d, "{\"id\":");
  Text id = {0};
  add(&id, "homey:%s", json_str(dev, "id", dev->key ? dev->key : "?"));
  jstr(d, id.s);
  add(d, ",\"name\":");
  jstr(d, json_str(dev, "name", "?"));
  add(d, ",\"room\":");
  jstr(d, zone_name(json_str(dev, "zone", NULL)));
  add(d, ",\"kind\":");
  jstr(d, kind_of(dev));
  add(d, ",\"reachable\":%s,\"values\":{", json_get(dev, "available") && !json_true(dev, "available") ? "false" : "true");
  JValue *caps = json_get(dev, "capabilitiesObj");
  int first = 1;
  for (JValue *c = caps ? caps->child : NULL; c; c = c->next) {
    const ValueMap *m = value_of(c->key);
    if (!m) continue;
    if (!full && strcmp(c->key, main_capability(dev, NULL) ? main_capability(dev, NULL) : "")) continue;
    add(d, first ? "" : ",");
    first = 0;
    jstr(d, m->name);
    add(d, ":{\"value\":");
    value_json(d, m, json_get(c, "value"));
    if (m->unit) {
      add(d, ",\"unit\":");
      jstr(d, m->unit);
    }
    const char *changed = json_str(c, "lastUpdated", NULL);
    if (changed) {
      add(d, ",\"changed\":");
      jstr(d, changed);
    }
    add(d, "}");
  }
  add(d, "}");
  if (full) {
    add(d, ",\"other\":{");
    first = 1;
    for (JValue *c = caps ? caps->child : NULL; c; c = c->next) {
      if (value_of(c->key)) continue;
      add(d, first ? "" : ",");
      first = 0;
      jstr(d, c->key);
      add(d, ":{\"value\":");
      value_json(d, NULL, json_get(c, "value"));
      const char *units = json_str(c, "units", NULL);
      if (units) {
        add(d, ",\"unit\":");
        jstr(d, units);
      }
      add(d, "}");
    }
    add(d, "}");
  }
  add(d, "}");
}

static int32_t rooms_list(void) {
  int32_t status;
  JValue *devices = load_devices(&status);
  if (!devices) return explain(status);
  Text t = {0}, d = {0};
  int count = 0;
  for (JValue *z = zones->child; z; z = z->next) count++;
  add(&t, "%d %s:\n", count, count == 1 ? "room" : "rooms");
  add(&d, "{\"rooms\":[");
  for (JValue *z = zones->child; z; z = z->next) {
    const char *id = json_str(z, "id", z->key);
    int n = 0;
    for (JValue *dev = devices->child; dev; dev = dev->next)
      if (!strcmp(json_str(dev, "zone", ""), id)) n++;
    const char *parent = json_str(z, "parent", NULL);
    add(&t, "- %s", json_str(z, "name", "?"));
    if (parent && json_get(zones, parent)) add(&t, ", in %s", zone_name(parent));
    add(&t, ": %d %s\n", n, n == 1 ? "device" : "devices");
    add(&d, "%s{\"id\":", z == zones->child ? "" : ",");
    Text zid = {0};
    add(&zid, "homey:%s", id);
    jstr(&d, zid.s);
    add(&d, ",\"name\":");
    jstr(&d, json_str(z, "name", "?"));
    add(&d, ",\"in\":");
    if (parent && json_get(zones, parent)) jstr(&d, zone_name(parent));
    else put(&d, "null", 4);
    add(&d, ",\"devices\":%d}", n);
  }
  add(&d, "]}");
  return answer(&t, &d);
}

static int32_t devices_list(const JValue *input) {
  const char *room = json_str(input, "room", NULL);
  const char *kind = json_str(input, "kind", NULL);
  const char *query = json_str(input, "query", NULL);
  int32_t status;
  JValue *devices = load_devices(&status);
  if (!devices) return explain(status);
  Text t = {0}, d = {0};
  Text lines = {0};
  int count = 0;
  add(&d, "{\"devices\":[");
  for (JValue *dev = devices->child; dev; dev = dev->next) {
    const char *k = kind_of(dev);
    if (kind && *kind && strcmp(kind, k)) continue;
    if (!in_room(dev, room)) continue;
    if (query && !contains(json_str(dev, "name", ""), query)) continue;
    add(&d, count ? "," : "");
    device_json(&d, dev, 0);
    count++;
    add(&lines, "- %s (", json_str(dev, "name", "?"));
    room_text(&lines, json_str(dev, "zone", NULL));
    add(&lines, ", %s)", k);
    const char *cap = main_capability(dev, k);
    if (cap) {
      add(&lines, ": ");
      value_text(&lines, value_of(cap), json_get(json_get(json_get(dev, "capabilitiesObj"), cap), "value"));
    }
    if (json_get(dev, "available") && !json_true(dev, "available")) add(&lines, ", not reachable");
    add(&lines, "\n");
  }
  add(&d, "]}");
  if (!count) {
    add(&t, "No device fits.");
  } else {
    add(&t, "%d %s:\n", count, count == 1 ? "device" : "devices");
    put(&t, lines.s, lines.len);
    if (lines.cut) t.cut = 1;
  }
  return answer(&t, &d);
}

/* One entry of a list by its id (with or without "homey:"), its exact name, or a part of its name that only one
 * entry has; NULL sets `problem`. `what` names the kind ("device", "flow" …), `hint` the tool that lists them. */
static JValue *find_in(JValue *list, const char *wanted, const char *what, const char *hint) {
  if (!wanted || !*wanted) {
    snprintf(problem, sizeof problem, "Name the %s. %s lists them.", what, hint);
    return NULL;
  }
  const char *id = strncmp(wanted, "homey:", 6) ? wanted : wanted + 6;
  for (JValue *e = list ? list->child : NULL; e; e = e->next)
    if (!strcmp(json_str(e, "id", e->key ? e->key : ""), id)) return e;
  JValue *hit = NULL;
  int hits = 0;
  for (JValue *e = list ? list->child : NULL; e; e = e->next)
    if (!strcmp(json_str(e, "name", ""), wanted)) {
      hit = e;
      hits++;
    }
  if (hits == 1) return hit;
  if (!hits)
    for (JValue *e = list ? list->child : NULL; e; e = e->next)
      if (contains(json_str(e, "name", ""), wanted)) {
        hit = e;
        hits++;
      }
  if (hits == 1) return hit;
  if (!hits) {
    snprintf(problem, sizeof problem, "No %s with that id or name. %s lists them.", what, hint);
    return NULL;
  }
  Text names = {.max = 300};
  int shown = 0;
  for (JValue *e = list->child; e && shown < 6; e = e->next)
    if (contains(json_str(e, "name", ""), wanted)) {
      add(&names, "%s\"%s\" (homey:%s)", shown ? ", " : "", json_str(e, "name", "?"), json_str(e, "id", e->key ? e->key : "?"));
      shown++;
    }
  snprintf(problem, sizeof problem, "%d %ss fit \"%s\": %s%s. Name one by its id.", hits, what, wanted,
           names.s ? names.s : "", hits > shown ? " …" : "");
  return NULL;
}

static JValue *find_device(JValue *devices, const char *wanted) {
  return find_in(devices, wanted, "device", "homey.devices.list");
}

static int32_t devices_get(const JValue *input) {
  int32_t status;
  JValue *devices = load_devices(&status);
  if (!devices) return explain(status);
  JValue *dev = find_device(devices, json_str(input, "device", NULL));
  if (!dev) return say(problem);
  Text t = {0}, d = {0};
  add(&t, "%s (", json_str(dev, "name", "?"));
  room_text(&t, json_str(dev, "zone", NULL));
  add(&t, ", %s)%s\n", kind_of(dev),
      json_get(dev, "available") && !json_true(dev, "available") ? ", not reachable" : "");
  JValue *caps = json_get(dev, "capabilitiesObj");
  for (JValue *c = caps ? caps->child : NULL; c; c = c->next) {
    const ValueMap *m = value_of(c->key);
    if (m) {
      add(&t, "- %s: ", m->name);
      value_text(&t, m, json_get(c, "value"));
    } else {
      add(&t, "- %s (Homey): ", c->key);
      JValue *v = json_get(c, "value");
      if (!v || v->type == J_NULL) add(&t, "unknown");
      else if (v->type == J_NUMBER) add(&t, "%g%s%s", v->number, json_str(c, "units", NULL) ? " " : "", json_str(c, "units", ""));
      else if (v->type == J_STRING) add(&t, "%s", v->string);
      else add(&t, v->type == J_TRUE ? "yes" : "no");
    }
    const char *changed = json_str(c, "lastUpdated", NULL);
    if (changed) add(&t, " (since %.16s)", changed);
    add(&t, "\n");
  }
  device_json(&d, dev, 1);
  return answer(&t, &d);
}

/* ---- Writing JSON, secrets, compact text of any answer ---- */

static int same_text(const char *a, const char *b) {
  for (; *a && *b; a++, b++) {
    char x = *a, y = *b;
    if (x >= 'A' && x <= 'Z') x += 32;
    if (y >= 'A' && y <= 'Z') y += 32;
    if (x != y) return 0;
  }
  return !*a && !*b;
}

/* Whether a name ends with "key" or "keys" (networkKeys, s0_legacy_key); a public key is no secret. */
static int key_name(const char *key) {
  size_t n = strlen(key);
  if (n && (key[n - 1] == 's' || key[n - 1] == 'S')) n--;
  if (n < 3 || !((key[n - 3] | 32) == 'k' && (key[n - 2] | 32) == 'e' && (key[n - 1] | 32) == 'y')) return 0;
  return !contains(key, "publickey") && !contains(key, "public_key");
}

/* Keys whose values are secrets (API keys, passwords, tokens of apps, the network keys of Z-Wave and Zigbee) or
 * personal (e-mail addresses); never shown. */
static int secret_key(const char *key) {
  if (!key) return 0;
  static const char *words[] = {"password", "passwd", "secret", "token", "apikey", "api_key", "passphrase",
                                "credential", "privatekey", "private_key", "email", "e-mail", "cookie", "session",
                                "psk", "networkkey", "network_key", "authorization"};
  for (size_t i = 0; i < sizeof words / sizeof *words; i++)
    if (contains(key, words[i])) return 1;
  return key_name(key) || same_text(key, "pin") || same_text(key, "pwd") || same_text(key, "auth") ||
         same_text(key, "dsk");
}

/* Names under which everything is a secret, however deep; a flow may well have a list named tokens. */
static int secret_tree(const char *key) {
  return key && (key_name(key) || contains(key, "networkkey") || contains(key, "network_key"));
}

/* A parsed value written back as JSON; with `shown`, secrets become "(hidden)". */
static void jwrite_as(Text *t, const JValue *v, int shown) {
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
        if (shown && v->type == J_OBJECT && secret_key(c->key) &&
            ((c->type != J_OBJECT && c->type != J_ARRAY) || secret_tree(c->key)))
          add(t, "\"(hidden)\"");
        else jwrite_as(t, c, shown);
        if (c->next) add(t, ",");
      }
      add(t, v->type == J_ARRAY ? "]" : "}");
      break;
  }
}

static void jwrite(Text *t, const JValue *v) { jwrite_as(t, v, 0); }

/* A value as short JSON for a person to read: secrets hidden, cut after max characters. */
static void compact(Text *t, const JValue *v, size_t max) {
  Text c = {.max = max};
  jwrite_as(&c, v, 1);
  if (c.s) put(t, c.s, c.len);
  if (c.cut) add(t, "…");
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

/* Any answer of Homey as compact text. */
static void render(Text *t, const JValue *v, int ind, int depth) {
  if (!v || empty_value(v)) {
    indent(t, ind);
    add(t, "(nothing)\n");
  } else if (scalar(v)) {
    indent(t, ind);
    scalar_text(t, v);
    add(t, "\n");
  } else if (v->type == J_ARRAY) {
    render_items(t, v, ind, depth);
  } else {
    render_members(t, v, ind, depth, 0);
  }
}

static int32_t say_text(Text *t) {
  Text d = {0};
  put(&d, "null", 4);
  return answer(t, &d);
}

/* ---- Flows, their cards and folders ---- */

static const char *const CARD_KINDS[3] = {"trigger", "condition", "action"};
static const char *const CARD_PATHS[3] = {"/api/manager/flow/flowcardtrigger", "/api/manager/flow/flowcardcondition",
                                          "/api/manager/flow/flowcardaction"};
static JValue *cards[3];
static int cards_loaded;

/* The flow cards Homey offers; 0 when one list cannot be read. */
static int load_cards(void) {
  if (cards_loaded) return cards_loaded > 0;
  cards_loaded = 1;
  for (int k = 0; k < 3; k++) {
    int32_t status;
    cards[k] = get(CARD_PATHS[k], &status);
    if (!cards[k]) cards_loaded = -1;
  }
  return cards_loaded > 0;
}

static int card_kind(const char *type) {
  for (int k = 0; k < 3; k++)
    if (!strcmp(type, CARD_KINDS[k])) return k;
  return -1;
}

/* The card Homey offers with this id (as a flow names it: the full id, or the owner's uri and the id). */
static JValue *card_of(int kind, const char *id) {
  if (!id || kind < 0) return NULL;
  for (JValue *c = cards[kind] ? cards[kind]->child : NULL; c; c = c->next) {
    const char *cid = json_str(c, "id", c->key ? c->key : "");
    if (!strcmp(cid, id)) return c;
    const char *uri = json_str(c, "uri", json_str(c, "ownerUri", NULL));
    size_t n = uri ? strlen(uri) : 0;
    if (n && !strncmp(id, uri, n) && id[n] == ':' && !strcmp(id + n + 1, cid)) return c;
  }
  return NULL;
}

static const char *card_title(const JValue *offered) {
  const char *title = json_str(offered, "title", NULL);
  if (!title) {
    JValue *t = json_get(offered, "title");
    title = json_str(t, "en", NULL);
  }
  return title;
}

/* One card of a flow as a line: its title (or id), "not" when inverted, its arguments. */
static void card_line(Text *t, const JValue *card, int kind, int ind) {
  indent(t, ind);
  add(t, "- ");
  if (json_true(card, "inverted")) add(t, "not: ");
  const char *id = json_str(card, "id", "?");
  JValue *offered = cards_loaded > 0 ? card_of(kind, id) : NULL;
  const char *title = offered ? card_title(offered) : NULL;
  if (title) add(t, "%s", title);
  const char *owner = offered ? json_str(offered, "ownerName", NULL) : NULL;
  if (owner) add(t, " (%s)", owner);
  add(t, " [%s]", id);
  JValue *args = json_get(card, "args");
  if (!empty_value(args)) {
    add(t, " ");
    compact(t, args, 400);
  }
  JValue *delay = json_get(card, "delay");
  if (delay && json_true(delay, "enabled")) {
    JValue *n = json_get(delay, "number");
    double number = n && n->type == J_NUMBER ? n->number : n && n->type == J_STRING ? atof(n->string) : 0;
    add(t, " after %g s", number * json_num(delay, "multiplier", 1));
  }
  JValue *duration = json_get(card, "duration");
  if (duration && json_true(duration, "enabled")) {
    JValue *n = json_get(duration, "number");
    double number = n && n->type == J_NUMBER ? n->number : n && n->type == J_STRING ? atof(n->string) : 0;
    add(t, " for %g s", number * json_num(duration, "multiplier", 1));
  }
  if (json_get(card, "group")) add(t, " group %s", json_str(card, "group", "?"));
  add(t, "\n");
}

static JValue *flows, *advanced_flows, *folders;
static int flow_count;
static JValue *flow_pool; /* standard flows first, then advanced ones, each a copy of its entry */

static int load_flows(int32_t *status) {
  flows = get("/api/manager/flow/flow", status);
  if (!flows) return 0;
  int32_t ignored;
  advanced_flows = get("/api/manager/flow/advancedflow", &ignored);
  folders = get("/api/manager/flow/flowfolder", &ignored);
  int n = 0;
  JValue *lists[2] = {flows, advanced_flows};
  for (int l = 0; l < 2; l++)
    for (JValue *f = lists[l] ? lists[l]->child : NULL; f; f = f->next) n++;
  flow_pool = calloc((size_t)n + 1, sizeof *flow_pool);
  JValue *copies = calloc((size_t)n + 1, sizeof *copies);
  if (!flow_pool || !copies) return 0;
  int i = 0;
  for (int l = 0; l < 2; l++)
    for (JValue *f = lists[l] ? lists[l]->child : NULL; f; f = f->next) {
      copies[i] = *f;
      copies[i].next = NULL;
      if (i) copies[i - 1].next = &copies[i];
      i++;
    }
  flow_count = 0;
  for (JValue *f = flows->child; f; f = f->next) flow_count++;
  flow_pool->type = J_OBJECT;
  flow_pool->child = n ? copies : NULL;
  return 1;
}

/* A flow by id or name, standard or advanced; NULL sets `problem`. */
static JValue *find_flow(const char *wanted, int *advanced) {
  JValue *f = find_in(flow_pool, wanted, "flow", "homey.automations.list");
  if (f) *advanced = (int)(f - flow_pool->child) >= flow_count;
  return f;
}

static const char *folder_name(const char *id) {
  JValue *f = id ? json_get(folders, id) : NULL;
  if (!f && id)
    for (JValue *x = folders ? folders->child : NULL; x; x = x->next)
      if (!strcmp(json_str(x, "id", ""), id)) f = x;
  return f ? json_str(f, "name", id) : id;
}

/* The cards of a standard flow: when, and if, then. */
static void flow_cards_text(Text *t, const JValue *trigger, const JValue *conditions, const JValue *actions,
                            int ind) {
  if (trigger) {
    indent(t, ind);
    add(t, "When:\n");
    card_line(t, trigger, 0, ind + 2);
  }
  if (conditions) {
    indent(t, ind);
    add(t, conditions->child ? "And:\n" : "And: (no conditions)\n");
    for (JValue *c = conditions->child; c; c = c->next) card_line(t, c, 1, ind + 2);
  }
  if (actions) {
    indent(t, ind);
    add(t, actions->child ? "Then:\n" : "Then: (no actions)\n");
    for (JValue *c = actions->child; c; c = c->next) card_line(t, c, 2, ind + 2);
  }
}

/* The cards of an advanced flow with what follows each. */
static void advanced_cards_text(Text *t, const JValue *list, int ind) {
  for (JValue *c = list ? list->child : NULL; c; c = c->next) {
    const char *type = json_str(c, "type", "?");
    int kind = card_kind(type);
    indent(t, ind);
    add(t, "%s %s: ", c->key ? c->key : "?", type);
    if (kind >= 0) {
      Text line = {.max = 1000};
      card_line(&line, c, kind, 0);
      if (line.s) put(t, line.s + 2, line.len - 3);
    } else if (json_get(c, "args")) {
      compact(t, json_get(c, "args"), 200);
    } else if (json_get(c, "value")) {
      compact(t, json_get(c, "value"), 200);
    }
    static const char *const outs[] = {"outputSuccess", "outputTrue", "outputFalse", "outputError"};
    static const char *const words[] = {"then", "if yes", "if no", "on error"};
    for (int o = 0; o < 4; o++) {
      JValue *to = json_get(c, outs[o]);
      if (!to || to->type != J_ARRAY || !to->child) continue;
      add(t, "; %s → ", words[o]);
      for (JValue *x = to->child; x; x = x->next) add(t, "%s%s", x == to->child ? "" : ", ", x->string ? x->string : "?");
    }
    add(t, "\n");
  }
}

static void flow_text(Text *t, const JValue *f, int advanced) {
  add(t, "%s: %s%s", json_str(f, "name", "?"), json_true(f, "enabled") ? "on" : "off",
      advanced ? ", advanced flow" : "");
  const char *folder = json_str(f, "folder", NULL);
  if (folder) add(t, ", folder %s", folder_name(folder));
  add(t, " (homey:%s)\n", json_str(f, "id", f->key ? f->key : "?"));
  if (json_get(f, "broken") && json_true(f, "broken")) add(t, "Broken: a card refers to something that is gone.\n");
  if (advanced) advanced_cards_text(t, json_get(f, "cards"), 2);
  else flow_cards_text(t, json_get(f, "trigger"), json_get(f, "conditions"), json_get(f, "actions"), 2);
}

/* ---- Automations, scenes ---- */

static int32_t automations_list(const JValue *input) {
  int32_t status;
  if (!load_flows(&status)) return explain(status);
  const char *wanted = json_str(input, "flow", NULL);
  if (wanted && *wanted) {
    int advanced = 0;
    JValue *f = find_flow(wanted, &advanced);
    if (!f) return say(problem);
    load_cards();
    Text t = {.max = 60000}, d = {.max = 30000};
    flow_text(&t, f, advanced);
    jwrite_as(&d, f, 1);
    if (d.cut) {
      d = (Text){0};
      put(&d, "null", 4);
    }
    return answer(&t, &d);
  }
  const char *query = json_str(input, "query", NULL);
  Text t = {0}, d = {0}, lines = {0};
  int count = 0, on = 0;
  add(&d, "{\"automations\":[");
  JValue *lists[2] = {flows, advanced_flows};
  for (int l = 0; l < 2; l++)
    for (JValue *f = lists[l] ? lists[l]->child : NULL; f; f = f->next) {
      const char *folder = json_str(f, "folder", NULL);
      if (query && !contains(json_str(f, "name", ""), query) && !(folder && contains(folder_name(folder), query)))
        continue;
      int enabled = json_true(f, "enabled");
      on += enabled;
      add(&lines, "- %s: %s%s", json_str(f, "name", "?"), enabled ? "on" : "off", l ? " (advanced flow)" : "");
      if (folder) add(&lines, ", folder %s", folder_name(folder));
      if (json_true(f, "broken")) add(&lines, ", broken");
      add(&lines, "\n");
      add(&d, count ? "," : "");
      add(&d, "{\"id\":");
      Text id = {0};
      add(&id, "homey:%s", json_str(f, "id", f->key));
      jstr(&d, id.s);
      add(&d, ",\"name\":");
      jstr(&d, json_str(f, "name", "?"));
      add(&d, ",\"enabled\":%s,\"advanced\":%s", enabled ? "true" : "false", l ? "true" : "false");
      if (folder) {
        add(&d, ",\"folder\":");
        jstr(&d, folder_name(folder));
      }
      add(&d, "}");
      count++;
    }
  add(&d, "]}");
  add(&t, "%d flows, %d of them on:\n", count, on);
  put(&t, lines.s ? lines.s : "", lines.len);
  if (lines.cut) t.cut = 1;
  return answer(&t, &d);
}

static int32_t scenes_list(void) {
  int32_t status;
  JValue *moods = get("/api/manager/moods/mood", &status);
  if (!moods) return explain(status);
  zones = get("/api/manager/zones/zone", &status);
  Text t = {0}, d = {0};
  int count = 0;
  for (JValue *m = moods->child; m; m = m->next) count++;
  add(&t, count ? "%d %s:\n" : "No moods.", count, count == 1 ? "mood" : "moods");
  add(&d, "{\"scenes\":[");
  for (JValue *m = moods->child; m; m = m->next) {
    const char *zone = json_str(m, "zone", NULL);
    add(&t, "- %s%s%s\n", json_str(m, "name", "?"), zone ? " in " : "", zone ? zone_name(zone) : "");
    add(&d, m == moods->child ? "{\"id\":" : ",{\"id\":");
    Text id = {0};
    add(&id, "homey:%s", json_str(m, "id", m->key));
    jstr(&d, id.s);
    add(&d, ",\"name\":");
    jstr(&d, json_str(m, "name", "?"));
    add(&d, ",\"room\":");
    if (zone) jstr(&d, zone_name(zone));
    else put(&d, "null", 4);
    add(&d, "}");
  }
  add(&d, "]}");
  return answer(&t, &d);
}

/* ---- History ---- */

static int safe_part(const char *s) {
  if (!s || !*s || strlen(s) > 80) return 0;
  for (const char *p = s; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
          *p == '_' || *p == '.'))
      return 0;
  return 1;
}

static const char *resolution_of(const char *span) {
  return !strcmp(span, "hour")    ? "lastHour"
         : !strcmp(span, "week")  ? "last7Days"
         : !strcmp(span, "month") ? "last31Days"
                                  : "last24Hours";
}

/* Lowest, highest, average and last of the numeric points of an Insights log, with every point as data. */
static int32_t history_answer(const char *label, const char *value_name, const char *key, const char *id, double factor,
                              const char *unit, const char *span, const JValue *log) {
  JValue *values = json_get(log, "values");
  int n = 0;
  double lo = INFINITY, hi = -INFINITY, sum = 0, last = NAN;
  const char *first_t = NULL, *last_t = NULL;
  Text d = {0};
  add(&d, "{\"%s\":", key);
  jstr(&d, id);
  add(&d, ",\"value\":");
  jstr(&d, value_name);
  add(&d, ",\"unit\":");
  if (*unit) jstr(&d, unit);
  else put(&d, "null", 4);
  add(&d, ",\"span\":");
  jstr(&d, span);
  add(&d, ",\"points\":[");
  for (JValue *p = values ? values->child : NULL; p; p = p->next) {
    JValue *v = json_get(p, "v");
    if (!v || (v->type != J_NUMBER && v->type != J_TRUE && v->type != J_FALSE)) continue;
    double x = v->type == J_NUMBER ? v->number * factor : v->type == J_TRUE;
    if (x < lo) lo = x;
    if (x > hi) hi = x;
    sum += x;
    last = x;
    if (!first_t) first_t = json_str(p, "t", NULL);
    last_t = json_str(p, "t", NULL);
    add(&d, n ? ",[" : "[");
    jstr(&d, json_str(p, "t", ""));
    add(&d, ",");
    jnum(&d, x);
    add(&d, "]");
    n++;
  }
  add(&d, "]}");
  Text t = {0};
  if (!n) {
    add(&t, "No values of %s for %s in this span.", value_name, label);
    return answer(&t, &d);
  }
  add(&t, "%s, %s over the last %s: %d values from %.16s to %.16s\n", label, value_name, span, n,
      first_t ? first_t : "?", last_t ? last_t : "?");
  add(&t, "lowest %.1f%s, highest %.1f%s, average %.1f%s, last %.1f%s\n", lo, unit, hi, unit, sum / n, unit, last,
      unit);
  return answer(&t, &d);
}

/* Percent-encodes a part of a path. */
static void penc(Text *t, const char *s) {
  for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
    if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
        *p == '_' || *p == '.' || *p == '~')
      add(t, "%c", *p);
    else add(t, "%%%02X", *p);
  }
}

/* The history of any Insights log, named "<owner uri>/<log id>" as homey.home.read area insights shows it. */
static int32_t log_history(const char *log, const char *span) {
  const char *slash = strrchr(log, '/');
  if (!slash || slash == log || !slash[1] || strlen(log) > 300)
    return say("Name the log as homey.home.read with area insights shows it, for example homey:manager:energy/power.");
  Text uri = {.max = 300};
  put(&uri, log, (size_t)(slash - log));
  Text path = {.max = 1200};
  add(&path, "/api/manager/insights/log/");
  penc(&path, uri.s);
  add(&path, "/");
  penc(&path, slash + 1);
  add(&path, "/entry?resolution=%s", resolution_of(span));
  int32_t status;
  JValue *entries = get(path.s, &status);
  if (!entries) return status == 404 ? say("Homey keeps no such log.") : explain(status);
  return history_answer(log, slash + 1, "log", log, 1, json_str(entries, "units", ""), span, entries);
}

static int32_t history_get(const JValue *input) {
  const char *span = json_str(input, "span", "day");
  const char *log = json_str(input, "log", NULL);
  if (log && *log) return log_history(log, span);
  int32_t status;
  JValue *devices = load_devices(&status);
  if (!devices) return explain(status);
  JValue *dev = find_device(devices, json_str(input, "device", NULL));
  if (!dev) return say(problem);
  const char *wanted = json_str(input, "value", NULL);
  const ValueMap *m = wanted ? value_named(wanted) : NULL;
  const char *cap = m ? m->homey : wanted ? wanted : main_capability(dev, NULL);
  if (!cap || !has(dev, cap)) return say("The device has no such value. devices.get shows its values.");
  const char *id = json_str(dev, "id", dev->key);
  if (!safe_part(id) || !safe_part(cap)) return say("This value has no history.");
  char path[300];
  snprintf(path, sizeof path, "/api/manager/insights/log/homey%%3Adevice%%3A%s/%s/entry?resolution=%s", id, cap,
           resolution_of(span));
  JValue *entries = get(path, &status);
  if (!entries) return status == 404 ? say("Homey keeps no history of this value.") : explain(status);
  if (!m) m = value_of(cap);
  Text did = {0};
  add(&did, "homey:%s", id);
  return history_answer(json_str(dev, "name", "?"), m ? m->name : cap, "device", did.s, m ? m->factor : 1,
                        m && m->unit ? m->unit : "", span, entries);
}

/* ---- System ---- */

static int32_t system_info(void) {
  int32_t status;
  JValue *info = get("/api/manager/system", &status);
  if (!info) return explain(status);
  JValue *devices = get("/api/manager/devices/device", &status);
  int count = 0, unreachable = 0;
  for (JValue *dev = devices ? devices->child : NULL; dev; dev = dev->next) {
    count++;
    if (json_get(dev, "available") && !json_true(dev, "available")) unreachable++;
  }
  Text t = {0}, d = {0};
  const char *model = json_str(info, "homeyModelName", json_str(info, "homeyModelId", "Homey"));
  const char *version = json_str(info, "homeyVersion", "?");
  add(&t, "%s, version %s, reachable.\n", model, version);
  add(&t, "Devices: %d, %d of them not reachable.\n", count, unreachable);
  double uptime = json_num(info, "uptime", -1);
  if (uptime >= 0) add(&t, "Running for %.0f days.\n", uptime / 86400);
  add(&d, "{\"system\":\"Homey\",\"model\":");
  jstr(&d, model);
  add(&d, ",\"version\":");
  jstr(&d, version);
  add(&d, ",\"reachable\":true,\"devices\":%d,\"unreachable\":%d}", count, unreachable);
  return answer(&t, &d);
}

/* ---- More to read: variables, users, Insights logs, flow cards, folders, tokens, apps, any GET path ---- */

static int32_t variables_read(const char *query) {
  int32_t status;
  JValue *vars = get("/api/manager/logic/variable", &status);
  if (!vars) return explain(status);
  Text t = {0}, d = {0}, lines = {0};
  int n = 0;
  add(&d, "{\"variables\":[");
  for (JValue *v = vars->child; v; v = v->next) {
    if (query && !contains(json_str(v, "name", ""), query)) continue;
    add(&lines, "- %s (%s): ", json_str(v, "name", "?"), json_str(v, "type", "?"));
    JValue *value = json_get(v, "value");
    if (value) scalar_text(&lines, value);
    add(&lines, " (homey:%s)\n", json_str(v, "id", v->key ? v->key : "?"));
    add(&d, n ? ",{\"id\":" : "{\"id\":");
    Text id = {0};
    add(&id, "homey:%s", json_str(v, "id", v->key ? v->key : "?"));
    jstr(&d, id.s);
    add(&d, ",\"name\":");
    jstr(&d, json_str(v, "name", "?"));
    add(&d, ",\"type\":");
    jstr(&d, json_str(v, "type", "?"));
    add(&d, ",\"value\":");
    jwrite(&d, value);
    add(&d, "}");
    n++;
  }
  add(&d, "]}");
  if (n) add(&t, "%d %s (Logic):\n", n, n == 1 ? "variable" : "variables");
  else add(&t, "No variable fits.");
  put(&t, lines.s ? lines.s : "", lines.len);
  if (lines.cut) t.cut = 1;
  return answer(&t, &d);
}

static int32_t users_read(void) {
  int32_t status;
  JValue *users = get("/api/manager/users/user", &status);
  if (!users) return explain(status);
  Text t = {0}, d = {0};
  int n = 0;
  for (JValue *u = users->child; u; u = u->next) n++;
  add(&t, "%d %s:\n", n, n == 1 ? "user" : "users");
  add(&d, "{\"users\":[");
  for (JValue *u = users->child; u; u = u->next) {
    int present = json_true(u, "present"), asleep = json_true(u, "asleep");
    int enabled = !json_get(u, "enabled") || json_true(u, "enabled");
    add(&t, "- %s, %s: %s%s%s\n", json_str(u, "name", "?"), json_str(u, "role", "?"), present ? "home" : "away",
        asleep ? ", asleep" : "", enabled ? "" : ", disabled");
    add(&d, u == users->child ? "{\"name\":" : ",{\"name\":");
    jstr(&d, json_str(u, "name", "?"));
    add(&d, ",\"role\":");
    jstr(&d, json_str(u, "role", "?"));
    add(&d, ",\"present\":%s,\"asleep\":%s,\"enabled\":%s}", present ? "true" : "false", asleep ? "true" : "false",
        enabled ? "true" : "false");
  }
  add(&d, "]}");
  return answer(&t, &d);
}

/* The owner uri and log id of an Insights log, as history.get takes them ("<uri>/<id>"). */
static void log_name(Text *t, const JValue *l) {
  const char *full = json_str(l, "id", l->key ? l->key : "?");
  const char *uri = json_str(l, "ownerUri", json_str(l, "uri", NULL));
  const char *id = json_str(l, "ownerId", NULL);
  if (uri && !id) {
    size_t n = strlen(uri);
    id = !strncmp(full, uri, n) && full[n] == ':' ? full + n + 1 : full;
  }
  if (uri) {
    add(t, "%s/%s", uri, id);
    return;
  }
  /* Only the full id ("homey:device:<id>:<capability>"): the owner is everything before the last colon. */
  const char *colon = strrchr(full, ':');
  if (!colon) add(t, "%s", full);
  else add(t, "%.*s/%s", (int)(colon - full), full, colon + 1);
}

static int32_t insights_read(const char *query, int limit) {
  int32_t status;
  JValue *logs = get("/api/manager/insights/log", &status);
  if (!logs) return explain(status);
  Text t = {0}, lines = {0};
  int n = 0, shown = 0;
  for (JValue *l = logs->child; l; l = l->next) {
    const char *title = json_str(l, "title", NULL);
    if (!title) title = json_str(json_get(l, "title"), "en", "?");
    const char *owner = json_str(l, "ownerName", "");
    if (query && !contains(title, query) && !contains(owner, query)) continue;
    n++;
    if (shown >= limit) continue;
    shown++;
    add(&lines, "- %s%s%s", owner, *owner ? ": " : "", title);
    const char *units = json_str(l, "units", NULL);
    if (units && *units) add(&lines, " (%s)", units);
    JValue *last = json_get(l, "lastValue");
    if (last && scalar(last) && last->type != J_NULL) {
      add(&lines, ", last ");
      scalar_text(&lines, last);
    }
    add(&lines, " — log ");
    log_name(&lines, l);
    add(&lines, "\n");
  }
  if (!n) add(&t, "No Insights log fits.");
  else add(&t, "%d Insights %s%s; homey.history.get with log reads one:\n", n, n == 1 ? "log" : "logs",
           n > shown ? " (the first shown; query narrows)" : "");
  put(&t, lines.s ? lines.s : "", lines.len);
  if (lines.cut) t.cut = 1;
  return say_text(&t);
}

static int32_t flow_cards_read(const char *query, const char *only, int limit) {
  if (!load_cards()) return say(*problem ? problem : "Homey did not list its flow cards.");
  Text t = {0}, lines = {0};
  int n = 0, shown = 0;
  for (int k = 0; k < 3; k++) {
    if (only && *only && strcmp(only, CARD_KINDS[k])) continue;
    for (JValue *c = cards[k]->child; c; c = c->next) {
      const char *title = card_title(c);
      const char *id = json_str(c, "id", c->key ? c->key : "?");
      const char *owner = json_str(c, "ownerName", "");
      if (query && !contains(title ? title : "", query) && !contains(id, query) && !contains(owner, query)) continue;
      n++;
      if (shown >= limit) continue;
      shown++;
      add(&lines, "- %s: %s%s%s%s [%s]", CARD_KINDS[k], title ? title : id, *owner ? " (" : "", owner,
          *owner ? ")" : "", id);
      JValue *args = json_get(c, "args");
      if (args && args->child) {
        add(&lines, " args:");
        for (JValue *a = args->child; a; a = a->next) {
          add(&lines, " %s (%s", json_str(a, "name", "?"), json_str(a, "type", "?"));
          JValue *values = json_get(a, "values");
          if (values && values->type == J_ARRAY && values->child) {
            add(&lines, ":");
            for (JValue *v = values->child; v; v = v->next) add(&lines, " %s", json_str(v, "id", "?"));
          }
          add(&lines, ")");
        }
      }
      JValue *tokens = json_get(c, "tokens");
      if (tokens && tokens->type == J_ARRAY && tokens->child) {
        add(&lines, " tokens:");
        for (JValue *x = tokens->child; x; x = x->next) add(&lines, " %s", json_str(x, "id", "?"));
      }
      add(&lines, "\n");
    }
  }
  if (!n) add(&t, "No flow card fits.");
  else add(&t, "%d flow %s%s:\n", n, n == 1 ? "card" : "cards", n > shown ? " (the first shown; query narrows)" : "");
  put(&t, lines.s ? lines.s : "", lines.len);
  if (lines.cut) t.cut = 1;
  return say_text(&t);
}

static int32_t list_read(const char *path, const char *what, const char *query, int limit) {
  int32_t status;
  JValue *list = get(path, &status);
  if (!list) return explain(status);
  Text t = {0}, lines = {0};
  int n = 0, shown = 0;
  for (JValue *e = list->child; e; e = e->next) {
    const char *name = json_str(e, "name", NULL);
    if (!name) name = json_str(e, "title", NULL);
    if (!name) name = json_str(json_get(e, "title"), "en", json_str(e, "id", e->key ? e->key : "?"));
    if (query && !contains(name, query)) continue;
    n++;
    if (shown >= limit) continue;
    shown++;
    add(&lines, "- %s", name);
    if (!strcmp(what, "folders")) {
      const char *parent = json_str(e, "parent", NULL);
      if (parent) add(&lines, ", in %s", folder_name(parent));
    } else if (!strcmp(what, "tokens")) {
      add(&lines, " (%s)", json_str(e, "type", "?"));
      JValue *value = json_get(e, "value");
      if (value && scalar(value)) {
        add(&lines, ": ");
        scalar_text(&lines, value);
      }
    } else if (!strcmp(what, "apps")) {
      add(&lines, " %s%s", json_str(e, "version", ""), json_get(e, "enabled") && !json_true(e, "enabled") ? ", off" : "");
      const char *state = json_str(e, "state", NULL);
      if (state) add(&lines, ", %s", state);
      if (json_get(e, "crashed") && json_true(e, "crashed")) add(&lines, ", crashed");
    }
    const char *id = json_str(e, "id", e->key ? e->key : NULL);
    const char *uri = !strcmp(what, "tokens") ? json_str(e, "uri", NULL) : NULL;
    if (id) add(&lines, " [%s%s%s]", uri ? uri : "", uri ? ":" : "", id);
    add(&lines, "\n");
  }
  if (!n) add(&t, "Nothing fits.");
  else add(&t, "%d %s%s:\n", n, what, n > shown ? " (the first shown; query narrows)" : "");
  put(&t, lines.s ? lines.s : "", lines.len);
  if (lines.cut) t.cut = 1;
  return say_text(&t);
}

/* A path of the Web API that may be read or changed: /api/manager/…, plain characters, no "..". */
static int api_path_ok(const char *path) {
  if (!path || strncmp(path, "/api/manager/", 13) || strstr(path, "..") || strlen(path) > 400) return 0;
  for (const char *p = path; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
          strchr("/-_.:%?=&,~", *p)))
      return 0;
  return 1;
}

static int32_t path_read(const char *path) {
  if (!api_path_ok(path))
    return say("path must start with /api/manager/ and hold only letters, digits and / - _ . : % ? = & , ~.");
  int32_t status;
  JValue *v = request("GET", path, NULL, &status);
  if (!v) return explain(status);
  Text t = {.max = 40000};
  add(&t, "GET %s:\n", path);
  /* A path may name one value (…/setting/api_token): its last part then says whether it is a secret. */
  char last[80];
  const char *end = path + strcspn(path, "?");
  while (end > path && end[-1] == '/') end--;
  const char *start = end;
  while (start > path && start[-1] != '/') start--;
  snprintf(last, sizeof last, "%.*s", (int)(end - start), start);
  int one = v->type != J_OBJECT && !empty_value(v) && (scalar(v) || scalar_array(v));
  if (one && secret_key(last)) add(&t, "(hidden)\n");
  else render(&t, v, 0, 6);
  return say_text(&t);
}

static int32_t home_read(const JValue *input) {
  const char *area = json_str(input, "area", NULL);
  const char *path = json_str(input, "path", NULL);
  const char *query = json_str(input, "query", NULL);
  int limit = (int)json_num(input, "limit", 100);
  if (limit < 1) limit = 1;
  if (path && *path) return path_read(path);
  if (!area) return say("Give area (or path).");
  if (!strcmp(area, "variables")) return variables_read(query);
  if (!strcmp(area, "users")) return users_read();
  if (!strcmp(area, "insights")) return insights_read(query, limit);
  if (!strcmp(area, "flow_cards")) return flow_cards_read(query, json_str(input, "kind", NULL), limit);
  if (!strcmp(area, "flow_folders")) {
    int32_t status;
    folders = get("/api/manager/flow/flowfolder", &status);
    return list_read("/api/manager/flow/flowfolder", "folders", query, limit);
  }
  if (!strcmp(area, "flow_tokens")) return list_read("/api/manager/flowtoken/flowtoken", "tokens", query, limit);
  if (!strcmp(area, "apps")) return list_read("/api/manager/apps/app", "apps", query, limit);
  return say("Unknown area.");
}

/* ---- Write tools: each says first what it would do, before and after, and changes only after the person
 * confirmed ---- */

static int preview_mode;
static const char *action_name = "";
static int action_is(const char *a) { return !strcmp(action_name, a); }

/* Sends a change; NULL with `problem` set when Homey refuses. */
static JValue *send(const char *method, const char *path, const Text *body) {
  int32_t status;
  return request(method, path, body && body->s ? body->s : NULL, &status);
}

/* A value given by the assistant as the value of a capability or variable of this type; 0 sets `problem`. */
static int convert(const JValue *to, const char *type, double factor, Text *out) {
  if (!to) {
    snprintf(problem, sizeof problem, "Give the new value as to.");
    return 0;
  }
  if (!strcmp(type, "boolean")) {
    int yes = -1;
    if (to->type == J_TRUE) yes = 1;
    else if (to->type == J_FALSE) yes = 0;
    else if (to->type == J_NUMBER && (to->number == 0 || to->number == 1)) yes = to->number == 1;
    else if (to->type == J_STRING) {
      static const char *const ja[] = {"true", "on", "yes", "1", "locked", NULL};
      static const char *const nein[] = {"false", "off", "no", "0", "unlocked", NULL};
      for (int i = 0; ja[i]; i++)
        if (same_text(to->string, ja[i])) yes = 1;
      for (int i = 0; nein[i]; i++)
        if (same_text(to->string, nein[i])) yes = 0;
    }
    if (yes < 0) {
      snprintf(problem, sizeof problem, "This value is yes or no: give to as true or false.");
      return 0;
    }
    add(out, yes ? "true" : "false");
    return 1;
  }
  if (!strcmp(type, "number")) {
    double x;
    char *end = NULL;
    if (to->type == J_NUMBER) x = to->number;
    else if (to->type == J_STRING && *to->string && (x = strtod(to->string, &end), end && !*end)) {
    } else {
      snprintf(problem, sizeof problem, "This value is a number: give to as a number.");
      return 0;
    }
    jnum(out, x / factor);
    return 1;
  }
  if (to->type == J_STRING) {
    jstr(out, to->string);
    return 1;
  }
  if (to->type == J_NUMBER || to->type == J_TRUE || to->type == J_FALSE) {
    Text s = {0};
    scalar_text(&s, to);
    jstr(out, s.s);
    return 1;
  }
  snprintf(problem, sizeof problem, "Give to as text, a number or true/false.");
  return 0;
}

static void device_where(Text *t, const JValue *dev) {
  add(t, "%s (", json_str(dev, "name", "?"));
  room_text(t, json_str(dev, "zone", NULL));
  add(t, ")");
}

/* A raw Homey value of a capability as text for a person, in the standard unit when there is one. */
static void cap_value_text(Text *t, const char *cap, const JValue *capobj, const JValue *v) {
  const ValueMap *m = value_of(cap);
  if (m) {
    value_text(t, m, v);
    return;
  }
  if (!v || v->type == J_NULL) add(t, "unknown");
  else scalar_text(t, v);
  const char *units = json_str(capobj, "units", NULL);
  if (units && v && v->type == J_NUMBER) add(t, " %s", units);
}

static int32_t device_set(const JValue *input) {
  int32_t status;
  JValue *devices = load_devices(&status);
  if (!devices) return explain(status);
  JValue *dev = find_device(devices, json_str(input, "device", NULL));
  if (!dev) return say(problem);
  const char *wanted = json_str(input, "value", NULL);
  JValue *caps = json_get(dev, "capabilitiesObj");
  const ValueMap *m = wanted ? value_named(wanted) : NULL;
  const char *cap = m ? m->homey : wanted;
  if (!cap) cap = main_capability(dev, NULL);
  JValue *capobj = cap ? json_get(caps, cap) : NULL;
  if (!capobj) {
    Text t = {0};
    add(&t, "%s has no value \"%s\". Values it can set:", json_str(dev, "name", "?"), wanted ? wanted : "");
    for (JValue *c = caps ? caps->child : NULL; c; c = c->next)
      if (!json_get(c, "setable") || json_true(c, "setable"))
        add(&t, " %s", value_of(c->key) ? value_of(c->key)->name : c->key);
    return say_text(&t);
  }
  if (json_get(capobj, "setable") && !json_true(capobj, "setable"))
    return say("This value can only be read; Homey does not let it be set.");
  const char *id = json_str(dev, "id", dev->key);
  if (!safe_part(id) || !safe_part(cap)) return say("This device cannot be addressed.");
  const char *type = json_str(capobj, "type", NULL);
  JValue *now = json_get(capobj, "value");
  if (!type) type = now && (now->type == J_TRUE || now->type == J_FALSE) ? "boolean"
                    : now && now->type == J_NUMBER                       ? "number"
                                                                         : "string";
  m = value_of(cap);
  double factor = m && !strcmp(type, "number") ? m->factor : 1;
  Text value = {.max = 2000};
  if (!convert(json_get(input, "to"), type, factor, &value)) return say(problem);
  JValue *newv = json_parse(value.s, value.len);
  if (!strcmp(type, "number") && newv) {
    JValue *min = json_get(capobj, "min"), *max = json_get(capobj, "max");
    if ((min && min->type == J_NUMBER && newv->number < min->number) ||
        (max && max->type == J_NUMBER && newv->number > max->number)) {
      Text t = {0};
      add(&t, "The value is out of range: ");
      Text lo = {0}, hi = {0};
      cap_value_text(&lo, cap, capobj, min);
      cap_value_text(&hi, cap, capobj, max);
      add(&t, "%s to %s.", lo.s ? lo.s : "?", hi.s ? hi.s : "?");
      return say_text(&t);
    }
  }
  if (!strcmp(type, "enum") && newv && newv->type == J_STRING) {
    JValue *values = json_get(capobj, "values");
    int ok = !values || !values->child;
    Text allowed = {.max = 600};
    for (JValue *v = values ? values->child : NULL; v; v = v->next) {
      add(&allowed, " %s", json_str(v, "id", "?"));
      if (!strcmp(json_str(v, "id", ""), newv->string)) ok = 1;
    }
    if (!ok) {
      Text t = {0};
      add(&t, "Allowed values:%s", allowed.s ? allowed.s : "");
      return say_text(&t);
    }
  }
  Text t = {0};
  Text before = {0}, after = {0};
  cap_value_text(&before, cap, capobj, now);
  cap_value_text(&after, cap, capobj, newv);
  const char *label = m ? m->name : cap;
  if (preview_mode) {
    add(&t, "Sets %s of ", label);
    device_where(&t, dev);
    add(&t, ": %s -> %s.", before.s ? before.s : "?", after.s ? after.s : "?");
    if (json_get(dev, "available") && !json_true(dev, "available"))
      add(&t, " The device is not reachable now; Homey may not get it there.");
    return say_text(&t);
  }
  char path[300];
  snprintf(path, sizeof path, "/api/manager/devices/device/%s/capability/%s", id, cap);
  Text body = {.max = 2100};
  add(&body, "{\"value\":%s}", value.s);
  if (!send("PUT", path, &body)) return say(problem);
  add(&t, "Done: %s of ", label);
  device_where(&t, dev);
  add(&t, " is now %s (was %s).", after.s ? after.s : "?", before.s ? before.s : "?");
  return say_text(&t);
}

static int32_t flow_start(const JValue *input) {
  int32_t status;
  if (!load_flows(&status)) return explain(status);
  int advanced = 0;
  JValue *f = find_flow(json_str(input, "flow", NULL), &advanced);
  if (!f) return say(problem);
  const char *id = json_str(f, "id", f->key);
  if (!safe_part(id)) return say("This flow cannot be addressed.");
  Text t = {0};
  if (preview_mode) {
    load_cards();
    add(&t, "Starts the %sflow \"%s\" now, as if its trigger fired%s. ", advanced ? "advanced " : "",
        json_str(f, "name", "?"), advanced ? "" : "; its conditions are checked first");
    if (!json_true(f, "enabled")) add(&t, "It is off; Homey may refuse to start it. ");
    if (json_get(f, "triggerable") && !json_true(f, "triggerable"))
      add(&t, "Homey marks it as not startable by hand; it will likely refuse. ");
    add(&t, "What it does:\n");
    if (advanced) advanced_cards_text(&t, json_get(f, "cards"), 2);
    else flow_cards_text(&t, NULL, json_get(f, "conditions"), json_get(f, "actions"), 2);
    return say_text(&t);
  }
  char path[300];
  snprintf(path, sizeof path, "/api/manager/flow/%s/%s/trigger", advanced ? "advancedflow" : "flow", id);
  if (!send("POST", path, NULL)) return say(problem);
  add(&t, "Started the flow \"%s\".", json_str(f, "name", "?"));
  return say_text(&t);
}

static int32_t mood_set(const JValue *input) {
  int32_t status;
  JValue *moods = get("/api/manager/moods/mood", &status);
  if (!moods) return explain(status);
  zones = get("/api/manager/zones/zone", &status);
  JValue *mood = find_in(moods, json_str(input, "mood", NULL), "mood", "homey.scenes.list");
  if (!mood) return say(problem);
  const char *id = json_str(mood, "id", mood->key);
  if (!safe_part(id)) return say("This mood cannot be addressed.");
  Text t = {0};
  const char *zone = json_str(mood, "zone", NULL);
  if (preview_mode) {
    JValue *devs = json_get(mood, "devices");
    int n = 0;
    for (JValue *d = devs ? devs->child : NULL; d; d = d->next) n++;
    add(&t, "Sets the mood \"%s\"%s%s: ", json_str(mood, "name", "?"), zone ? " in " : "", zone ? zone_name(zone) : "");
    if (n) add(&t, "%d %s take the stored values.", n, n == 1 ? "device" : "devices");
    else add(&t, "its devices take the stored values.");
    return say_text(&t);
  }
  char path[300];
  snprintf(path, sizeof path, "/api/manager/moods/mood/%s/set", id);
  if (!send("POST", path, NULL)) return say(problem);
  add(&t, "Set the mood \"%s\".", json_str(mood, "name", "?"));
  return say_text(&t);
}

static int32_t devices_control(const JValue *input) {
  action_name = json_str(input, "action", "");
  if (action_is("device_set")) return device_set(input);
  if (action_is("flow_start")) return flow_start(input);
  if (action_is("mood_set")) return mood_set(input);
  return say("Unknown action.");
}

static int32_t device_rename_or_move(const JValue *input) {
  int32_t status;
  JValue *devices = load_devices(&status);
  if (!devices) return explain(status);
  JValue *dev = find_device(devices, json_str(input, "device", NULL));
  if (!dev) return say(problem);
  const char *id = json_str(dev, "id", dev->key);
  if (!safe_part(id)) return say("This device cannot be addressed.");
  Text body = {.max = 1000}, t = {0};
  int rename = action_is("device_rename");
  const char *name = json_str(input, "name", "");
  JValue *room = NULL;
  if (rename) {
    if (!*name || strlen(name) > 120) return say("Give the new name, 1 to 120 characters.");
    add(&body, "{\"name\":");
    jstr(&body, name);
    add(&body, "}");
  } else {
    room = find_in(zones, json_str(input, "room", NULL), "room", "homey.rooms.list");
    if (!room) return say(problem);
    add(&body, "{\"zone\":");
    jstr(&body, json_str(room, "id", room->key));
    add(&body, "}");
  }
  if (preview_mode) {
    if (rename) {
      add(&t, "Renames the device in ");
      room_text(&t, json_str(dev, "zone", NULL));
      add(&t, ": \"%s\" -> \"%s\".", json_str(dev, "name", "?"), name);
    } else {
      add(&t, "Moves \"%s\": room ", json_str(dev, "name", "?"));
      room_text(&t, json_str(dev, "zone", NULL));
      add(&t, " -> ");
      room_text(&t, json_str(room, "id", room->key));
      add(&t, ".");
    }
    add(&t, " Flows that use the device keep working.");
    return say_text(&t);
  }
  char path[300];
  snprintf(path, sizeof path, "/api/manager/devices/device/%s", id);
  if (!send("PUT", path, &body)) return say(problem);
  if (rename) add(&t, "Done: \"%s\" is now called \"%s\".", json_str(dev, "name", "?"), name);
  else add(&t, "Done: \"%s\" is now in %s.", json_str(dev, "name", "?"), zone_name(json_str(room, "id", room->key)));
  return say_text(&t);
}

static int32_t variable_set(const JValue *input) {
  int32_t status;
  JValue *vars = get("/api/manager/logic/variable", &status);
  if (!vars) return explain(status);
  JValue *v = find_in(vars, json_str(input, "variable", NULL), "variable", "homey.home.read with area variables");
  if (!v) return say(problem);
  const char *id = json_str(v, "id", v->key);
  if (!safe_part(id)) return say("This variable cannot be addressed.");
  Text value = {.max = 2000};
  if (!convert(json_get(input, "to"), json_str(v, "type", "string"), 1, &value)) return say(problem);
  JValue *newv = json_parse(value.s, value.len);
  Text before = {0}, after = {0}, t = {0};
  JValue *now = json_get(v, "value");
  if (now) scalar_text(&before, now);
  if (newv) scalar_text(&after, newv);
  if (preview_mode) {
    add(&t, "Sets the variable \"%s\" (%s): %s -> %s. Flows that react to it run.", json_str(v, "name", "?"),
        json_str(v, "type", "?"), before.s ? before.s : "-", after.s ? after.s : "-");
    return say_text(&t);
  }
  char path[300];
  snprintf(path, sizeof path, "/api/manager/logic/variable/%s", id);
  Text body = {.max = 2100};
  add(&body, "{\"value\":%s}", value.s);
  if (!send("PUT", path, &body)) return say(problem);
  add(&t, "Done: \"%s\" is now %s (was %s).", json_str(v, "name", "?"), after.s ? after.s : "-",
      before.s ? before.s : "-");
  return say_text(&t);
}

static int32_t home_change(const JValue *input) {
  action_name = json_str(input, "action", "");
  if (action_is("device_rename") || action_is("device_move")) return device_rename_or_move(input);
  if (action_is("variable_set")) return variable_set(input);
  return say("Unknown action.");
}

/* Every card of a flow (standard or advanced) must be one Homey offers; 0 sets `problem`. */
static int check_card(const JValue *card, int kind) {
  const char *id = json_str(card, "id", NULL);
  if (!id) {
    snprintf(problem, sizeof problem, "Every %s card needs its id, as homey.home.read with area flow_cards names it.",
             CARD_KINDS[kind]);
    return 0;
  }
  if (!card_of(kind, id)) {
    snprintf(problem, sizeof problem,
             "Homey offers no %s card \"%s\". homey.home.read with area flow_cards and kind %s lists them.",
             CARD_KINDS[kind], id, CARD_KINDS[kind]);
    return 0;
  }
  return 1;
}

static int check_cards(const JValue *flow, int advanced) {
  if (!load_cards()) return 1; /* the key may not read cards: Homey itself checks them then */
  if (advanced) {
    for (JValue *c = json_get(flow, "cards") ? json_get(flow, "cards")->child : NULL; c; c = c->next) {
      int kind = card_kind(json_str(c, "type", ""));
      if (kind >= 0 && !check_card(c, kind)) return 0;
    }
    return 1;
  }
  JValue *trigger = json_get(flow, "trigger");
  if (trigger && !check_card(trigger, 0)) return 0;
  for (int k = 1; k < 3; k++) {
    JValue *list = json_get(flow, k == 1 ? "conditions" : "actions");
    for (JValue *c = list ? list->child : NULL; c; c = c->next)
      if (!check_card(c, k)) return 0;
  }
  return 1;
}

/* One field of a flow for the preview: its value as text (cards as lines). */
static void field_text(Text *t, const char *key, const JValue *v, int advanced) {
  if (!v) {
    add(t, "(none)\n");
  } else if (!strcmp(key, "folder")) {
    add(t, "%s\n", v->type == J_STRING ? folder_name(v->string) : "(none)");
  } else if (!strcmp(key, "trigger") && v->type == J_OBJECT) {
    add(t, "\n");
    card_line(t, v, 0, 4);
  } else if ((!strcmp(key, "conditions") || !strcmp(key, "actions")) && v->type == J_ARRAY) {
    add(t, v->child ? "\n" : "(none)\n");
    for (JValue *c = v->child; c; c = c->next) card_line(t, c, !strcmp(key, "conditions") ? 1 : 2, 4);
  } else if (!strcmp(key, "cards") && advanced) {
    add(t, "\n");
    advanced_cards_text(t, v, 4);
  } else if (scalar(v)) {
    scalar_text(t, v);
    add(t, "\n");
  } else {
    compact(t, v, 600);
    add(t, "\n");
  }
}

static int32_t flow_on_off(const JValue *input) {
  int32_t status;
  if (!load_flows(&status)) return explain(status);
  int advanced = 0;
  JValue *f = find_flow(json_str(input, "flow", NULL), &advanced);
  if (!f) return say(problem);
  const char *id = json_str(f, "id", f->key);
  if (!safe_part(id)) return say("This flow cannot be addressed.");
  int on = action_is("flow_on"), was = json_true(f, "enabled");
  Text t = {0};
  if (preview_mode) {
    if (on == was) add(&t, "The flow \"%s\" is %s already; nothing changes.", json_str(f, "name", "?"), on ? "on" : "off");
    else add(&t, "Switches the flow \"%s\": %s -> %s.", json_str(f, "name", "?"), was ? "on" : "off", on ? "on" : "off");
    return say_text(&t);
  }
  char path[300];
  snprintf(path, sizeof path, "/api/manager/flow/%s/%s", advanced ? "advancedflow" : "flow", id);
  Text body = {0};
  add(&body, "{\"enabled\":%s}", on ? "true" : "false");
  if (!send("PUT", path, &body)) return say(problem);
  add(&t, "Done: the flow \"%s\" is %s now.", json_str(f, "name", "?"), on ? "on" : "off");
  return say_text(&t);
}

static int32_t flow_update(const JValue *input) {
  int32_t status;
  if (!load_flows(&status)) return explain(status);
  int advanced = 0;
  JValue *f = find_flow(json_str(input, "flow", NULL), &advanced);
  if (!f) return say(problem);
  const char *id = json_str(f, "id", f->key);
  if (!safe_part(id)) return say("This flow cannot be addressed.");
  JValue *changes = json_get(input, "changes");
  if (!changes || changes->type != J_OBJECT || !changes->child)
    return say("Give changes: the fields to change, for example {\"name\": \"…\"} or {\"actions\": […]}.");
  static const char *const standard[] = {"name", "folder", "enabled", "trigger", "conditions", "actions", NULL};
  static const char *const adv[] = {"name", "folder", "enabled", "cards", NULL};
  for (JValue *c = changes->child; c; c = c->next)
    if (!any_of(c->key, advanced ? adv : standard)) {
      snprintf(problem, sizeof problem, "An %s flow has no field \"%s\"; it has %s.", advanced ? "advanced" : "standard",
               c->key, advanced ? "name, folder, enabled, cards" : "name, folder, enabled, trigger, conditions, actions");
      return say(problem);
    }
  if (!check_cards(changes, advanced)) return say(problem);
  Text t = {.max = 60000};
  if (preview_mode) {
    add(&t, "Changes the %sflow \"%s\":\n", advanced ? "advanced " : "", json_str(f, "name", "?"));
    for (JValue *c = changes->child; c; c = c->next) {
      add(&t, "%s before: ", c->key);
      field_text(&t, c->key, json_get(f, c->key), advanced);
      add(&t, "%s after: ", c->key);
      field_text(&t, c->key, c, advanced);
    }
    return say_text(&t);
  }
  char path[300];
  snprintf(path, sizeof path, "/api/manager/flow/%s/%s", advanced ? "advancedflow" : "flow", id);
  Text body = {.max = 200000};
  jwrite(&body, changes);
  if (body.cut) return say("The changes are too large.");
  if (!send("PUT", path, &body)) return say(problem);
  add(&t, "Done: changed the flow \"%s\" (", json_str(f, "name", "?"));
  for (JValue *c = changes->child; c; c = c->next) add(&t, "%s%s", c->key, c->next ? ", " : "");
  add(&t, ").");
  return say_text(&t);
}

static int32_t flow_create(const JValue *input) {
  JValue *flow = json_get(input, "new_flow");
  if (!flow || flow->type != J_OBJECT) return say("Give new_flow: the flow as an object with name and its cards.");
  int advanced = json_get(flow, "cards") != NULL;
  const char *name = json_str(flow, "name", "");
  if (!*name || strlen(name) > 200) return say("The new flow needs a name, 1 to 200 characters.");
  if (!advanced && (!json_get(flow, "trigger") || json_get(flow, "trigger")->type != J_OBJECT))
    return say("A standard flow needs a trigger card (\"trigger\": {\"id\": …}); an advanced flow needs \"cards\".");
  static const char *const standard[] = {"name", "folder", "enabled", "trigger", "conditions", "actions", NULL};
  static const char *const adv[] = {"name", "folder", "enabled", "cards", NULL};
  for (JValue *c = flow->child; c; c = c->next)
    if (!any_of(c->key, advanced ? adv : standard)) {
      snprintf(problem, sizeof problem, "A new %s flow has no field \"%s\".", advanced ? "advanced" : "standard", c->key);
      return say(problem);
    }
  int32_t status;
  folders = get("/api/manager/flow/flowfolder", &status);
  if (!check_cards(flow, advanced)) return say(problem);
  Text body = {.max = 200000};
  jwrite(&body, flow);
  if (body.cut) return say("The flow is too large.");
  if (!advanced) {
    /* Homey wants both lists, even empty. */
    body.len--;
    if (!json_get(flow, "conditions")) add(&body, ",\"conditions\":[]");
    if (!json_get(flow, "actions")) add(&body, ",\"actions\":[]");
    add(&body, "}");
  }
  Text t = {.max = 60000};
  if (preview_mode) {
    add(&t, "Creates the %sflow \"%s\", %s", advanced ? "advanced " : "", name,
        json_get(flow, "enabled") && !json_true(flow, "enabled") ? "off" : "on");
    const char *folder = json_str(flow, "folder", NULL);
    if (folder) add(&t, ", in folder %s", folder_name(folder));
    add(&t, ":\n");
    if (advanced) advanced_cards_text(&t, json_get(flow, "cards"), 2);
    else flow_cards_text(&t, json_get(flow, "trigger"), json_get(flow, "conditions"), json_get(flow, "actions"), 2);
    if (!advanced && !json_get(flow, "conditions")) add(&t, "  (no conditions)\n");
    if (!advanced && !json_get(flow, "actions")) add(&t, "  (no actions)\n");
    return say_text(&t);
  }
  JValue *made = send("POST", advanced ? "/api/manager/flow/advancedflow" : "/api/manager/flow/flow", &body);
  if (!made) return say(problem);
  add(&t, "Done: created the flow \"%s\"", name);
  const char *made_id = json_str(made, "id", NULL);
  if (made_id) add(&t, " (homey:%s)", made_id);
  add(&t, ".");
  return say_text(&t);
}

static int32_t flows_change(const JValue *input) {
  action_name = json_str(input, "action", "");
  if (action_is("flow_on") || action_is("flow_off")) return flow_on_off(input);
  if (action_is("flow_update")) return flow_update(input);
  if (action_is("flow_create")) return flow_create(input);
  return say("Unknown action.");
}

/* Managers api.change may reach: what the person controls in the home; never users, system, updates or apps. */
static int api_change_allowed(const char *path) {
  static const char *const managers[] = {"devices/", "flow/", "logic/", "zones/", "moods/", "insights/", NULL};
  for (int i = 0; managers[i]; i++)
    if (!strncmp(path + 13, managers[i], strlen(managers[i]))) return 1;
  return 0;
}

static int32_t api_change(const JValue *input) {
  const char *method = json_str(input, "method", "");
  if (strcmp(method, "POST") && strcmp(method, "PUT") && strcmp(method, "DELETE"))
    return say("method must be POST, PUT or DELETE.");
  const char *path = json_str(input, "path", "");
  if (!api_path_ok(path))
    return say("path must start with /api/manager/ and hold only letters, digits and / - _ . : % ? = & , ~.");
  if (!api_change_allowed(path))
    return say("api.change reaches only devices, flow, logic, zones, moods and insights; never users, system, "
               "updates or apps.");
  const JValue *b = json_get(input, "body");
  Text body = {.max = 200000};
  if (b) jwrite(&body, b);
  if (body.cut) return say("The body is too large.");
  Text t = {.max = 60000};
  if (preview_mode) {
    add(&t, "Sends %s %s to Homey", method, path);
    if (body.len) {
      add(&t, " with:\n");
      compact(&t, b, 8000);
      add(&t, "\n");
    } else {
      add(&t, ".\n");
    }
    if (strcmp(method, "POST")) {
      int32_t status;
      JValue *now = request("GET", path, NULL, &status);
      if (now) {
        add(&t, "Now:\n");
        Text cur = {.max = 8000};
        render(&cur, now, 2, 4);
        add(&t, "%s%s", cur.s ? cur.s : "", cur.cut ? "  …\n" : "");
      }
    }
    if (!strcmp(method, "DELETE")) add(&t, "Deleting cannot be undone.\n");
    return say_text(&t);
  }
  JValue *answered = send(method, path, body.len ? &body : NULL);
  if (!answered) return say(problem);
  add(&t, "Done: %s %s.\n", method, path);
  if (!empty_value(answered)) render(&t, answered, 0, 4);
  return say_text(&t);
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
  api_key = json_str(settings, "api_key", NULL);
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of Homey is missing in the settings of the package.");
  if (!api_key || !*api_key) return say("The API key of Homey is missing in the settings of the package.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;

  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "rooms.list")) return rooms_list();
  if (!strcmp(tool, "devices.list")) return devices_list(in);
  if (!strcmp(tool, "devices.get")) return devices_get(in);
  if (!strcmp(tool, "automations.list")) return automations_list(in);
  if (!strcmp(tool, "scenes.list")) return scenes_list();
  if (!strcmp(tool, "history.get")) return history_get(in);
  if (!strcmp(tool, "system.info")) return system_info();
  if (!strcmp(tool, "home.read")) return home_read(in);
  preview_mode = json_true(call, "preview");
  if (!strcmp(tool, "devices.control")) return devices_control(in);
  if (!strcmp(tool, "home.change")) return home_change(in);
  if (!strcmp(tool, "flows.change")) return flows_change(in);
  if (!strcmp(tool, "api.change")) return api_change(in);
  return fail("Unknown tool.");
}
