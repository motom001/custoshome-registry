/*
 * The home_assistant package of CustosHome, its code part: level 1 of the smart home tools of CustosHome
 * (docs/smart-home-tools.md there) for Home Assistant, read over its local REST API with the same long-lived token
 * as the pass-through of its MCP server (contents/upstream.yaml). Rooms, devices, automations, scenes, history and
 * system, every tool kind "read". Kinds of device and values follow Matter, the same names as the homey package.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"devices.list","input":{...},"preview":false,
 *    "settings":{"url":"http://192.168.1.20:8123","token":"…"}}
 * and gets {"text": "…", "data": {…}} through `result`.
 *
 * Every entity of a domain below counts as one device; Home Assistant's own devices group entities, which the
 * tools do not need. Rooms are the areas, read with a template (POST /api/template renders and changes nothing).
 */
#include <math.h>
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

/* ---- The REST API of Home Assistant ---- */

static const char *address;
static const char *token;

/* <method> <address><path> with the token; the parsed answer, or NULL with *status set. */
static JValue *call(const char *method, const char *path, const char *body, int32_t *status) {
  Text request = {0};
  add(&request, "{\"url\":");
  Text url = {0};
  add(&url, "%s%s", address, path);
  jstr(&request, url.s);
  add(&request, ",\"method\":\"%s\",\"headers\":{\"Content-Type\":\"application/json\",\"Authorization\":", method);
  Text bearer = {0};
  add(&bearer, "Bearer %s", token);
  jstr(&request, bearer.s);
  add(&request, "}}");
  *status = basis_net(request.s, (int32_t)request.len, body, body ? (int32_t)strlen(body) : 0);
  if (*status != 200) return NULL;
  int32_t len = basis_answer_length();
  char *text = malloc((size_t)len + 1);
  if (!text) return NULL;
  size_t got = (size_t)basis_answer_read(text, len);
  text[got] = 0;
  return json_parse(text, got);
}

static int32_t explain(int32_t status) {
  if (status == 401)
    return say("Home Assistant does not accept the token (401). Check it under Settings of the package.");
  if (status == 403) return say("The user of the token may not read this in Home Assistant (403).");
  if (status == 404) return say("Home Assistant does not know this (404).");
  if (status == -2)
    return say("Home Assistant was refused: for https, check and trust its certificate in the settings of the package.");
  if (status < 0) return say("Home Assistant cannot be reached at the address in the settings.");
  char m[80];
  snprintf(m, sizeof m, "Home Assistant answered %d.", (int)status);
  return say(m);
}

/* ---- Entities as devices, after Matter ---- */

static int is(const char *a, const char *b) { return a && b && !strcmp(a, b); }

static int domain_is(const char *entity, const char *domain) {
  size_t n = strlen(domain);
  return !strncmp(entity, domain, n) && entity[n] == '.';
}

static const char *const DOMAINS[] = {"light", "switch", "climate", "cover", "lock", "fan", "vacuum",
                                      "media_player", "binary_sensor", "sensor", NULL};

/* Sensor classes with a standard value: device class, value name, kind. */
static const char *const SENSORS[][3] = {
    {"temperature", "temperature", "temperature_sensor"},
    {"humidity", "humidity", "humidity_sensor"},
    {"illuminance", "illuminance", "other"},
    {"carbon_dioxide", "co2", "air_quality_sensor"},
    {"pm25", "pm25", "air_quality_sensor"},
    {"power", "power", "energy_meter"},
    {"energy", "energy", "energy_meter"},
    {"battery", "battery", "other"},
};
#define SENSOR_COUNT (sizeof SENSORS / sizeof SENSORS[0])

