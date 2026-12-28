/*
 * The zigbee2mqtt package of CustosHome: reads Zigbee2MQTT in the home network over the WebSocket of its frontend,
 * never through a cloud. Level 1 of the smart home tools of CustosHome (docs/smart-home-tools.md there): rooms,
 * devices, scenes and system, every tool kind "read".
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"devices.list","input":{...},"preview":false,
 *    "settings":{"address":"http://192.168.1.50:8080","token":"…"}}
 * and gets {"text": "…", "data": {…}} through `result`: the same content for the assistant and as data.
 *
 * Right after the WebSocket at <address>/api opens, Zigbee2MQTT sends everything it knows: the retained bridge
 * topics (bridge/info, bridge/state, bridge/devices, bridge/groups, <device>/availability) and the last state of
 * every device. The package reads that once with `net_ws`, sends nothing and closes.
 *
 * Zigbee2MQTT has no rooms; a friendly name like "Kitchen/Ceiling lamp" (its own convention for topics) puts the
 * device in the room "Kitchen". Kinds of device and values follow Matter (device types, clusters); what has no place
 * there stays under "other" with Zigbee2MQTT's own name.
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

IMPORT("net_ws") int32_t basis_net_ws(const char *json, int32_t len, const char *body, int32_t body_len);
IMPORT("answer_length") int32_t basis_answer_length(void);
IMPORT("answer_read") int32_t basis_answer_read(char *to, int32_t max);
IMPORT("result") int32_t basis_result(const char *text, int32_t len);
IMPORT("log") int32_t basis_log(int32_t level, const char *text, int32_t len);

/* The result may hold at most 64,000 characters: text and data share it. */
#define PART_MAX 29000
#define PREFIX "zigbee2mqtt:"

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
    size_t cap = t->cap ? t->cap * 2 : 1024;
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

static void jopt(Text *t, const char *s) {
  if (s && *s) jstr(t, s);
  else put(t, "null", 4);
}

/* A number as JSON: whole numbers without decimals, others with up to 3 significant digits after rounding. */
static void jnum(Text *t, double v) {
  if (!isfinite(v)) put(t, "null", 4);
  else if (v == floor(v) && fabs(v) < 1e15) add(t, "%.0f", v);
  else add(t, "%.4g", v);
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

/* ---- What Zigbee2MQTT sends when the WebSocket opens ---- */

typedef struct {
  const char *topic;
  JValue *payload;
} Message;

static Message *messages;
static int message_count;
static JValue *info, *bridge_devices, *bridge_groups;
static const char *bridge_state;

static const char *state_word(const JValue *payload) {
  if (!payload) return NULL;
  if (payload->type == J_STRING) return payload->string;
  return json_str(payload, "state", NULL);
}

/* Reads the snapshot; 0, or an answer already sent (1 + its return code). */
static int32_t load(const char *address, const char *token, int32_t *sent) {
  Text url = {0};
  /* http → ws, https → wss; the path of the frontend (base_url) stays. */
  add(&url, "ws%s/api", address + 4);
  if (token && *token) {
    add(&url, "?token=");
    for (const unsigned char *p = (const unsigned char *)token; *p; p++) {
      if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("-_.~", *p))
        add(&url, "%c", *p);
      else
        add(&url, "%%%02X", *p);
    }
  }
  Text request = {0};
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"quiet_ms\":400,\"max_ms\":15000}");
  int32_t status = basis_net_ws(request.s, (int32_t)request.len, NULL, 0);
  if (status != 101) {
    *sent = status == -2   ? say("CustosHome refuses the address of Zigbee2MQTT: confirm it again under Settings of the package.")
            : status == -3 ? say("Zigbee2MQTT sent more than CustosHome reads at once (10 MB).")
                           : say("Zigbee2MQTT cannot be reached at the address in the settings. Is its frontend on (frontend: true)?");
    return 1;
  }
  int32_t len = basis_answer_length();
  char *body = malloc((size_t)len + 1);
  if (!body) {
    *sent = fail("Out of memory.");
    return 1;
  }
  size_t got = (size_t)basis_answer_read(body, len);
  body[got] = 0;
  JValue *snap = json_parse(body, got);
  if (!snap) {
    *sent = fail("The snapshot is not JSON.");
    return 1;
  }
  double close = json_num(snap, "close", 0);
  if (close == 4401) {
    *sent = say("Zigbee2MQTT does not accept the token (4401). Set the auth_token of its frontend under Settings of the package.");
    return 1;
  }
  JValue *list = json_get(snap, "messages");
  int n = 0;
  for (JValue *m = list ? list->child : NULL; m; m = m->next) n++;
  messages = calloc((size_t)n + 1, sizeof *messages);
  if (!messages) {
    *sent = fail("Out of memory.");
    return 1;
  }
  for (JValue *m = list ? list->child : NULL; m; m = m->next) {
    if (m->type != J_STRING) continue;
    JValue *msg = json_parse(m->string, strlen(m->string));
    const char *topic = json_str(msg, "topic", NULL);
    if (!topic) continue;
    JValue *payload = json_get(msg, "payload");
    if (!strcmp(topic, "bridge/info")) info = payload;
    else if (!strcmp(topic, "bridge/devices")) bridge_devices = payload;
    else if (!strcmp(topic, "bridge/groups")) bridge_groups = payload;
    else if (!strcmp(topic, "bridge/state")) bridge_state = state_word(payload);
    else if (strncmp(topic, "bridge/", 7)) {
      messages[message_count].topic = topic;
      messages[message_count].payload = payload;
      message_count++;
    }
  }
  if (!bridge_devices) {
    *sent = say("Zigbee2MQTT answered, but sent no device list. Is it running and connected to its coordinator?");
    return 1;
  }
  return 0;
}

