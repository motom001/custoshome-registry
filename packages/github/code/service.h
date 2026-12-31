/*
 * The shared language `service` 1 (CustosHome ADR 0004, schema/service/1.json of this registry): what a package
 * says about the state of its service. The same file in every package that speaks it (scripts/service.test.ts).
 * Include it once, after basis_result is declared. One answer per call:
 *
 *   service_begin("items");
 *   ServiceItem it = service_item("demo:box", "Box", "device");
 *   it.version = "1.2";
 *   service_because(&it, "down", "not_reachable", NULL);
 *   service_put(&it);
 *   return service_send(0);
 */
#ifndef SERVICE_H
#define SERVICE_H

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The result may hold at most 64,000 characters. */
#define SERVICE_MAX 62000
#define SERVICE_REASONS 6

static struct {
  char s[SERVICE_MAX + 1];
  size_t len;
  int cut, count;
  const char *what;
} service_out;

static void service_raw(const char *fmt, ...) {
  if (service_out.cut) return;
  va_list ap;
  va_start(ap, fmt);
  size_t room = sizeof service_out.s - service_out.len;
  int n = vsnprintf(service_out.s + service_out.len, room, fmt, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= room) service_out.cut = 1;
  else service_out.len += (size_t)n;
}

/* A string of JSON, or null. */
static void service_str(const char *s) {
  if (!s) {
    service_raw("null");
    return;
  }
  service_raw("\"");
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    if (*p == '"' || *p == '\\') service_raw("\\%c", *p);
    else if (*p < 0x20) service_raw("\\u%04x", *p);
    else service_raw("%c", *p);
  }
  service_raw("\"");
}

/* Starts the answer: "items" or "sensors". */
static void service_begin(const char *what) {
  service_out.len = 0;
  service_out.cut = service_out.count = 0;
  service_out.what = what;
  service_raw("{\"data\":{\"%s\":[", what);
}

typedef struct {
  char id[300], name[200];
  const char *kind;    /* container, device, app, repository, other */
  const char *status;  /* ok until a reason says otherwise */
  const char *version; /* the running one; NULL: unknown */
  struct {
    const char *id;
    char detail[160];
  } reasons[SERVICE_REASONS];
  int n;
  int reported;                                  /* 1: the system says something about updates */
  int update;                                    /* an update waits */
  const char *newest;                            /* its version; NULL: not named */
  const char *github;                            /* where to look up: owner/name */
  const char *lookup_image, *lookup_tag;         /* where to look up: an image with registry, and its tag */
  int image;                                     /* 1: a container, with the three below */
  const char *image_name, *image_tag, *image_digest;
} ServiceItem;

/* Copies text and never ends inside a character of UTF-8. */
static void service_copy(char *to, size_t size, const char *from) {
  size_t n = strlen(from);
  if (n >= size) {
    n = size - 1;
    while (n && ((unsigned char)from[n] & 0xC0) == 0x80) n--;
  }
  memcpy(to, from, n);
  to[n] = 0;
}

static ServiceItem service_item(const char *id, const char *name, const char *kind) {
  ServiceItem it = {.kind = kind, .status = "ok"};
  service_copy(it.id, sizeof it.id, id);
  service_copy(it.name, sizeof it.name, *name ? name : id);
  return it;
}

static int service_weight(const char *status) {
  return !strcmp(status, "down") ? 3 : !strcmp(status, "degraded") ? 2 : !strcmp(status, "unknown") ? 1 : 0;
}

/* A reason why it is not ok; the worst status of all reasons counts. detail (or NULL) is for people. */
static void service_because(ServiceItem *it, const char *status, const char *reason, const char *detail) {
  if (service_weight(status) > service_weight(it->status)) it->status = status;
  if (it->n == SERVICE_REASONS) return;
  it->reasons[it->n].id = reason;
  service_copy(it->reasons[it->n].detail, sizeof it->reasons[0].detail, detail ? detail : "");
  it->n++;
}

static void service_put(const ServiceItem *it) {
  service_raw("%s{\"id\":", service_out.count++ ? "," : "");
  service_str(it->id);
  service_raw(",\"name\":");
  service_str(it->name);
  service_raw(",\"kind\":\"%s\",\"status\":\"%s\",\"reasons\":[", it->kind, it->status);
  for (int i = 0; i < it->n; i++) {
    service_raw("%s{\"id\":\"%s\"", i ? "," : "", it->reasons[i].id);
    if (*it->reasons[i].detail) {
      service_raw(",\"detail\":");
      service_str(it->reasons[i].detail);
    }
    service_raw("}");
  }
  service_raw("],\"version\":");
  service_str(it->version && *it->version ? it->version : NULL);
  if (it->reported) {
    service_raw(",\"reported\":{\"update\":%s,\"version\":", it->update ? "true" : "false");
    service_str(it->newest && *it->newest ? it->newest : NULL);
    service_raw("}");
  }
  if (it->github) {
    service_raw(",\"lookup\":{\"from\":\"github\",\"repo\":");
    service_str(it->github);
    service_raw("}");
  } else if (it->lookup_image) {
    service_raw(",\"lookup\":{\"from\":\"image\",\"image\":");
    service_str(it->lookup_image);
    service_raw(",\"tag\":");
    service_str(it->lookup_tag);
    service_raw("}");
  }
  if (it->image) {
    service_raw(",\"image\":{\"name\":");
    service_str(it->image_name);
    service_raw(",\"tag\":");
    service_str(it->image_tag);
    service_raw(",\"digest\":");
    service_str(it->image_digest);
    service_raw("}");
  }
  service_raw("}");
}

/* A sensor up to its value; every sensor belongs to an item. */
static void service_sensor(const char *id, const char *item, const char *name, const char *name_de) {
  service_raw("%s{\"id\":", service_out.count++ ? "," : "");
  service_str(id);
  service_raw(",\"item\":");
  service_str(item);
  service_raw(",\"name\":");
  service_str(name);
  service_raw(",\"name_de\":");
  service_str(name_de);
}

/* known 0: the value is null. unit may be NULL. normal: a JSON object such as {"min":1}, or NULL. */
__attribute__((unused)) static void service_number(const char *id, const char *item, const char *name,
                                                   const char *name_de, int known, double value, const char *unit,
                                                   const char *normal) {
  service_sensor(id, item, name, name_de);
  if (known) service_raw(",\"value\":%.10g,\"unit\":", value);
  else service_raw(",\"value\":null,\"unit\":");
  service_str(unit);
  if (normal) service_raw(",\"normal\":%s", normal);
  service_raw("}");
}

/* value 1 or 0; below 0: unknown. normal: 1 or 0 is what counts as normal, below 0: nothing does. */
__attribute__((unused)) static void service_flag(const char *id, const char *item, const char *name,
                                                 const char *name_de, int value, int normal) {
  service_sensor(id, item, name, name_de);
  service_raw(",\"value\":%s,\"unit\":null", value < 0 ? "null" : value ? "true" : "false");
  if (normal >= 0) service_raw(",\"normal\":{\"is\":%s}", normal ? "true" : "false");
  service_raw("}");
}

/* Sends the answer; failed: the system could not be read, the item says why. */
static int32_t service_send(int failed) {
  service_raw("]},\"text\":\"%d %s.\"%s}", service_out.count, service_out.what, failed ? ",\"failed\":true" : "");
  if (service_out.cut) {
    static const char more[] = "{\"text\":\"There is more than fits into one answer.\",\"failed\":true}";
    basis_result(more, (int32_t)sizeof more - 1);
  } else basis_result(service_out.s, (int32_t)service_out.len);
  return 0;
}

#endif