/* Binary sensor classes: device class, value name, kind. */
static const char *const BINARIES[][3] = {
    {"door", "contact_open", "contact_sensor"},
    {"window", "contact_open", "contact_sensor"},
    {"opening", "contact_open", "contact_sensor"},
    {"garage_door", "contact_open", "contact_sensor"},
    {"motion", "occupancy", "occupancy_sensor"},
    {"occupancy", "occupancy", "occupancy_sensor"},
    {"presence", "occupancy", "occupancy_sensor"},
    {"moisture", "water_leak", "water_leak_detector"},
    {"smoke", "smoke", "smoke_alarm"},
    {"carbon_monoxide", "co", "smoke_alarm"},
    {"gas", "smoke", "smoke_alarm"},
};
#define BINARY_COUNT (sizeof BINARIES / sizeof BINARIES[0])

static const char *const *sensor_row(const JValue *e) {
  const char *id = json_str(e, "entity_id", "");
  const char *cls = json_str(json_get(e, "attributes"), "device_class", NULL);
  if (domain_is(id, "sensor"))
    for (size_t i = 0; i < SENSOR_COUNT; i++)
      if (is(cls, SENSORS[i][0])) return SENSORS[i];
  if (domain_is(id, "binary_sensor"))
    for (size_t i = 0; i < BINARY_COUNT; i++)
      if (is(cls, BINARIES[i][0])) return BINARIES[i];
  return NULL;
}

/* Whether an entity counts as a device: a domain above; sensors only with a class of the tables. */
static int is_device(const JValue *e) {
  const char *id = json_str(e, "entity_id", "");
  for (const char *const *d = DOMAINS; *d; d++)
    if (domain_is(id, *d)) return (domain_is(id, "sensor") || domain_is(id, "binary_sensor")) ? sensor_row(e) != NULL : 1;
  return 0;
}

static int has_mode(const JValue *attrs, const char *const *modes) {
  JValue *list = json_get(attrs, "supported_color_modes");
  for (JValue *m = list ? list->child : NULL; m; m = m->next)
    for (const char *const *w = modes; *w; w++)
      if (m->type == J_STRING && !strcmp(m->string, *w)) return 1;
  return 0;
}

static const char *kind_of(const JValue *e) {
  const char *id = json_str(e, "entity_id", "");
  JValue *a = json_get(e, "attributes");
  const char *cls = json_str(a, "device_class", NULL);
  if (domain_is(id, "light")) {
    static const char *const color[] = {"hs", "xy", "rgb", "rgbw", "rgbww", NULL};
    static const char *const dim[] = {"brightness", "color_temp", "white", NULL};
    return has_mode(a, color) ? "color_light" : has_mode(a, dim) ? "dimmable_light" : "light";
  }
  if (domain_is(id, "switch")) return is(cls, "outlet") ? "plug" : "switch";
  if (domain_is(id, "climate")) return "thermostat";
  if (domain_is(id, "cover")) return "window_covering";
  if (domain_is(id, "lock")) return "door_lock";
  if (domain_is(id, "fan")) return "fan";
  if (domain_is(id, "vacuum")) return "robot_vacuum";
  if (domain_is(id, "media_player")) return "speaker";
  const char *const *row = sensor_row(e);
  return row ? row[2] : "other";
}

/* One standard value of an entity. */
typedef struct {
  const char *name;
  const char *unit;  /* NULL: yes/no or text */
  const char *attr;  /* NULL: the state */
  double factor;     /* number × factor */
  int yes_no;        /* the state compared with `on` */
  const char *on;
} Value;

#define MAX_VALUES 6