/* The last message on a topic: a device's state is its friendly name, availability below it. */
static JValue *payload_of(const char *topic) {
  JValue *found = NULL;
  for (int i = 0; i < message_count; i++)
    if (!strcmp(messages[i].topic, topic)) found = messages[i].payload;
  return found;
}

/* ---- Kinds and values after Matter ---- */

typedef struct {
  const char *name; /* standard value */
  const char *unit; /* NULL: yes/no or text */
  int kind;         /* 'b' yes/no, 'n' number, 's' text */
  int b;
  double n;
  const char *s;
} Value;

typedef struct {
  const char *name;
  const char *unit;
  const JValue *v;
} Other;

typedef struct {
  const JValue *raw;  /* entry of bridge/devices */
  const char *ieee;
  const char *full;   /* friendly name */
  char *room;         /* before the last "/", or NULL */
  const char *name;   /* after the last "/" */
  const char *kind;
  const char *model, *vendor, *description, *power;
  int reachable;      /* 1, 0, -1 unknown */
  char changed[32];   /* last_seen as ISO 8601, or "" */
  Value values[24];
  int nvalues;
  Other other[48];
  int nother;
} Device;

static Device *devices;
static int device_count;

/* Exposes of a device, the features of lights, switches, climate … included. */
typedef struct {
  const char *types[16]; /* light, switch, climate, cover, lock, fan */
  int ntypes;
  const JValue *props[96];
  int nprops;
} Exposes;

static void walk_exposes(const JValue *list, Exposes *x) {
  for (const JValue *e = list ? list->child : NULL; e; e = e->next) {
    const char *type = json_str(e, "type", "");
    JValue *features = json_get(e, "features");
    if (features && features->type == J_ARRAY) {
      if (x->ntypes < 16) x->types[x->ntypes++] = type;
      walk_exposes(features, x);
    }
    if (json_str(e, "property", NULL) && x->nprops < 96) x->props[x->nprops++] = e;
  }
}

static int has_type(const Exposes *x, const char *type) {
  for (int i = 0; i < x->ntypes; i++)
    if (!strcmp(x->types[i], type)) return 1;
  return 0;
}

static const JValue *prop(const Exposes *x, const char *name) {
  for (int i = 0; i < x->nprops; i++)
    if (!strcmp(json_str(x->props[i], "property", ""), name)) return x->props[i];
  return NULL;
}

static int has_prop(const Exposes *x, const char *name) { return prop(x, name) != NULL; }

