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

#include "service.h"
#include "service_address.h"
#include "service_affected.h"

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

/* A time of Home Assistant ("2026-12-13T07:12:00.123+00:00", always UTC) in the shared language: ISO 8601 with Z, or
   null when there is none. */
static void jtime(Text *t, const char *s) {
  size_t n = strlen(s);
  if (!n) {
    add(t, "null");
    return;
  }
  if (n > 6 && !strcmp(s + n - 6, "+00:00")) {
    add(t, "\"%.*sZ\"", (int)(n - 6), s);
    return;
  }
  jstr(t, s);
}

/* A number as JSON: whole numbers without decimals, others with up to 3. */
static void jnum(Text *t, double v) {
  if (!isfinite(v)) put(t, "null", 4);
  else if (v == floor(v) && fabs(v) < 1e15) add(t, "%.0f", v);
  else add(t, "%.3g", v);
}

/* While several items run in one call, their answers are collected here instead of being sent. */
static Text *capture;
static int capture_failed;

/* Sends {"text": text, "data": data}. failed: the tool could not do its job, the text says why
 * ("failed": true, ABI of @basis-app/packages). */
static int32_t send_answer(Text *text, Text *data, int failed) {
  if (capture) {
    capture_failed |= failed;
    add(capture, "%s", text->s ? text->s : "");
    return 0;
  }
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
      jtime(d, json_str(e, "last_changed", ""));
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

/* ---- Everything else of Home Assistant: the WebSocket API, configuration, automations, data, changes ----
 *
 * The registries (entities, devices, areas, floors, labels), integrations, repairs, the system log, energy
 * settings, traces and long-term statistics exist only in the WebSocket API. One snapshot (`net_ws` of
 * @basis-app/packages) signs in with the body and sends the commands after it (`send`); the answers come by id.
 * Automations, scripts and scenes are read and saved through the REST paths the editor of Home Assistant uses
 * (/api/config/<kind>/config/<id>). Secrets (tokens, passwords, codes, webhook ids) are shown as (hidden), in every
 * answer and every preview, because previews and results go into the log of CustosHome.
 */

IMPORT("net_ws") int32_t basis_net_ws(const char *json, int32_t len, const char *body, int32_t body_len);

/* The longest text answer of the tools below; the result may hold 64,000 characters. */
#define LONG_MAX_TEXT 60000

static char problem[600];
static int preview_mode;

static int32_t finish(Text *t) {
  if (t->cut) {
    static const char more[] = "\n… (shortened: narrow it with query, id or limit)\n";
    t->cut = 0;
    t->max = t->max + sizeof more;
    put(t, more, sizeof more - 1);
  }
  const char *s = t->s ? t->s : "";
  if (capture) {
    add(capture, "%s", s);
    return 0;
  }
  basis_result(s, (int32_t)strlen(s));
  return 0;
}

static int32_t say_problem(void) { return say(problem); }

static void status_problem(int32_t status) {
  if (status == 401)
    snprintf(problem, sizeof problem, "Home Assistant does not accept the token (401). Check it under Settings of the package.");
  else if (status == 403)
    snprintf(problem, sizeof problem, "The user of the token may not do this in Home Assistant (403); some parts need an administrator.");
  else if (status == 404) snprintf(problem, sizeof problem, "Home Assistant does not know this (404).");
  else if (status == -2)
    snprintf(problem, sizeof problem, "Home Assistant was refused: for https, check and trust its certificate in the settings of the package.");
  else if (status < 0) snprintf(problem, sizeof problem, "Home Assistant cannot be reached at the address in the settings.");
  else snprintf(problem, sizeof problem, "Home Assistant answered %d.", (int)status);
}

/* Secrets of the home: never shown, also not inside an automation or a trace. */
static int secret_key(const char *key) {
  if (!key) return 0;
  static const char *const words[] = {"password", "passwd", "token", "secret", "api_key", "apikey", "private_key",
                                      "webhook_id", "credential", "access_key", "passphrase", "psk", "network_key",
                                      "networkkey", "encryption_key", "dataset_tlv"};
  for (size_t i = 0; i < sizeof words / sizeof *words; i++)
    if (contains(key, words[i])) return 1;
  return is(key, "pin") || is(key, "code") || is(key, "key") || is(key, "auth") || is(key, "authorization") ||
         is(key, "tlv") || is(key, "dsk");
}

/* The keys of a radio network (Z-Wave, Zigbee, Thread): everything below such a name is hidden, lists too. */
static int secret_tree(const char *key) {
  return key && (contains(key, "network_key") || contains(key, "networkkey") || contains(key, "security_keys"));
}

/* A value under a name that ends with key (s2_unauthenticated_key) that looks like a real key: 16 and more hex digits,
 * or a long mix of letters and digits. A translation_key is a word and stays. */
static int real_key(const char *key, const JValue *v) {
  if (!key || !v || v->type != J_STRING) return 0;
  size_t n = strlen(key);
  if (n && (key[n - 1] == 's' || key[n - 1] == 'S')) n--;
  if (n < 3 || (key[n - 3] | 32) != 'k' || (key[n - 2] | 32) != 'e' || (key[n - 1] | 32) != 'y') return 0;
  if (contains(key, "public")) return 0;
  size_t len = 0, hex = 0, upper = 0, lower = 0, digit = 0;
  for (const char *p = v->string; *p; p++, len++) {
    if (*p >= '0' && *p <= '9') digit++, hex++;
    else if (*p >= 'a' && *p <= 'z') lower++, hex += *p <= 'f';
    else if (*p >= 'A' && *p <= 'Z') upper++, hex += *p <= 'F';
    else if (!strchr("+/=_-", *p)) return 0;
  }
  return (len >= 16 && hex == len) || (len >= 20 && upper && lower && digit);
}

/* A text that carries a secret in itself, such as a picture address with ?token=. */
static int secret_text(const char *s) { return s && (contains(s, "token=") || contains(s, "Bearer ")); }

static const char HIDDEN[] = "(hidden)";

/* A value as JSON, secrets as (hidden). */
static void jout(Text *t, const JValue *v, const char *key) {
  if (v && v->type != J_NULL && (secret_tree(key) || real_key(key, v) ||
                                 (key && secret_key(key) && v->type != J_ARRAY && v->type != J_OBJECT))) {
    jstr(t, HIDDEN);
    return;
  }
  if (!v) {
    add(t, "null");
    return;
  }
  switch (v->type) {
    case J_NULL: add(t, "null"); break;
    case J_FALSE: add(t, "false"); break;
    case J_TRUE: add(t, "true"); break;
    case J_NUMBER:
      if (v->number == (double)(long long)v->number && fabs(v->number) < 1e15) add(t, "%lld", (long long)v->number);
      else add(t, "%.10g", v->number);
      break;
    case J_STRING: jstr(t, secret_text(v->string) ? HIDDEN : v->string); break;
    case J_ARRAY:
    case J_OBJECT:
      add(t, v->type == J_ARRAY ? "[" : "{");
      for (const JValue *c = v->child; c; c = c->next) {
        if (v->type == J_OBJECT) {
          jstr(t, c->key);
          add(t, ":");
        }
        jout(t, c, v->type == J_OBJECT ? c->key : key);
        if (c->next) add(t, ",");
      }
      add(t, v->type == J_ARRAY ? "]" : "}");
      break;
  }
}

/* A value as JSON exactly as it is, for a request to Home Assistant. */
static void jraw(Text *t, const JValue *v) {
  if (!v) {
    add(t, "null");
    return;
  }
  switch (v->type) {
    case J_NULL: add(t, "null"); break;
    case J_FALSE: add(t, "false"); break;
    case J_TRUE: add(t, "true"); break;
    case J_NUMBER:
      if (v->number == (double)(long long)v->number && fabs(v->number) < 1e15) add(t, "%lld", (long long)v->number);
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
        jraw(t, c);
        if (c->next) add(t, ",");
      }
      add(t, v->type == J_ARRAY ? "]" : "}");
      break;
  }
}

/* Whether a value given back by the assistant holds (hidden) somewhere. */
static int holds_hidden(const JValue *v) {
  if (!v) return 0;
  if (v->type == J_STRING) return is(v->string, HIDDEN);
  for (const JValue *c = v->child; c; c = c->next)
    if (holds_hidden(c)) return 1;
  return 0;
}

/* Puts back the secrets the assistant saw as (hidden): the value at the same place in the old configuration.
 * 1 when every (hidden) found its value. */
static int restore_hidden(JValue *now, const JValue *old) {
  if (!now) return 1;
  int ok = 1;
  if (now->type == J_OBJECT) {
    for (JValue *c = now->child; c; c = c->next) {
      const JValue *o = old && old->type == J_OBJECT ? json_get(old, c->key) : NULL;
      if (c->type == J_STRING && is(c->string, HIDDEN)) {
        if (o && o->type != J_ARRAY && o->type != J_OBJECT) {
          JValue *next = c->next;
          char *key = c->key;
          *c = *o;
          c->key = key;
          c->next = next;
        } else ok = 0;
      } else ok &= restore_hidden(c, o);
    }
  } else if (now->type == J_ARRAY) {
    const JValue *o = old && old->type == J_ARRAY ? old->child : NULL;
    for (JValue *c = now->child; c; c = c->next) {
      if (c->type == J_STRING && is(c->string, HIDDEN)) {
        if (o && o->type == J_STRING) {
          JValue *next = c->next;
          *c = *o;
          c->next = next;
        } else ok = 0;
      } else ok &= restore_hidden(c, o);
      if (o) o = o->next;
    }
  }
  return ok;
}

/* ---- Compact text of any answer ---- */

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
      else add(t, "%.4g", v->number);
      break;
    case J_STRING: add(t, "%s", secret_text(v->string) ? HIDDEN : v->string); break;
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
    } else if (depth > 0) {
      add(t, "\n");
      render_items(t, c, ind + 2, depth - 1);
    } else {
      add(t, "[…]\n");
    }
  }
}

