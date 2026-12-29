/*
 * ESPHome for CustosHome: devices, configurations, logs and firmware through ESPHome Device Builder, the web
 * interface in the container of ESPHome. Every tool answers in text; what changes something shows a preview first.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esphome.h"

const char *text_of(const kit_json *j, const char *key, const char *otherwise) {
  return kit_json_text(kit_json_get(j, key), otherwise);
}

double number_of(const kit_json *j, const char *key, double otherwise) { return kit_json_number(kit_json_get(j, key), otherwise); }

int bool_of(const kit_json *j, const char *key, int otherwise) { return kit_json_bool(kit_json_get(j, key), otherwise); }

void end_cut(kit_text *t, const char *ending) {
  size_t n = strlen(ending), at = t->max > n ? t->max - n : 0;
  if (!t->cut) return;
  if (at < t->len) {
    while (at && ((unsigned char)t->data[at] & 0xC0) == 0x80) at--; /* no half character */
    t->len = at;
  }
  t->cut = 0;
  kit_add(t, ending);
}

int32_t say(const char *text) {
  kit_result(text);
  return 0;
}

int32_t refuse(const char *format, ...) {
  char message[6000];
  va_list values;
  va_start(values, format);
  vsnprintf(message, sizeof message, format, values);
  va_end(values);
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_add(&t, "{\"text\":");
  kit_add_quoted(&t, message);
  kit_add(&t, ",\"failed\":true}");
  kit_result(t.data);
  return 0;
}

int32_t finish(kit_text *t) {
  end_cut(t, "\n… (shortened; ask for less)");
  return say(t->data);
}

int fold(const char **s) {
  const unsigned char *p = (const unsigned char *)*s;
  int c = *p;
  *s += c != 0;
  if (c >= 'A' && c <= 'Z') return c + 32;
  if (c == 0xC3 && p[1]) { /* À to Þ */
    ++*s;
    return 0x100 + (p[1] >= 0x80 && p[1] <= 0x9E ? p[1] + 0x20 : p[1]);
  }
  return c;
}

int same(const char *a, const char *b) {
  int x, y;
  do {
    x = fold(&a);
    y = fold(&b);
  } while (x && x == y);
  return x == y;
}

int contains(const char *text, const char *part) {
  for (; *text; text++) {
    const char *a = text, *b = part;
    while (*b) {
      const char *p = b;
      if (fold(&a) != fold(&p)) break;
      b = p;
    }
    if (!*b) return 1;
  }
  return !*part;
}

kit_text arg(const char *key, const char *text) {
  kit_text t = kit_text_new(3 * 1048576);
  kit_addf(&t, "{\"%s\":", key);
  kit_add_quoted(&t, text);
  return t;
}

const char *when(const char *iso) {
  static char out[4][24];
  static int at;
  char *o = out[at++ & 3];
  if (strlen(iso) < 16) return "?";
  snprintf(o, sizeof out[0], "%.10s %.5s UTC", iso, iso + 11);
  return o;
}

/* ---------- Devices ---------- */

static const kit_json *listing;

const kit_json *devices_load(void) {
  if (!listing && !(listing = ws_call("devices/list", NULL))) return NULL;
  return kit_json_get(listing, "configured");
}

const kit_json *devices_new(void) { return kit_json_get(listing, "importable"); }

const char *device_file(const kit_json *d) { return text_of(d, "configuration", ""); }

const char *device_name(const kit_json *d) {
  const char *friendly = text_of(d, "friendly_name", ""), *name = text_of(d, "name", "");
  return *friendly ? friendly : *name ? name : device_file(d);
}

const char *device_state(const kit_json *d) {
  return text_of(kit_json_get(d, "runtime_state"), "state", "unknown");
}

const kit_json *device_find(const char *wanted) {
  const kit_json *list = devices_load(), *hit = NULL;
  if (!list) return NULL;
  for (const kit_json *d = kit_json_first(list); d; d = kit_json_next(d))
    if (!strcmp(device_file(d), wanted)) return d;
  for (int part = 0; part < 2; part++) {
    int hits = 0;
    kit_text names = kit_text_new(700);
    for (const kit_json *d = kit_json_first(list); d; d = kit_json_next(d)) {
      const char *name = text_of(d, "name", ""), *friendly = device_name(d);
      if (part ? !contains(name, wanted) && !contains(friendly, wanted) : !same(name, wanted) && !same(friendly, wanted)) continue;
      kit_addf(&names, "%s%s (%s)", hits++ ? ", " : "", friendly, device_file(d));
      hit = d;
    }
    if (hits == 1) return hit;
    if (hits) {
      end_cut(&names, " …");
      snprintf(problem, sizeof problem, "Several devices fit \"%.100s\": %s. Name one by its file.", wanted, names.data);
      return NULL;
    }
  }
  snprintf(problem, sizeof problem, "ESPHome knows no device \"%.100s\". devices.list shows them all.", wanted);
  return NULL;
}

/* ---------- Calls ---------- */

static int32_t run(const kit_json *call) {
  const char *tool = text_of(call, "tool", "");
  const kit_json *in = kit_json_get(call, "input");
  if (!net_open(kit_json_get(call, "settings"))) return refuse("%s", problem);
  int known = 1;
  int32_t code = read_tool(tool, in, &known);
  if (!known) {
    known = 1;
    code = write_tool(tool, in, bool_of(call, "preview", 0), &known);
  }
  net_close();
  return known ? code : kit_fail(1, "Unknown tool.");
}

/* The package reacts to no event of the app. */
KIT_EVENT(json, len) {
  (void)json;
  (void)len;
  return 0;
}

KIT_ACTION(json, len) {
  const kit_json *call = kit_json_read(json, len);
  if (!call) return kit_fail(1, "The call is not JSON.");
  if (strcmp(text_of(call, "action", ""), "tool")) return kit_fail(1, "Unknown action.");
  return run(call);
}
