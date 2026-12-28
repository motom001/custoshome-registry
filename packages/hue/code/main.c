/*
 * The hue package of CustosHome: reads a Philips Hue Bridge in the home network through its local CLIP API v2,
 * with an application key, never through the cloud. Level 1 of the smart home tools of CustosHome
 * (docs/smart-home-tools.md there): rooms, devices, automations, scenes and system, every tool kind "read".
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"devices.list","input":{...},"preview":false,
 *    "settings":{"address":"https://192.168.1.40","application_key":"…"}}
 * and gets {"text": "…", "data": {…}} through `result`: the same content for the assistant and as data.
 *
 * The bridge speaks HTTPS only, with a certificate no public CA signed: the admin trusts its fingerprint in the
 * Settings tab of the package, and the runner then accepts exactly that certificate.
 *
 * One GET of /clip/v2/resource returns every resource of the bridge (devices, lights, sensors, rooms, zones,
 * scenes, automations …); each tool reads it once and joins the parts. Kinds of device and values follow Matter
 * (device types, clusters); what has no place there stays under "other" with Hue's own name.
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

/* "hue:<id>" as a JSON string. */
static void jid(Text *t, const char *id) {
  Text s = {0};
  add(&s, "hue:%s", id ? id : "?");
  jstr(t, s.s);
}

/* A number as JSON: whole numbers without decimals, others with up to 3 significant digits. */
static void jnum(Text *t, double v) {
  if (!isfinite(v)) put(t, "null", 4);
  else if (v == floor(v) && fabs(v) < 1e15) add(t, "%.0f", v);
  else {
    char s[40];
    int n = snprintf(s, sizeof s, "%.2f", v);
    while (n > 0 && s[n - 1] == '0') s[--n] = 0;
    if (n > 0 && s[n - 1] == '.') s[--n] = 0;
    put(t, s, (size_t)n);
  }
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

/* ---- The CLIP API v2 of the bridge ---- */

static const char *address;
static const char *app_key;
static char net_reason[400];

/* GET <address><path> with the application key; the parsed answer, or NULL with *status set. */
static JValue *get(const char *path, int32_t *status) {
  Text request = {0}, url = {0};
  add(&url, "%s%s", address, path);
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"method\":\"GET\",\"headers\":{\"hue-application-key\":");
  jstr(&request, app_key);
  add(&request, ",\"Accept\":\"application/json\"}}");
  *status = basis_net(request.s, (int32_t)request.len, NULL, 0);
  net_reason[0] = 0;
  if (*status != 200) {
    if (*status < 0) {
      int32_t got = basis_answer_read(net_reason, sizeof net_reason - 1);
      net_reason[got > 0 ? got : 0] = 0;
    }
    return NULL;
  }
  int32_t len = basis_answer_length();
  char *body = malloc((size_t)len + 1);
  if (!body) return NULL;
  size_t got = (size_t)basis_answer_read(body, len);
  body[got] = 0;
  return json_parse(body, got);
}

static int32_t explain(int32_t status) {
  if (status == 401 || status == 403)
    return say("The Hue Bridge does not accept the application key. Create a new one as the README of the package "
               "shows and enter it under Settings of the package.");
  if (status == -2 && contains(net_reason, "certificate"))
    return say("The Hue Bridge shows a different certificate than the one trusted in the Settings tab of the "
               "package. Check the new fingerprint there and trust it only if the bridge was reset or replaced.");
  if (status == 429 || status == 503) return say("The Hue Bridge is busy right now. Try again in a moment.");
  /* The runner does not say why a connection failed; with HTTPS a certificate not trusted yet is the usual cause. */
  if (status < 0)
    return say("The Hue Bridge cannot be reached at the address in the settings, or its certificate is not trusted "
               "yet: check its fingerprint in the Settings tab of the package and trust it.");
  char m[80];
  snprintf(m, sizeof m, "The Hue Bridge answered %d.", (int)status);
  return say(m);
}