/* The standard values of an entity, the main one first. */
static int values_of(const JValue *e, Value *v) {
  const char *id = json_str(e, "entity_id", "");
  JValue *a = json_get(e, "attributes");
  int n = 0;
  const char *unit = json_str(a, "unit_of_measurement", NULL);
  if (domain_is(id, "light") || domain_is(id, "switch") || domain_is(id, "fan")) {
    v[n++] = (Value){"on_off", NULL, NULL, 1, 1, "on"};
    if (json_get(a, "brightness")) v[n++] = (Value){"level", "%", "brightness", 100.0 / 255, 0, NULL};
    if (json_get(a, "percentage")) v[n++] = (Value){"level", "%", "percentage", 1, 0, NULL};
    if (json_get(a, "color_temp_kelvin")) v[n++] = (Value){"color_temperature", "K", "color_temp_kelvin", 1, 0, NULL};
  } else if (domain_is(id, "climate")) {
    v[n++] = (Value){"temperature", "°C", "current_temperature", 1, 0, NULL};
    v[n++] = (Value){"target_temperature", "°C", "temperature", 1, 0, NULL};
    v[n++] = (Value){"thermostat_mode", NULL, NULL, 1, 0, NULL};
    if (json_get(a, "current_humidity")) v[n++] = (Value){"humidity", "%", "current_humidity", 1, 0, NULL};
  } else if (domain_is(id, "cover")) {
    if (json_get(a, "current_position")) v[n++] = (Value){"position", "%", "current_position", 1, 0, NULL};
    v[n++] = (Value){"contact_open", NULL, NULL, 1, 1, "open"};
  } else if (domain_is(id, "lock")) {
    v[n++] = (Value){"locked", NULL, NULL, 1, 1, "locked"};
  } else if (domain_is(id, "vacuum") || domain_is(id, "media_player")) {
    v[n++] = (Value){"state", NULL, NULL, 1, 0, NULL};
  } else {
    const char *const *row = sensor_row(e);
    if (row && domain_is(id, "binary_sensor")) v[n++] = (Value){row[1], NULL, NULL, 1, 1, "on"};
    else if (row) v[n++] = (Value){row[1], unit, NULL, 1, 0, NULL};
  }
  return n;
}

/* The raw value: an attribute, or the state (a number if it reads as one). */
static void value_json(Text *d, const JValue *e, const Value *v) {
  const char *state = json_str(e, "state", "");
  if (is(state, "unavailable") || is(state, "unknown")) {
    put(d, "null", 4);
    return;
  }
  if (v->yes_no) {
    put(d, is(state, v->on) ? "true" : "false", is(state, v->on) ? 4 : 5);
    return;
  }
  if (v->attr) {
    JValue *x = json_get(json_get(e, "attributes"), v->attr);
    if (x && x->type == J_NUMBER) jnum(d, round(x->number * v->factor * 10) / 10);
    else if (x && x->type == J_STRING) jstr(d, x->string);
    else put(d, "null", 4);
    return;
  }
  char *end;
  double x = strtod(state, &end);
  if (*state && !*end) jnum(d, x * v->factor);
  else jstr(d, state);
}

static void value_text(Text *t, const JValue *e, const Value *v) {
  const char *state = json_str(e, "state", "");
  if (is(state, "unavailable") || is(state, "unknown")) {
    add(t, "unknown");
    return;
  }
  if (v->yes_no) {
    int yes = is(state, v->on);
    if (is(v->name, "on_off")) add(t, yes ? "on" : "off");
    else if (is(v->name, "contact_open")) add(t, yes ? "open" : "closed");
    else if (is(v->name, "locked")) add(t, yes ? "locked" : "unlocked");
    else add(t, yes ? "yes" : "no");
    return;
  }
  Text raw = {0};
  value_json(&raw, e, v);
  if (raw.s && raw.s[0] == '"') add(t, "%.*s", (int)raw.len - 2, raw.s + 1);
  else if (raw.s && strcmp(raw.s, "null")) {
    add(t, "%s", raw.s);
    if (v->unit) add(t, (v->unit[0] == '%' || (unsigned char)v->unit[0] == 0xc2) ? "%s" : " %s", v->unit);
  } else add(t, "unknown");
}

static const char *name_of(const JValue *e) {
  return json_str(json_get(e, "attributes"), "friendly_name", json_str(e, "entity_id", "?"));
}

/* ---- Areas ---- */