/* The kind of a device: the first row of the table in smart-home-tools.md that fits. */
static const char *kind_of(const Exposes *x) {
  if (has_type(x, "light"))
    return has_prop(x, "color") || prop(x, "color_xy") || prop(x, "color_hs") ? "color_light"
           : has_prop(x, "brightness")                                           ? "dimmable_light"
                                                                                 : "light";
  if (has_type(x, "switch")) return "plug";
  if (has_prop(x, "action")) return "switch";
  if (has_type(x, "climate")) return "thermostat";
  if (has_type(x, "cover")) return "window_covering";
  if (has_type(x, "lock")) return "door_lock";
  if (has_type(x, "fan")) return "fan";
  if (has_prop(x, "contact")) return "contact_sensor";
  if (has_prop(x, "occupancy") || has_prop(x, "presence")) return "occupancy_sensor";
  if (has_prop(x, "temperature") || has_prop(x, "local_temperature")) return "temperature_sensor";
  if (has_prop(x, "humidity")) return "humidity_sensor";
  if (has_prop(x, "co2") || has_prop(x, "pm25")) return "air_quality_sensor";
  if (has_prop(x, "smoke") || has_prop(x, "carbon_monoxide")) return "smoke_alarm";
  if (has_prop(x, "water_leak")) return "water_leak_detector";
  if (has_prop(x, "energy") || has_prop(x, "power")) return "energy_meter";
  return "other";
}

static void add_value(Device *d, const char *name, const char *unit, const JValue *v, double factor, int invert) {
  if (!v || d->nvalues >= 24) return;
  for (int i = 0; i < d->nvalues; i++)
    if (!strcmp(d->values[i].name, name)) return;
  Value *x = &d->values[d->nvalues];
  memset(x, 0, sizeof *x);
  x->name = name;
  x->unit = unit;
  if (v->type == J_TRUE || v->type == J_FALSE) {
    x->kind = 'b';
    x->b = (v->type == J_TRUE) != invert;
  } else if (v->type == J_NUMBER) {
    x->kind = 'n';
    x->n = v->number * factor;
  } else if (v->type == J_STRING) {
    x->kind = 's';
    x->s = v->string;
  } else {
    return;
  }
  d->nvalues++;
}

static void add_bool(Device *d, const char *name, int yes) {
  if (d->nvalues >= 24) return;
  Value *x = &d->values[d->nvalues++];
  memset(x, 0, sizeof *x);
  x->name = name;
  x->kind = 'b';
  x->b = yes;
}

static void add_number(Device *d, const char *name, const char *unit, double n) {
  if (d->nvalues >= 24) return;
  Value *x = &d->values[d->nvalues++];
  memset(x, 0, sizeof *x);
  x->name = name;
  x->unit = unit;
  x->kind = 'n';
  x->n = n;
}

/* Properties that are mapped, or carry nothing for a person; everything else goes to "other". */
static const char *const MAPPED[] = {
    "state",       "brightness", "color_temp",  "color",        "temperature", "local_temperature",
    "occupied_heating_setpoint", "current_heating_setpoint",    "system_mode", "humidity",
    "illuminance", "illuminance_lux", "occupancy", "presence",  "contact",     "water_leak",
    "smoke",       "carbon_monoxide", "co2",    "pm25",         "position",    "lock_state",
    "power",       "energy",     "battery",     "last_seen",    "update",      "update_available",
    "color_mode",  "action",     NULL,
};

static int mapped(const char *key) {
  for (const char *const *m = MAPPED; *m; m++)
    if (!strcmp(*m, key)) return 1;
  return 0;
}

/* Turns last_seen (ISO 8601, ISO 8601 with offset, or milliseconds since 1970) into ISO 8601 UTC. */
static void changed_of(const JValue *v, char *out, size_t max) {
  out[0] = 0;
  if (!v) return;
  if (v->type == J_NUMBER && v->number > 0) {
    time_t t = (time_t)(v->number / 1000);
    struct tm u;
    gmtime_r(&t, &u);
    strftime(out, max, "%Y-%m-%dT%H:%M:%SZ", &u);
  } else if (v->type == J_STRING && strlen(v->string) >= 19) {
    struct tm tm = {0};
    const char *s = v->string;
    if (sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min,
               &tm.tm_sec) != 6)
      return;
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    time_t t = timegm(&tm);
    const char *z = s + 19;
    while (*z == '.' || (*z >= '0' && *z <= '9')) z++;
    int oh = 0, om = 0;
    if ((*z == '+' || *z == '-') && sscanf(z + 1, "%2d:%2d", &oh, &om) >= 1) t += (*z == '+' ? -1 : 1) * (oh * 3600 + om * 60);
    struct tm u;
    gmtime_r(&t, &u);
    strftime(out, max, "%Y-%m-%dT%H:%M:%SZ", &u);
  }
}

