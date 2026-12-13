/*
 * The homey package of CustosHome: reads a Homey Pro in the home network through its local Web API, with an API
 * key, never through the cloud. Level 1 of the smart home tools of CustosHome (docs/smart-home-tools.md there):
 * rooms, devices, automations, scenes, history and system, every tool kind "read".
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

/* A number as JSON: whole numbers without decimals, others with up to 3. */
static void jnum(Text *t, double v) {
  if (!isfinite(v)) put(t, "null", 4);
  else if (v == floor(v) && fabs(v) < 1e15) add(t, "%.0f", v);
  else add(t, "%.3g", v);
}

/* Sends {"text": text, "data": data}. */
static int32_t answer(Text *text, Text *data) {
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
  size_t need = escaped.len + (whole ? data->len : 4) + 32;
  char *s = malloc(need);
  if (!s) return 1;
  int n = snprintf(s, need, "{\"text\":%s,\"data\":%s}", escaped.s, whole ? data->s : "null");
  basis_result(s, n);
  return 0;
}

static int32_t say(const char *message) {
  Text t = {0}, d = {0};
  add(&t, "%s", message);
  put(&d, "null", 4);
  return answer(&t, &d);
}

static int32_t fail(const char *message) {
  basis_log(2, message, (int32_t)strlen(message));
  return 1;
}

/* ---- The local Web API of Homey ---- */

static const char *address;
static const char *api_key;

/* GET <address><path> with the API key; the parsed answer, or NULL with *status set. */
static JValue *get(const char *path, int32_t *status) {
  Text request = {0};
  add(&request, "{\"url\":");
  Text url = {0};
  add(&url, "%s%s", address, path);
  jstr(&request, url.s);
  add(&request, ",\"method\":\"GET\",\"headers\":{\"Authorization\":");
  Text bearer = {0};
  add(&bearer, "Bearer %s", api_key);
  jstr(&request, bearer.s);
  add(&request, "}}");
  *status = basis_net(request.s, (int32_t)request.len, NULL, 0);
  if (*status != 200) return NULL;
  int32_t len = basis_answer_length();
  char *body = malloc((size_t)len + 1);
  if (!body) return NULL;
  size_t got = (size_t)basis_answer_read(body, len);
  body[got] = 0;
  return json_parse(body, got);
}