static void render_members(Text *t, const JValue *o, int ind, int depth, int inline_first) {
  int first = 1;
  for (const JValue *m = o->child; m; m = m->next) {
    if (empty_value(m)) continue;
    if (!(inline_first && first)) indent(t, ind);
    first = 0;
    add(t, "%s: ", m->key ? m->key : "?");
    if (secret_tree(m->key) || real_key(m->key, m) ||
        (secret_key(m->key) && (scalar(m) || scalar_array(m)))) {
      add(t, "%s\n", HIDDEN);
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

/* ---- REST with the answer also on errors ---- */

/* <method> <path>; the parsed answer (NULL when it is not JSON), the raw text in *raw. */
static JValue *rest(const char *method, const char *path, const char *body, int32_t *status, char **raw) {
  Text request = {.max = 4000};
  add(&request, "{\"url\":");
  Text url = {.max = 4000};
  add(&url, "%s%s", address, path);
  jstr(&request, url.s);
  add(&request, ",\"method\":\"%s\",\"headers\":{\"Content-Type\":\"application/json\",\"Authorization\":", method);
  Text bearer = {.max = 4000};
  add(&bearer, "Bearer %s", token);
  jstr(&request, bearer.s);
  add(&request, "}}");
  *status = basis_net(request.s, (int32_t)request.len, body, body ? (int32_t)strlen(body) : 0);
  if (raw) *raw = NULL;
  if (*status < 0) return NULL;
  int32_t len = basis_answer_length();
  char *text = malloc((size_t)len + 1);
  if (!text) return NULL;
  size_t got = (size_t)basis_answer_read(text, len);
  text[got] = 0;
  if (raw) *raw = text;
  return json_parse(text, got);
}

/* The message of an error answer of Home Assistant. */
static void rest_problem(int32_t status, const JValue *answer, const char *raw) {
  const char *m = json_str(answer, "message", NULL);
  if (status == 400 && (m || (raw && *raw)))
    snprintf(problem, sizeof problem, "Home Assistant refused it: %.500s", m ? m : raw);
  else status_problem(status);
}

/* ---- The WebSocket API ---- */

#define WS_MAX 12
static JValue *ws_msg[WS_MAX];

/* Sends commands (JSON objects without id) in one snapshot; ws_msg[i] holds the answer of command i. 1 when
 * Home Assistant signed in and answered every command (with success or an error), else 0 with problem set. */
static int ws_run(const char *const *cmds, int n) {
  if (n > WS_MAX) n = WS_MAX;
  int secure = !strncmp(address, "https://", 8);
  Text url = {.max = 4000};
  add(&url, "%s%s/api/websocket", secure ? "wss://" : "ws://", address + (secure ? 8 : 7));
  Text req = {.max = 400000};
  add(&req, "{\"url\":");
  jstr(&req, url.s);
  add(&req, ",\"send\":[");
  for (int i = 0; i < n; i++) {
    Text m = {.max = 200000};
    add(&m, "{\"id\":%d,", i + 1);
    const char *rest_of = cmds[i] + 1;
    put(&m, rest_of, strlen(rest_of));
    if (m.cut) {
      snprintf(problem, sizeof problem, "The request is too large.");
      return 0;
    }
    if (i) add(&req, ",");
    jstr(&req, m.s);
  }
  add(&req, "],\"replies\":%d,\"quiet_ms\":8000,\"max_ms\":25000}", n + 2);
  if (req.cut) {
    snprintf(problem, sizeof problem, "The request is too large.");
    return 0;
  }
  Text auth = {.max = 4000};
  add(&auth, "{\"type\":\"auth\",\"access_token\":");
  jstr(&auth, token);
  add(&auth, "}");
  for (int i = 0; i < WS_MAX; i++) ws_msg[i] = NULL;
  int32_t status = basis_net_ws(req.s, (int32_t)req.len, auth.s, (int32_t)auth.len);
  if (status != 101) {
    status_problem(status == 404 ? 404 : status);
    return 0;
  }
  int32_t len = basis_answer_length();
  char *text = malloc((size_t)len + 1);
  if (!text) return 0;
  size_t got = (size_t)basis_answer_read(text, len);
  text[got] = 0;
  JValue *snap = json_parse(text, got);
  int signed_in = 0;
  JValue *list = json_get(snap, "messages");
  for (JValue *m = list ? list->child : NULL; m; m = m->next) {
    if (m->type != J_STRING) continue;
    JValue *x = json_parse(m->string, strlen(m->string));
    const char *type = json_str(x, "type", "");
    if (is(type, "auth_invalid")) {
      snprintf(problem, sizeof problem, "Home Assistant does not accept the token. Check it under Settings of the package.");
      return 0;
    }
    if (is(type, "auth_ok")) signed_in = 1;
    if (is(type, "result")) {
      int id = (int)json_num(x, "id", 0);
      if (id >= 1 && id <= n) ws_msg[id - 1] = x;
    }
  }
  if (!signed_in) {
    snprintf(problem, sizeof problem, "Home Assistant did not sign in over its WebSocket API (/api/websocket).");
    return 0;
  }
  for (int i = 0; i < n; i++)
    if (!ws_msg[i]) {
      snprintf(problem, sizeof problem,
               "Home Assistant did not answer in time. If CustosHome is older than the version that sends WebSocket "
               "messages after the sign-in, update CustosHome.");
      return 0;
    }
  return 1;
}

static int ws_ok(int i) { return json_true(ws_msg[i], "success"); }
static JValue *ws_res(int i) { return json_get(ws_msg[i], "result"); }
static const char *ws_err(int i) {
  return json_str(json_get(ws_msg[i], "error"), "message", json_str(json_get(ws_msg[i], "error"), "code", "error"));
}

/* One command; its result, or NULL with problem set. */
static JValue *ws1(const char *cmd) {
  const char *cmds[1] = {cmd};
  if (!ws_run(cmds, 1)) return NULL;
  if (!ws_ok(0)) {
    snprintf(problem, sizeof problem, "Home Assistant: %.500s", ws_err(0));
    return NULL;
  }
  JValue *r = ws_res(0);
  static JValue none = {.type = J_NULL};
  return r ? r : &none;
}

/* ---- Names of areas, floors and labels ---- */

static JValue *area_reg, *floor_reg, *label_reg;

static const char *reg_name(const JValue *reg, const char *idkey, const char *id) {
  if (!id) return NULL;
  for (JValue *a = reg ? reg->child : NULL; a; a = a->next)
    if (is(json_str(a, idkey, NULL), id)) return json_str(a, "name", id);
  return id;
}
static const char *area_name_of(const char *id) { return reg_name(area_reg, "area_id", id); }
static const char *floor_name_of(const char *id) { return reg_name(floor_reg, "floor_id", id); }
static const char *label_name_of(const char *id) { return reg_name(label_reg, "label_id", id); }

static void labels_text(Text *t, const JValue *labels) {
  int first = 1;
  for (JValue *l = labels ? labels->child : NULL; l; l = l->next) {
    if (l->type != J_STRING) continue;
    add(t, "%s%s", first ? "" : ", ", label_name_of(l->string));
    first = 0;
  }
  if (first) add(t, "-");
}

/* The id of an area, floor or label by its id or name (case does not matter); NULL with problem set. */
static const char *reg_find(const JValue *reg, const char *idkey, const char *wanted, const char *what) {
  for (JValue *a = reg ? reg->child : NULL; a; a = a->next)
    if (is(json_str(a, idkey, NULL), wanted)) return json_str(a, idkey, NULL);
  for (JValue *a = reg ? reg->child : NULL; a; a = a->next) {
    const char *name = json_str(a, "name", "");
    if (strlen(name) == strlen(wanted) && contains(name, wanted)) return json_str(a, idkey, NULL);
  }
  snprintf(problem, sizeof problem, "No %s named \"%.80s\". config.read with area %ss lists them.", what, wanted, what);
  return NULL;
}

/* ---- Small helpers ---- */

static int limit_of(const JValue *input, int fallback) {
  double l = json_num(input, "limit", fallback);
  return l < 1 ? 1 : l > 2000 ? 2000 : (int)l;
}

static void iso(char out[32], time_t when) {
  struct tm tm;
  gmtime_r(&when, &tm);
  snprintf(out, 32, "%04d-%02d-%02dT%02d:%02d:%02dZ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
           tm.tm_min, tm.tm_sec);
}

static long span_seconds(const char *span) {
  return is(span, "hour") ? 3600 : is(span, "week") ? 7 * 86400 : is(span, "month") ? 31 * 86400
       : is(span, "year") ? 366 * 86400 : 86400;
}

/* An ISO time given by the assistant: only digits, -, :, T, Z, + and . */
static int safe_time(const char *s) {
  if (!s || !*s || strlen(s) > 40) return 0;
  for (const char *p = s; *p; p++)
    if (!((*p >= '0' && *p <= '9') || *p == '-' || *p == ':' || *p == 'T' || *p == 'Z' || *p == '+' || *p == '.'))
      return 0;
  return 1;
}

/* From and to of a span or of start and end; 0 with problem set. */
static int period_of(const JValue *input, char from[48], char to[48]) {
  const char *start = json_str(input, "start", NULL), *end = json_str(input, "end", NULL);
  if ((start && !safe_time(start)) || (end && !safe_time(end))) {
    snprintf(problem, sizeof problem, "start and end are times like 2026-12-01T00:00:00Z.");
    return 0;
  }
  time_t now = time(NULL);
  char a[32], b[32];
  iso(a, now - span_seconds(json_str(input, "span", "day")));
  iso(b, now);
  snprintf(from, 48, "%s", start ? start : a);
  snprintf(to, 48, "%s", end ? end : b);
  return 1;
}

/* Percent-encodes a value for a path or query string. */
static void qenc(Text *t, const char *s) {
  for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
    if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
        *p == '_' || *p == '.' || *p == '~')
      add(t, "%c", *p);
    else add(t, "%%%02X", *p);
  }
}

/* An id for a path: letters, digits, _ and - only. */
static int safe_id(const char *s) {
  if (!s || !*s || strlen(s) > 120) return 0;
  for (const char *p = s; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_' ||
          *p == '-'))
      return 0;
  return 1;
}

static JValue *state_of(const char *entity) {
  for (JValue *e = states ? states->child : NULL; e; e = e->next)
    if (is(json_str(e, "entity_id", ""), entity)) return e;
  return NULL;
}

/* An entity by its id, its exact name or a unique part of the name; NULL with problem set. Needs states. */
static const char *find_entity(const char *wanted, const char *domain) {
  if (!wanted || !*wanted) {
    snprintf(problem, sizeof problem, "Name the entity (entity id or name).");
    return NULL;
  }
  const char *w = strncmp(wanted, "ha:", 3) ? wanted : wanted + 3;
  JValue *found = NULL;
  int n = 0;
  for (JValue *e = states ? states->child : NULL; e; e = e->next) {
    const char *id = json_str(e, "entity_id", "");
    if (domain && !domain_is(id, domain)) continue;
    if (is(id, w)) return id;
  }
  for (JValue *e = states ? states->child : NULL; e; e = e->next) {
    const char *id = json_str(e, "entity_id", "");
    if (domain && !domain_is(id, domain)) continue;
    const char *name = name_of(e);
    if (strlen(name) == strlen(w) && contains(name, w)) return id;
  }
  Text some = {.max = 400};
  for (JValue *e = states ? states->child : NULL; e; e = e->next) {
    const char *id = json_str(e, "entity_id", "");
    if (domain && !domain_is(id, domain)) continue;
    if (contains(name_of(e), w) || contains(id, w)) {
      if (n < 5) add(&some, "%s%s", n ? ", " : "", id);
      found = e;
      n++;
    }
  }
  if (n == 1) return json_str(found, "entity_id", "");
  if (!n)
    snprintf(problem, sizeof problem, "No entity%s%s fits \"%.80s\".", domain ? " of " : "", domain ? domain : "", w);
  else snprintf(problem, sizeof problem, "%d entities fit \"%.80s\": %s%s. Name one exactly.", n, w, some.s ? some.s : "", n > 5 ? " …" : "");
  return NULL;
}

/* ---- config.read ---- */

static int entity_fits(const JValue *e, const char *query) {
  if (!query || !*query) return 1;
  return contains(json_str(e, "entity_id", ""), query) || contains(json_str(e, "name", ""), query) ||
         contains(json_str(e, "original_name", ""), query) || contains(json_str(e, "platform", ""), query) ||
         contains(area_name_of(json_str(e, "area_id", NULL)), query);
}

static int32_t config_entities(const JValue *input) {
  const char *query = json_str(input, "query", NULL), *id = json_str(input, "id", NULL);
  int limit = limit_of(input, 200);
  Text cmd = {.max = 1000};
  if (id) {
    add(&cmd, "{\"type\":\"config/entity_registry/get\",\"entity_id\":");
    jstr(&cmd, id);
    add(&cmd, "}");
  } else add(&cmd, "{\"type\":\"config/entity_registry/list\"}");
  const char *cmds[] = {cmd.s, "{\"type\":\"config/area_registry/list\"}", "{\"type\":\"config/label_registry/list\"}",
                        "{\"type\":\"config/device_registry/list\"}"};
  if (!ws_run(cmds, 4)) return say_problem();
  if (!ws_ok(0)) {
    snprintf(problem, sizeof problem, "Home Assistant: %.300s (the entity may have no unique id, so it is not in the registry).", ws_err(0));
    return say_problem();
  }
  area_reg = ws_res(1);
  label_reg = ws_res(2);
  JValue *devices = ws_res(3);
  Text t = {.max = LONG_MAX_TEXT};
  if (id) {
    JValue *e = ws_res(0);
    add(&t, "%s\n", json_str(e, "entity_id", id));
    const char *dev = json_str(e, "device_id", NULL);
    for (JValue *d = devices ? devices->child : NULL; d && dev; d = d->next)
      if (is(json_str(d, "id", NULL), dev))
        add(&t, "device: %s (%s)\n", json_str(d, "name_by_user", json_str(d, "name", "?")), dev);
    if (json_str(e, "area_id", NULL)) add(&t, "area name: %s\n", area_name_of(json_str(e, "area_id", NULL)));
    if (json_get(e, "labels") && json_get(e, "labels")->child) {
      add(&t, "label names: ");
      labels_text(&t, json_get(e, "labels"));
      add(&t, "\n");
    }
    render(&t, e, 0, 4);
    return finish(&t);
  }
  int count = 0, shown = 0;
  Text lines = {.max = LONG_MAX_TEXT};
  for (JValue *e = ws_res(0) ? ws_res(0)->child : NULL; e; e = e->next) {
    if (!entity_fits(e, query)) continue;
    count++;
    if (shown >= limit) continue;
    shown++;
    const char *name = json_str(e, "name", NULL);
    add(&lines, "- %s", json_str(e, "entity_id", "?"));
    if (name) add(&lines, " \"%s\"", name);
    else if (json_str(e, "original_name", NULL)) add(&lines, " (%s)", json_str(e, "original_name", ""));
    const char *area = json_str(e, "area_id", NULL);
    if (area) add(&lines, ", area %s", area_name_of(area));
    else if (json_str(e, "device_id", NULL)) {
      const char *dev = json_str(e, "device_id", NULL);
      for (JValue *d = devices ? devices->child : NULL; d; d = d->next)
        if (is(json_str(d, "id", NULL), dev) && json_str(d, "area_id", NULL))
          add(&lines, ", area %s (of the device)", area_name_of(json_str(d, "area_id", NULL)));
    }
    JValue *labels = json_get(e, "labels");
    if (labels && labels->child) {
      add(&lines, ", labels ");
      labels_text(&lines, labels);
    }
    add(&lines, ", %s", json_str(e, "platform", "?"));
    if (json_str(e, "disabled_by", NULL)) add(&lines, ", disabled by %s", json_str(e, "disabled_by", ""));
    if (json_str(e, "hidden_by", NULL)) add(&lines, ", hidden");
    add(&lines, "\n");
  }
  add(&t, "%d %s in the registry%s", count, count == 1 ? "entity" : "entities", query ? " fit" : "");
  if (shown < count) add(&t, ", the first %d (limit)", shown);
  add(&t, ":\n");
  put(&t, lines.s ? lines.s : "", lines.len);
  t.cut |= lines.cut;
  return finish(&t);
}

static int32_t config_devices(const JValue *input) {
  const char *query = json_str(input, "query", NULL), *id = json_str(input, "id", NULL);
  int limit = limit_of(input, 200);
  const char *cmds[] = {"{\"type\":\"config/device_registry/list\"}", "{\"type\":\"config/area_registry/list\"}",
                        "{\"type\":\"config/label_registry/list\"}", "{\"type\":\"config/entity_registry/list\"}"};
  int32_t status;
  if (id && !states) load(&status);
  if (!ws_run(cmds, id ? 4 : 3)) return say_problem();
  if (!ws_ok(0)) {
    snprintf(problem, sizeof problem, "Home Assistant: %.500s", ws_err(0));
    return say_problem();
  }
  area_reg = ws_res(1);
  label_reg = ws_res(2);
  Text t = {.max = LONG_MAX_TEXT}, lines = {.max = LONG_MAX_TEXT};
  int count = 0, shown = 0;
  for (JValue *d = ws_res(0)->child; d; d = d->next) {
    const char *name = json_str(d, "name_by_user", json_str(d, "name", "?"));
    if (id) {
      if (!is(json_str(d, "id", NULL), id) && !(strlen(name) == strlen(id) && contains(name, id))) continue;
      add(&t, "%s (%s)\n", name, json_str(d, "id", "?"));
      if (json_str(d, "area_id", NULL)) add(&t, "area name: %s\n", area_name_of(json_str(d, "area_id", NULL)));
      render(&t, d, 0, 3);
      add(&t, "entities:\n");
      for (JValue *e = ws_res(3) ? ws_res(3)->child : NULL; e; e = e->next)
        if (is(json_str(e, "device_id", NULL), json_str(d, "id", NULL))) {
          JValue *s = state_of(json_str(e, "entity_id", ""));
          add(&t, "- %s", json_str(e, "entity_id", "?"));
          if (s) add(&t, ": %s", json_str(s, "state", "?"));
          if (json_str(e, "disabled_by", NULL)) add(&t, " (disabled)");
          add(&t, "\n");
        }
      return finish(&t);
    }
    const char *area = area_name_of(json_str(d, "area_id", NULL));
    if (query && !contains(name, query) && !contains(json_str(d, "manufacturer", ""), query) &&
        !contains(json_str(d, "model", ""), query) && !contains(area, query))
      continue;
    count++;
    if (shown >= limit) continue;
    shown++;
    add(&lines, "- %s [%s]", name, json_str(d, "id", "?"));
    if (json_str(d, "manufacturer", NULL) || json_str(d, "model", NULL))
      add(&lines, ", %s %s", json_str(d, "manufacturer", ""), json_str(d, "model", ""));
    if (area) add(&lines, ", area %s", area);
    JValue *labels = json_get(d, "labels");
    if (labels && labels->child) {
      add(&lines, ", labels ");
      labels_text(&lines, labels);
    }
    if (json_str(d, "sw_version", NULL)) add(&lines, ", firmware %s", json_str(d, "sw_version", ""));
    if (json_str(d, "disabled_by", NULL)) add(&lines, ", disabled");
    add(&lines, "\n");
  }
  if (id) {
    snprintf(problem, sizeof problem, "No device with the id or name \"%.80s\".", id);
    return say_problem();
  }
  add(&t, "%d %s%s", count, count == 1 ? "device" : "devices", query ? " fit" : "");
  if (shown < count) add(&t, ", the first %d (limit)", shown);
  add(&t, ":\n");
  put(&t, lines.s ? lines.s : "", lines.len);
  t.cut |= lines.cut;
  return finish(&t);
}