static void read_device(Device *d, const JValue *raw) {
  memset(d, 0, sizeof *d);
  d->raw = raw;
  d->ieee = json_str(raw, "ieee_address", "?");
  d->full = json_str(raw, "friendly_name", d->ieee);
  const char *slash = strrchr(d->full, '/');
  if (slash && slash != d->full && slash[1]) {
    size_t n = (size_t)(slash - d->full);
    d->room = malloc(n + 1);
    if (d->room) {
      memcpy(d->room, d->full, n);
      d->room[n] = 0;
    }
    d->name = slash + 1;
  } else {
    d->name = d->full;
  }
  JValue *def = json_get(raw, "definition");
  d->model = json_str(def, "model", json_str(raw, "model_id", NULL));
  d->vendor = json_str(def, "vendor", json_str(raw, "manufacturer", NULL));
  d->description = json_str(def, "description", NULL);
  d->power = json_str(raw, "power_source", NULL);
  Exposes x = {0};
  walk_exposes(json_get(def, "exposes"), &x);
  d->kind = kind_of(&x);

  Text topic = {0};
  add(&topic, "%s/availability", d->full);
  const char *availability = state_word(payload_of(topic.s));
  d->reachable = !availability ? -1 : !strcmp(availability, "online") ? 1 : 0;

  const JValue *s = payload_of(d->full);
  if (!s || s->type != J_OBJECT) return;
  changed_of(json_get(s, "last_seen"), d->changed, sizeof d->changed);

  const JValue *state = json_get(s, "state");
  if (state && state->type == J_STRING) {
    if (!strcmp(state->string, "ON") || !strcmp(state->string, "OFF")) add_bool(d, "on_off", !strcmp(state->string, "ON"));
    else if (!strcmp(state->string, "LOCK") || !strcmp(state->string, "UNLOCK"))
      add_bool(d, "locked", !strcmp(state->string, "LOCK"));
  }
  const JValue *brightness = json_get(s, "brightness");
  if (brightness && brightness->type == J_NUMBER) {
    const JValue *b = prop(&x, "brightness");
    double max = json_num(b, "value_max", 254);
    add_number(d, "level", "%", round(brightness->number * 100 / (max > 0 ? max : 254)));
  }
  const JValue *mired = json_get(s, "color_temp");
  if (mired && mired->type == J_NUMBER && mired->number > 0) add_number(d, "color_temperature", "K", round(1e6 / mired->number));
  const JValue *color = json_get(s, "color");
  if (color && color->type == J_OBJECT) {
    add_value(d, "hue", "°", json_get(color, "hue"), 1, 0);
    add_value(d, "saturation", "%", json_get(color, "saturation"), 1, 0);
  }
  add_value(d, "temperature", "°C", json_get(s, "local_temperature"), 1, 0);
  add_value(d, "temperature", "°C", json_get(s, "temperature"), 1, 0);
  add_value(d, "target_temperature", "°C", json_get(s, "occupied_heating_setpoint"), 1, 0);
  add_value(d, "target_temperature", "°C", json_get(s, "current_heating_setpoint"), 1, 0);
  add_value(d, "thermostat_mode", NULL, json_get(s, "system_mode"), 1, 0);
  add_value(d, "humidity", "%", json_get(s, "humidity"), 1, 0);
  add_value(d, "illuminance", "lx", json_get(s, "illuminance_lux"), 1, 0);
  add_value(d, "illuminance", "lx", json_get(s, "illuminance"), 1, 0);
  add_value(d, "occupancy", NULL, json_get(s, "occupancy"), 1, 0);
  add_value(d, "occupancy", NULL, json_get(s, "presence"), 1, 0);
  /* Zigbee2MQTT's contact true means closed; the standard's contact_open true means open. */
  add_value(d, "contact_open", NULL, json_get(s, "contact"), 1, 1);
  add_value(d, "water_leak", NULL, json_get(s, "water_leak"), 1, 0);
  add_value(d, "smoke", NULL, json_get(s, "smoke"), 1, 0);
  add_value(d, "co", NULL, json_get(s, "carbon_monoxide"), 1, 0);
  add_value(d, "co2", "ppm", json_get(s, "co2"), 1, 0);
  add_value(d, "pm25", "µg/m³", json_get(s, "pm25"), 1, 0);
  add_value(d, "position", "%", json_get(s, "position"), 1, 0);
  const JValue *lock = json_get(s, "lock_state");
  if (lock && lock->type == J_STRING) add_bool(d, "locked", !strcmp(lock->string, "locked"));
  add_value(d, "power", "W", json_get(s, "power"), 1, 0);
  add_value(d, "energy", "kWh", json_get(s, "energy"), 1, 0);
  add_value(d, "battery", "%", json_get(s, "battery"), 1, 0);

  for (const JValue *m = s->child; m; m = m->next) {
    if (!m->key || mapped(m->key) || d->nother >= 48) continue;
    if (m->type == J_OBJECT || m->type == J_ARRAY || m->type == J_NULL) continue;
    const JValue *e = prop(&x, m->key);
    d->other[d->nother].name = m->key;
    d->other[d->nother].unit = json_str(e, "unit", NULL);
    d->other[d->nother].v = m;
    d->nother++;
  }
}