/* Every resource of the bridge: the "data" list of /clip/v2/resource. */
static JValue *all;

static int load(int32_t *status) {
  JValue *root = get("/clip/v2/resource", status);
  if (!root) {
    if (*status == 200) *status = 0;
    return 0;
  }
  all = json_get(root, "data");
  if (!all || all->type != J_ARRAY) {
    *status = 0;
    return 0;
  }
  return 1;
}

static int is(const JValue *r, const char *type) { return !strcmp(json_str(r, "type", ""), type); }

static const char *id_of(const JValue *r) { return json_str(r, "id", ""); }

static JValue *by_id(const char *id) {
  if (!id || !*id) return NULL;
  for (JValue *r = all->child; r; r = r->next)
    if (!strcmp(id_of(r), id)) return r;
  return NULL;
}

static const char *name_of(const JValue *r) { return json_str(json_get(r, "metadata"), "name", "?"); }

/* The first service of a device with this type, or NULL. */
static JValue *service(const JValue *dev, const char *type) {
  JValue *services = json_get(dev, "services");
  for (JValue *s = services ? services->child : NULL; s; s = s->next)
    if (!strcmp(json_str(s, "rtype", ""), type)) {
      JValue *r = by_id(json_str(s, "rid", NULL));
      if (r) return r;
    }
  return NULL;
}

/* The device a service belongs to. */
static JValue *owner(const JValue *r) { return by_id(json_str(json_get(r, "owner"), "rid", NULL)); }

static int is_bridge(const JValue *dev) { return service(dev, "bridge") != NULL; }

/* Does a room or zone hold the device, directly or through one of its lights? */
static int holds(const JValue *group, const JValue *dev) {
  JValue *children = json_get(group, "children");
  const char *id = id_of(dev);
  for (JValue *c = children ? children->child : NULL; c; c = c->next) {
    const char *rid = json_str(c, "rid", "");
    if (!strcmp(rid, id)) return 1;
    if (strcmp(json_str(c, "rtype", ""), "device")) {
      JValue *r = by_id(rid);
      if (r && !strcmp(json_str(json_get(r, "owner"), "rid", ""), id)) return 1;
    }
  }
  return 0;
}

/* Does a room or zone hold this light: named itself (zones), or its device (rooms)? */
static int light_in(const JValue *group, const JValue *light) {
  JValue *children = json_get(group, "children");
  const char *id = id_of(light), *dev = json_str(json_get(light, "owner"), "rid", "");
  for (JValue *c = children ? children->child : NULL; c; c = c->next) {
    const char *rid = json_str(c, "rid", "");
    if (!strcmp(rid, id) || !strcmp(rid, dev)) return 1;
  }
  return 0;
}

static JValue *room_of(const JValue *dev) {
  for (JValue *r = all->child; r; r = r->next)
    if (is(r, "room") && holds(r, dev)) return r;
  return NULL;
}

static const char *room_name(const JValue *dev) {
  JValue *room = room_of(dev);
  return room ? name_of(room) : "no room";
}

/* A room filter matches the device's room or a zone that holds it (Hue has no floors; zones often stand in). */
static int in_room(const JValue *dev, const char *wanted) {
  if (!wanted || !*wanted) return 1;
  for (JValue *r = all->child; r; r = r->next)
    if ((is(r, "room") || is(r, "zone")) && contains(name_of(r), wanted) && holds(r, dev)) return 1;
  return 0;
}

/* ---- Kinds and values after Matter ---- */

static const char *archetype(const JValue *dev) {
  const char *a = json_str(json_get(dev, "metadata"), "archetype", NULL);
  return a ? a : json_str(json_get(dev, "product_data"), "product_archetype", "");
}