static int32_t config_areas(void) {
  const char *cmds[] = {"{\"type\":\"config/area_registry/list\"}", "{\"type\":\"config/floor_registry/list\"}",
                        "{\"type\":\"config/label_registry/list\"}"};
  if (!ws_run(cmds, 3)) return say_problem();
  area_reg = ws_res(0);
  floor_reg = ws_res(1);
  label_reg = ws_res(2);
  Text t = {.max = LONG_MAX_TEXT};
  int n = 0;
  for (JValue *f = floor_reg ? floor_reg->child : NULL; f; f = f->next) n++;
  add(&t, "Floors (%d):\n", n);
  for (JValue *f = floor_reg ? floor_reg->child : NULL; f; f = f->next) {
    add(&t, "- %s [%s]", json_str(f, "name", "?"), json_str(f, "floor_id", "?"));
    if (json_get(f, "level") && json_get(f, "level")->type == J_NUMBER) add(&t, ", level %g", json_num(f, "level", 0));
    add(&t, "\n");
  }
  n = 0;
  for (JValue *a = area_reg ? area_reg->child : NULL; a; a = a->next) n++;
  add(&t, "Areas (%d):\n", n);
  for (JValue *a = area_reg ? area_reg->child : NULL; a; a = a->next) {
    add(&t, "- %s [%s]", json_str(a, "name", "?"), json_str(a, "area_id", "?"));
    if (json_str(a, "floor_id", NULL)) add(&t, ", floor %s", floor_name_of(json_str(a, "floor_id", NULL)));
    JValue *labels = json_get(a, "labels");
    if (labels && labels->child) {
      add(&t, ", labels ");
      labels_text(&t, labels);
    }
    JValue *aliases = json_get(a, "aliases");
    if (aliases && aliases->child) {
      add(&t, ", also called ");
      for (JValue *x = aliases->child; x; x = x->next) add(&t, "%s%s", x->type == J_STRING ? x->string : "", x->next ? ", " : "");
    }
    add(&t, "\n");
  }
  n = 0;
  for (JValue *l = label_reg ? label_reg->child : NULL; l; l = l->next) n++;
  add(&t, "Labels (%d):\n", n);
  for (JValue *l = label_reg ? label_reg->child : NULL; l; l = l->next) {
    add(&t, "- %s [%s]", json_str(l, "name", "?"), json_str(l, "label_id", "?"));
    if (json_str(l, "description", NULL)) add(&t, ": %s", json_str(l, "description", ""));
    add(&t, "\n");
  }
  return finish(&t);
}

static int32_t config_integrations(const JValue *input) {
  const char *query = json_str(input, "query", NULL);
  JValue *r = ws1("{\"type\":\"config_entries/get\"}");
  if (!r) return say_problem();
  Text t = {.max = LONG_MAX_TEXT}, lines = {.max = LONG_MAX_TEXT};
  int count = 0, bad = 0;
  for (JValue *e = r->child; e; e = e->next) {
    if (query && !contains(json_str(e, "domain", ""), query) && !contains(json_str(e, "title", ""), query) &&
        !is(json_str(e, "entry_id", ""), query))
      continue;
    const char *state = json_str(e, "state", "?");
    int ok = is(state, "loaded") || is(state, "not_loaded");
    if (!is(state, "loaded") && !json_str(e, "disabled_by", NULL)) bad++;
    count++;
    add(&lines, "- %s: %s [%s], %s", json_str(e, "domain", "?"), json_str(e, "title", "?"), json_str(e, "entry_id", "?"),
        json_str(e, "disabled_by", NULL) ? "disabled" : state);
    if (!ok && json_str(e, "reason", NULL)) add(&lines, " (%s)", json_str(e, "reason", ""));
    add(&lines, "\n");
  }
  add(&t, "%d %s%s, %d not loaded:\n", count, count == 1 ? "integration entry" : "integration entries", query ? " fit" : "", bad);
  put(&t, lines.s ? lines.s : "", lines.len);
  t.cut |= lines.cut;
  return finish(&t);
}

static int32_t config_repairs(void) {
  const char *cmds[] = {"{\"type\":\"repairs/list_issues\"}"};
  if (!ws_run(cmds, 1)) return say_problem();
  int32_t status;
  if (!states) load(&status);
  Text t = {.max = LONG_MAX_TEXT};
  int n = 0;
  JValue *issues = json_get(ws_res(0), "issues");
  for (JValue *i = issues ? issues->child : NULL; i; i = i->next)
    if (!json_str(i, "dismissed_version", NULL) && !json_true(i, "ignored")) n++;
  add(&t, "Repairs (%d open):\n", n);
  for (JValue *i = issues ? issues->child : NULL; i; i = i->next) {
    int dismissed = json_str(i, "dismissed_version", NULL) || json_true(i, "ignored");
    add(&t, "- %s / %s, severity %s%s%s", json_str(i, "domain", "?"), json_str(i, "issue_id", "?"),
        json_str(i, "severity", "?"), dismissed ? ", ignored" : "", json_true(i, "is_fixable") ? ", fixable" : "");
    if (json_str(i, "translation_key", NULL)) add(&t, ", %s", json_str(i, "translation_key", ""));
    JValue *ph = json_get(i, "translation_placeholders");
    if (ph && ph->child) {
      add(&t, " (");
      for (JValue *p = ph->child; p; p = p->next) {
        add(&t, "%s: ", p->key);
        scalar_text(&t, p);
        if (p->next) add(&t, ", ");
      }
      add(&t, ")");
    }
    if (json_str(i, "learn_more_url", NULL)) add(&t, ", %s", json_str(i, "learn_more_url", ""));
    add(&t, "\n");
  }
  int updates = 0;
  for (JValue *e = states ? states->child : NULL; e; e = e->next)
    if (domain_is(json_str(e, "entity_id", ""), "update") && is(json_str(e, "state", ""), "on")) {
      if (!updates) add(&t, "Updates available:\n");
      updates++;
      JValue *a = json_get(e, "attributes");
      add(&t, "- %s: %s → %s\n", name_of(e), json_str(a, "installed_version", "?"), json_str(a, "latest_version", "?"));
    }
  if (!updates) add(&t, "No updates waiting.\n");
  return finish(&t);
}

static int32_t config_log(const JValue *input) {
  const char *query = json_str(input, "query", NULL), *level = json_str(input, "level", NULL);
  int limit = limit_of(input, 50);
  JValue *r = ws1("{\"type\":\"system_log/list\"}");
  if (!r) return say_problem();
  Text t = {.max = LONG_MAX_TEXT}, lines = {.max = LONG_MAX_TEXT};
  int count = 0, shown = 0;
  for (JValue *e = r->child; e; e = e->next) {
    if (level && !contains(json_str(e, "level", ""), level)) continue;
    JValue *msgs = json_get(e, "message");
    const char *first = msgs && msgs->child && msgs->child->type == J_STRING ? msgs->child->string : json_str(e, "message", "");
    if (query && !contains(first, query) && !contains(json_str(e, "name", ""), query)) continue;
    count++;
    if (shown >= limit) continue;
    shown++;
    char when[32];
    iso(when, (time_t)json_num(e, "timestamp", 0));
    add(&lines, "- %s %s %s (%gx", when, json_str(e, "level", "?"), json_str(e, "name", "?"), json_num(e, "count", 1));
    JValue *src = json_get(e, "source");
    if (src && src->child && src->child->type == J_STRING) add(&lines, ", %s", src->child->string);
    add(&lines, "): ");
    if (secret_text(first)) add(&lines, "%s", HIDDEN);
    else add(&lines, "%.600s", first);
    add(&lines, "\n");
  }
  add(&t, "%d %s in the system log%s", count, count == 1 ? "entry" : "entries", query || level ? " fit" : "");
  if (shown < count) add(&t, ", the newest %d (limit)", shown);
  add(&t, ":\n");
  put(&t, lines.s ? lines.s : "", lines.len);
  t.cut |= lines.cut;
  return finish(&t);
}

static int32_t config_addons(void) {
  JValue *r = ws1("{\"type\":\"supervisor/api\",\"endpoint\":\"/addons\",\"method\":\"get\"}");
  if (!r) {
    snprintf(problem + strlen(problem), sizeof problem - strlen(problem),
             " Add-ons exist only with Home Assistant OS or Supervised, and need an administrator.");
    return say_problem();
  }
  JValue *list = json_get(r, "addons");
  Text t = {.max = LONG_MAX_TEXT};
  int n = 0, updates = 0;
  for (JValue *a = list ? list->child : NULL; a; a = a->next) {
    n++;
    updates += json_true(a, "update_available");
  }
  add(&t, "%d add-ons, %d with an update:\n", n, updates);
  for (JValue *a = list ? list->child : NULL; a; a = a->next) {
    add(&t, "- %s [%s] %s, %s", json_str(a, "name", "?"), json_str(a, "slug", "?"), json_str(a, "version", "?"),
        json_str(a, "state", "?"));
    if (json_true(a, "update_available")) add(&t, ", update to %s", json_str(a, "version_latest", "?"));
    add(&t, "\n");
  }
  return finish(&t);
}

static int32_t config_simple(const char *cmd, const char *heading) {
  JValue *r = ws1(cmd);
  if (!r) return say_problem();
  Text t = {.max = LONG_MAX_TEXT};
  add(&t, "%s\n", heading);
  render(&t, r, 0, 8);
  return finish(&t);
}

/* The lists of the energy settings. Home Assistant 2027.1 puts every source, device and fixed cost into three lists and
 * gives the older ones besides until 2028.1, derived from them; before, there are only the older ones. */
static const char *const ENERGY_LISTS[] = {"sources", "devices", "fixed_costs", NULL};
static const char *const ENERGY_LISTS_OLD[] = {"energy_sources", "device_consumption", "device_consumption_water", NULL};

static const char *const *energy_lists(const JValue *prefs) {
  return json_get(prefs, "sources") ? ENERGY_LISTS : ENERGY_LISTS_OLD;
}

static int32_t config_energy(void) {
  JValue *r = ws1("{\"type\":\"energy/get_prefs\"}");
  if (!r) return say_problem();
  /* The derived lists say the same a second time. */
  if (energy_lists(r) == ENERGY_LISTS)
    for (JValue **p = &r->child; *p;) {
      const char *key = (*p)->key;
      if (is(key, "energy_sources") || (key && !strncmp(key, "device_consumption", 18))) *p = (*p)->next;
      else p = &(*p)->next;
    }
  Text t = {.max = LONG_MAX_TEXT};
  add(&t, "Energy settings:\n");
  render(&t, r, 0, 8);
  return finish(&t);
}

static int32_t config_read(const JValue *input) {
  const char *area = json_str(input, "area", "");
  if (is(area, "entities")) return config_entities(input);
  if (is(area, "devices")) return config_devices(input);
  if (is(area, "areas") || is(area, "floors") || is(area, "labels")) return config_areas();
  if (is(area, "integrations")) return config_integrations(input);
  if (is(area, "repairs")) return config_repairs();
  if (is(area, "system_log")) return config_log(input);
  if (is(area, "addons")) return config_addons();
  if (is(area, "energy")) return config_energy();
  if (is(area, "core")) return config_simple("{\"type\":\"get_config\"}", "Core configuration:");
  return say("area must be one of entities, devices, areas, integrations, repairs, system_log, addons, energy, core.");
}

/* ---- Automations, scripts, scenes ---- */

static const char *kind_in(const JValue *input) {
  const char *k = json_str(input, "kind", "automation");
  return is(k, "script") || is(k, "scene") ? k : "automation";
}

/* The config id of an entity of the kind: the attribute id (automations, scenes), the object id (scripts). */
static const char *config_id_of(const JValue *e, const char *kind) {
  if (is(kind, "script")) return json_str(e, "entity_id", "script.") + 7;
  return json_str(json_get(e, "attributes"), "id", NULL);
}

/* The entity of a kind by entity id, config id or name; NULL (problem set) when none. */
static JValue *find_item(const char *kind, const char *wanted) {
  for (JValue *e = states ? states->child : NULL; e; e = e->next) {
    const char *eid = json_str(e, "entity_id", "");
    if (!domain_is(eid, kind)) continue;
    if (is(eid, wanted) || is(config_id_of(e, kind), wanted)) return e;
  }
  const char *eid = find_entity(wanted, kind);
  return eid ? state_of(eid) : NULL;
}

/* GET /api/config/<kind>/config/<id>: the configuration, or NULL with *status (404: not from the editor). */
static JValue *item_config(const char *kind, const char *id, int32_t *status) {
  if (!safe_id(id)) {
    *status = 404;
    return NULL;
  }
  char path[300];
  snprintf(path, sizeof path, "/api/config/%s/config/%s", kind, id);
  JValue *r = rest("GET", path, NULL, status, NULL);
  return *status == 200 ? r : NULL;
}