static void load_devices(void) {
  int n = 0;
  for (JValue *e = bridge_devices->child; e; e = e->next) n++;
  devices = calloc((size_t)n + 1, sizeof *devices);
  if (!devices) return;
  for (JValue *e = bridge_devices->child; e; e = e->next) {
    if (!strcmp(json_str(e, "type", ""), "Coordinator")) continue;
    read_device(&devices[device_count++], e);
  }
}

static const Value *value_named(const Device *d, const char *name) {
  for (int i = 0; i < d->nvalues; i++)
    if (!strcmp(d->values[i].name, name)) return &d->values[i];
  return NULL;
}

/* The value that says most about a device. */
static const Value *main_value(const Device *d) {
  static const char *const order[] = {"on_off",      "contact_open", "occupancy",          "water_leak",
                                      "smoke",       "co",           "locked",             "position",
                                      "target_temperature",          "temperature",        "humidity",
                                      "co2",         "pm25",         "power",              NULL};
  for (const char *const *n = order; *n; n++) {
    const Value *v = value_named(d, *n);
    if (v) return v;
  }
  return NULL;
}

static void value_text(Text *t, const Value *v) {
  if (v->kind == 'b') {
    if (!strcmp(v->name, "on_off")) add(t, v->b ? "on" : "off");
    else if (!strcmp(v->name, "contact_open")) add(t, v->b ? "open" : "closed");
    else if (!strcmp(v->name, "locked")) add(t, v->b ? "locked" : "unlocked");
    else add(t, v->b ? "yes" : "no");
  } else if (v->kind == 'n') {
    add(t, v->n == floor(v->n) ? "%.0f" : "%.1f", v->n);
    if (v->unit) add(t, v->unit[0] == '%' || v->unit[0] == '\xc2' ? "%s" : " %s", v->unit);
  } else {
    add(t, "%s", v->s);
  }
}

static void value_json(Text *t, const Value *v, const char *changed) {
  add(t, "{\"value\":");
  if (v->kind == 'b') add(t, v->b ? "true" : "false");
  else if (v->kind == 'n') jnum(t, v->n);
  else jstr(t, v->s);
  if (v->unit) {
    add(t, ",\"unit\":");
    jstr(t, v->unit);
  }
  if (changed && *changed) {
    add(t, ",\"changed\":");
    jstr(t, changed);
  }
  add(t, "}");
}

static void raw_json(Text *t, const JValue *v) {
  if (v->type == J_TRUE) add(t, "true");
  else if (v->type == J_FALSE) add(t, "false");
  else if (v->type == J_NUMBER) jnum(t, v->number);
  else if (v->type == J_STRING) jstr(t, v->string);
  else add(t, "null");
}

