/*
 * The entries a sensor is about (`affected` in service 1, CustosHome ADR 0004): which devices do not answer, which
 * updates wait. The same file in every package that names them (scripts/service.test.ts). Include it after service.h
 * and name the entries right after their sensor; none named says that none is affected. What the package cannot list
 * gets neither begin nor end:
 *
 *   service_number("demo:offline", ...);
 *   service_affected_begin();
 *   service_affect("lamp-1", "Lamp", "Kitchen", "/devices/lamp-1", NULL);
 *   service_affected_end();
 *
 * Write the whole answer in one function and let service_fit call it, so that long lists never cost a sensor.
 */
#ifndef SERVICE_AFFECTED_H
#define SERVICE_AFFECTED_H

#include "service.h"

#define SERVICE_AFFECTED_MAX 100
static int service_affected_limit = SERVICE_AFFECTED_MAX;
static int service_affected_seen;

/* Opens the sensor written last again. */
static void service_affected_begin(void) {
  service_affected_seen = 0;
  if (!service_out.cut && service_out.len) service_out.s[--service_out.len] = 0;
}

/* One entry. id stays the same from answer to answer. detail, path (a page of the system, from its address on, such
 * as "/devices/1") and link (a page elsewhere, with https://) may be NULL; path and link never come together. */
static void service_affect(const char *id, const char *name, const char *detail, const char *path, const char *link) {
  if (!id || !*id) return;
  int nth = service_affected_seen++;
  if (nth >= service_affected_limit) return;
  char text[200];
  service_raw("%s{\"id\":", nth ? "," : ",\"affected\":[");
  service_str(id);
  service_raw(",\"name\":");
  service_copy(text, sizeof text, name && *name ? name : id);
  service_str(text);
  if (detail && *detail) {
    service_raw(",\"detail\":");
    service_copy(text, 160, detail);
    service_str(text);
  }
  if (path || link) {
    service_raw(path ? ",\"path\":" : ",\"link\":");
    service_str(path ? path : link);
  }
  service_raw("}");
}

/* Closes the sensor. Entries without room for a single one are left out as a whole: an empty list would say that none
 * is affected. */
static void service_affected_end(void) {
  if (!service_affected_seen) service_raw(",\"affected\":[]}");
  else service_raw(service_affected_limit ? "]}" : "}");
}

/* Lets `put` write the answer, with shorter lists until it fits; the values stay whole. */
static void service_fit(void (*put)(void)) {
  for (service_affected_limit = SERVICE_AFFECTED_MAX;; service_affected_limit /= 2) {
    put();
    if (!service_out.cut || !service_affected_limit) return;
  }
}

#endif