static int32_t automations_list(const char *kind, const char *query, int limit) {
  Text t = {.max = LONG_MAX_TEXT}, lines = {.max = LONG_MAX_TEXT};
  int count = 0, shown = 0;
  for (JValue *e = states->child; e; e = e->next) {
    const char *eid = json_str(e, "entity_id", "");
    if (!domain_is(eid, kind)) continue;
    if (query && !contains(eid, query) && !contains(name_of(e), query)) continue;
    count++;
    if (shown >= limit) continue;
    shown++;
    JValue *a = json_get(e, "attributes");
    add(&lines, "- %s \"%s\"", eid, name_of(e));
    const char *cid = config_id_of(e, kind);
    if (cid && !is(kind, "script")) add(&lines, ", id %s", cid);
    if (!is(kind, "scene")) add(&lines, ", %s", json_str(e, "state", "?"));
    if (json_str(a, "mode", NULL)) add(&lines, ", mode %s", json_str(a, "mode", ""));
    if (json_str(a, "last_triggered", NULL)) add(&lines, ", last run %.19s", json_str(a, "last_triggered", ""));
    if (is(kind, "scene") && !is(json_str(e, "state", ""), "unknown")) add(&lines, ", last on %.19s", json_str(e, "state", ""));
    add(&lines, "\n");
  }
  add(&t, "%d %ss%s", count, kind, query ? " fit" : "");
  if (shown < count) add(&t, ", the first %d (limit)", shown);
  add(&t, ":\n");
  put(&t, lines.s ? lines.s : "", lines.len);
  t.cut |= lines.cut;
  if (count) add(&t, "With id: the whole configuration and the last runs.\n");
  return finish(&t);
}

static void trace_step(Text *t, const char *path, const JValue *step) {
  add(t, "- %s", path);
  const char *when = json_str(step, "timestamp", NULL);
  if (when) add(t, " %.19s", when);
  const char *err = json_str(step, "error", NULL);
  if (err) add(t, " ERROR %s", err);
  JValue *result = json_get(step, "result");
  if (result && result->child) {
    add(t, ": ");
    Text r = {.max = 600};
    jout(&r, result, NULL);
    add(t, "%s%s", r.s ? r.s : "", r.cut ? "…" : "");
  }
  add(t, "\n");
}

static int32_t automations_trace(const char *kind, const char *item, const char *run) {
  Text cmd = {.max = 1000};
  add(&cmd, "{\"type\":\"trace/get\",\"domain\":\"%s\",\"item_id\":", kind);
  jstr(&cmd, item);
  add(&cmd, ",\"run_id\":");
  jstr(&cmd, run);
  add(&cmd, "}");
  JValue *r = ws1(cmd.s);
  if (!r) return say_problem();
  Text t = {.max = LONG_MAX_TEXT};
  JValue *ts = json_get(r, "timestamp");
  add(&t, "Run %s of %s.%s: %s, %s", run, kind, item, json_str(r, "state", "?"), json_str(r, "script_execution", "?"));
  if (ts) add(&t, ", %.19s to %.19s", json_str(ts, "start", "?"), json_str(ts, "finish", "?"));
  add(&t, "\n");
  if (json_str(r, "error", NULL)) add(&t, "Error: %s\n", json_str(r, "error", ""));
  if (json_str(r, "trigger", NULL)) add(&t, "Trigger: %s\n", json_str(r, "trigger", ""));
  add(&t, "Steps:\n");
  JValue *trace = json_get(r, "trace");
  for (JValue *p = trace ? trace->child : NULL; p; p = p->next)
    for (JValue *s = p->child; s; s = s->next) trace_step(&t, p->key, s);
  JValue *ctx = json_get(r, "context");
  if (ctx) add(&t, "Context: %s\n", json_str(ctx, "id", "?"));
  return finish(&t);
}

static int32_t automations_read(const JValue *input) {
  const char *kind = kind_in(input);
  const char *id = json_str(input, "id", NULL), *run = json_str(input, "run", NULL);
  int32_t status;
  if (!load(&status)) return explain(status);
  if (!id) return automations_list(kind, json_str(input, "query", NULL), limit_of(input, 300));
  JValue *e = find_item(kind, id);
  if (!e) return say_problem();
  const char *eid = json_str(e, "entity_id", "");
  const char *cid = config_id_of(e, kind);
  if (run) {
    if (!cid) return say("This item has no id, so Home Assistant keeps no runs of it.");
    return automations_trace(kind, cid, run);
  }
  Text t = {.max = LONG_MAX_TEXT};
  add(&t, "%s \"%s\"", eid, name_of(e));
  if (!is(kind, "scene")) add(&t, ", %s", json_str(e, "state", "?"));
  if (json_str(json_get(e, "attributes"), "last_triggered", NULL))
    add(&t, ", last run %.19s", json_str(json_get(e, "attributes"), "last_triggered", ""));
  add(&t, "\n");
  JValue *config = cid ? item_config(kind, cid, &status) : NULL;
  if (config) {
    add(&t, "id %s, editable with automations.change. Configuration:\n", cid);
  } else if (!is(kind, "scene")) {
    Text cmd = {.max = 600};
    add(&cmd, "{\"type\":\"%s/config\",\"entity_id\":", kind);
    jstr(&cmd, eid);
    add(&cmd, "}");
    JValue *r = ws1(cmd.s);
    config = r ? json_get(r, "config") : NULL;
    add(&t, "Defined in YAML outside the editor, so automations.change cannot save it. Configuration:\n");
  }
  if (config) {
    Text c = {.max = 40000};
    jout(&c, config, NULL);
    put(&t, c.s ? c.s : "", c.len);
    if (c.cut) add(&t, "…");
    add(&t, "\n");
  } else {
    add(&t, "Home Assistant did not give its configuration.\n");
  }
  if (cid && !is(kind, "scene")) {
    Text cmd = {.max = 600};
    add(&cmd, "{\"type\":\"trace/list\",\"domain\":\"%s\",\"item_id\":", kind);
    jstr(&cmd, cid);
    add(&cmd, "}");
    JValue *runs = ws1(cmd.s);
    int n = 0;
    for (JValue *r = runs ? runs->child : NULL; r; r = r->next) n++;
    add(&t, "Last runs (%d, newest last; run gives the steps):\n", n);
    int skip = n > 10 ? n - 10 : 0;
    for (JValue *r = runs ? runs->child : NULL; r; r = r->next) {
      if (skip-- > 0) continue;
      JValue *ts = json_get(r, "timestamp");
      add(&t, "- run %s, %.19s, %s, %s", json_str(r, "run_id", "?"), json_str(ts, "start", "?"), json_str(r, "state", "?"),
          json_str(r, "script_execution", "?"));
      if (json_str(r, "error", NULL)) add(&t, ", error: %s", json_str(r, "error", ""));
      if (json_str(r, "trigger", NULL)) add(&t, ", trigger: %s", json_str(r, "trigger", ""));
      add(&t, "\n");
    }
  }
  return finish(&t);
}

/* ---- data.read ---- */

static int32_t data_states(const JValue *input) {
  int32_t status;
  if (!load(&status)) return explain(status);
  const char *entity = json_str(input, "entity", NULL), *query = json_str(input, "query", NULL);
  Text t = {.max = LONG_MAX_TEXT};
  if (entity) {
    const char *eid = find_entity(entity, NULL);
    if (!eid) return say_problem();
    JValue *e = state_of(eid);
    add(&t, "%s: %s (changed %.19s, updated %.19s)\nattributes:\n", eid, json_str(e, "state", "?"),
        json_str(e, "last_changed", "?"), json_str(e, "last_updated", "?"));
    render(&t, json_get(e, "attributes"), 2, 5);
    return finish(&t);
  }
  int limit = limit_of(input, 300), count = 0, shown = 0;
  Text lines = {.max = LONG_MAX_TEXT};
  for (JValue *e = states->child; e; e = e->next) {
    const char *eid = json_str(e, "entity_id", "");
    if (query && !contains(eid, query) && !contains(name_of(e), query)) continue;
    count++;
    if (shown >= limit) continue;
    shown++;
    const char *s = json_str(e, "state", "?");
    const char *unit = json_str(json_get(e, "attributes"), "unit_of_measurement", NULL);
    add(&lines, "- %s: %s%s%s", eid, secret_text(s) ? HIDDEN : s, unit ? " " : "", unit ? unit : "");
    if (!is(name_of(e), eid)) add(&lines, " (%s)", name_of(e));
    add(&lines, "\n");
  }
  add(&t, "%d %s%s", count, count == 1 ? "entity" : "entities", query ? " fit" : "");
  if (shown < count) add(&t, ", the first %d (limit)", shown);
  add(&t, ":\n");
  put(&t, lines.s ? lines.s : "", lines.len);
  t.cut |= lines.cut;
  return finish(&t);
}

static int32_t data_history(const JValue *input) {
  int32_t status;
  if (!load(&status)) return explain(status);
  const char *eid = find_entity(json_str(input, "entity", NULL), NULL);
  if (!eid) return say_problem();
  if (!safe_entity(eid)) return say("This entity has no history.");
  char from[48], to[48];
  if (!period_of(input, from, to)) return say_problem();
  Text path = {.max = 1000};
  add(&path, "/api/history/period/");
  qenc(&path, from);
  add(&path, "?filter_entity_id=%s&end_time=", eid);
  qenc(&path, to);
  add(&path, "&minimal_response&no_attributes");
  JValue *log = rest("GET", path.s, NULL, &status, NULL);
  if (status != 200 || !log) return explain(status);
  int limit = limit_of(input, 300), n = 0;
  JValue *rows = log->child;
  for (JValue *p = rows ? rows->child : NULL; p; p = p->next) n++;
  Text t = {.max = LONG_MAX_TEXT};
  add(&t, "%s from %s to %s: %d changes", eid, from, to, n);
  int skip = n > limit ? n - limit : 0;
  if (skip) add(&t, ", the last %d (limit)", limit);
  add(&t, ":\n");
  for (JValue *p = rows ? rows->child : NULL; p; p = p->next) {
    if (skip-- > 0) continue;
    add(&t, "- %.19s %s\n", json_str(p, "last_changed", json_str(p, "last_updated", "?")), json_str(p, "state", "?"));
  }
  return finish(&t);
}

static void ms_iso(Text *t, const JValue *v) {
  if (v && v->type == J_NUMBER) {
    char when[32];
    iso(when, (time_t)(v->number / 1000));
    add(t, "%s", when);
  } else if (v && v->type == J_STRING) add(t, "%.19s", v->string);
  else add(t, "?");
}

static int32_t data_statistics(const JValue *input) {
  const char *stat = json_str(input, "statistic", NULL), *query = json_str(input, "query", NULL);
  if (!stat) {
    JValue *r = ws1("{\"type\":\"recorder/list_statistic_ids\"}");
    if (!r) return say_problem();
    int limit = limit_of(input, 300), count = 0, shown = 0;
    Text t = {.max = LONG_MAX_TEXT}, lines = {.max = LONG_MAX_TEXT};
    for (JValue *s = r->child; s; s = s->next) {
      const char *id = json_str(s, "statistic_id", "");
      if (query && !contains(id, query) && !contains(json_str(s, "name", ""), query)) continue;
      count++;
      if (shown >= limit) continue;
      shown++;
      add(&lines, "- %s", id);
      if (json_str(s, "name", NULL)) add(&lines, " \"%s\"", json_str(s, "name", ""));
      const char *unit = json_str(s, "statistics_unit_of_measurement", json_str(s, "display_unit_of_measurement", NULL));
      if (unit) add(&lines, ", %s", unit);
      add(&lines, ", %s%s%s\n", json_str(s, "source", "?"), json_true(s, "has_mean") || json_str(s, "mean_type", NULL) ? ", mean" : "",
          json_true(s, "has_sum") ? ", sum" : "");
    }
    add(&t, "%d long-term statistics%s", count, query ? " fit" : "");
    if (shown < count) add(&t, ", the first %d (limit)", shown);
    add(&t, ":\n");
    put(&t, lines.s ? lines.s : "", lines.len);
    t.cut |= lines.cut;
    return finish(&t);
  }
  char from[48], to[48];
  if (!period_of(input, from, to)) return say_problem();
  const char *span = json_str(input, "span", "day");
  const char *period = json_str(input, "period", is(span, "hour") ? "5minute" : is(span, "day") ? "hour"
                                                  : is(span, "year") ? "month" : "day");
  Text cmd = {.max = 4000};
  add(&cmd, "{\"type\":\"recorder/statistics_during_period\",\"start_time\":");
  jstr(&cmd, from);
  add(&cmd, ",\"end_time\":");
  jstr(&cmd, to);
  add(&cmd, ",\"period\":");
  jstr(&cmd, period);
  add(&cmd, ",\"types\":[\"mean\",\"min\",\"max\",\"sum\",\"change\",\"state\"],\"statistic_ids\":[");
  /* Several statistics, separated by commas. */
  char ids[600];
  snprintf(ids, sizeof ids, "%s", stat);
  int first = 1;
  for (char *s = strtok(ids, ", "); s; s = strtok(NULL, ", ")) {
    add(&cmd, first ? "" : ",");
    jstr(&cmd, s);
    first = 0;
  }
  add(&cmd, "]}");
  JValue *r = ws1(cmd.s);
  if (!r) return say_problem();
  Text t = {.max = LONG_MAX_TEXT};
  int limit = limit_of(input, 400);
  add(&t, "Statistics per %s from %s to %s:\n", period, from, to);
  if (!r->child) add(&t, "(no values; config.read does not list statistics, data.read statistics without statistic does)\n");
  for (JValue *s = r->child; s; s = s->next) {
    int n = 0;
    for (JValue *p = s->child; p; p = p->next) n++;
    add(&t, "%s (%d rows%s):\n", s->key, n, n > limit ? ", the last ones (limit)" : "");
    int skip = n > limit ? n - limit : 0;
    for (JValue *p = s->child; p; p = p->next) {
      if (skip-- > 0) continue;
      add(&t, "- ");
      ms_iso(&t, json_get(p, "start"));
      static const char *const keys[] = {"mean", "min", "max", "state", "sum", "change"};
      for (size_t k = 0; k < 6; k++) {
        JValue *v = json_get(p, keys[k]);
        if (v && v->type == J_NUMBER) add(&t, " %s %.4g", keys[k], v->number);
      }
      add(&t, "\n");
    }
  }
  return finish(&t);
}