static void device_line(Text *t, const Device *d) {
  add(t, "- %s (%s, %s)", d->name, d->room ? d->room : "no room", d->kind);
  const Value *v = main_value(d);
  if (v) {
    add(t, ": ");
    value_text(t, v);
  }
  if (d->reachable == 0) add(t, ", not reachable");
  add(t, "\n");
}

static void device_json(Text *t, const Device *d, int full) {
  add(t, "{\"id\":");
  Text id = {0};
  add(&id, PREFIX "%s", d->ieee);
  jstr(t, id.s);
  add(t, ",\"name\":");
  jstr(t, d->name);
  add(t, ",\"room\":");
  jopt(t, d->room);
  add(t, ",\"kind\":");
  jstr(t, d->kind);
  add(t, ",\"reachable\":%s,\"values\":{", d->reachable == 1 ? "true" : d->reachable == 0 ? "false" : "null");
  const Value *main = main_value(d);
  int first = 1;
  for (int i = 0; i < d->nvalues; i++) {
    if (!full && &d->values[i] != main) continue;
    add(t, first ? "" : ",");
    first = 0;
    jstr(t, d->values[i].name);
    add(t, ":");
    value_json(t, &d->values[i], d->changed);
  }
  add(t, "}");
  if (full) {
    add(t, ",\"other\":{");
    for (int i = 0; i < d->nother; i++) {
      add(t, i ? "," : "");
      jstr(t, d->other[i].name);
      add(t, ":{\"value\":");
      raw_json(t, d->other[i].v);
      if (d->other[i].unit) {
        add(t, ",\"unit\":");
        jstr(t, d->other[i].unit);
      }
      add(t, "}");
    }
    add(t, "},\"friendly_name\":");
    jstr(t, d->full);
    add(t, ",\"model\":");
    jopt(t, d->model);
    add(t, ",\"vendor\":");
    jopt(t, d->vendor);
    add(t, ",\"description\":");
    jopt(t, d->description);
    add(t, ",\"power_source\":");
    jopt(t, d->power);
    add(t, ",\"last_seen\":");
    jopt(t, d->changed);
    add(t, ",\"groups\":[");
    int g = 0;
    for (JValue *gr = bridge_groups ? bridge_groups->child : NULL; gr; gr = gr->next)
      for (JValue *m = json_get(gr, "members") ? json_get(gr, "members")->child : NULL; m; m = m->next)
        if (!strcmp(json_str(m, "ieee_address", ""), d->ieee)) {
          add(t, g++ ? "," : "");
          jstr(t, json_str(gr, "friendly_name", "?"));
          break;
        }
    add(t, "]");
  }
  add(t, "}");
}

/* Whether a device is in a group whose name contains the filter. */
static int in_group(const Device *d, const char *filter) {
  for (JValue *gr = bridge_groups ? bridge_groups->child : NULL; gr; gr = gr->next) {
    if (!contains(json_str(gr, "friendly_name", ""), filter)) continue;
    for (JValue *m = json_get(gr, "members") ? json_get(gr, "members")->child : NULL; m; m = m->next)
      if (!strcmp(json_str(m, "ieee_address", ""), d->ieee)) return 1;
  }
  return 0;
}

/* ---- Tools ---- */