static int32_t explain(int32_t status) {
  if (status == 401) return say("Homey does not accept the API key (401). Check it under Settings of the package.");
  if (status == 403)
    return say("The API key of Homey lacks the right for this (403). Give it the read rights named in the README.");
  if (status == 404) return say("Homey does not know this (404).");
  if (status < 0) return say("Homey cannot be reached at the address in the settings.");
  char m[80];
  snprintf(m, sizeof m, "Homey answered %d.", (int)status);
  return say(m);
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

/* A device by its id (with or without "homey:") or by its exact name. */
static JValue *find_device(JValue *devices, const char *wanted) {
  if (!wanted || !*wanted) return NULL;
  const char *id = strncmp(wanted, "homey:", 6) ? wanted : wanted + 6;
  for (JValue *dev = devices->child; dev; dev = dev->next)
    if (!strcmp(json_str(dev, "id", dev->key), id)) return dev;
  for (JValue *dev = devices->child; dev; dev = dev->next)
    if (!strcmp(json_str(dev, "name", ""), wanted)) return dev;
  for (JValue *dev = devices->child; dev; dev = dev->next)
    if (contains(json_str(dev, "name", ""), wanted)) return dev;
  return NULL;
}

static int32_t devices_get(const JValue *input) {
  int32_t status;
  JValue *devices = load_devices(&status);
  if (!devices) return explain(status);
  JValue *dev = find_device(devices, json_str(input, "device", NULL));
  if (!dev) return say("No device with that id or name. devices.list shows them.");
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

/* ---- Automations, scenes ---- */

static int32_t automations_list(void) {
  int32_t status;
  JValue *flows = get("/api/manager/flow/flow", &status);
  if (!flows) return explain(status);
  JValue *advanced = get("/api/manager/flow/advancedflow", &status);
  Text t = {0}, d = {0}, lines = {0};
  int count = 0, on = 0;
  add(&d, "{\"automations\":[");
  JValue *lists[2] = {flows, advanced};
  for (int l = 0; l < 2; l++)
    for (JValue *f = lists[l] ? lists[l]->child : NULL; f; f = f->next) {
      int enabled = json_true(f, "enabled");
      on += enabled;
      add(&lines, "- %s: %s%s\n", json_str(f, "name", "?"), enabled ? "on" : "off",
          l ? " (advanced flow)" : "");
      add(&d, count ? "," : "");
      add(&d, "{\"id\":");
      Text id = {0};
      add(&id, "homey:%s", json_str(f, "id", f->key));
      jstr(&d, id.s);
      add(&d, ",\"name\":");
      jstr(&d, json_str(f, "name", "?"));
      add(&d, ",\"enabled\":%s,\"advanced\":%s}", enabled ? "true" : "false", l ? "true" : "false");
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

static int32_t history_get(const JValue *input) {
  int32_t status;
  JValue *devices = load_devices(&status);
  if (!devices) return explain(status);
  JValue *dev = find_device(devices, json_str(input, "device", NULL));
  if (!dev) return say("No device with that id or name. devices.list shows them.");
  const char *wanted = json_str(input, "value", NULL);
  const ValueMap *m = wanted ? value_named(wanted) : NULL;
  const char *cap = m ? m->homey : wanted ? wanted : main_capability(dev, NULL);
  if (!cap || !has(dev, cap)) return say("The device has no such value. devices.get shows its values.");
  const char *id = json_str(dev, "id", dev->key);
  if (!safe_part(id) || !safe_part(cap)) return say("This value has no history.");
  const char *span = json_str(input, "span", "day");
  const char *resolution = !strcmp(span, "hour")    ? "lastHour"
                           : !strcmp(span, "week")  ? "last7Days"
                           : !strcmp(span, "month") ? "last31Days"
                                                    : "last24Hours";
  char path[300];
  snprintf(path, sizeof path, "/api/manager/insights/log/homey%%3Adevice%%3A%s/%s/entry?resolution=%s", id, cap,
           resolution);
  JValue *log = get(path, &status);
  if (!log) return status == 404 ? say("Homey keeps no history of this value.") : explain(status);
  JValue *values = json_get(log, "values");
  if (!m) m = value_of(cap);
  double factor = m ? m->factor : 1;
  const char *unit = m && m->unit ? m->unit : "";
  int n = 0;
  double lo = INFINITY, hi = -INFINITY, sum = 0, last = NAN;
  const char *first_t = NULL, *last_t = NULL;
  Text d = {0};
  add(&d, "{\"device\":");
  Text did = {0};
  add(&did, "homey:%s", id);
  jstr(&d, did.s);
  add(&d, ",\"value\":");
  jstr(&d, m ? m->name : cap);
  add(&d, ",\"unit\":");
  if (*unit) jstr(&d, unit);
  else put(&d, "null", 4);
  add(&d, ",\"span\":");
  jstr(&d, span);
  add(&d, ",\"points\":[");
  for (JValue *p = values ? values->child : NULL; p; p = p->next) {
    JValue *v = json_get(p, "v");
    if (!v || v->type != J_NUMBER) continue;
    double x = v->number * factor;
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
    add(&t, "No values of %s for %s in this span.", m ? m->name : cap, json_str(dev, "name", "?"));
    return answer(&t, &d);
  }
  add(&t, "%s, %s over the last %s: %d values from %.16s to %.16s\n", json_str(dev, "name", "?"),
      m ? m->name : cap, span, n, first_t ? first_t : "?", last_t ? last_t : "?");
  add(&t, "lowest %.1f%s, highest %.1f%s, average %.1f%s, last %.1f%s\n", lo, unit, hi, unit, sum / n, unit,
      last, unit);
  return answer(&t, &d);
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
  if (!strcmp(tool, "automations.list")) return automations_list();
  if (!strcmp(tool, "scenes.list")) return scenes_list();
  if (!strcmp(tool, "history.get")) return history_get(in);
  if (!strcmp(tool, "system.info")) return system_info();
  return fail("Unknown tool.");
}
