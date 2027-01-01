/*
 * The address of a system for the browser (`address` in service 1, CustosHome ADR 0004): where a person opens it.
 * The same file in every package that names one (scripts/service.test.ts). Include it after service.h and start the
 * answer with service_begin_at instead of service_begin:
 *
 *   service_begin_at("items", service_browser(address));
 */
#ifndef SERVICE_ADDRESS_H
#define SERVICE_ADDRESS_H

#include <ctype.h>
#include "service.h"

/* Does the host (without port) mean the same system in the browser of a person? Not sure means no: names without a
 * dot, `.internal`, the machine itself and 172.17 to 172.31, where Docker puts its containers. */
static int service_host_for_people(const char *host) {
  if (!strchr(host, '.')) return 0;
  const char *last = strrchr(host, '.');
  if (!last[1] || !strcmp(last, ".internal") || !strcmp(last, ".localhost")) return 0;
  if (strspn(host, "0123456789.") < strlen(host)) return 1;
  int a = -1, b = -1;
  sscanf(host, "%d.%d", &a, &b);
  return !(a <= 0 || a == 127 || (a == 169 && b == 254) || (a == 172 && b >= 17 && b <= 31));
}

/* The address without a slash at its end, or NULL when a person cannot surely open it: no http(s), a host only
 * containers know, or something in it that does not belong there (user, password, query, fragment). */
static const char *service_browser(const char *url) {
  static char out[300];
  if (!url) return NULL;
  size_t scheme = !strncmp(url, "http://", 7) ? 7 : !strncmp(url, "https://", 8) ? 8 : 0;
  size_t n = strlen(url);
  while (n > scheme && url[n - 1] == '/') n--;
  if (!scheme || n >= sizeof out) return NULL;
  for (size_t i = 0; i < n; i++)
    if ((unsigned char)url[i] <= ' ' || strchr("@?#\\\"<>", url[i])) return NULL;
  char host[sizeof out];
  size_t h = strcspn(url + scheme, ":/");
  if (h > n - scheme) h = n - scheme;
  for (size_t i = 0; i < h; i++) host[i] = (char)tolower((unsigned char)url[scheme + i]);
  host[h] = 0;
  if (!service_host_for_people(host)) return NULL;
  memcpy(out, url, n);
  out[n] = 0;
  return out;
}

/* Starts the answer like service_begin, with the address for the browser; NULL: the package does not know it. */
static void service_begin_at(const char *what, const char *browser) {
  service_begin(what);
  if (!browser) return;
  service_out.len = 0;
  service_raw("{\"data\":{\"address\":");
  service_str(browser);
  service_raw(",\"%s\":[", what);
}

#endif