static JValue *states, *areas;

static const char AREA_TEMPLATE[] =
    "{\"template\":\"{% set ns = namespace(o=[]) %}{% for a in areas() %}{% set ns.o = ns.o + [{'id': a, "
    "'name': area_name(a), 'floor': (floor_name(floor_id(a)) if floor_id(a) else none), 'entities': "
    "area_entities(a)}] %}{% endfor %}{{ ns.o | tojson }}\"}";

static int load(int32_t *status) {
  states = call("GET", "/api/states", NULL, status);
  if (!states) return 0;
  int32_t ignored;
  areas = call("POST", "/api/template", AREA_TEMPLATE, &ignored);
  return 1;
}

static JValue *area_of(const char *entity) {
  for (JValue *a = areas ? areas->child : NULL; a; a = a->next) {
    JValue *list = json_get(a, "entities");
    for (JValue *x = list ? list->child : NULL; x; x = x->next)
      if (x->type == J_STRING && !strcmp(x->string, entity)) return a;
  }
  return NULL;
}

static const char *room_name(const JValue *e) {
  JValue *a = area_of(json_str(e, "entity_id", ""));
  return a ? json_str(a, "name", "?") : NULL;
}

static void room_text(Text *t, const JValue *e) {
  JValue *a = area_of(json_str(e, "entity_id", ""));
  if (!a) {
    add(t, "no room");
    return;
  }
  add(t, "%s", json_str(a, "name", "?"));
  const char *floor = json_str(a, "floor", NULL);
  if (floor) add(t, " (%s)", floor);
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

static int in_room(const JValue *e, const char *room) {
  if (!room || !*room) return 1;
  JValue *a = area_of(json_str(e, "entity_id", ""));
  return a && (contains(json_str(a, "name", ""), room) || contains(json_str(a, "floor", ""), room));
}

static int reachable(const JValue *e) { return !is(json_str(e, "state", ""), "unavailable"); }

static void device_json(Text *d, const JValue *e, int full) {
  add(d, "{\"id\":");
  Text id = {0};
  add(&id, "ha:%s", json_str(e, "entity_id", "?"));
  jstr(d, id.s);
  add(d, ",\"name\":");
  jstr(d, name_of(e));
  add(d, ",\"room\":");
  const char *room = room_name(e);
  if (room) jstr(d, room);
  else put(d, "null", 4);
  add(d, ",\"kind\":");
  jstr(d, kind_of(e));
  add(d, ",\"reachable\":%s,\"values\":{", reachable(e) ? "true" : "false");
  Value v[MAX_VALUES];
  int n = values_of(e, v);
  if (!full && n > 1) n = 1;
  for (int i = 0; i < n; i++) {
    add(d, i ? "," : "");
    jstr(d, v[i].name);
    add(d, ":{\"value\":");
    value_json(d, e, &v[i]);
    if (v[i].unit) {
      add(d, ",\"unit\":");
      jstr(d, v[i].unit);
    }
    if (!v[i].attr) {
      add(d, ",\"changed\":");
      jstr(d, json_str(e, "last_changed", ""));
    }
    add(d, "}");
  }
  add(d, "}}");
}

/* ---- Tools ---- */

static int32_t rooms_list(void) {
  int32_t status;
  if (!load(&status)) return explain(status);
  if (!areas) return say("Home Assistant did not name its areas (the template could not be rendered).");
  Text t = {0}, d = {0};
  int count = 0;
  for (JValue *a = areas->child; a; a = a->next) count++;
  add(&t, "%d %s:\n", count, count == 1 ? "room" : "rooms");
  add(&d, "{\"rooms\":[");
  for (JValue *a = areas->child; a; a = a->next) {
    int n = 0;
    JValue *list = json_get(a, "entities");
    for (JValue *x = list ? list->child : NULL; x; x = x->next)
      for (JValue *e = states->child; e; e = e->next)
        if (x->type == J_STRING && is(json_str(e, "entity_id", ""), x->string) && is_device(e)) n++;
    const char *floor = json_str(a, "floor", NULL);
    add(&t, "- %s", json_str(a, "name", "?"));
    if (floor) add(&t, ", in %s", floor);
    add(&t, ": %d %s\n", n, n == 1 ? "device" : "devices");
    add(&d, "%s{\"id\":", a == areas->child ? "" : ",");
    Text id = {0};
    add(&id, "ha:%s", json_str(a, "id", "?"));
    jstr(&d, id.s);
    add(&d, ",\"name\":");
    jstr(&d, json_str(a, "name", "?"));
    add(&d, ",\"in\":");
    if (floor) jstr(&d, floor);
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
  if (!load(&status)) return explain(status);
  Text t = {0}, d = {0}, lines = {0};
  int count = 0;
  add(&d, "{\"devices\":[");
  for (JValue *e = states->child; e; e = e->next) {
    if (!is_device(e)) continue;
    const char *k = kind_of(e);
    if (kind && *kind && strcmp(kind, k)) continue;
    if (!in_room(e, room)) continue;
    if (query && !contains(name_of(e), query) && !contains(json_str(e, "entity_id", ""), query)) continue;
    add(&d, count ? "," : "");
    device_json(&d, e, 0);
    count++;
    add(&lines, "- %s (", name_of(e));
    room_text(&lines, e);
    add(&lines, ", %s)", k);
    Value v[MAX_VALUES];
    if (values_of(e, v) && reachable(e)) {
      add(&lines, ": ");
      value_text(&lines, e, &v[0]);
    }
    if (!reachable(e)) add(&lines, ", not reachable");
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

/* A device by its id (with or without "ha:"), by its exact name, or by part of the name. */
static JValue *find_device(const char *wanted) {
  if (!wanted || !*wanted) return NULL;
  const char *id = strncmp(wanted, "ha:", 3) ? wanted : wanted + 3;
  for (JValue *e = states->child; e; e = e->next)
    if (is_device(e) && is(json_str(e, "entity_id", ""), id)) return e;
  for (JValue *e = states->child; e; e = e->next)
    if (is_device(e) && is(name_of(e), wanted)) return e;
  for (JValue *e = states->child; e; e = e->next)
    if (is_device(e) && contains(name_of(e), wanted)) return e;
  return NULL;
}

static int32_t devices_get(const JValue *input) {
  int32_t status;
  if (!load(&status)) return explain(status);
  JValue *e = find_device(json_str(input, "device", NULL));
  if (!e) return say("No device with that id or name. devices.list shows them.");
  Text t = {0}, d = {0};
  add(&t, "%s (", name_of(e));
  room_text(&t, e);
  add(&t, ", %s)%s\n", kind_of(e), reachable(e) ? "" : ", not reachable");
  Value v[MAX_VALUES];
  int n = values_of(e, v);
  for (int i = 0; i < n; i++) {
    add(&t, "- %s: ", v[i].name);
    value_text(&t, e, &v[i]);
    add(&t, "\n");
  }
  add(&t, "Last change %.16s\n", json_str(e, "last_changed", "?"));
  device_json(&d, e, 1);
  return answer(&t, &d);
}

/* Entities of one domain as a list (automations, scenes). */
static int32_t domain_list(const char *domain, const char *one, const char *many, const char *key) {
  int32_t status;
  if (!load(&status)) return explain(status);
  Text t = {0}, d = {0}, lines = {0};
  int count = 0, on = 0;
  add(&d, "{\"%s\":[", key);
  for (JValue *e = states->child; e; e = e->next) {
    const char *id = json_str(e, "entity_id", "");
    if (!domain_is(id, domain)) continue;
    int enabled = is(json_str(e, "state", ""), "on");
    on += enabled;
    const char *room = room_name(e);
    add(&lines, "- %s", name_of(e));
    if (!strcmp(domain, "automation")) {
      add(&lines, ": %s", enabled ? "on" : "off");
      const char *last = json_str(json_get(e, "attributes"), "last_triggered", NULL);
      if (last) add(&lines, ", last run %.16s", last);
    } else if (room) {
      add(&lines, " in %s", room);
    }
    add(&lines, "\n");
    add(&d, count ? ",{\"id\":" : "{\"id\":");
    Text eid = {0};
    add(&eid, "ha:%s", id);
    jstr(&d, eid.s);
    add(&d, ",\"name\":");
    jstr(&d, name_of(e));
    if (!strcmp(domain, "automation")) {
      add(&d, ",\"enabled\":%s}", enabled ? "true" : "false");
    } else {
      add(&d, ",\"room\":");
      if (room) jstr(&d, room);
      else put(&d, "null", 4);
      add(&d, "}");
    }
    count++;
  }
  add(&d, "]}");
  if (!count) add(&t, "No %s.", many);
  else if (!strcmp(domain, "automation")) add(&t, "%d %s, %d of them on:\n", count, count == 1 ? one : many, on);
  else add(&t, "%d %s:\n", count, count == 1 ? one : many);
  put(&t, lines.s ? lines.s : "", lines.len);
  if (lines.cut) t.cut = 1;
  return answer(&t, &d);
}

/* ---- History ---- */

static int safe_entity(const char *s) {
  if (!s || !*s || strlen(s) > 120) return 0;
  for (const char *p = s; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '.')) return 0;
  return 1;
}

static int32_t history_get(const JValue *input) {
  int32_t status;
  if (!load(&status)) return explain(status);
  JValue *e = find_device(json_str(input, "device", NULL));
  if (!e) return say("No device with that id or name. devices.list shows them.");
  const char *id = json_str(e, "entity_id", "");
  if (!safe_entity(id)) return say("This device has no history.");
  Value v[MAX_VALUES];
  int n = values_of(e, v);
  const char *wanted = json_str(input, "value", NULL);
  const Value *val = NULL;
  for (int i = 0; i < n && !val; i++)
    if (!wanted || is(v[i].name, wanted)) val = &v[i];
  if (!val) return say("The device has no such value. devices.get shows its values.");
  const char *span = json_str(input, "span", "day");
  long seconds = is(span, "hour") ? 3600 : is(span, "week") ? 7 * 86400 : is(span, "month") ? 31 * 86400 : 86400;
  time_t now = time(NULL), from = now - seconds;
  struct tm a, b;
  gmtime_r(&from, &a);
  gmtime_r(&now, &b);
  char path[400];
  snprintf(path, sizeof path,
           "/api/history/period/%04d-%02d-%02dT%02d:%02d:%02dZ?filter_entity_id=%s&end_time=%04d-%02d-%02dT%02d:%02d:%02dZ%s",
           a.tm_year + 1900, a.tm_mon + 1, a.tm_mday, a.tm_hour, a.tm_min, a.tm_sec, id, b.tm_year + 1900,
           b.tm_mon + 1, b.tm_mday, b.tm_hour, b.tm_min, b.tm_sec, val->attr ? "" : "&minimal_response&no_attributes");
  JValue *log = call("GET", path, NULL, &status);
  if (!log) return explain(status);
  JValue *rows = log->child;
  int count = 0;
  double lo = INFINITY, hi = -INFINITY, sum = 0, last = NAN;
  const char *first_t = NULL, *last_t = NULL;
  Text d = {0};
  add(&d, "{\"device\":");
  Text did = {0};
  add(&did, "ha:%s", id);
  jstr(&d, did.s);
  add(&d, ",\"value\":");
  jstr(&d, val->name);
  add(&d, ",\"unit\":");
  if (val->unit) jstr(&d, val->unit);
  else put(&d, "null", 4);
  add(&d, ",\"span\":");
  jstr(&d, span);
  add(&d, ",\"points\":[");
  for (JValue *p = rows ? rows->child : NULL; p; p = p->next) {
    double x;
    if (val->attr) {
      JValue *y = json_get(json_get(p, "attributes"), val->attr);
      if (!y || y->type != J_NUMBER) continue;
      x = y->number * val->factor;
    } else if (val->yes_no) {
      x = is(json_str(p, "state", ""), val->on);
    } else {
      const char *s = json_str(p, "state", "");
      char *end;
      x = strtod(s, &end);
      if (!*s || *end) continue;
    }
    const char *when = json_str(p, "last_changed", json_str(p, "last_updated", ""));
    if (x < lo) lo = x;
    if (x > hi) hi = x;
    sum += x;
    last = x;
    if (!first_t) first_t = when;
    last_t = when;
    add(&d, count ? ",[" : "[");
    jstr(&d, when);
    add(&d, ",");
    jnum(&d, x);
    add(&d, "]");
    count++;
  }
  add(&d, "]}");
  Text t = {0};
  if (!count) {
    add(&t, "No values of %s for %s in this span.", val->name, name_of(e));
    return answer(&t, &d);
  }
  add(&t, "%s, %s over the last %s: %d values from %.16s to %.16s\n", name_of(e), val->name, span, count,
      first_t, last_t);
  const char *unit = val->unit ? val->unit : "";
  if (val->yes_no)
    add(&t, "%s in %.0f%% of the recorded states, now %s\n", val->on, sum * 100 / count, last ? val->on : "not");
  else
    add(&t, "lowest %.1f%s, highest %.1f%s, average %.1f%s, last %.1f%s\n", lo, unit, hi, unit, sum / count, unit,
        last, unit);
  return answer(&t, &d);
}

/* ---- System ---- */

static int32_t system_info(void) {
  int32_t status;
  JValue *config = call("GET", "/api/config", NULL, &status);
  if (!config) return explain(status);
  if (!load(&status)) return explain(status);
  int count = 0, unreachable = 0;
  for (JValue *e = states->child; e; e = e->next)
    if (is_device(e)) {
      count++;
      unreachable += !reachable(e);
    }
  const char *version = json_str(config, "version", "?");
  Text t = {0}, d = {0};
  add(&t, "Home Assistant %s, reachable.\n", version);
  add(&t, "Devices: %d, %d of them not reachable.\n", count, unreachable);
  const char *state = json_str(config, "state", NULL);
  if (state && strcmp(state, "RUNNING")) add(&t, "State: %s\n", state);
  add(&d, "{\"system\":\"Home Assistant\",\"version\":");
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
  JValue *call_json = json_parse(input, (size_t)len);
  if (!call_json) return fail("The call is not JSON.");
  if (strcmp(json_str(call_json, "action", ""), "tool") != 0) return fail("Unknown action.");
  JValue *settings = json_get(call_json, "settings");
  address = json_str(settings, "url", NULL);
  token = json_str(settings, "token", NULL);
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of Home Assistant is missing in the settings of the package.");
  if (!token || !*token) return say("The token of Home Assistant is missing in the settings of the package.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;

  const char *tool = json_str(call_json, "tool", "");
  const JValue *in = json_get(call_json, "input");
  if (!strcmp(tool, "rooms.list")) return rooms_list();
  if (!strcmp(tool, "devices.list")) return devices_list(in);
  if (!strcmp(tool, "devices.get")) return devices_get(in);
  if (!strcmp(tool, "automations.list")) return domain_list("automation", "automation", "automations", "automations");
  if (!strcmp(tool, "scenes.list")) return domain_list("scene", "scene", "scenes", "scenes");
  if (!strcmp(tool, "history.get")) return history_get(in);
  if (!strcmp(tool, "system.info")) return system_info();
  return fail("Unknown tool.");
}