static int32_t data_logbook(const JValue *input) {
  int32_t status;
  char from[48], to[48];
  if (!period_of(input, from, to)) return say_problem();
  Text path = {.max = 1000};
  add(&path, "/api/logbook/");
  qenc(&path, from);
  add(&path, "?end_time=");
  qenc(&path, to);
  const char *entity = json_str(input, "entity", NULL);
  if (entity) {
    if (!load(&status)) return explain(status);
    const char *eid = find_entity(entity, NULL);
    if (!eid) return say_problem();
    add(&path, "&entity=%s", eid);
  }
  JValue *log = rest("GET", path.s, NULL, &status, NULL);
  if (status != 200 || !log) return explain(status);
  const char *query = json_str(input, "query", NULL);
  int limit = limit_of(input, 200), n = 0;
  for (JValue *p = log->child; p; p = p->next)
    if (!query || contains(json_str(p, "name", ""), query) || contains(json_str(p, "message", ""), query) ||
        contains(json_str(p, "entity_id", ""), query))
      n++;
  Text t = {.max = LONG_MAX_TEXT};
  add(&t, "Logbook from %s to %s: %d entries", from, to, n);
  int skip = n > limit ? n - limit : 0;
  if (skip) add(&t, ", the last %d (limit)", limit);
  add(&t, ":\n");
  for (JValue *p = log->child; p; p = p->next) {
    if (query && !contains(json_str(p, "name", ""), query) && !contains(json_str(p, "message", ""), query) &&
        !contains(json_str(p, "entity_id", ""), query))
      continue;
    if (skip-- > 0) continue;
    add(&t, "- %.19s %s", json_str(p, "when", "?"), json_str(p, "name", json_str(p, "entity_id", "?")));
    if (json_str(p, "message", NULL)) add(&t, " %s", json_str(p, "message", ""));
    else if (json_str(p, "state", NULL)) add(&t, " → %s", json_str(p, "state", ""));
    if (json_str(p, "context_event_type", NULL) || json_str(p, "context_name", NULL))
      add(&t, " (by %s)", json_str(p, "context_name", json_str(p, "context_event_type", "")));
    add(&t, "\n");
  }
  return finish(&t);
}

static int32_t data_template(const JValue *input) {
  const char *tpl = json_str(input, "template", NULL);
  if (!tpl || !*tpl) return say("Give the template, for example {{ states('sun.sun') }}.");
  Text body = {.max = 20000};
  add(&body, "{\"template\":");
  jstr(&body, tpl);
  add(&body, "}");
  int32_t status;
  char *raw;
  JValue *r = rest("POST", "/api/template", body.s, &status, &raw);
  if (status != 200) {
    rest_problem(status, r, raw);
    return say_problem();
  }
  Text t = {.max = LONG_MAX_TEXT};
  add(&t, "%s", secret_text(raw) ? HIDDEN : (raw ? raw : ""));
  return finish(&t);
}

static int32_t data_actions(const JValue *input) {
  const char *query = json_str(input, "query", NULL);
  int32_t status;
  JValue *r = rest("GET", "/api/services", NULL, &status, NULL);
  if (status != 200 || !r) return explain(status);
  Text t = {.max = LONG_MAX_TEXT};
  const char *dot = query ? strchr(query, '.') : NULL;
  if (dot) {
    for (JValue *d = r->child; d; d = d->next) {
      const char *domain = json_str(d, "domain", "");
      if (strlen(domain) != (size_t)(dot - query) || strncmp(domain, query, dot - query)) continue;
      JValue *s = json_get(json_get(d, "services"), dot + 1);
      if (!s) break;
      add(&t, "%s: %s\n%s\n", query, json_str(s, "name", ""), json_str(s, "description", ""));
      if (json_get(s, "target")) {
        add(&t, "target:\n");
        render(&t, json_get(s, "target"), 2, 4);
      }
      if (json_get(s, "response")) {
        add(&t, "response:\n");
        render(&t, json_get(s, "response"), 2, 2);
      }
      add(&t, "fields:\n");
      render(&t, json_get(s, "fields"), 2, 5);
      return finish(&t);
    }
    return say("No such action. data.read actions with part of the name lists them.");
  }
  int limit = limit_of(input, 400), count = 0, shown = 0;
  Text lines = {.max = LONG_MAX_TEXT};
  for (JValue *d = r->child; d; d = d->next) {
    const char *domain = json_str(d, "domain", "");
    for (JValue *s = json_get(d, "services") ? json_get(d, "services")->child : NULL; s; s = s->next) {
      if (query && !contains(domain, query) && !contains(s->key, query) && !contains(json_str(s, "name", ""), query)) continue;
      count++;
      if (shown >= limit) continue;
      shown++;
      add(&lines, "- %s.%s", domain, s->key);
      if (json_str(s, "name", NULL) && *json_str(s, "name", "")) add(&lines, ": %s", json_str(s, "name", ""));
      add(&lines, "\n");
    }
  }
  add(&t, "%d actions%s", count, query ? " fit" : "");
  if (shown < count) add(&t, ", the first %d (limit)", shown);
  add(&t, ":\n");
  put(&t, lines.s ? lines.s : "", lines.len);
  t.cut |= lines.cut;
  add(&t, "With query domain.action: its fields.\n");
  return finish(&t);
}

static int32_t data_read(const JValue *input) {
  const char *what = json_str(input, "what", "");
  if (is(what, "states")) return data_states(input);
  if (is(what, "history")) return data_history(input);
  if (is(what, "statistics")) return data_statistics(input);
  if (is(what, "logbook")) return data_logbook(input);
  if (is(what, "template")) return data_template(input);
  if (is(what, "actions")) return data_actions(input);
  return say("what must be one of states, history, statistics, logbook, template, actions.");
}

/* ---- api.read and api.change ---- */

/* A WebSocket command that only reads, judged by its last part (config/entity_registry/list → list). */
static int ws_reads(const char *type) {
  if (!strncmp(type, "auth/", 5) && !is(type, "auth/current_user")) return 0;
  if (contains(type, "subscribe")) return 0;
  const char *last = strrchr(type, '/');
  last = last ? last + 1 : type;
  static const char *const starts[] = {"get", "list", "info", "search", "related", "config", "validate",
                                       "statistics_during_period", "statistic_during_period", "history_during_period",
                                       "find", "current_user", "ping"};
  for (size_t i = 0; i < sizeof starts / sizeof *starts; i++)
    if (!strncmp(last, starts[i], strlen(starts[i]))) return 1;
  return 0;
}

/* The command of type with fields; NULL with problem set. */
static char *ws_command(const JValue *input) {
  const char *type = json_str(input, "type", "");
  if (!*type || strlen(type) > 120) {
    snprintf(problem, sizeof problem, "Give the type of the command, for example config/entity_registry/list.");
    return NULL;
  }
  Text cmd = {.max = 200000};
  add(&cmd, "{\"type\":");
  jstr(&cmd, type);
  const JValue *fields = json_get(input, "fields");
  for (const JValue *f = fields && fields->type == J_OBJECT ? fields->child : NULL; f; f = f->next) {
    if (is(f->key, "id") || is(f->key, "type")) continue;
    add(&cmd, ",");
    jstr(&cmd, f->key);
    add(&cmd, ":");
    jraw(&cmd, f);
  }
  add(&cmd, "}");
  if (cmd.cut) {
    snprintf(problem, sizeof problem, "The command is too large.");
    return NULL;
  }
  return cmd.s;
}

/* A REST path below /api/; NULL with problem set. */
static const char *api_path(const JValue *input) {
  const char *path = json_str(input, "path", "");
  if (strncmp(path, "/api/", 5) || strstr(path, "..") || strchr(path, ' ') || strlen(path) > 400) {
    snprintf(problem, sizeof problem, "path must start with /api/, for example /api/config.");
    return NULL;
  }
  return path;
}

static int32_t api_read(const JValue *input) {
  Text t = {.max = LONG_MAX_TEXT};
  if (json_str(input, "type", NULL)) {
    const char *type = json_str(input, "type", "");
    if (!ws_reads(type))
      return say("This command may change something; api.read sends only commands that read (get…, list…, info, "
                 "search, config …). Use api.change.");
    char *cmd = ws_command(input);
    if (!cmd) return say_problem();
    JValue *r = ws1(cmd);
    if (!r) return say_problem();
    add(&t, "%s:\n", type);
    if (json_true(input, "json")) jout(&t, r, NULL);
    else render(&t, r, 0, 8);
    return finish(&t);
  }
  const char *path = api_path(input);
  if (!path) return say_problem();
  if (strstr(path, "/config_entries/") && strstr(path, "/flow/"))
    return say("Read an open setup with setup.read open_setups and its id: passwords in the form stay hidden there.");
  if (strstr(path, "/api/camera_proxy") || strstr(path, "/api/image_proxy"))
    return say("Pictures of cameras are not read here.");
  int32_t status;
  char *raw;
  JValue *r = rest("GET", path, NULL, &status, &raw);
  if (status != 200) {
    rest_problem(status, r, raw);
    return say_problem();
  }
  add(&t, "GET %s:\n", path);
  if (!r) add(&t, "%.50000s\n", secret_text(raw) ? HIDDEN : (raw ? raw : ""));
  else if (json_true(input, "json")) jout(&t, r, NULL);
  else render(&t, r, 0, 8);
  return finish(&t);
}

static int32_t api_change(const JValue *input) {
  Text t = {.max = LONG_MAX_TEXT};
  if (json_str(input, "type", NULL)) {
    char *cmd = ws_command(input);
    if (!cmd) return say_problem();
    if (preview_mode) {
      JValue *c = json_parse(cmd, strlen(cmd));
      add(&t, "Would send the command %s to Home Assistant:\n", json_str(input, "type", ""));
      jout(&t, c, NULL);
      add(&t, "\n");
      return finish(&t);
    }
    JValue *r = ws1(cmd);
    if (!r) return say_problem();
    add(&t, "Done: %s.\n", json_str(input, "type", ""));
    if (!empty_value(r)) render(&t, r, 0, 6);
    return finish(&t);
  }
  const char *method = json_str(input, "method", "POST");
  if (!is(method, "POST") && !is(method, "DELETE")) return say("method must be POST or DELETE.");
  const char *path = api_path(input);
  if (!path) return say_problem();
  const JValue *body = json_get(input, "body");
  Text b = {.max = 100000};
  if (body) jraw(&b, body);
  if (b.cut) return say("The body is too large.");
  if (holds_hidden(body)) return say("The body holds (hidden): send the real value or leave that field out.");
  int32_t status;
  char *raw;
  if (preview_mode) {
    add(&t, "Would send %s %s to Home Assistant", method, path);
    if (body) {
      add(&t, " with:\n");
      jout(&t, body, NULL);
      add(&t, "\n");
    } else add(&t, ".\n");
    if (strstr(path, "/api/config/")) {
      JValue *now = rest("GET", path, NULL, &status, NULL);
      if (status == 200 && now) {
        add(&t, "Now:\n");
        jout(&t, now, NULL);
        add(&t, "\n");
      }
    }
    return finish(&t);
  }
  JValue *r = rest(method, path, b.len ? b.s : NULL, &status, &raw);
  if (status < 200 || status >= 300) {
    rest_problem(status, r, raw);
    return say_problem();
  }
  add(&t, "Done: %s %s.\n", method, path);
  if (r && !empty_value(r)) render(&t, r, 0, 6);
  return finish(&t);
}

/* ---- home.change ---- */

/* The entities a target names, with their state now, for the preview. */
static void target_states(Text *t, const JValue *target, const JValue *data) {
  const JValue *ids = json_get(target, "entity_id");
  if (!ids) ids = json_get(data, "entity_id");
  if (!ids) return;
  const JValue *one = ids->type == J_ARRAY ? ids->child : ids;
  for (; one; one = ids->type == J_ARRAY ? one->next : NULL) {
    if (one->type != J_STRING) continue;
    JValue *e = state_of(one->string);
    if (!e) {
      add(t, "  %s: unknown entity\n", one->string);
      continue;
    }
    add(t, "  %s (%s): now %s", one->string, name_of(e), json_str(e, "state", "?"));
    Value v[MAX_VALUES];
    int n = values_of(e, v);
    for (int i = 0; i < n; i++)
      if (v[i].attr) {
        add(t, ", %s ", v[i].name);
        value_text(t, e, &v[i]);
      }
    add(t, "\n");
  }
}

static int32_t change_call(const JValue *input) {
  const char *name = json_str(input, "call", "");
  const char *dot = strchr(name, '.');
  if (!dot || dot == name || !dot[1] || !safe_entity(name))
    return say("call names the action as domain.action, for example light.turn_on (data.read actions lists them).");
  const JValue *target = json_get(input, "target"), *data = json_get(input, "data");
  if (holds_hidden(data)) return say("data holds (hidden): send the real value or leave that field out.");
  int32_t status;
  if (!load(&status)) return explain(status);
  Text t = {.max = LONG_MAX_TEXT};
  if (preview_mode) {
    add(&t, "Would call %s", name);
    if (target) {
      add(&t, " on ");
      jout(&t, target, NULL);
    }
    if (data) {
      add(&t, " with ");
      jout(&t, data, NULL);
    }
    add(&t, ".\n");
    target_states(&t, target, data);
    return finish(&t);
  }
  Text body = {.max = 100000};
  add(&body, "{");
  int first = 1;
  for (const JValue *f = data && data->type == J_OBJECT ? data->child : NULL; f; f = f->next) {
    add(&body, first ? "" : ",");
    jstr(&body, f->key);
    add(&body, ":");
    jraw(&body, f);
    first = 0;
  }
  for (const JValue *f = target && target->type == J_OBJECT ? target->child : NULL; f; f = f->next) {
    add(&body, first ? "" : ",");
    jstr(&body, f->key);
    add(&body, ":");
    jraw(&body, f);
    first = 0;
  }
  add(&body, "}");
  Text path = {.max = 400};
  add(&path, "/api/services/%.*s/%s%s", (int)(dot - name), name, dot + 1, json_true(input, "response") ? "?return_response" : "");
  char *raw;
  JValue *r = rest("POST", path.s, body.s, &status, &raw);
  if (status != 200) {
    rest_problem(status, r, raw);
    return say_problem();
  }
  add(&t, "Called %s.\n", name);
  JValue *changed = json_true(input, "response") ? json_get(r, "changed_states") : r;
  if (json_true(input, "response") && json_get(r, "service_response")) {
    add(&t, "Response:\n");
    render(&t, json_get(r, "service_response"), 2, 8);
  }
  int n = 0;
  for (JValue *e = changed ? changed->child : NULL; e; e = e->next) n++;
  if (n) add(&t, "Changed now:\n");
  for (JValue *e = changed ? changed->child : NULL; e; e = e->next)
    add(&t, "  %s: %s\n", json_str(e, "entity_id", "?"), json_str(e, "state", "?"));
  return finish(&t);
}