/* The kind of a device: the first row of the table in smart-home-tools.md that fits. */
static const char *kind_of(const JValue *dev) {
  JValue *light = service(dev, "light");
  if (light) {
    if (!strcmp(archetype(dev), "plug")) return "plug";
    if (json_get(light, "color")) return "color_light";
    if (json_get(light, "dimming")) return "dimmable_light";
    return "light";
  }
  if (service(dev, "button") || service(dev, "relative_rotary")) return "switch";
  if (service(dev, "contact")) return "contact_sensor";
  if (service(dev, "motion") || service(dev, "camera_motion")) return "occupancy_sensor";
  if (service(dev, "temperature")) return "temperature_sensor";
  return "other";
}

/* Is the device reachable? Zigbee says so; a device without a Zigbee connection counts as reachable. */
static int reachable(const JValue *dev) {
  JValue *z = service(dev, "zigbee_connectivity");
  return !z || !strcmp(json_str(z, "status", "connected"), "connected");
}

typedef enum { V_BOOL, V_NUM, V_TEXT } VType;

/* One value of a device, in its standard unit. */
typedef struct {
  const char *name;
  const char *unit; /* NULL: yes/no or text */
  VType type;
  int yes;
  double num;
  const char *text;
  const char *changed;
  int other; /* no place in the standard: Hue's own name */
} Val;

#define VAL_MAX 24

typedef struct {
  Val v[VAL_MAX];
  int n;
} Vals;

static Val *push(Vals *vs, const char *name, const char *unit, int other) {
  if (vs->n >= VAL_MAX) return NULL;
  Val *v = &vs->v[vs->n++];
  memset(v, 0, sizeof *v);
  v->name = name;
  v->unit = unit;
  v->other = other;
  return v;
}

static void push_bool(Vals *vs, const char *name, int yes, const char *changed, int other) {
  Val *v = push(vs, name, NULL, other);
  if (!v) return;
  v->type = V_BOOL;
  v->yes = yes;
  v->changed = changed;
}

static void push_num(Vals *vs, const char *name, const char *unit, double x, const char *changed, int other) {
  Val *v = push(vs, name, unit, other);
  if (!v) return;
  v->type = V_NUM;
  v->num = x;
  v->changed = changed;
}

static void push_text(Vals *vs, const char *name, const char *text, const char *changed, int other) {
  Val *v = push(vs, name, NULL, other);
  if (!v) return;
  v->type = V_TEXT;
  v->text = text;
  v->changed = changed;
}