static int32_t rooms_list(void) {
  Text t = {0}, d = {0};
  /* Rooms in the order they first appear. */
  const char *rooms[512];
  int counts[512], n = 0, without = 0;
  for (int i = 0; i < device_count; i++) {
    const char *r = devices[i].room;
    if (!r) {
      without++;
      continue;
    }
    int k = 0;
    while (k < n && strcmp(rooms[k], r)) k++;
    if (k == n && n < 512) {
      rooms[n] = r;
      counts[n++] = 0;
    }
    if (k < n) counts[k]++;
  }
  if (n) add(&t, "%d %s:\n", n, n == 1 ? "room" : "rooms");
  else add(&t, "No rooms: Zigbee2MQTT knows rooms only from names like \"Kitchen/Ceiling lamp\".\n");
  add(&d, "{\"rooms\":[");
  for (int k = 0; k < n; k++) {
    add(&t, "- %s: %d %s\n", rooms[k], counts[k], counts[k] == 1 ? "device" : "devices");
    add(&d, "%s{\"id\":", k ? "," : "");
    Text id = {0};
    add(&id, PREFIX "room:%s", rooms[k]);
    jstr(&d, id.s);
    add(&d, ",\"name\":");
    jstr(&d, rooms[k]);
    add(&d, ",\"in\":null,\"devices\":%d}", counts[k]);
  }
  if (without) add(&t, "%d %s without a room.\n", without, without == 1 ? "device" : "devices");
  add(&d, "],\"without_room\":%d,\"groups\":[", without);
  int g = 0;
  for (JValue *gr = bridge_groups ? bridge_groups->child : NULL; gr; gr = gr->next) {
    int members = 0;
    for (JValue *m = json_get(gr, "members") ? json_get(gr, "members")->child : NULL; m; m = m->next) members++;
    if (!g) add(&t, "Zigbee groups:\n");
    add(&t, "- %s: %d %s\n", json_str(gr, "friendly_name", "?"), members, members == 1 ? "member" : "members");
    add(&d, "%s{\"id\":\"" PREFIX "group:%.0f\",\"name\":", g++ ? "," : "", json_num(gr, "id", 0));
    jstr(&d, json_str(gr, "friendly_name", "?"));
    add(&d, ",\"members\":%d}", members);
  }
  add(&d, "]}");
  return answer(&t, &d);
}