static void before_after(Text *t, const char *what, const char *before, const char *after) {
  add(t, "  %s: %s → %s\n", what, before && *before ? before : "-", after && *after ? after : "-");
}

/* Label ids of the input "labels" (names or ids) as a JSON list; NULL with problem set. */
static char *labels_json(const JValue *labels, Text *names) {
  Text j = {.max = 4000};
  add(&j, "[");
  for (const JValue *l = labels ? labels->child : NULL; l; l = l->next) {
    if (l->type != J_STRING) continue;
    const char *id = reg_find(label_reg, "label_id", l->string, "label");
    if (!id) return NULL;
    add(&j, "%s", l == labels->child ? "" : ",");
    jstr(&j, id);
    add(names, "%s%s", names->len ? ", " : "", label_name_of(id));
  }
  add(&j, "]");
  return j.s;
}

static int32_t change_entity(const JValue *input) {
  int32_t status;
  if (!load(&status)) return explain(status);
  const char *eid = find_entity(json_str(input, "entity", NULL), NULL);
  if (!eid) return say_problem();
  Text get = {.max = 600};
  add(&get, "{\"type\":\"config/entity_registry/get\",\"entity_id\":");
  jstr(&get, eid);
  add(&get, "}");
  const char *cmds[] = {get.s, "{\"type\":\"config/area_registry/list\"}", "{\"type\":\"config/label_registry/list\"}"};
  if (!ws_run(cmds, 3)) return say_problem();
  if (!ws_ok(0)) return say("This entity is not in the registry (it has no unique id), so it cannot be renamed or moved.");
  JValue *e = ws_res(0);
  area_reg = ws_res(1);
  label_reg = ws_res(2);
  Text upd = {.max = 8000}, t = {.max = LONG_MAX_TEXT};
  add(&upd, "{\"type\":\"config/entity_registry/update\",\"entity_id\":");
  jstr(&upd, eid);
  add(&t, "%s %s (%s):\n", preview_mode ? "Would change" : "Changed", eid, name_of(state_of(eid)));
  int changes = 0;
  JValue *name = json_get(input, "name");
  if (name && name->type == J_STRING) {
    add(&upd, ",\"name\":");
    if (*name->string) jstr(&upd, name->string);
    else add(&upd, "null");
    before_after(&t, "name", json_str(e, "name", json_str(e, "original_name", NULL)),
                 *name->string ? name->string : json_str(e, "original_name", "(the integration's name)"));
    changes++;
  }
  JValue *area = json_get(input, "area");
  if (area && area->type == J_STRING) {
    const char *id = *area->string ? reg_find(area_reg, "area_id", area->string, "area") : NULL;
    if (*area->string && !id) return say_problem();
    add(&upd, ",\"area_id\":");
    if (id) jstr(&upd, id);
    else add(&upd, "null");
    before_after(&t, "area", area_name_of(json_str(e, "area_id", NULL)), id ? area_name_of(id) : "(the device's area)");
    changes++;
  }
  JValue *labels = json_get(input, "labels");
  if (labels && labels->type == J_ARRAY) {
    Text names = {.max = 2000}, old = {.max = 2000};
    char *j = labels_json(labels, &names);
    if (!j) return say_problem();
    add(&upd, ",\"labels\":%s", j);
    labels_text(&old, json_get(e, "labels"));
    before_after(&t, "labels", old.s, names.s);
    changes++;
  }
  JValue *icon = json_get(input, "icon");
  if (icon && icon->type == J_STRING) {
    add(&upd, ",\"icon\":");
    if (*icon->string) jstr(&upd, icon->string);
    else add(&upd, "null");
    before_after(&t, "icon", json_str(e, "icon", NULL), icon->string);
    changes++;
  }
  JValue *dis = json_get(input, "disabled");
  if (dis && (dis->type == J_TRUE || dis->type == J_FALSE)) {
    add(&upd, ",\"disabled_by\":%s", dis->type == J_TRUE ? "\"user\"" : "null");
    before_after(&t, "disabled", json_str(e, "disabled_by", NULL) ? "yes" : "no", dis->type == J_TRUE ? "yes" : "no");
    changes++;
  }
  JValue *hid = json_get(input, "hidden");
  if (hid && (hid->type == J_TRUE || hid->type == J_FALSE)) {
    add(&upd, ",\"hidden_by\":%s", hid->type == J_TRUE ? "\"user\"" : "null");
    before_after(&t, "hidden", json_str(e, "hidden_by", NULL) ? "yes" : "no", hid->type == J_TRUE ? "yes" : "no");
    changes++;
  }
  const char *new_id = json_str(input, "new_entity_id", NULL);
  if (new_id) {
    if (!safe_entity(new_id) || !strchr(new_id, '.') || strncmp(new_id, eid, (size_t)(strchr(eid, '.') - eid + 1)))
      return say("new_entity_id must keep the domain, for example light.kitchen_ceiling.");
    add(&upd, ",\"new_entity_id\":");
    jstr(&upd, new_id);
    before_after(&t, "entity id", eid, new_id);
    if (preview_mode) add(&t, "  Automations, scripts and dashboards that use %s must be changed too.\n", eid);
    changes++;
  }
  JValue *aliases = json_get(input, "aliases");
  if (aliases && aliases->type == J_ARRAY) {
    add(&upd, ",\"aliases\":");
    jraw(&upd, aliases);
    Text old = {.max = 2000}, now = {.max = 2000};
    jout(&old, json_get(e, "aliases"), NULL);
    jout(&now, aliases, NULL);
    before_after(&t, "aliases", old.s, now.s);
    changes++;
  }
  add(&upd, "}");
  if (!changes) return say("Name what changes: name, area, labels, icon, disabled, hidden, new_entity_id or aliases.");
  if (preview_mode) return finish(&t);
  if (!ws1(upd.s)) return say_problem();
  return finish(&t);
}

static int32_t change_device(const JValue *input) {
  const char *wanted = json_str(input, "device", NULL);
  if (!wanted) return say("Name the device (its id or name; config.read devices lists them).");
  const char *cmds[] = {"{\"type\":\"config/device_registry/list\"}", "{\"type\":\"config/area_registry/list\"}",
                        "{\"type\":\"config/label_registry/list\"}"};
  if (!ws_run(cmds, 3)) return say_problem();
  area_reg = ws_res(1);
  label_reg = ws_res(2);
  JValue *dev = NULL;
  int n = 0;
  for (JValue *d = ws_res(0) ? ws_res(0)->child : NULL; d && !dev; d = d->next)
    if (is(json_str(d, "id", NULL), wanted)) dev = d;
  for (JValue *d = ws_res(0) ? ws_res(0)->child : NULL; d && !dev; d = d->next) {
    const char *name = json_str(d, "name_by_user", json_str(d, "name", ""));
    if (strlen(name) == strlen(wanted) && contains(name, wanted)) dev = d;
  }
  if (!dev) {
    JValue *last = NULL;
    for (JValue *d = ws_res(0) ? ws_res(0)->child : NULL; d; d = d->next)
      if (contains(json_str(d, "name_by_user", json_str(d, "name", "")), wanted)) {
        last = d;
        n++;
      }
    if (n == 1) dev = last;
    else if (n) return say("Several devices fit; name one exactly or by its id (config.read devices).");
    else return say("No device fits; config.read devices lists them.");
  }
  const char *id = json_str(dev, "id", "");
  const char *now_name = json_str(dev, "name_by_user", json_str(dev, "name", "?"));
  Text upd = {.max = 8000}, t = {.max = LONG_MAX_TEXT};
  add(&upd, "{\"type\":\"config/device_registry/update\",\"device_id\":");
  jstr(&upd, id);
  add(&t, "%s the device %s [%s]:\n", preview_mode ? "Would change" : "Changed", now_name, id);
  int changes = 0;
  JValue *name = json_get(input, "name");
  if (name && name->type == J_STRING) {
    add(&upd, ",\"name_by_user\":");
    if (*name->string) jstr(&upd, name->string);
    else add(&upd, "null");
    before_after(&t, "name", now_name, *name->string ? name->string : json_str(dev, "name", "(the integration's name)"));
    changes++;
  }
  JValue *area = json_get(input, "area");
  if (area && area->type == J_STRING) {
    const char *aid = *area->string ? reg_find(area_reg, "area_id", area->string, "area") : NULL;
    if (*area->string && !aid) return say_problem();
    add(&upd, ",\"area_id\":");
    if (aid) jstr(&upd, aid);
    else add(&upd, "null");
    before_after(&t, "area", area_name_of(json_str(dev, "area_id", NULL)), aid ? area_name_of(aid) : NULL);
    if (preview_mode) add(&t, "  Its entities without an area of their own move with it.\n");
    changes++;
  }
  JValue *labels = json_get(input, "labels");
  if (labels && labels->type == J_ARRAY) {
    Text names = {.max = 2000}, old = {.max = 2000};
    char *j = labels_json(labels, &names);
    if (!j) return say_problem();
    add(&upd, ",\"labels\":%s", j);
    labels_text(&old, json_get(dev, "labels"));
    before_after(&t, "labels", old.s, names.s);
    changes++;
  }
  JValue *dis = json_get(input, "disabled");
  if (dis && (dis->type == J_TRUE || dis->type == J_FALSE)) {
    add(&upd, ",\"disabled_by\":%s", dis->type == J_TRUE ? "\"user\"" : "null");
    before_after(&t, "disabled", json_str(dev, "disabled_by", NULL) ? "yes" : "no", dis->type == J_TRUE ? "yes" : "no");
    changes++;
  }
  add(&upd, "}");
  if (!changes) return say("Name what changes: name, area, labels or disabled.");
  if (preview_mode) return finish(&t);
  if (!ws1(upd.s)) return say_problem();
  return finish(&t);
}

static int32_t change_create(const JValue *input, const char *what) {
  const char *name = json_str(input, "name", NULL);
  if (!name || !*name) return say("Give the name.");
  Text cmd = {.max = 2000}, t = {.max = 2000};
  add(&cmd, "{\"type\":\"config/%s_registry/create\",\"name\":", what);
  jstr(&cmd, name);
  if (is(what, "area") && json_str(input, "floor", NULL)) {
    const char *cmds[] = {"{\"type\":\"config/floor_registry/list\"}"};
    if (!ws_run(cmds, 1)) return say_problem();
    const char *fid = reg_find(ws_res(0), "floor_id", json_str(input, "floor", ""), "floor");
    if (!fid) return say_problem();
    add(&cmd, ",\"floor_id\":");
    jstr(&cmd, fid);
  }
  if (json_str(input, "icon", NULL)) {
    add(&cmd, ",\"icon\":");
    jstr(&cmd, json_str(input, "icon", ""));
  }
  add(&cmd, "}");
  if (preview_mode) {
    add(&t, "Would create the %s \"%s\"", what, name);
    if (json_str(input, "floor", NULL)) add(&t, " on the floor %s", json_str(input, "floor", ""));
    add(&t, ". Before: there is none of that name.\n");
    return finish(&t);
  }
  JValue *r = ws1(cmd.s);
  if (!r) return say_problem();
  add(&t, "Created the %s \"%s\" [%s].\n", what, name, json_str(r, is(what, "area") ? "area_id" : is(what, "floor") ? "floor_id" : "label_id", "?"));
  return finish(&t);
}

static int32_t change_energy(const JValue *input) {
  const JValue *prefs = json_get(input, "prefs");
  if (!prefs || prefs->type != J_OBJECT || !prefs->child)
    return say("prefs holds the lists that change, each as a whole (config.read energy shows them now).");
  JValue *now = ws1("{\"type\":\"energy/get_prefs\"}");
  if (!now) return say_problem();
  const char *const *lists = energy_lists(now);
  for (const JValue *p = prefs->child; p; p = p->next) {
    int known = 0;
    for (int i = 0; lists[i]; i++) known |= is(p->key, lists[i]);
    if (!known) {
      Text m = {0};
      add(&m, "In this version of Home Assistant prefs knows only %s, %s and %s (config.read energy shows them now).",
          lists[0], lists[1], lists[2]);
      return say(m.s);
    }
  }
  Text t = {.max = LONG_MAX_TEXT};
  add(&t, "%s the energy settings:\n", preview_mode ? "Would change" : "Changed");
  for (const JValue *p = prefs->child; p; p = p->next) {
    add(&t, "%s before:\n", p->key);
    jout(&t, json_get(now, p->key), NULL);
    add(&t, "\n%s after:\n", p->key);
    jout(&t, p, NULL);
    add(&t, "\n");
  }
  if (preview_mode) return finish(&t);
  Text cmd = {.max = 200000};
  add(&cmd, "{\"type\":\"energy/save_prefs\"");
  for (const JValue *p = prefs->child; p; p = p->next) {
    add(&cmd, ",");
    jstr(&cmd, p->key);
    add(&cmd, ":");
    jraw(&cmd, p);
  }
  add(&cmd, "}");
  if (!ws1(cmd.s)) return say_problem();
  return finish(&t);
}