static double clamp01(double x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

/*
 * Hue and saturation of a CIE xy colour, as Hue's documentation converts xy to RGB (wide gamut D65), then to HSV.
 * Brightness stays out: it is `level`.
 */
static void xy_to_hs(double x, double y, double *hue, double *sat) {
  if (y <= 0) y = 1e-6;
  double X = x / y, Y = 1, Z = (1 - x - y) / y;
  double r = X * 1.656492 - Y * 0.354851 - Z * 0.255038;
  double g = -X * 0.707196 + Y * 1.655397 + Z * 0.036152;
  double b = X * 0.051713 - Y * 0.121364 + Z * 1.011530;
  if (r < 0) r = 0;
  if (g < 0) g = 0;
  if (b < 0) b = 0;
  double m = fmax(r, fmax(g, b));
  if (m <= 0) {
    *hue = 0;
    *sat = 0;
    return;
  }
  r /= m;
  g /= m;
  b /= m;
  double c[3] = {r, g, b};
  for (int i = 0; i < 3; i++)
    c[i] = clamp01(c[i] <= 0.0031308 ? 12.92 * c[i] : 1.055 * pow(c[i], 1 / 2.4) - 0.055);
  double hi = fmax(c[0], fmax(c[1], c[2])), lo = fmin(c[0], fmin(c[1], c[2])), d = hi - lo;
  double h = 0;
  if (d > 0) {
    if (hi == c[0]) h = fmod((c[1] - c[2]) / d, 6);
    else if (hi == c[1]) h = (c[2] - c[0]) / d + 2;
    else h = (c[0] - c[1]) / d + 4;
    h *= 60;
    if (h < 0) h += 360;
  }
  *hue = round(h);
  *sat = round(hi > 0 ? d / hi * 100 : 0);
}

/* Every value of a device: lights, sensors, battery; then what has no place in the standard. */
static void values_of(const JValue *dev, Vals *vs) {
  JValue *light = service(dev, "light");
  if (light) {
    push_bool(vs, "on_off", json_true(json_get(light, "on"), "on"), NULL, 0);
    JValue *dim = json_get(light, "dimming");
    if (dim) push_num(vs, "level", "%", round(json_num(dim, "brightness", 0) * 10) / 10, NULL, 0);
    JValue *ct = json_get(light, "color_temperature");
    double mirek = json_num(ct, "mirek", 0);
    if (ct && json_true(ct, "mirek_valid") && mirek > 0)
      push_num(vs, "color_temperature", "K", round(1e6 / mirek / 10) * 10, NULL, 0);
    JValue *xy = json_get(json_get(light, "color"), "xy");
    if (xy && !(ct && json_true(ct, "mirek_valid"))) {
      double h, s;
      xy_to_hs(json_num(xy, "x", 0.3127), json_num(xy, "y", 0.329), &h, &s);
      push_num(vs, "hue", "°", h, NULL, 0);
      push_num(vs, "saturation", "%", s, NULL, 0);
    }
  }
  JValue *contact = service(dev, "contact");
  if (contact) {
    JValue *report = json_get(contact, "contact_report");
    if (report)
      push_bool(vs, "contact_open", !strcmp(json_str(report, "state", ""), "no_contact"),
                json_str(report, "changed", NULL), 0);
  }
  const char *motions[] = {"motion", "camera_motion"};
  for (int i = 0; i < 2; i++) {
    JValue *motion = service(dev, motions[i]);
    if (!motion) continue;
    JValue *m = json_get(motion, "motion");
    JValue *report = json_get(m, "motion_report");
    if (report) push_bool(vs, "occupancy", json_true(report, "motion"), json_str(report, "changed", NULL), 0);
    else if (json_get(m, "motion")) push_bool(vs, "occupancy", json_true(m, "motion"), NULL, 0);
    break;
  }
  JValue *temp = service(dev, "temperature");
  if (temp) {
    JValue *t = json_get(temp, "temperature");
    JValue *report = json_get(t, "temperature_report");
    if (report)
      push_num(vs, "temperature", "°C", json_num(report, "temperature", NAN), json_str(report, "changed", NULL), 0);
    else if (json_get(t, "temperature")) push_num(vs, "temperature", "°C", json_num(t, "temperature", NAN), NULL, 0);
  }
  JValue *level = service(dev, "light_level");
  if (level) {
    JValue *l = json_get(level, "light");
    JValue *report = json_get(l, "light_level_report");
    double raw = report ? json_num(report, "light_level", NAN) : json_num(l, "light_level", NAN);
    /* Hue keeps 10000 * log10(lux) + 1. */
    if (isfinite(raw))
      push_num(vs, "illuminance", "lx", round(pow(10, (raw - 1) / 10000)), json_str(report, "changed", NULL), 0);
  }
  JValue *power = service(dev, "device_power");
  JValue *ps = json_get(power, "power_state");
  if (ps && json_get(ps, "battery_level")) push_num(vs, "battery", "%", json_num(ps, "battery_level", 0), NULL, 0);

  /* Hue's own, under "other". */
  if (ps && json_str(ps, "battery_state", NULL)) push_text(vs, "battery_state", json_str(ps, "battery_state", ""), NULL, 1);
  JValue *tamper = service(dev, "tamper");
  JValue *reports = json_get(tamper, "tamper_reports");
  if (reports) {
    int tampered = 0;
    const char *changed = NULL;
    for (JValue *r = reports->child; r; r = r->next) {
      if (!strcmp(json_str(r, "state", ""), "tampered")) tampered = 1;
      changed = json_str(r, "changed", changed);
    }
    push_bool(vs, "tampered", tampered, changed, 1);
  }
  JValue *services = json_get(dev, "services");
  for (JValue *s = services ? services->child : NULL; s; s = s->next) {
    if (strcmp(json_str(s, "rtype", ""), "button")) continue;
    JValue *b = by_id(json_str(s, "rid", NULL));
    JValue *button = json_get(b, "button");
    JValue *report = json_get(button, "button_report");
    const char *event = report ? json_str(report, "event", NULL) : json_str(button, "last_event", NULL);
    if (!event) continue;
    Text name = {.max = 40};
    add(&name, "button_%d", (int)json_num(json_get(b, "metadata"), "control_id", 0));
    push_text(vs, name.s, event, report ? json_str(report, "updated", NULL) : NULL, 1);
  }
  JValue *rotary = service(dev, "relative_rotary");
  JValue *rr = json_get(json_get(rotary, "relative_rotary"), "rotary_report");
  if (rr) {
    JValue *rot = json_get(rr, "rotation");
    push_text(vs, "rotary", json_str(rot, "direction", json_str(rr, "action", "?")), json_str(rr, "updated", NULL), 1);
  }
  if (light) {
    const char *effect = json_str(json_get(light, "effects"), "status", NULL);
    if (effect && strcmp(effect, "no_effect")) push_text(vs, "effect", effect, NULL, 1);
    const char *mode = json_str(light, "mode", NULL);
    if (mode && strcmp(mode, "normal")) push_text(vs, "mode", mode, NULL, 1);
  }
  JValue *zigbee = service(dev, "zigbee_connectivity");
  if (zigbee) push_text(vs, "connectivity", json_str(zigbee, "status", "?"), NULL, 1);
  JValue *update = service(dev, "device_software_update");
  const char *ustate = json_str(update, "state", NULL);
  if (ustate) push_text(vs, "software_update", ustate, NULL, 1);
  JValue *product = json_get(dev, "product_data");
  if (product) {
    push_text(vs, "product", json_str(product, "product_name", "?"), NULL, 1);
    push_text(vs, "software_version", json_str(product, "software_version", "?"), NULL, 1);
  }
}

/* The value that says most about a device. */
static const Val *main_value(const Vals *vs) {
  static const char *const order[] = {"on_off", "contact_open", "occupancy", "temperature", "illuminance",
                                      "battery", NULL};
  for (const char *const *o = order; *o; o++)
    for (int i = 0; i < vs->n; i++)
      if (!vs->v[i].other && !strcmp(vs->v[i].name, *o)) return &vs->v[i];
  return NULL;
}

static void val_text(Text *t, const Val *v) {
  if (v->type == V_BOOL) {
    if (!strcmp(v->name, "on_off")) add(t, v->yes ? "on" : "off");
    else if (!strcmp(v->name, "contact_open")) add(t, v->yes ? "open" : "closed");
    else if (!strcmp(v->name, "occupancy")) add(t, v->yes ? "motion" : "no motion");
    else add(t, v->yes ? "yes" : "no");
  } else if (v->type == V_NUM) {
    if (!isfinite(v->num)) add(t, "unknown");
    else add(t, v->num == floor(v->num) ? "%.0f" : "%.1f", v->num);
    if (v->unit && isfinite(v->num))
      add(t, v->unit[0] == '%' || !strcmp(v->unit, "°") || !strcmp(v->unit, "°C") ? "%s" : " %s", v->unit);
  } else {
    add(t, "%s", v->text ? v->text : "?");
  }
}

static void val_json(Text *t, const Val *v) {
  jstr(t, v->name);
  add(t, ":{\"value\":");
  if (v->type == V_BOOL) add(t, v->yes ? "true" : "false");
  else if (v->type == V_NUM) jnum(t, v->num);
  else jstr(t, v->text);
  if (v->unit) {
    add(t, ",\"unit\":");
    jstr(t, v->unit);
  }
  if (v->changed) {
    add(t, ",\"changed\":");
    jstr(t, v->changed);
  }
  add(t, "}");
}

static void device_json(Text *d, const JValue *dev, const Vals *vs, int full) {
  add(d, "{\"id\":");
  jid(d, id_of(dev));
  add(d, ",\"name\":");
  jstr(d, name_of(dev));
  add(d, ",\"room\":");
  jstr(d, room_name(dev));
  add(d, ",\"kind\":");
  jstr(d, kind_of(dev));
  add(d, ",\"reachable\":%s,\"values\":{", reachable(dev) ? "true" : "false");
  const Val *main = main_value(vs);
  int first = 1;
  for (int i = 0; i < vs->n; i++) {
    const Val *v = &vs->v[i];
    if (v->other || (!full && v != main)) continue;
    add(d, first ? "" : ",");
    first = 0;
    val_json(d, v);
  }
  add(d, "}");
  if (full) {
    add(d, ",\"other\":{");
    first = 1;
    for (int i = 0; i < vs->n; i++) {
      if (!vs->v[i].other) continue;
      add(d, first ? "" : ",");
      first = 0;
      val_json(d, &vs->v[i]);
    }
    add(d, "}");
  }
  add(d, "}");
}

/* ---- Rooms, devices ---- */

static int32_t rooms_list(void) {
  int32_t status;
  if (!load(&status)) return explain(status);
  Text t = {0}, d = {0}, lines = {0};
  int rooms = 0, zones = 0;
  add(&d, "{\"rooms\":[");
  for (int pass = 0; pass < 2; pass++)
    for (JValue *g = all->child; g; g = g->next) {
      if (!is(g, pass ? "zone" : "room")) continue;
      int devices = 0, lights = 0, on = 0;
      for (JValue *r = all->child; r; r = r->next) {
        if (is(r, "device") && !is_bridge(r) && holds(g, r)) devices++;
        if (is(r, "light") && light_in(g, r)) {
          lights++;
          on += json_true(json_get(r, "on"), "on");
        }
      }
      add(&lines, "- %s%s: %d %s", name_of(g), pass ? " (zone)" : "", devices, devices == 1 ? "device" : "devices");
      if (lights) add(&lines, ", %d of %d %s on", on, lights, lights == 1 ? "light" : "lights");
      add(&lines, "\n");
      add(&d, rooms + zones ? ",{\"id\":" : "{\"id\":");
      jid(&d, id_of(g));
      add(&d, ",\"name\":");
      jstr(&d, name_of(g));
      add(&d, ",\"in\":null,\"kind\":\"%s\",\"devices\":%d,\"lights\":%d,\"lights_on\":%d}", pass ? "zone" : "room", devices,
          lights, on);
      if (pass) zones++;
      else rooms++;
    }
  add(&d, "]}");
  if (!rooms && !zones) add(&t, "No rooms or zones.");
  else {
    add(&t, "%d %s", rooms, rooms == 1 ? "room" : "rooms");
    if (zones) add(&t, " and %d %s", zones, zones == 1 ? "zone" : "zones");
    add(&t, ":\n");
    put(&t, lines.s ? lines.s : "", lines.len);
    if (lines.cut) t.cut = 1;
  }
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
  for (JValue *dev = all->child; dev; dev = dev->next) {
    if (!is(dev, "device") || is_bridge(dev)) continue;
    const char *k = kind_of(dev);
    if (kind && *kind && strcmp(kind, k)) continue;
    if (!in_room(dev, room)) continue;
    if (query && !contains(name_of(dev), query)) continue;
    Vals vs = {0};
    values_of(dev, &vs);
    add(&d, count ? "," : "");
    device_json(&d, dev, &vs, 0);
    count++;
    add(&lines, "- %s (%s, %s)", name_of(dev), room_name(dev), k);
    const Val *main = main_value(&vs);
    if (main) {
      add(&lines, ": ");
      val_text(&lines, main);
    }
    if (!reachable(dev)) add(&lines, ", not reachable");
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

/* A device by its id (with or without "hue:", also the id of one of its services) or by its name. */
static JValue *find_device(const char *wanted) {
  if (!wanted || !*wanted) return NULL;
  const char *id = strncmp(wanted, "hue:", 4) ? wanted : wanted + 4;
  JValue *r = by_id(id);
  if (r && !is(r, "device")) r = owner(r);
  if (r && is(r, "device")) return r;
  for (JValue *dev = all->child; dev; dev = dev->next)
    if (is(dev, "device") && !strcmp(name_of(dev), wanted)) return dev;
  for (JValue *dev = all->child; dev; dev = dev->next)
    if (is(dev, "device") && contains(name_of(dev), wanted)) return dev;
  return NULL;
}

static int32_t devices_get(const JValue *input) {
  int32_t status;
  if (!load(&status)) return explain(status);
  JValue *dev = find_device(json_str(input, "device", NULL));
  if (!dev) return say("No device with that id or name. devices.list shows them.");
  Vals vs = {0};
  values_of(dev, &vs);
  Text t = {0}, d = {0};
  add(&t, "%s (%s, %s)%s\n", name_of(dev), room_name(dev), kind_of(dev), reachable(dev) ? "" : ", not reachable");
  for (int i = 0; i < vs.n; i++) {
    const Val *v = &vs.v[i];
    add(&t, "- %s%s: ", v->name, v->other ? " (Hue)" : "");
    val_text(&t, v);
    if (v->changed) add(&t, " (since %.16s)", v->changed);
    add(&t, "\n");
  }
  device_json(&d, dev, &vs, 1);
  return answer(&t, &d);
}

/* ---- Automations, scenes ---- */

static int32_t automations_list(void) {
  int32_t status;
  if (!load(&status)) return explain(status);
  Text t = {0}, d = {0}, lines = {0};
  int count = 0, on = 0;
  add(&d, "{\"automations\":[");
  for (JValue *a = all->child; a; a = a->next) {
    if (!is(a, "behavior_instance")) continue;
    int enabled = json_true(a, "enabled");
    on += enabled;
    JValue *script = by_id(json_str(a, "script_id", NULL));
    const char *kind = script ? name_of(script) : NULL;
    const char *state = json_str(a, "status", NULL);
    add(&lines, "- %s", name_of(a));
    if (kind) add(&lines, " (%s)", kind);
    add(&lines, ": %s", enabled ? "on" : "off");
    if (state && strcmp(state, "running") && strcmp(state, "disabled")) add(&lines, ", %s", state);
    add(&lines, "\n");
    add(&d, count ? ",{\"id\":" : "{\"id\":");
    jid(&d, id_of(a));
    add(&d, ",\"name\":");
    jstr(&d, name_of(a));
    add(&d, ",\"enabled\":%s,\"kind\":", enabled ? "true" : "false");
    if (kind) jstr(&d, kind);
    else put(&d, "null", 4);
    add(&d, ",\"status\":");
    if (state) jstr(&d, state);
    else put(&d, "null", 4);
    add(&d, "}");
    count++;
  }
  add(&d, "]}");
  if (!count) add(&t, "No automations.");
  else {
    add(&t, "%d %s, %d of them on:\n", count, count == 1 ? "automation" : "automations", on);
    put(&t, lines.s, lines.len);
    if (lines.cut) t.cut = 1;
  }
  return answer(&t, &d);
}

static int32_t scenes_list(void) {
  int32_t status;
  if (!load(&status)) return explain(status);
  Text t = {0}, d = {0}, lines = {0};
  int count = 0;
  add(&d, "{\"scenes\":[");
  for (int smart = 0; smart < 2; smart++)
    for (JValue *s = all->child; s; s = s->next) {
      if (!is(s, smart ? "smart_scene" : "scene")) continue;
      JValue *group = by_id(json_str(json_get(s, "group"), "rid", NULL));
      int active = smart ? !strcmp(json_str(s, "state", ""), "active")
                         : strcmp(json_str(json_get(s, "status"), "active", "inactive"), "inactive") != 0;
      add(&lines, "- %s", name_of(s));
      if (group) add(&lines, " in %s", name_of(group));
      if (smart) add(&lines, " (smart scene)");
      if (active) add(&lines, ", active");
      add(&lines, "\n");
      add(&d, count ? ",{\"id\":" : "{\"id\":");
      jid(&d, id_of(s));
      add(&d, ",\"name\":");
      jstr(&d, name_of(s));
      add(&d, ",\"room\":");
      if (group) jstr(&d, name_of(group));
      else put(&d, "null", 4);
      add(&d, ",\"active\":%s,\"smart\":%s}", active ? "true" : "false", smart ? "true" : "false");
      count++;
    }
  add(&d, "]}");
  if (!count) add(&t, "No scenes.");
  else {
    add(&t, "%d %s:\n", count, count == 1 ? "scene" : "scenes");
    put(&t, lines.s, lines.len);
    if (lines.cut) t.cut = 1;
  }
  return answer(&t, &d);
}

/* ---- System ---- */

static int32_t system_info(void) {
  int32_t status;
  if (!load(&status)) return explain(status);
  JValue *bridge = NULL;
  int count = 0, unreachable = 0, updates = 0;
  for (JValue *r = all->child; r; r = r->next) {
    if (is(r, "device")) {
      if (is_bridge(r)) {
        bridge = r;
        continue;
      }
      count++;
      if (!reachable(r)) unreachable++;
      const char *u = json_str(service(r, "device_software_update"), "state", "no_update");
      if (strcmp(u, "no_update")) updates++;
    }
  }
  JValue *product = json_get(bridge, "product_data");
  const char *name = json_str(product, "product_name", "Hue Bridge");
  const char *model = json_str(product, "model_id", NULL);
  const char *version = json_str(product, "software_version", "?");
  Text t = {0}, d = {0};
  add(&t, "%s", name);
  if (model) add(&t, " (%s)", model);
  add(&t, ", software %s, reachable.\n", version);
  add(&t, "Devices: %d, %d of them not reachable.\n", count, unreachable);
  if (updates) add(&t, "Software updates waiting: %d %s.\n", updates, updates == 1 ? "device" : "devices");
  add(&d, "{\"system\":\"Philips Hue\",\"model\":");
  jstr(&d, model ? model : name);
  add(&d, ",\"version\":");
  jstr(&d, version);
  add(&d, ",\"reachable\":true,\"devices\":%d,\"unreachable\":%d,\"updates\":%d}", count, unreachable, updates);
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
  app_key = json_str(settings, "application_key", NULL);
  if (!address || !*address) return say("The address of the Hue Bridge is missing in the settings of the package.");
  if (strncmp(address, "https://", 8))
    return say("The Hue Bridge answers only over HTTPS: enter its address as https://… in the settings of the "
               "package.");
  if (!app_key || !*app_key)
    return say("The application key of the Hue Bridge is missing in the settings of the package.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;

  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "rooms.list")) return rooms_list();
  if (!strcmp(tool, "devices.list")) return devices_list(in);
  if (!strcmp(tool, "devices.get")) return devices_get(in);
  if (!strcmp(tool, "automations.list")) return automations_list();
  if (!strcmp(tool, "scenes.list")) return scenes_list();
  if (!strcmp(tool, "system.info")) return system_info();
  return fail("Unknown tool.");
}