static int32_t devices_list(const JValue *input) {
  const char *room = json_str(input, "room", NULL);
  const char *kind = json_str(input, "kind", NULL);
  const char *query = json_str(input, "query", NULL);
  Text t = {0}, d = {0}, lines = {0};
  int count = 0;
  add(&d, "{\"devices\":[");
  for (int i = 0; i < device_count; i++) {
    const Device *x = &devices[i];
    if (kind && *kind && strcmp(kind, x->kind)) continue;
    if (room && *room && !contains(x->room, room) && !in_group(x, room)) continue;
    if (query && *query && !contains(x->name, query)) continue;
    add(&d, count++ ? "," : "");
    device_json(&d, x, 0);
    device_line(&lines, x);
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

/* A device by its id (with or without the prefix, the IEEE address), its friendly name, or part of its name. */
static const Device *find_device(const char *wanted) {
  if (!wanted || !*wanted) return NULL;
  const char *id = strncmp(wanted, PREFIX, strlen(PREFIX)) ? wanted : wanted + strlen(PREFIX);
  for (int i = 0; i < device_count; i++)
    if (!strcmp(devices[i].ieee, id)) return &devices[i];
  for (int i = 0; i < device_count; i++)
    if (!strcmp(devices[i].full, wanted) || !strcmp(devices[i].name, wanted)) return &devices[i];
  for (int i = 0; i < device_count; i++)
    if (contains(devices[i].full, wanted)) return &devices[i];
  return NULL;
}

static int32_t devices_get(const JValue *input) {
  const Device *x = find_device(json_str(input, "device", NULL));
  if (!x) return say("No device with that id or name. devices.list shows them.");
  Text t = {0}, d = {0};
  add(&t, "%s (%s, %s)%s\n", x->name, x->room ? x->room : "no room", x->kind,
      x->reachable == 0 ? ", not reachable" : "");
  if (x->vendor || x->model) add(&t, "%s %s%s%s\n", x->vendor ? x->vendor : "", x->model ? x->model : "",
                                  x->description ? ": " : "", x->description ? x->description : "");
  for (int i = 0; i < x->nvalues; i++) {
    add(&t, "- %s: ", x->values[i].name);
    value_text(&t, &x->values[i]);
    add(&t, "\n");
  }
  for (int i = 0; i < x->nother; i++) {
    const JValue *v = x->other[i].v;
    add(&t, "- %s (Zigbee2MQTT): ", x->other[i].name);
    if (v->type == J_NUMBER) add(&t, "%g%s%s", v->number, x->other[i].unit ? " " : "", x->other[i].unit ? x->other[i].unit : "");
    else if (v->type == J_STRING) add(&t, "%s", v->string);
    else add(&t, v->type == J_TRUE ? "yes" : "no");
    add(&t, "\n");
  }
  if (!x->nvalues && !x->nother) add(&t, "No values yet: the device has not reported since Zigbee2MQTT started.\n");
  if (*x->changed) add(&t, "Last seen %.16s.\n", x->changed);
  device_json(&d, x, 1);
  return answer(&t, &d);
}

static int32_t scenes_list(void) {
  Text t = {0}, d = {0}, lines = {0};
  int count = 0;
  add(&d, "{\"scenes\":[");
  for (JValue *gr = bridge_groups ? bridge_groups->child : NULL; gr; gr = gr->next) {
    const char *group = json_str(gr, "friendly_name", "?");
    for (JValue *sc = json_get(gr, "scenes") ? json_get(gr, "scenes")->child : NULL; sc; sc = sc->next) {
      const char *name = json_str(sc, "name", NULL);
      char fallback[24];
      if (!name) {
        snprintf(fallback, sizeof fallback, "Scene %.0f", json_num(sc, "id", 0));
        name = fallback;
      }
      add(&lines, "- %s in %s\n", name, group);
      add(&d, "%s{\"id\":\"" PREFIX "scene:%.0f:%.0f\",\"name\":", count++ ? "," : "", json_num(gr, "id", 0),
          json_num(sc, "id", 0));
      jstr(&d, name);
      add(&d, ",\"room\":");
      jstr(&d, group);
      add(&d, "}");
    }
  }
  add(&d, "]}");
  if (!count) add(&t, "No scenes: Zigbee2MQTT keeps scenes in its groups, and none has one.");
  else {
    add(&t, "%d %s:\n", count, count == 1 ? "scene" : "scenes");
    put(&t, lines.s, lines.len);
  }
  return answer(&t, &d);
}

static int32_t system_info(void) {
  int unreachable = 0;
  for (int i = 0; i < device_count; i++)
    if (devices[i].reachable == 0) unreachable++;
  const char *version = json_str(info, "version", "?");
  JValue *coordinator = json_get(info, "coordinator");
  const char *ctype = json_str(coordinator, "type", NULL);
  JValue *network = json_get(info, "network");
  double channel = json_num(network, "channel", -1);
  int permit = json_true(info, "permit_join");
  const char *state = bridge_state ? bridge_state : "unknown";
  Text t = {0}, d = {0};
  add(&t, "Zigbee2MQTT %s, %s.\n", version, !strcmp(state, "online") ? "online" : state);
  if (ctype) add(&t, "Coordinator: %s", ctype);
  if (ctype && channel >= 0) add(&t, ", channel %.0f", channel);
  if (ctype) add(&t, ".\n");
  add(&t, "Devices: %d, %d of them not reachable.\n", device_count, unreachable);
  if (permit) add(&t, "Joining is open: new devices can pair right now.\n");
  add(&d, "{\"system\":\"Zigbee2MQTT\",\"version\":");
  jstr(&d, version);
  add(&d, ",\"reachable\":true,\"state\":");
  jstr(&d, state);
  add(&d, ",\"coordinator\":");
  jopt(&d, ctype);
  add(&d, ",\"channel\":");
  if (channel >= 0) add(&d, "%.0f", channel);
  else add(&d, "null");
  add(&d, ",\"permit_join\":%s,\"devices\":%d,\"unreachable\":%d}", permit ? "true" : "false", device_count,
      unreachable);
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
  const char *address = json_str(settings, "address", NULL);
  const char *token = json_str(settings, "token", NULL);
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of Zigbee2MQTT is missing in the settings of the package.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;

  const char *tool = json_str(call, "tool", "");
  static const char *const TOOLS[] = {"rooms.list", "devices.list", "devices.get", "scenes.list", "system.info", NULL};
  int known = 0;
  for (const char *const *k = TOOLS; *k; k++) known |= !strcmp(*k, tool);
  if (!known) return fail("Unknown tool.");

  int32_t sent = 0;
  if (load(address, token, &sent)) return sent;
  load_devices();
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "rooms.list")) return rooms_list();
  if (!strcmp(tool, "devices.list")) return devices_list(in);
  if (!strcmp(tool, "devices.get")) return devices_get(in);
  if (!strcmp(tool, "scenes.list")) return scenes_list();
  return system_info();
}