static int32_t change_reload(const JValue *input) {
  const char *wanted = json_str(input, "integration", NULL);
  if (!wanted) return say("Name the integration: its entry id, title or domain (config.read integrations).");
  JValue *r = ws1("{\"type\":\"config_entries/get\"}");
  if (!r) return say_problem();
  JValue *entry = NULL;
  int n = 0;
  for (JValue *e = r->child; e && !entry; e = e->next)
    if (is(json_str(e, "entry_id", NULL), wanted)) entry = e;
  if (!entry)
    for (JValue *e = r->child; e; e = e->next) {
      const char *title = json_str(e, "title", ""), *domain = json_str(e, "domain", "");
      if ((strlen(title) == strlen(wanted) && contains(title, wanted)) || is(domain, wanted)) {
        entry = e;
        n++;
      }
    }
  if (!entry) return say("No integration entry fits; config.read integrations lists them.");
  if (n > 1) return say("Several entries fit; name one by its entry id (config.read integrations).");
  const char *id = json_str(entry, "entry_id", "");
  Text t = {.max = 2000};
  if (preview_mode) {
    add(&t, "Would reload the integration %s \"%s\" [%s], now %s. Its entities are unavailable for a moment.\n",
        json_str(entry, "domain", "?"), json_str(entry, "title", "?"), id, json_str(entry, "state", "?"));
    return finish(&t);
  }
  if (!safe_id(id)) return say("The entry id is not valid.");
  char path[300];
  snprintf(path, sizeof path, "/api/config/config_entries/entry/%s/reload", id);
  int32_t status;
  char *raw;
  JValue *a = rest("POST", path, NULL, &status, &raw);
  if (status != 200) {
    rest_problem(status, a, raw);
    return say_problem();
  }
  add(&t, "Reloaded %s \"%s\".%s\n", json_str(entry, "domain", "?"), json_str(entry, "title", "?"),
      json_true(a, "require_restart") ? " Home Assistant needs a restart for it to take effect." : "");
  return finish(&t);
}

static int32_t home_change(const JValue *input) {
  const char *action = json_str(input, "action", "");
  if (is(action, "call_action")) return change_call(input);
  if (is(action, "entity_update")) return change_entity(input);
  if (is(action, "device_update")) return change_device(input);
  if (is(action, "area_create")) return change_create(input, "area");
  if (is(action, "floor_create")) return change_create(input, "floor");
  if (is(action, "label_create")) return change_create(input, "label");
  if (is(action, "energy_update")) return change_energy(input);
  if (is(action, "integration_reload")) return change_reload(input);
  return say("Unknown action.");
}

#include "setup.h"

/* ---- automations.change ---- */

/* The top-level keys that differ between two configurations. */
static void changed_keys(Text *t, const JValue *old, const JValue *now) {
  int n = 0;
  for (const JValue *c = now ? now->child : NULL; c; c = c->next) {
    const JValue *o = json_get(old, c->key);
    Text a = {.max = 100000}, b = {.max = 100000};
    jraw(&a, o);
    jraw(&b, c);
    if (!o || !a.s || !b.s || strcmp(a.s, b.s)) add(t, "%s%s", n++ ? ", " : "", c->key);
  }
  for (const JValue *o = old ? old->child : NULL; o; o = o->next)
    if (!json_get(now, o->key)) add(t, "%s%s (removed)", n++ ? ", " : "", o->key);
  if (!n) add(t, "nothing");
}

/* A script id from its alias: lower case letters, digits and _. */
static void slug(char out[64], const char *alias) {
  size_t n = 0;
  for (const unsigned char *p = (const unsigned char *)alias; *p && n < 60; p++) {
    char c = (char)*p;
    if (c >= 'A' && c <= 'Z') c += 32;
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out[n++] = c;
    else if (n && out[n - 1] != '_') out[n++] = '_';
  }
  while (n && out[n - 1] == '_') n--;
  out[n] = 0;
}

static int32_t automation_change(const JValue *input) {
  const char *kind = kind_in(input), *action = json_str(input, "action", "");
  const char *wanted = json_str(input, "id", NULL);
  int32_t status;
  /* Several items of one call share the states. */
  if (!(capture && states) && !load(&status)) return explain(status);
  JValue *e = wanted ? find_item(kind, wanted) : NULL;
  const char *eid = e ? json_str(e, "entity_id", "") : NULL;
  const char *cid = e ? config_id_of(e, kind) : NULL;
  Text t = {.max = LONG_MAX_TEXT};

  if (is(action, "enable") || is(action, "disable") || is(action, "run")) {
    if (!e) return wanted ? say_problem() : say("Name it with id (entity id, id or name).");
    if (!is(kind, "automation") && !is(action, "run")) return say("Only automations are switched on and off.");
    const char *svc = is(action, "enable") ? "automation/turn_on" : is(action, "disable") ? "automation/turn_off"
                    : is(kind, "automation") ? "automation/trigger" : is(kind, "script") ? "script/turn_on" : "scene/turn_on";
    if (preview_mode) {
      add(&t, "Would %s %s \"%s\"", is(action, "run") ? (is(kind, "scene") ? "activate" : "run") : is(action, "enable") ? "switch on" : "switch off",
          eid, name_of(e));
      if (!is(kind, "scene")) add(&t, ", now %s", json_str(e, "state", "?"));
      add(&t, is(action, "run") && is(kind, "automation") ? ". Its actions run now, its conditions are skipped.\n" : ".\n");
      return finish(&t);
    }
    Text path = {.max = 200}, body = {.max = 400};
    add(&path, "/api/services/%s", svc);
    add(&body, "{\"entity_id\":");
    jstr(&body, eid);
    add(&body, "}");
    char *raw;
    JValue *r = rest("POST", path.s, body.s, &status, &raw);
    if (status != 200) {
      rest_problem(status, r, raw);
      return say_problem();
    }
    add(&t, "Done: %s %s.\n", is(action, "run") ? "ran" : is(action, "enable") ? "switched on" : "switched off", eid);
    return finish(&t);
  }

  if (!is(action, "save") && !is(action, "delete")) return say("action must be save, delete, enable, disable or run.");
  if (wanted && !e) {
    /* A new item may come with its own id. */
    if (!is(action, "save") || !safe_id(wanted)) return say_problem();
    cid = wanted;
  }
  JValue *old = cid ? item_config(kind, cid, &status) : NULL;
  if (e && !old) {
    if (status == 404)
      return say("This one is defined in YAML outside the editor of Home Assistant, so it cannot be changed here.");
    return explain(status);
  }
  if (is(action, "delete")) {
    if (!old) return say("Name what to delete with id.");
    if (preview_mode) {
      add(&t, "Would delete %s \"%s\" (id %s). Its configuration now:\n", eid ? eid : kind, e ? name_of(e) : cid, cid);
      jout(&t, old, NULL);
      add(&t, "\n");
      return finish(&t);
    }
    char path[300];
    snprintf(path, sizeof path, "/api/config/%s/config/%s", kind, cid);
    char *raw;
    JValue *r = rest("DELETE", path, NULL, &status, &raw);
    if (status != 200) {
      rest_problem(status, r, raw);
      return say_problem();
    }
    add(&t, "Deleted %s \"%s\" (id %s).\n", eid ? eid : kind, e ? name_of(e) : cid, cid);
    return finish(&t);
  }

  JValue *config = json_get(input, "config");
  if (!config || config->type != J_OBJECT || !config->child)
    return say("config holds the whole configuration as Home Assistant's editor saves it (automations.read shows one).");
  if (holds_hidden(config) && !restore_hidden(config, old))
    return say("config holds (hidden) where the old configuration has no value: send the real value there.");
  char made[64];
  if (!cid) {
    if (is(kind, "script")) {
      slug(made, json_str(config, "alias", ""));
      if (!*made) return say("A new script needs an alias or an id.");
      for (JValue *x = states->child; x; x = x->next)
        if (domain_is(json_str(x, "entity_id", ""), "script") && is(json_str(x, "entity_id", "") + 7, made))
          return say("A script with this id exists; give another alias or id, or name it with id to change it.");
    } else {
      static long long last;
      struct timespec ts;
      clock_gettime(CLOCK_REALTIME, &ts);
      long long now = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
      last = now > last ? now : last + 1; /* two of one call never share an id */
      snprintf(made, sizeof made, "%lld", last);
    }
    cid = made;
  }
  const char *label = json_str(config, "alias", json_str(config, "name", cid));
  if (preview_mode) {
    if (old) {
      add(&t, "Would change %s \"%s\" (%s, id %s). Changes: ", kind, label, eid ? eid : "-", cid);
      changed_keys(&t, old, config);
      add(&t, "\nBefore:\n");
      jout(&t, old, NULL);
      add(&t, "\nAfter:\n");
    } else {
      add(&t, "Would create the %s \"%s\" (id %s). Before: new.\nAfter:\n", kind, label, cid);
    }
    jout(&t, config, NULL);
    add(&t, "\n");
    return finish(&t);
  }
  Text body = {.max = 200000};
  jraw(&body, config);
  if (body.cut) return say("The configuration is too large.");
  char path[300];
  snprintf(path, sizeof path, "/api/config/%s/config/%s", kind, cid);
  char *raw;
  JValue *r = rest("POST", path, body.s, &status, &raw);
  if (status != 200) {
    rest_problem(status, r, raw);
    return say_problem();
  }
  add(&t, "%s the %s \"%s\" (id %s). Home Assistant reloads it at once; automations.read shows it.\n",
      old ? "Saved" : "Created", kind, label, cid);
  return finish(&t);
}

/* One item, or with items several, each as if it were called alone; one that fails does not stop the others. */
static int32_t automations_change(const JValue *input) {
  JValue *items = json_get(input, "items");
  if (!items) return automation_change(input);
  const char *action = json_str(input, "action", "");
  if (!is(action, "save") && !is(action, "delete")) return say("items goes with save and delete.");
  if (json_get(input, "id") || json_get(input, "config")) return say("Give either items or one id and config, not both.");
  int n = 0, failed = 0;
  for (JValue *i = items->child; i; i = i->next) n++;
  if (!n || n > 50) return say("items holds 1 to 50 entries.");
  Text all = {.max = LONG_MAX_TEXT};
  long begin = seconds_now();
  capture = &all;
  for (JValue *i = items->child; i; i = i->next) {
    if (seconds_now() - begin > 80) {
      add(&all, "Not reached in time, send again: %s\n", json_str(i, "id", json_str(json_get(i, "config"), "alias", "?")));
      failed++;
      continue;
    }
    JValue act = {.type = J_STRING, .string = (char *)action, .key = (char *)"action"};
    JValue kind = {.type = J_STRING, .string = (char *)kind_in(json_get(i, "kind") ? i : input), .key = (char *)"kind"};
    JValue one = *i;
    act.next = &kind;
    kind.next = i->child;
    one.child = &act;
    capture_failed = 0;
    if (capture->len) add(&all, "\n");
    automation_change(&one);
    if (capture_failed) {
      add(&all, " (%s)\n", json_str(i, "id", json_str(json_get(i, "config"), "alias", "?")));
      failed++;
    }
  }
  capture = NULL;
  if (preview_mode && all.cut) return say("The preview of so many does not fit into one answer. Send fewer at once.");
  all.cut = 0;
  all.max += 200;
  add(&all, "\n%d of %d %s.\n", n - failed, n, preview_mode ? "would be sent" : "done");
  return failed == n ? say(all.s) : finish(&all);
}

/* ---- ABI ---- */

/* ---- How Home Assistant is doing (service 1, ADR 0004 of CustosHome) ---- */

#define CORE "home_assistant:core"

static int32_t service_unreadable(const char *question, int32_t status) {
  service_begin(question);
  if (strcmp(question, "items")) return service_send(1);
  ServiceItem it = service_item(CORE, "Home Assistant", "app");
  char detail[40];
  snprintf(detail, sizeof detail, "HTTP %d", (int)status);
  if (status == 401 || status == 403) service_because(&it, "unknown", "access_denied", NULL);
  else if (status == -2) service_because(&it, "unknown", "certificate_changed", NULL);
  else if (status < 0) service_because(&it, "down", "not_reachable", NULL);
  else service_because(&it, "unknown", "answer_unusable", detail);
  service_put(&it);
  return service_send(1);
}

/* What only the WebSocket API tells; -1: this user may not read it, or it did not answer. */
typedef struct {
  int repairs, urgent, failed;
  char domains[160]; /* the integrations that failed, by domain */
  JValue *issues, *entries;
} Troubles;

static int open_issue(const JValue *i) { return !json_str(i, "dismissed_version", NULL) && !json_true(i, "ignored"); }

static int entry_failed(const JValue *e) {
  const char *state = json_str(e, "state", "");
  return !json_str(e, "disabled_by", NULL) && (is(state, "setup_error") || is(state, "setup_retry") ||
                                               is(state, "migration_error") || is(state, "failed_unload"));
}

static Troubles troubles(void) {
  Troubles x = {.repairs = -1, .urgent = -1, .failed = -1};
  const char *cmds[] = {"{\"type\":\"repairs/list_issues\"}", "{\"type\":\"config_entries/get\"}"};
  if (!ws_run(cmds, 2)) return x;
  JValue *issues = ws_ok(0) ? json_get(ws_res(0), "issues") : NULL;
  if (issues && issues->type == J_ARRAY) {
    x.issues = issues;
    x.repairs = x.urgent = 0;
    for (JValue *i = issues->child; i; i = i->next) {
      if (!open_issue(i)) continue;
      x.repairs++;
      x.urgent += is(json_str(i, "severity", ""), "critical") || is(json_str(i, "severity", ""), "error");
    }
  }
  JValue *entries = ws_ok(1) ? ws_res(1) : NULL;
  if (entries && entries->type == J_ARRAY) {
    x.entries = entries;
    x.failed = 0;
    for (JValue *e = entries->child; e; e = e->next) {
      if (!entry_failed(e)) continue;
      size_t n = strlen(x.domains);
      const char *domain = json_str(e, "domain", "?");
      if (!strstr(x.domains, domain) && n + strlen(domain) + 3 < sizeof x.domains)
        snprintf(x.domains + n, sizeof x.domains - n, "%s%s", n ? ", " : "", domain);
      x.failed++;
    }
  }
  return x;
}

/* Where a person opens Home Assistant: as it says itself (Settings, System, Network), else the address of the
 * connection, which serves the same pages. */
static const char *surface(const JValue *config) {
  const char *own = service_browser(json_str(config, "external_url", NULL));
  if (!own) own = service_browser(json_str(config, "internal_url", NULL));
  return own ? own : service_browser(address);
}

static int32_t service_items(void) {
  int32_t status;
  JValue *config = call("GET", "/api/config", NULL, &status);
  if (!config) return service_unreadable("items", status);
  ServiceItem it = service_item(CORE, "Home Assistant", "app");
  it.version = json_str(config, "version", NULL);
  it.github = "home-assistant/core";
  /* What Home Assistant found out itself; there is no such entity without its Supervisor. */
  JValue *update = call("GET", "/api/states/update.home_assistant_core_update", NULL, &status);
  if (is(json_str(update, "state", ""), "on") || is(json_str(update, "state", ""), "off")) {
    it.reported = 1;
    it.update = is(json_str(update, "state", ""), "on");
    if (it.update) it.newest = json_str(json_get(update, "attributes"), "latest_version", NULL);
  }
  const char *state = json_str(config, "state", NULL);
  if (state && strcmp(state, "RUNNING")) service_because(&it, "unknown", "starting", state);
  Troubles x = troubles();
  if (x.failed > 0) service_because(&it, "degraded", "integration_failed", x.domains);
  if (x.urgent > 0) {
    char detail[20];
    snprintf(detail, sizeof detail, "%d", x.urgent);
    service_because(&it, "degraded", "repair_needed", detail);
  }
  service_begin_at("items", surface(config));
  service_put(&it);
  return service_send(0);
}

/* ---- The entries behind the numbers ---- */

/* A device of the device registry that is not disabled, as its entities make it look. */
typedef struct {
  const JValue *device;
  const char *id;
  int active, unavailable; /* its entities that are not disabled and have a state */
} Device;

/* All there is to say, read before the answer is written: writing may take several rounds (service_fit). */
static struct {
  const char *browser;
  Troubles troubles;
  JValue *titles; /* the titles of repairs, in the language of Home Assistant */
  Device *devices;
  int device_count; /* -1: the registries could not be read */
  int backup;       /* 1: `last_backup` holds when; 0: there is none; -1: it cannot be found out */
  char last_backup[32];
} seen;

static int by_entity_id(const void *a, const void *b) {
  return strcmp(json_str(*(JValue *const *)a, "entity_id", ""), json_str(*(JValue *const *)b, "entity_id", ""));
}

static int by_device_id(const void *a, const void *b) {
  return strcmp(((const Device *)a)->id, ((const Device *)b)->id);
}

/* When Home Assistant last backed itself up, from the sensor of its integration Backup. Its entity id can be renamed,
 * so the registry says which one it is. The state is a time in UTC, or "unknown" as long as there was no backup. */
static void load_backup(const JValue *entities) {
  for (const JValue *e = entities->child; e; e = e->next) {
    if (!is(json_str(e, "platform", ""), "backup") ||
        !is(json_str(e, "translation_key", ""), "last_successful_automatic_backup"))
      continue;
    const char *when = json_str(state_of(json_str(e, "entity_id", "")), "state", "");
    if (is(when, "unknown")) seen.backup = 0;
    else if (strlen(when) == 25 && when[10] == 'T' && is(when + 19, "+00:00")) {
      snprintf(seen.last_backup, sizeof seen.last_backup, "%.19sZ", when);
      seen.backup = 1;
    }
    return;
  }
}

/* The devices as Home Assistant counts them, each with how many of its entities are unavailable. */
static void load_devices(void) {
  seen.device_count = -1;
  const char *cmds[] = {"{\"type\":\"config/device_registry/list\"}", "{\"type\":\"config/entity_registry/list\"}",
                        "{\"type\":\"config/area_registry/list\"}"};
  if (!ws_run(cmds, 3)) return;
  JValue *devices = ws_ok(0) ? ws_res(0) : NULL, *entities = ws_ok(1) ? ws_res(1) : NULL;
  if (entities && entities->type == J_ARRAY) load_backup(entities);
  if (!devices || devices->type != J_ARRAY || !entities || entities->type != J_ARRAY) return;
  area_reg = ws_ok(2) ? ws_res(2) : NULL;

  size_t n = 0, m = 0;
  for (JValue *d = devices->child; d; d = d->next) n++;
  for (JValue *e = states->child; e; e = e->next) m++;
  seen.devices = calloc(n + 1, sizeof *seen.devices);
  JValue **sorted = calloc(m + 1, sizeof *sorted);
  if (!seen.devices || !sorted) return;
  int count = 0;
  for (JValue *d = devices->child; d; d = d->next) {
    const char *id = json_str(d, "id", NULL);
    if (id && !json_str(d, "disabled_by", NULL)) seen.devices[count++] = (Device){.device = d, .id = id};
  }
  qsort(seen.devices, (size_t)count, sizeof *seen.devices, by_device_id);
  m = 0;
  for (JValue *e = states->child; e; e = e->next) sorted[m++] = e;
  qsort(sorted, m, sizeof *sorted, by_entity_id);

  for (JValue *e = entities->child; e; e = e->next) {
    Device wanted = {.id = json_str(e, "device_id", NULL)};
    if (!wanted.id || json_str(e, "disabled_by", NULL)) continue;
    Device *d = bsearch(&wanted, seen.devices, (size_t)count, sizeof *seen.devices, by_device_id);
    const JValue *key = e;
    JValue **state = d ? bsearch(&key, sorted, m, sizeof *sorted, by_entity_id) : NULL;
    if (!state) continue;
    d->active++;
    d->unavailable += !reachable(*state);
  }
  seen.device_count = count;
}

/* Every entity counts: one that answers, even with "unknown", shows that the device is there. */
static int device_gone(const Device *d) { return d->active > 0 && d->unavailable == d->active; }

/* Asks for the titles of the open repairs; without them their key has to do. */
static void load_titles(const char *language) {
  Text cmd = {.max = 8000};
  add(&cmd, "{\"type\":\"frontend/get_translations\",\"category\":\"issues\",\"language\":");
  jstr(&cmd, language);
  add(&cmd, ",\"integration\":[");
  int n = 0;
  for (JValue *i = seen.troubles.issues->child; i; i = i->next) {
    if (!open_issue(i)) continue;
    add(&cmd, n++ ? "," : "");
    jstr(&cmd, json_str(i, "issue_domain", json_str(i, "domain", "")));
  }
  add(&cmd, "]}");
  if (n && !cmd.cut) seen.titles = json_get(ws1(cmd.s), "resources");
}

/* The title of a repair as Home Assistant shows it, its {placeholders} filled in. */
static void repair_name(Text *t, const JValue *i) {
  const char *domain = json_str(i, "issue_domain", json_str(i, "domain", "?"));
  const char *which = json_str(i, "translation_key", json_str(i, "issue_id", "?"));
  char key[400];
  snprintf(key, sizeof key, "component.%s.issues.%s.title", domain, which);
  const char *title = json_str(seen.titles, key, NULL);
  if (!title) {
    add(t, "%s: %s", domain, which);
    return;
  }
  for (const char *p = title; *p;) {
    size_t n = strcspn(p, "{");
    put(t, p, n);
    p += n;
    if (!*p) break;
    const char *end = strchr(p, '}');
    char name[80] = "";
    if (end && (size_t)(end - p) < sizeof name) snprintf(name, sizeof name, "%.*s", (int)(end - p - 1), p + 1);
    const JValue *value = *name ? json_get(json_get(i, "translation_placeholders"), name) : NULL;
    if (value) {
      scalar_text(t, value);
      p = end + 1;
    } else put(t, p++, 1);
  }
}

/* An error text without what may be secret in the addresses it names: a sign-in before the @, the query after the ?. */
static void without_secrets(Text *t, const char *s) {
  while (*s) {
    size_t n = strcspn(s, " \t\r\n");
    const char *scheme = strstr(s, "://");
    if (scheme && scheme < s + n) {
      const char *host = scheme + 3, *end = s + n;
      const char *query = memchr(host, '?', (size_t)(end - host));
      if (query) end = query;
      for (const char *p = host; p < end; p++)
        if (*p == '@') host = p + 1;
      put(t, s, (size_t)(scheme + 3 - s));
      put(t, host, (size_t)(end - host));
    } else put(t, s, n);
    s += n;
    n = strspn(s, " \t\r\n");
    if (n && s[n]) put(t, " ", 1);
    s += n;
  }
}

static void affected_updates(void) {
  service_affected_begin();
  for (JValue *e = states->child; e; e = e->next)
    if (domain_is(json_str(e, "entity_id", ""), "update") && is(json_str(e, "state", ""), "on"))
      service_affect(json_str(e, "entity_id", ""), name_of(e),
                     json_str(json_get(e, "attributes"), "latest_version", NULL), "/config/updates", NULL);
  service_affected_end();
}

static void affected_repairs(void) {
  service_affected_begin();
  for (JValue *i = seen.troubles.issues->child; i; i = i->next) {
    if (!open_issue(i)) continue;
    Text id = {0}, name = {0};
    add(&id, "%s/%s", json_str(i, "domain", "?"), json_str(i, "issue_id", "?"));
    repair_name(&name, i);
    service_affect(id.s, name.s, json_str(i, "severity", NULL), "/config/repairs", NULL);
  }
  service_affected_end();
}

static void affected_integrations(void) {
  service_affected_begin();
  for (JValue *e = seen.troubles.entries->child; e; e = e->next) {
    if (!entry_failed(e)) continue;
    /* The title of an integration that signs in somewhere is often the mail address of the account. */
    const char *domain = json_str(e, "domain", "?"), *title = json_str(e, "title", "");
    Text path = {0}, why = {0};
    add(&path, "/config/integrations/integration/");
    qenc(&path, domain);
    without_secrets(&why, json_str(e, "reason", ""));
    service_affect(json_str(e, "entry_id", domain), *title && !strchr(title, '@') ? title : domain, why.s, path.s, NULL);
  }
  service_affected_end();
}

static void affected_devices(void) {
  service_affected_begin();
  for (int i = 0; i < seen.device_count; i++) {
    const Device *d = &seen.devices[i];
    if (!device_gone(d)) continue;
    const char *name = json_str(d->device, "name_by_user", NULL);
    if (!name || !*name) name = json_str(d->device, "name", json_str(d->device, "model", NULL));
    Text path = {0};
    add(&path, "/config/devices/device/");
    qenc(&path, d->id);
    service_affect(d->id, name, area_name_of(json_str(d->device, "area_id", NULL)), path.s, NULL);
  }
  service_affected_end();
}

static void put_sensors(void) {
  const Troubles *x = &seen.troubles;
  int entities = 0, off = 0, updates = 0, gone = 0;
  for (JValue *e = states->child; e; e = e->next) {
    if (is_device(e)) {
      entities++;
      off += !reachable(e);
    }
    updates += domain_is(json_str(e, "entity_id", ""), "update") && is(json_str(e, "state", ""), "on");
  }
  for (int i = 0; i < seen.device_count; i++) gone += device_gone(&seen.devices[i]);
  int known = seen.device_count >= 0;
  service_begin_at("sensors", seen.browser);
  service_number("home_assistant:updates", CORE, "Updates waiting", "Wartende Updates", 1, updates, NULL,
                 "{\"max\":0}");
  affected_updates();
  service_number("home_assistant:repairs", CORE, "Open repairs", "Offene Reparaturen", x->repairs >= 0, x->repairs,
                 NULL, "{\"max\":0}");
  if (x->issues) affected_repairs();
  service_number("home_assistant:failed_integrations", CORE, "Integrations that do not load",
                 "Integrationen, die nicht laden", x->failed >= 0, x->failed, NULL, "{\"max\":0}");
  if (x->entries) affected_integrations();
  service_number("home_assistant:registry_devices", CORE, "Devices", "Geräte", known, seen.device_count, NULL, NULL);
  service_number("home_assistant:unreachable_devices", CORE, "Devices not reachable", "Nicht erreichbare Geräte", known,
                 gone, NULL, NULL);
  if (known) affected_devices();
  service_number("home_assistant:devices", CORE, "Entities", "Entitäten", 1, entities, NULL, NULL);
  service_number("home_assistant:unreachable", CORE, "Entities not reachable", "Nicht erreichbare Entitäten", 1, off,
                 NULL, NULL);
  if (seen.backup >= 0) {
    service_sensor("home_assistant:last_backup", CORE, "Last backup", "Letzte Sicherung");
    service_raw(",\"value\":");
    service_str(seen.backup ? seen.last_backup : NULL);
    service_raw(",\"unit\":null}");
  }
}

static int32_t service_sensors(void) {
  int32_t status;
  if (!load(&status)) return service_unreadable("sensors", status);
  JValue *config = call("GET", "/api/config", NULL, &status);
  seen.browser = config ? surface(config) : NULL;
  seen.device_count = seen.backup = -1;
  seen.troubles = troubles();
  /* Without an answer to the first question the WebSocket API is not there; asking again would only take time. */
  if (seen.troubles.issues || seen.troubles.entries) load_devices();
  if (seen.troubles.repairs > 0) load_titles(json_str(config, "language", "en"));
  service_fit(put_sensors);
  return service_send(0);
}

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
  preview_mode = json_true(call_json, "preview");
  if (!strcmp(tool, "service.items")) return service_items();
  if (!strcmp(tool, "service.sensors")) return service_sensors();
  if (!strcmp(tool, "config.read")) return config_read(in);
  if (!strcmp(tool, "automations.read")) return automations_read(in);
  if (!strcmp(tool, "data.read")) return data_read(in);
  if (!strcmp(tool, "api.read")) return api_read(in);
  if (!strcmp(tool, "home.change")) return home_change(in);
  if (!strcmp(tool, "automations.change")) return automations_change(in);
  if (!strcmp(tool, "setup.read")) return setup_read(in);
  if (!strcmp(tool, "setup.change")) return setup_change(in);
  if (!strcmp(tool, "integrations.change")) return integrations_change(in);
  if (!strcmp(tool, "dashboards.change")) return dashboards_change(in);
  if (!strcmp(tool, "api.change")) return api_change(in);
  return fail("Unknown tool.");
}
