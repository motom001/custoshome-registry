/*
 * The fritzbox package of CustosHome: reads an AVM FRITZ!Box (or FRITZ!Repeater, FRITZ!Powerline) in the home
 * network through TR-064, its official interface for applications, and changes it where the person allows. Nothing
 * goes through MyFRITZ! or another cloud.
 *
 * TR-064 is SOAP over HTTP on port 49000, or HTTPS on 49443, signed in with HTTP digest authentication (MD5, as the
 * FRITZ!Box asks for it). The box describes itself in /tr64desc.xml: every service with its control address and its
 * own description (SCPD) with the actions and their arguments. Longer lists (hosts, calls, messages, mesh) come as
 * files the box names in an answer, with a short-lived session id in the path; that id never reaches the answer.
 *
 * Few tools on purpose, since an assistant asks for each one: an overview, the devices of the home network, one read
 * tool for every area (and any read action of TR-064), one change tool (common changes, and any other action).
 * Write tools first run with "preview": true and then only read and describe; the change comes with the second call
 * after the person confirmed. Wi-Fi keys, passwords of telephony and DynDNS, PINs, the provider's sign-in and the
 * session ids are never shown.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"overview","input":{...},"preview":false,
 *    "settings":{"address":"https://192.168.178.1:49443","user":"…","password":"…"}}
 * and gets plain text through `result`.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "json.h"
#include "md5.h"
#include "xml.h"

#define IMPORT(name) __attribute__((import_module("basis"), import_name(name)))
#define EXPORT(name) __attribute__((export_name(name)))

IMPORT("net") int32_t basis_net(const char *json, int32_t len, const char *body, int32_t body_len);
IMPORT("net_header") int32_t basis_net_header(const char *name, int32_t len);
IMPORT("answer_length") int32_t basis_answer_length(void);
IMPORT("answer_read") int32_t basis_answer_read(char *to, int32_t max);
IMPORT("result") int32_t basis_result(const char *text, int32_t len);

#include "service.h"
#include "service_address.h"

IMPORT("log") int32_t basis_log(int32_t level, const char *text, int32_t len);

/* The result may hold at most 64,000 characters; keep room for the closing line. */
#define RESULT_MAX 60000
#define SERVICES_MAX 96
#define ARGS_MAX 16
/* Lists the box counts by index (DECT, smart home, port forwardings) are read up to this many entries. */
#define INDEX_MAX 120

/* ---- Text built piece by piece ---- */

typedef struct {
  char *s;
  size_t len, cap;
  size_t max; /* 0: RESULT_MAX */
  int cut;
} Text;

static void add(Text *t, const char *fmt, ...) {
  if (t->cut) return;
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if (t->len + (size_t)n > (t->max ? t->max : RESULT_MAX)) {
    t->cut = 1;
    return;
  }
  if (t->len + (size_t)n + 1 > t->cap) {
    size_t cap = t->cap ? t->cap * 2 : 4096;
    while (cap < t->len + (size_t)n + 1) cap *= 2;
    char *s = realloc(t->s, cap);
    if (!s) return;
    t->s = s;
    t->cap = cap;
  }
  va_start(ap, fmt);
  vsnprintf(t->s + t->len, (size_t)n + 1, fmt, ap);
  va_end(ap);
  t->len += (size_t)n;
}

/* A JSON string, escaped. */
static void jstr(Text *t, const char *s) {
  add(t, "\"");
  for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
    if (*p == '"' || *p == '\\') add(t, "\\%c", *p);
    else if (*p < 0x20) add(t, "\\u%04x", *p);
    else add(t, "%c", *p);
  }
  add(t, "\"");
}

static int32_t finish(Text *t) {
  if (t->cut) {
    static const char more[] = "\n… (shortened: there is more; narrow with query, limit, days or one area)";
    char *s = t->len + sizeof more <= t->cap ? t->s : realloc(t->s, t->len + sizeof more);
    if (s) {
      t->s = s;
      memcpy(t->s + t->len, more, sizeof more - 1);
      t->len += sizeof more - 1;
    }
  }
  basis_result(t->s ? t->s : "", (int32_t)t->len);
  return 0;
}

/* The same text with data beside it, a JSON object: {"text": text, "data": data}. */
static int32_t finish_with(Text *t, Text *data) {
  Text o = {0};
  add(&o, "{\"text\":");
  jstr(&o, t->s ? t->s : "");
  add(&o, ",\"data\":%s}", data->s);
  if (t->cut || o.cut || !o.s) return finish(t);
  basis_result(o.s, (int32_t)o.len);
  return 0;
}

/* Why the tool could not do its job: {"text": text, "failed": true} (ABI of @basis-app/packages). */
static int32_t finish_failed(Text *t) {
  Text o = {0};
  add(&o, "{\"text\":");
  jstr(&o, t->s ? t->s : "");
  add(&o, ",\"failed\":true}");
  if (o.cut || !o.s) return finish(t);
  basis_result(o.s, (int32_t)o.len);
  return 0;
}

static int32_t say(const char *message) {
  Text t = {0};
  add(&t, "%s", message);
  return finish_failed(&t);
}

/* A good answer with nothing in it. */
static int32_t none(const char *message) {
  Text t = {0};
  add(&t, "%s", message);
  return finish(&t);
}

static int32_t fail(const char *message) {
  basis_log(2, message, (int32_t)strlen(message));
  return 1;
}

/* ---- Small helpers for text ---- */

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int contains(const char *hay, const char *needle) {
  if (!needle || !*needle) return 1;
  if (!hay) return 0;
  size_t n = strlen(needle);
  for (const char *h = hay; *h; h++) {
    size_t i = 0;
    while (i < n && h[i] && lower(h[i]) == lower(needle[i])) i++;
    if (i == n) return 1;
  }
  return 0;
}

static int same_text(const char *a, const char *b) {
  if (!a || !b) return 0;
  while (*a && *b && lower(*a) == lower(*b)) a++, b++;
  return !*a && !*b;
}

static int ends_with(const char *s, const char *end) {
  size_t a = strlen(s), b = strlen(end);
  return a >= b && same_text(s + a - b, end);
}

static int starts_with(const char *s, const char *start) { return !strncmp(s, start, strlen(start)); }

/* The text without spaces and line breaks around it, as a new string. */
static char *trimmed(const char *s) {
  if (!s) return "";
  while (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') s++;
  size_t n = strlen(s);
  while (n && (s[n - 1] == ' ' || s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == '\t')) n--;
  char *x = malloc(n + 1);
  if (!x) return "";
  memcpy(x, s, n);
  x[n] = 0;
  return x;
}

/* Names TR-064 accepts for services, actions and arguments: letters, digits, '_' and '-'. */
static int safe_name(const char *s) {
  if (!s || !*s || strlen(s) > 80) return 0;
  for (const char *p = s; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
          *p == '_'))
      return 0;
  return 1;
}

static void duration_text(Text *t, double seconds) {
  if (seconds < 0) return;
  long s = (long)seconds;
  if (s >= 86400) add(t, "%ldd %ldh", s / 86400, s % 86400 / 3600);
  else if (s >= 3600) add(t, "%ldh %ldmin", s / 3600, s % 3600 / 60);
  else add(t, "%ldmin", s / 60);
}

static void rate_text(Text *t, double bits) {
  if (bits >= 1e9) add(t, "%.1f Gbit/s", bits / 1e9);
  else if (bits >= 1e6) add(t, "%.1f Mbit/s", bits / 1e6);
  else add(t, "%.0f kbit/s", bits / 1e3);
}

/* ---- Secrets ---- */

/* Names of values that are secrets: Wi-Fi keys, passwords of telephony, DynDNS and VPN, PINs, session ids, and the
 * provider's sign-in (also the user name, as for Omada). Never shown, also not by a generic read. */
static int secret_name(const char *service, const char *name) {
  if (!name) return 0;
  static const char *words[] = {"password", "passwd", "passphrase", "presharedkey", "wepkey", "secret",
                                "psk",      "pincode", "token",     "credential",   "privatekey"};
  for (size_t i = 0; i < sizeof words / sizeof *words; i++)
    if (contains(name, words[i])) return 1;
  if (ends_with(name, "pin") || ends_with(name, "key") || ends_with(name, "sid") || ends_with(name, "keys"))
    return 1;
  if (contains(name, "username") &&
      (!service || starts_with(service, "WANPPP") || starts_with(service, "X_VoIP") ||
       starts_with(service, "X_AVM-DE_RemoteAccess") || contains(name, "voip") || contains(name, "client")))
    return 1;
  return 0;
}

/* Hides a session id inside a value (a path such as /calllist.lua?sid=…). */
static void value_text(Text *t, const char *v) {
  for (const char *p = v; *p; p++) {
    if ((p == v || p[-1] == '?' || p[-1] == '&') && !strncmp(p, "sid=", 4)) {
      add(t, "sid=(hidden)");
      p += 4;
      while (*p && *p != '&') p++;
      p--;
      continue;
    }
    add(t, "%c", *p);
  }
}

/* ---- HTTP to the box ---- */

static const char *address, *user_setting, *password;
static char user[130];
/* Why the last call failed, in plain words for the assistant; the SOAP error code of the box (0: none, -1: the
 * service or action does not exist here). */
static char problem[700];
static int fault_code;

static char realm[200], nonce[300], opaque[300];
static int digest_ready, digest_has_opaque;
static unsigned nc;

/* Says in plain words why the last call reached no answer, from the reason the host gives with a negative status
 * (since @basis-app/packages names the cause, for example "self-signed certificate (DEPTH_ZERO_SELF_SIGNED_CERT)"
 * or "ECONNREFUSED"); the reason itself follows in brackets. */
static void reach_problem(int32_t status) {
  char why[200];
  int32_t len = basis_answer_length();
  if (len < 0) len = 0;
  if (len > (int32_t)sizeof why - 1) len = (int32_t)sizeof why - 1;
  size_t n = len ? (size_t)basis_answer_read(why, len) : 0;
  why[n] = 0;
  for (size_t i = 0; i < n; i++)
    if ((unsigned char)why[i] < 32) why[i] = ' ';
  const char *text;
  if (contains(why, "certificate") || contains(why, "CERT_") || contains(why, "_CERT"))
    text = status == -2 || contains(why, "changed") || contains(why, "not the confirmed")
               ? "The certificate of the FRITZ!Box is not the trusted one. Check and trust it in the settings of the "
                 "connection."
               : "The FRITZ!Box answers with its own, self-signed certificate, and CustosHome does not trust it yet. "
                 "In the settings of the connection, choose \"Check certificate\", compare the fingerprint and "
                 "trust it. Or use TR-064 without TLS: http://<box>:49000.";
  else if (status == -2)
    text = "CustosHome does not let the package reach this address. Save the address of the FRITZ!Box in the "
           "settings of the connection, so CustosHome confirms it.";
  else if (contains(why, "ECONNREFUSED"))
    text = "The FRITZ!Box refuses the connection on this port. TR-064 answers on port 49443 (HTTPS) or 49000 (HTTP), "
           "and only when \"Allow access for applications\" is on (Home Network, Network, Network Settings).";
  else if (contains(why, "ENOTFOUND") || contains(why, "EAI_AGAIN"))
    text = "The name in the address cannot be resolved where CustosHome runs. Use the IP address of the FRITZ!Box, "
           "for example https://192.168.178.1:49443.";
  else if (contains(why, "time limit") || contains(why, "ETIMEDOUT") || contains(why, "UNREACH") ||
           contains(why, "timeout"))
    text = "No answer from the address in the settings. Check the address, and that the network where CustosHome "
           "runs (another VLAN, a second router, a firewall) lets it reach the FRITZ!Box on this port.";
  else
    text = "The FRITZ!Box cannot be reached at the address in the settings. TR-064 answers on port 49443 (HTTPS) or "
           "49000 (HTTP), and only when \"Allow access for applications\" is on (Home Network, Network, Network "
           "Settings).";
  if (why[0])
    snprintf(problem, sizeof problem, "%s (%s)", text, why);
  else
    snprintf(problem, sizeof problem, "%s", text);
}

/* Sends one request; the answer (zero-terminated, length in got) or NULL with `problem` set. */
static char *http(const char *method, const char *path, const char *soapaction, const char *auth,
                  const char *body, int32_t *status, size_t *got) {
  Text request = {.max = 6000};
  Text url = {.max = 2000};
  add(&url, "%s%s", address, path);
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"method\":\"%s\",\"headers\":{", method);
  if (soapaction) {
    add(&request, "\"Content-Type\":\"text/xml; charset=\\\"utf-8\\\"\",\"SOAPACTION\":");
    jstr(&request, soapaction);
  }
  if (auth) {
    add(&request, "%s\"Authorization\":", soapaction ? "," : "");
    jstr(&request, auth);
  }
  add(&request, "}}");
  if (request.cut || url.cut) {
    snprintf(problem, sizeof problem, "The request got too long.");
    return NULL;
  }
  *status = basis_net(request.s, (int32_t)request.len, body, body ? (int32_t)strlen(body) : 0);
  if (*status < 0) {
    reach_problem(*status);
    return NULL;
  }
  int32_t len = basis_answer_length();
  char *text = malloc((size_t)len + 1);
  if (!text) return NULL;
  size_t n = (size_t)basis_answer_read(text, len);
  text[n] = 0;
  if (got) *got = n;
  return text;
}

/* Reads one parameter of a digest challenge (realm="…", nonce="…"). */
static int challenge_param(const char *h, const char *name, char *out, size_t size) {
  size_t n = strlen(name);
  for (const char *p = h; *p; p++) {
    if ((p == h || p[-1] == ' ' || p[-1] == ',') && !strncmp(p, name, n) && p[n] == '=') {
      const char *v = p + n + 1;
      size_t o = 0;
      if (*v == '"') {
        v++;
        while (*v && *v != '"' && o + 1 < size) out[o++] = *v++;
      } else {
        while (*v && *v != ',' && *v != ' ' && o + 1 < size) out[o++] = *v++;
      }
      out[o] = 0;
      return 1;
    }
  }
  out[0] = 0;
  return 0;
}

/* Takes the challenge of the last answer; 0 if there is none. Sets *stale when the box only renewed the nonce. */
static int take_challenge(int *stale) {
  int32_t len = basis_net_header("www-authenticate", 16);
  if (len <= 0 || len > 2000) return 0;
  char h[2001];
  size_t got = (size_t)basis_answer_read(h, len);
  h[got] = 0;
  if (!contains(h, "digest")) return 0;
  char s[16];
  challenge_param(h, "stale", s, sizeof s);
  *stale = same_text(s, "true");
  if (!challenge_param(h, "realm", realm, sizeof realm) || !challenge_param(h, "nonce", nonce, sizeof nonce))
    return 0;
  digest_has_opaque = challenge_param(h, "opaque", opaque, sizeof opaque);
  nc = 0;
  digest_ready = 1;
  return 1;
}

/* The Authorization header for a POST to uri. */
static char *authorization(const char *uri) {
  char ha1[33], ha2[33], response[33], cnonce[17];
  unsigned char r[8] = {0};
  if (getentropy(r, sizeof r) != 0)
    for (int i = 0; i < 8; i++) r[i] = (unsigned char)(time(NULL) >> (i * 3));
  for (int i = 0; i < 8; i++) snprintf(cnonce + i * 2, 3, "%02x", r[i]);
  nc++;
  Text a = {.max = 2000};
  add(&a, "%s:%s:%s", user, realm, password);
  md5_hex(a.s, a.len, ha1);
  Text b = {.max = 2000};
  add(&b, "POST:%s", uri);
  md5_hex(b.s, b.len, ha2);
  Text c = {.max = 2000};
  add(&c, "%s:%s:%08x:%s:auth:%s", ha1, nonce, nc, cnonce, ha2);
  md5_hex(c.s, c.len, response);
  Text h = {.max = 2000};
  add(&h, "Digest username=\"%s\", realm=\"%s\", nonce=\"%s\", uri=\"%s\", algorithm=MD5, qop=auth, nc=%08x, "
          "cnonce=\"%s\", response=\"%s\"",
      user, realm, nonce, uri, nc, cnonce, response);
  if (digest_has_opaque) add(&h, ", opaque=\"%s\"", opaque);
  return h.s;
}

/* A file the box named in an answer (a path with its session id), read without further sign-in. */
static char *fetch(const char *url_or_path, size_t *got) {
  const char *path = url_or_path;
  const char *scheme = strstr(url_or_path, "://");
  if (scheme) path = strchr(scheme + 3, '/');
  if (!path || *path != '/') {
    snprintf(problem, sizeof problem, "The FRITZ!Box named no file to read.");
    return NULL;
  }
  int32_t status;
  char *text = http("GET", path, NULL, NULL, NULL, &status, got);
  if (text && status != 200) {
    snprintf(problem, sizeof problem, "The FRITZ!Box answered %d for a list it named itself.", (int)status);
    return NULL;
  }
  return text;
}

/* ---- The services of the box (tr64desc.xml) ---- */

typedef struct {
  char *id;      /* WLANConfiguration1: the last part of the serviceId */
  char *type;    /* urn:dslforum-org:service:WLANConfiguration:1 */
  char *name;    /* WLANConfiguration */
  char *control; /* /upnp/control/wlanconfig1 */
  char *scpd;    /* /wlanconfigSCPD.xml */
  XNode *actions;
} Service;

static Service services[SERVICES_MAX];
static int n_services;
static const char *model = "FRITZ!Box", *box_version = "";

static void collect_services(XNode *node) {
  for (XNode *c = node ? node->child : NULL; c; c = c->next) {
    if (!strcmp(c->name, "service") && n_services < SERVICES_MAX) {
      const char *id = trimmed(xml_text(c, "serviceId", ""));
      const char *type = trimmed(xml_text(c, "serviceType", ""));
      const char *control = trimmed(xml_text(c, "controlURL", ""));
      const char *last = strrchr(id, ':');
      if (!*type || *control != '/') continue;
      Service *s = &services[n_services++];
      s->id = (char *)(last ? last + 1 : id);
      s->type = (char *)type;
      s->control = (char *)control;
      s->scpd = trimmed(xml_text(c, "SCPDURL", ""));
      /* urn:dslforum-org:service:NAME:1 */
      const char *end = strrchr(type, ':');
      const char *start = end;
      while (start && start > type && start[-1] != ':') start--;
      size_t n = start && end ? (size_t)(end - start) : 0;
      s->name = malloc(n + 1);
      if (s->name) {
        memcpy(s->name, start ? start : "", n);
        s->name[n] = 0;
      }
    } else {
      collect_services(c);
    }
  }
}

static int load_services(void) {
  if (n_services) return 1;
  int32_t status;
  size_t got = 0;
  char *text = http("GET", "/tr64desc.xml", NULL, NULL, NULL, &status, &got);
  if (!text) return 0;
  if (status != 200) {
    snprintf(problem, sizeof problem,
             "The address answers %d, but no TR-064. Use the TR-064 port of the FRITZ!Box: https://<box>:49443 "
             "(or http://<box>:49000), and check that \"Allow access for applications\" is on (Home Network, "
             "Network, Network Settings).",
             (int)status);
    return 0;
  }
  XNode *doc = xml_parse(text, got);
  XNode *device = xml_find(doc, "device");
  if (!device) {
    snprintf(problem, sizeof problem, "The FRITZ!Box sent no readable description of TR-064.");
    return 0;
  }
  const char *m = trimmed(xml_text(device, "modelName", xml_text(device, "friendlyName", "")));
  if (*m) model = m;
  XNode *sv = xml_find(doc, "systemVersion");
  if (sv) box_version = trimmed(xml_text(sv, "Display", ""));
  collect_services(doc);
  if (!n_services) {
    snprintf(problem, sizeof problem, "The FRITZ!Box names no services in its description of TR-064.");
    return 0;
  }
  return 1;
}

/* A service by its id (WLANConfiguration2) or its name (DeviceInfo, then the first one). */
static Service *service_of(const char *wanted) {
  if (!wanted || !*wanted) return NULL;
  for (int i = 0; i < n_services; i++)
    if (same_text(services[i].id, wanted)) return &services[i];
  for (int i = 0; i < n_services; i++)
    if (same_text(services[i].name, wanted)) return &services[i];
  return NULL;
}

/* ---- SOAP ---- */

typedef struct {
  const char *name;
  const char *value;
} Arg;

static void find_user(void);

/* Calls an action; the element <ActionResponse> of the answer, or NULL with `problem` and `fault_code` set. */
static XNode *soap(const char *service, const char *action, const Arg *args, int n) {
  fault_code = 0;
  problem[0] = 0;
  Service *s = service_of(service);
  if (!s) {
    fault_code = -1;
    snprintf(problem, sizeof problem, "This FRITZ!Box offers no service %s.", service);
    return NULL;
  }
  Text body = {.max = 20000};
  add(&body,
      "<?xml version=\"1.0\" encoding=\"utf-8\"?><s:Envelope "
      "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\" "
      "xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body><u:%s xmlns:u=\"%s\">",
      action, s->type);
  for (int i = 0; i < n; i++) {
    char value[4000];
    if (!xml_escape(args[i].value, value, sizeof value)) {
      snprintf(problem, sizeof problem, "The value of %s is too long.", args[i].name);
      return NULL;
    }
    add(&body, "<%s>%s</%s>", args[i].name, value, args[i].name);
  }
  add(&body, "</u:%s></s:Body></s:Envelope>", action);
  if (body.cut) {
    snprintf(problem, sizeof problem, "The request got too long.");
    return NULL;
  }
  Text soapaction = {.max = 400};
  add(&soapaction, "%s#%s", s->type, action);

  int32_t status = 0;
  size_t got = 0;
  char *text = NULL;
  int sent_auth = 0;
  for (int attempt = 0; attempt < 3; attempt++) {
    char *auth = digest_ready ? authorization(s->control) : NULL;
    sent_auth = auth != NULL;
    text = http("POST", s->control, soapaction.s, auth, body.s, &status, &got);
    if (!text) return NULL;
    if (status != 401) break;
    int stale = 0;
    if (!take_challenge(&stale)) break;
    if (sent_auth && !stale) {
      status = 401;
      break;
    }
    if (!*user) find_user();
  }
  if (status == 401) {
    snprintf(problem, sizeof problem,
             "The FRITZ!Box does not accept the user name and password%s. Check them in the settings of the "
             "connection; after several wrong tries the box waits a while before it accepts a sign-in again.",
             *user_setting ? "" : " (no user name is set: the package used the one the box named last)");
    return NULL;
  }
  if (status == 200) {
    XNode *doc = xml_parse(text, got);
    XNode *b = xml_find(doc, "Body");
    if (b && b->child) return b->child;
    snprintf(problem, sizeof problem, "The FRITZ!Box sent no readable answer to %s.", action);
    return NULL;
  }
  XNode *doc = xml_parse(text, got);
  XNode *detail = doc ? xml_find(doc, "UPnPError") : NULL;
  if (detail) {
    fault_code = atoi(xml_text(detail, "errorCode", "0"));
    const char *why = trimmed(xml_text(detail, "errorDescription", ""));
    if (fault_code == 401 || (fault_code == 501 && contains(why, "invalid action"))) fault_code = -1;
    if (fault_code == -1)
      snprintf(problem, sizeof problem, "This FRITZ!Box does not offer %s %s.", s->id, action);
    else if (fault_code == 606 || contains(why, "not authorized"))
      snprintf(problem, sizeof problem,
               "The FRITZ!Box refused %s %s: the user of the connection lacks the right for it (606). Give it the "
               "right \"FRITZ!Box settings\" (for calls and messages also \"Voice messages, fax messages, "
               "FRITZ!App Fon and call list\", for smart home \"Smart Home\") under System, FRITZ!Box Users.",
               s->id, action);
    else
      snprintf(problem, sizeof problem, "The FRITZ!Box refused %s %s: %s (%d).", s->id, action,
               *why ? why : "no reason given", fault_code);
    return NULL;
  }
  snprintf(problem, sizeof problem, "The FRITZ!Box answered %d to %s %s.", (int)status, s->id, action);
  return NULL;
}

static XNode *call0(const char *service, const char *action) { return soap(service, action, NULL, 0); }

static XNode *call1(const char *service, const char *action, const char *name, const char *value) {
  Arg a[1] = {{name, value}};
  return soap(service, action, a, 1);
}

static XNode *call_index(const char *service, const char *action, const char *name, int index) {
  char v[16];
  snprintf(v, sizeof v, "%d", index);
  return call1(service, action, name, v);
}

/* A value of an answer, trimmed; "" if missing. */
static const char *val(const XNode *answer, const char *name) { return trimmed(xml_text(answer, name, "")); }
static double num(const XNode *answer, const char *name) { return atof(val(answer, name)); }

/* Without a user name: the one the box names as the last one used (as FRITZ!OS does for sign-in with password
 * only). The list of user names needs no sign-in. */
static void find_user(void) {
  if (*user) return;
  int ready = digest_ready;
  digest_ready = 0;
  XNode *a = call0("LANConfigSecurity1", "X_AVM-DE_GetUserList");
  digest_ready = ready;
  const char *list = val(a, "NewX_AVM-DE_UserList");
  XNode *doc = *list ? xml_parse(list, strlen(list)) : NULL;
  const char *first = NULL, *chosen = NULL;
  for (XNode *u = doc ? xml_find(doc, "Username") : NULL; u; u = u->next) {
    if (strcmp(u->name, "Username")) continue;
    if (!first) first = u->text;
    if (xml_attr_is(u, "last", "1")) chosen = u->text;
  }
  if (!chosen) chosen = first;
  if (chosen && strlen(trimmed(chosen)) < sizeof user) strcpy(user, trimmed(chosen));
}

/* ---- Rendering any answer ---- */

static void indent(Text *t, int n) { add(t, "%*s", n, ""); }

/* An XML list inside a value (the box sends some lists so), as lines; secrets hidden. */
static void render_xml(Text *t, const char *service, const XNode *n, int ind, int depth) {
  for (XNode *c = n->child; c; c = c->next) {
    const char *text = trimmed(c->text);
    if (!c->child && !*text) continue;
    indent(t, ind);
    if (c->child) {
      add(t, "%s:\n", c->name);
      if (depth > 0) render_xml(t, service, c, ind + 2, depth - 1);
    } else if (secret_name(service, c->name)) {
      add(t, "%s: (hidden)\n", c->name);
    } else {
      add(t, "%s: ", c->name);
      value_text(t, text);
      add(t, "\n");
    }
  }
}

/* The out-arguments of an answer as "Name: value" lines; empty ones are left out, secrets hidden. */
static void render_answer(Text *t, const char *service, const XNode *answer, int ind) {
  int any = 0;
  for (XNode *c = answer ? answer->child : NULL; c; c = c->next) {
    const char *v = trimmed(c->text);
    if (!*v) continue;
    any = 1;
    indent(t, ind);
    if (secret_name(service, c->name)) {
      add(t, "%s: (hidden)\n", c->name);
      continue;
    }
    if (*v == '<') {
      XNode *doc = xml_parse(v, strlen(v));
      if (doc && doc->child) {
        add(t, "%s:\n", c->name);
        render_xml(t, service, doc, ind + 2, 6);
        continue;
      }
    }
    add(t, "%s: ", c->name);
    value_text(t, v);
    add(t, "\n");
  }
  if (!any) {
    indent(t, ind);
    add(t, "(nothing)\n");
  }
}

/* One action as a section; silent when this box does not offer it. */
static void section(Text *t, const char *service, const char *action, const Arg *args, int n) {
  XNode *a = soap(service, action, args, n);
  if (!a && fault_code == -1) return;
  Service *s = service_of(service);
  add(t, "%s %s\n", s ? s->id : service, action);
  if (!a) add(t, "  %s\n", problem);
  else render_answer(t, service, a, 2);
}

/* ---- Common lookups ---- */

/* The service of the internet connection (WANPPPConnection1 or WANIPConnection1). */
static const char *connection_service(void) {
  XNode *a = call0("Layer3Forwarding1", "GetDefaultConnectionService");
  const char *d = val(a, "NewDefaultConnectionService");
  if (contains(d, "WANPPPConnection") && service_of("WANPPPConnection1")) return "WANPPPConnection1";
  if (contains(d, "WANIPConnection") && service_of("WANIPConnection1")) return "WANIPConnection1";
  if (service_of("WANPPPConnection1")) {
    XNode *p = call0("WANPPPConnection1", "GetInfo");
    if (same_text(val(p, "NewConnectionStatus"), "Connected") || !service_of("WANIPConnection1"))
      return "WANPPPConnection1";
  }
  return service_of("WANIPConnection1") ? "WANIPConnection1" : NULL;
}

/* The Wi-Fi networks: WLANConfiguration1 … 4. */
typedef struct {
  Service *s;
  XNode *info;
  int guest;
  int clients;
  const char *band;
} Wlan;

static Wlan wlans[8];
static int n_wlans = -1;

static int load_wlans(void) {
  if (n_wlans >= 0) return n_wlans;
  n_wlans = 0;
  for (int i = 0; i < n_services && n_wlans < 8; i++) {
    if (strcmp(services[i].name, "WLANConfiguration")) continue;
    Wlan *w = &wlans[n_wlans++];
    w->s = &services[i];
    w->info = call0(w->s->id, "GetInfo");
    XNode *ext = call0(w->s->id, "X_AVM-DE_GetWLANExtInfo");
    w->guest = contains(val(ext, "NewX_AVM-DE_APType"), "guest");
    XNode *assoc = call0(w->s->id, "GetTotalAssociations");
    w->clients = assoc ? atoi(val(assoc, "NewTotalAssociations")) : -1;
    const char *band = val(w->info, "NewX_AVM-DE_FrequencyBand");
    int channel = atoi(val(w->info, "NewChannel"));
    if (*band) w->band = contains(band, "24") ? "2.4 GHz" : contains(band, "60") ? "6 GHz" : "5 GHz";
    else if (channel) w->band = channel <= 14 ? "2.4 GHz" : "5 GHz";
    else w->band = "";
  }
  /* Without a type from the box: as FRITZ!OS counts them, the last of three or four is the guest network. */
  int typed = 0;
  for (int i = 0; i < n_wlans; i++) typed |= wlans[i].guest;
  if (!typed && n_wlans >= 3) wlans[n_wlans - 1].guest = 1;
  return n_wlans;
}

static void wlan_line(Text *t, const Wlan *w) {
  const char *ssid = val(w->info, "NewSSID");
  int on = atoi(val(w->info, "NewEnable"));
  add(t, "\"%s\"%s%s%s: %s", *ssid ? ssid : "?", *w->band ? " " : "", w->band, w->guest ? " (guest)" : "",
      !w->info ? "unknown" : on ? "on" : "off");
  if (on) {
    const char *ch = val(w->info, "NewChannel");
    const char *std = val(w->info, "NewStandard");
    if (*ch) add(t, ", channel %s", ch);
    if (*std) add(t, ", 802.11%s", std);
    if (w->clients >= 0) add(t, ", %d device%s", w->clients, w->clients == 1 ? "" : "s");
  }
  add(t, " [%s]", w->s->id);
}

/* ---- The hosts (devices of the home network) ---- */

typedef struct {
  XNode **items;
  int n;
} Hosts;

/* A field of a host, as in the host list file (IPAddress) or an answer (NewIPAddress). */
static const char *field(const XNode *item, const char *name) {
  const char *v = xml_text(item, name, NULL);
  if (v) return trimmed(v);
  char n[100];
  snprintf(n, sizeof n, "New%s", name);
  return trimmed(xml_text(item, n, ""));
}

static Hosts load_hosts(void) {
  Hosts h = {0};
  XNode *a = call0("Hosts1", "X_AVM-DE_GetHostListPath");
  const char *path = val(a, "NewX_AVM-DE_HostListPath");
  XNode *doc = NULL;
  if (*path) {
    size_t got = 0;
    char *text = fetch(path, &got);
    doc = text ? xml_parse(text, got) : NULL;
  }
  XNode *list = doc ? xml_find(doc, "List") : NULL;
  if (list) {
    for (XNode *c = list->child; c; c = c->next) h.n += !strcmp(c->name, "Item");
    h.items = calloc((size_t)h.n + 1, sizeof *h.items);
    int i = 0;
    for (XNode *c = list->child; c && h.items; c = c->next)
      if (!strcmp(c->name, "Item")) h.items[i++] = c;
    return h;
  }
  /* Older FRITZ!OS: one entry after the other. */
  XNode *count = call0("Hosts1", "GetHostNumberOfEntries");
  int n = count ? atoi(val(count, "NewHostNumberOfEntries")) : 0;
  if (n > 400) n = 400;
  h.items = calloc((size_t)n + 1, sizeof *h.items);
  for (int i = 0; i < n && h.items; i++) {
    XNode *e = call_index("Hosts1", "GetGenericHostEntry", "NewIndex", i);
    if (e) h.items[h.n++] = e;
  }
  return h;
}

static void mac_plain(const char *s, char out[13]) {
  int o = 0;
  for (; s && *s && o < 12; s++) {
    char c = (char)lower(*s);
    if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) out[o++] = c;
  }
  out[o] = 0;
}

static int mac_eq(const char *a, const char *b) {
  char x[13], y[13];
  mac_plain(a, x);
  mac_plain(b, y);
  return strlen(x) == 12 && !strcmp(x, y);
}

static const char *host_name(const XNode *h) {
  const char *n = field(h, "HostName");
  if (!*n) n = field(h, "X_AVM-DE_FriendlyName");
  return *n ? n : field(h, "IPAddress");
}

static int host_active(const XNode *h) { return atoi(field(h, "Active")) == 1; }

/* The one host that fits: name, IP or MAC address exactly, else a unique part of the name. */
static XNode *find_host(const Hosts *h, const char *wanted) {
  XNode *exact = NULL, *part = NULL;
  int n_part = 0;
  Text names = {.max = 600};
  for (int i = 0; i < h->n; i++) {
    XNode *x = h->items[i];
    if (mac_eq(field(x, "MACAddress"), wanted) || same_text(field(x, "IPAddress"), wanted) ||
        same_text(host_name(x), wanted)) {
      if (!exact || (host_active(x) && !host_active(exact))) exact = x;
    } else if (contains(host_name(x), wanted)) {
      if (n_part < 8) add(&names, "%s%s", n_part ? ", " : "", host_name(x));
      part = x;
      n_part++;
    }
  }
  if (exact) return exact;
  if (n_part == 1) return part;
  if (n_part > 1)
    snprintf(problem, sizeof problem, "Several devices fit \"%s\": %s%s. Name one exactly, or its IP or MAC.",
             wanted, names.s ? names.s : "", n_part > 8 ? " …" : "");
  else
    snprintf(problem, sizeof problem, "No device of the home network fits \"%s\".", wanted);
  return NULL;
}

static void host_line(Text *t, const XNode *x) {
  const char *ip = field(x, "IPAddress");
  const char *type = field(x, "InterfaceType");
  add(t, "%s", host_name(x));
  if (*ip && strcmp(ip, host_name(x))) add(t, "  %s", ip);
  const char *mac = field(x, "MACAddress");
  if (*mac) add(t, "  %s", mac);
  if (!host_active(x)) add(t, "  offline");
  else if (same_text(type, "Ethernet")) {
    const char *port = field(x, "X_AVM-DE_Port");
    add(t, "  LAN%s%s", *port && strcmp(port, "0") ? " " : "", *port && strcmp(port, "0") ? port : "");
  } else if (contains(type, "802.11")) add(t, "  Wi-Fi");
  else if (*type) add(t, "  %s", type);
  double speed = atof(field(x, "X_AVM-DE_Speed"));
  if (host_active(x) && speed > 0) add(t, " %.0f Mbit/s", speed);
  if (atoi(field(x, "X_AVM-DE_Guest")) == 1) add(t, "  guest");
  if (atoi(field(x, "X_AVM-DE_VPN")) == 1) add(t, "  VPN");
  if (same_text(field(x, "X_AVM-DE_WANAccess"), "denied") || atoi(field(x, "X_AVM-DE_Disallow")) == 1)
    add(t, "  internet blocked");
  const char *model_of = field(x, "X_AVM-DE_Model");
  if (*model_of) add(t, "  (%s)", model_of);
  add(t, "\n");
}

/* ---- Tools: overview ---- */

static int32_t overview(const JValue *input) {
  (void)input;
  Text t = {0};
  const char *ip = "", *ip6 = "";
  int connected = -1; /* unknown */
  XNode *info = call0("DeviceInfo1", "GetInfo");
  const char *name = info ? val(info, "NewModelName") : model;
  add(&t, "%s", *name ? name : model);
  const char *fw = info ? val(info, "NewSoftwareVersion") : box_version;
  if (*fw) add(&t, ", FRITZ!OS %s", fw);
  if (info && *val(info, "NewUpTime")) {
    add(&t, ", up ");
    duration_text(&t, num(info, "NewUpTime"));
  }
  add(&t, "\n");
  if (!info && fault_code != -1) add(&t, "  %s\n", problem);
  XNode *ui = call0("UserInterface1", "GetInfo");
  if (ui) {
    if (atoi(val(ui, "NewUpgradeAvailable")) == 1)
      add(&t, "Update: FRITZ!OS %s is available\n", *val(ui, "NewX_AVM-DE_Version") ? val(ui, "NewX_AVM-DE_Version") : "(newer)");
    else add(&t, "Update: FRITZ!OS is current\n");
  }

  const char *conn = connection_service();
  XNode *link = call0("WANCommonInterfaceConfig1", "GetCommonLinkProperties");
  if (conn) {
    XNode *c = call0(conn, "GetInfo");
    const char *state = val(c, "NewConnectionStatus");
    if (c) connected = same_text(state, "Connected");
    add(&t, "Internet: %s", !c ? "unknown" : same_text(state, "Connected") ? "connected" : *state ? state : "?");
    const char *type = val(link, "NewWANAccessType");
    if (*type) add(&t, " over %s", starts_with(type, "X_AVM-DE_") ? type + 9 : type);
    if (c && same_text(state, "Connected") && *val(c, "NewUptime")) {
      add(&t, " for ");
      duration_text(&t, num(c, "NewUptime"));
    }
    ip = val(c, "NewExternalIPAddress");
    if (*ip) add(&t, ", IP %s", ip);
    XNode *v6 = service_of("WANIPConnection1") ? call0("WANIPConnection1", "X_AVM-DE_GetExternalIPv6Address") : NULL;
    ip6 = val(v6, "NewExternalIPv6Address");
    if (*ip6) add(&t, ", IPv6 %s", ip6);
    double down = num(link, "NewLayer1DownstreamMaxBitRate"), up = num(link, "NewLayer1UpstreamMaxBitRate");
    if (down > 0) {
      add(&t, ", line ");
      rate_text(&t, down);
      add(&t, " down / ");
      rate_text(&t, up);
      add(&t, " up");
    }
    if (!c && fault_code != -1) add(&t, " (%s)", problem);
    add(&t, "\n");
  } else if (link) {
    add(&t, "Internet: link %s\n", val(link, "NewPhysicalLinkStatus"));
  }

  if (load_wlans()) {
    add(&t, "Wi-Fi:\n");
    for (int i = 0; i < n_wlans; i++) {
      add(&t, "  ");
      wlan_line(&t, &wlans[i]);
      add(&t, "\n");
    }
  }

  Hosts h = load_hosts();
  if (h.n) {
    int on = 0, lan = 0, wifi = 0, guests = 0, blocked = 0;
    for (int i = 0; i < h.n; i++) {
      XNode *x = h.items[i];
      if (!host_active(x)) continue;
      on++;
      const char *type = field(x, "InterfaceType");
      if (same_text(type, "Ethernet")) lan++;
      else if (contains(type, "802.11")) wifi++;
      if (atoi(field(x, "X_AVM-DE_Guest")) == 1) guests++;
      if (same_text(field(x, "X_AVM-DE_WANAccess"), "denied")) blocked++;
    }
    add(&t, "Devices: %d online of %d known (%d LAN, %d Wi-Fi", on, h.n, lan, wifi);
    if (guests) add(&t, ", %d guest%s", guests, guests == 1 ? "" : "s");
    add(&t, ")");
    if (blocked) add(&t, ", %d without internet", blocked);
    add(&t, "\n");
  }

  XNode *dect = call0("X_AVM-DE_Dect1", "GetNumberOfDectEntries");
  if (dect) add(&t, "DECT: %s handset%s\n", val(dect, "NewNumberOfEntries"),
                 atoi(val(dect, "NewNumberOfEntries")) == 1 ? "" : "s");
  add(&t, "More: fritzbox.devices.list, fritzbox.box.read (area)\n");
  /* For programs that need the public addresses; without a connection the box may say 0.0.0.0. */
  int known = connected == 1 && *ip && strcmp(ip, "0.0.0.0");
  Text d = {0};
  add(&d, "{\"internet\":{\"connected\":%s,\"ipv4\":", connected < 0 ? "null" : connected ? "true" : "false");
  if (known) jstr(&d, ip);
  else add(&d, "null");
  add(&d, ",\"ipv6\":");
  if (connected == 1 && *ip6 && strcmp(ip6, "::")) jstr(&d, ip6);
  else add(&d, "null");
  add(&d, "}}");
  return finish_with(&t, &d);
}

/* ---- Tools: devices ---- */

static int32_t devices_list(const JValue *input) {
  const char *device = json_str(input, "device", "");
  const char *query = json_str(input, "query", "");
  int all = json_true(input, "all");
  Hosts h = load_hosts();
  if (!h.n) return *problem ? say(problem) : none("The FRITZ!Box lists no devices.");
  Text t = {0};
  if (*device) {
    XNode *x = find_host(&h, device);
    if (!x) return say(problem);
    host_line(&t, x);
    render_xml(&t, "Hosts", x, 2, 2);
    const char *mac = field(x, "MACAddress");
    if (host_active(x) && contains(field(x, "InterfaceType"), "802.11") && *mac && load_wlans()) {
      for (int i = 0; i < n_wlans; i++) {
        XNode *a = call1(wlans[i].s->id, "GetSpecificAssociatedDeviceInfo", "NewAssociatedDeviceMACAddress", mac);
        if (!a) continue;
        add(&t, "Wi-Fi \"%s\" %s:\n", val(wlans[i].info, "NewSSID"), wlans[i].band);
        render_answer(&t, wlans[i].s->id, a, 2);
        break;
      }
    }
    return finish(&t);
  }
  int shown = 0, offline = 0;
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < h.n; i++) {
      XNode *x = h.items[i];
      if (host_active(x) != (pass == 0)) continue;
      if (*query && !contains(host_name(x), query) && !contains(field(x, "IPAddress"), query) &&
          !mac_eq(field(x, "MACAddress"), query) && !contains(field(x, "X_AVM-DE_Model"), query))
        continue;
      if (pass == 1 && !all) {
        offline++;
        continue;
      }
      host_line(&t, x);
      shown++;
    }
  }
  if (!shown) add(&t, "No device fits.\n");
  if (offline) add(&t, "(%d known device%s offline; all: true lists them too)\n", offline, offline == 1 ? "" : "s");
  return finish(&t);
}

/* ---- Tools: areas of box.read ---- */

static int input_int(const JValue *input, const char *key, int fallback, int lo, int hi) {
  double v = json_num(input, key, fallback);
  if (v < lo) v = lo;
  if (v > hi) v = hi;
  return (int)v;
}

static void area_system(Text *t, const JValue *in) {
  (void)in;
  section(t, "DeviceInfo1", "GetInfo", NULL, 0);
  section(t, "UserInterface1", "GetInfo", NULL, 0);
  section(t, "Time1", "GetInfo", NULL, 0);
  section(t, "LANConfigSecurity1", "X_AVM-DE_GetCurrentUser", NULL, 0);
}

static void area_internet(Text *t, const JValue *in) {
  (void)in;
  section(t, "Layer3Forwarding1", "GetDefaultConnectionService", NULL, 0);
  section(t, "WANCommonInterfaceConfig1", "GetCommonLinkProperties", NULL, 0);
  section(t, "WANCommonInterfaceConfig1", "GetTotalBytesSent", NULL, 0);
  section(t, "WANCommonInterfaceConfig1", "GetTotalBytesReceived", NULL, 0);
  Arg sync[1] = {{"NewSyncGroupIndex", "0"}};
  section(t, "WANCommonInterfaceConfig1", "X_AVM-DE_GetOnlineMonitor", sync, 1);
  if (service_of("WANDSLInterfaceConfig1")) section(t, "WANDSLInterfaceConfig1", "GetInfo", NULL, 0);
  const char *conn = connection_service();
  if (conn) section(t, conn, "GetInfo", NULL, 0);
  if (service_of("WANIPConnection1")) {
    section(t, "WANIPConnection1", "X_AVM-DE_GetExternalIPv6Address", NULL, 0);
    section(t, "WANIPConnection1", "X_AVM-DE_GetIPv6Prefix", NULL, 0);
    section(t, "WANIPConnection1", "X_AVM-DE_GetDNSServer", NULL, 0);
  }
  if (service_of("X_AVM-DE_RemoteAccess1")) section(t, "X_AVM-DE_RemoteAccess1", "GetDDNSInfo", NULL, 0);
}

static void area_wlan(Text *t, const JValue *in) {
  (void)in;
  if (!load_wlans()) {
    add(t, "This FRITZ!Box has no Wi-Fi.\n");
    return;
  }
  for (int i = 0; i < n_wlans; i++) {
    wlan_line(t, &wlans[i]);
    add(t, "\n");
    if (wlans[i].info) render_answer(t, wlans[i].s->id, wlans[i].info, 2);
  }
  add(t, "Wi-Fi keys are never shown.\n");
}

static void area_lan(Text *t, const JValue *in) {
  (void)in;
  section(t, "LANHostConfigManagement1", "GetInfo", NULL, 0);
  section(t, "LANEthernetInterfaceConfig1", "GetInfo", NULL, 0);
  section(t, "LANEthernetInterfaceConfig1", "GetStatistics", NULL, 0);
}

static void area_mesh(Text *t, const JValue *in) {
  (void)in;
  XNode *a = call0("Hosts1", "X_AVM-DE_GetMeshListPath");
  const char *path = val(a, "NewX_AVM-DE_MeshListPath");
  if (!*path) {
    add(t, "%s\n", *problem ? problem : "The FRITZ!Box names no mesh list.");
    return;
  }
  size_t got = 0;
  char *text = fetch(path, &got);
  JValue *mesh = text ? json_parse(text, got) : NULL;
  JValue *nodes = json_get(mesh, "nodes");
  if (!nodes || nodes->type != J_ARRAY) {
    add(t, "%s\n", *problem ? problem : "The mesh list of the FRITZ!Box is not readable.");
    return;
  }
  int others = 0;
  for (JValue *n = nodes->child; n; n = n->next) {
    if (!json_true(n, "is_meshed")) {
      others++;
      continue;
    }
    const char *role = json_str(n, "mesh_role", "");
    add(t, "%s (%s), firmware %s, %s\n", json_str(n, "device_name", "?"), json_str(n, "device_model", "?"),
        json_str(n, "device_firmware_version", "?"),
        !strcmp(role, "master") ? "mesh master" : !strcmp(role, "slave") ? "mesh repeater" : role);
    const char *uid = json_str(n, "uid", "");
    if (strcmp(role, "slave")) continue;
    JValue *ifs = json_get(n, "node_interfaces");
    for (JValue *i = ifs ? ifs->child : NULL; i; i = i->next) {
      JValue *links = json_get(i, "node_links");
      for (JValue *l = links ? links->child : NULL; l; l = l->next) {
        if (strcmp(json_str(l, "state", ""), "CONNECTED")) continue;
        const char *other = strcmp(json_str(l, "node_1_uid", ""), uid) ? json_str(l, "node_1_uid", "")
                                                                         : json_str(l, "node_2_uid", "");
        const JValue *up = NULL;
        for (JValue *m = nodes->child; m; m = m->next)
          if (!strcmp(json_str(m, "uid", ""), other)) up = m;
        /* Only the links to the mesh: the uplink of a repeater, not every device it serves. */
        if (!up || !json_true(up, "is_meshed")) continue;
        const char *to = json_str(up, "device_name", other);
        add(t, "  link over %s %s to %s", json_str(i, "type", "?"), json_str(i, "name", ""), to);
        double rx = json_num(l, "cur_data_rate_rx", 0), tx = json_num(l, "cur_data_rate_tx", 0);
        if (rx > 0 || tx > 0) {
          add(t, ", ");
          rate_text(t, rx * 1000);
          add(t, " / ");
          rate_text(t, tx * 1000);
        }
        add(t, "\n");
      }
    }
  }
  if (others) add(t, "%d other device%s in the home network (fritzbox.devices.list)\n", others, others == 1 ? "" : "s");
}

static void area_ports(Text *t, const JValue *in) {
  (void)in;
  const char *conn = connection_service();
  if (!conn) {
    add(t, "The FRITZ!Box names no internet connection.\n");
    return;
  }
  XNode *count = call0(conn, "GetPortMappingNumberOfEntries");
  int n = count ? atoi(val(count, "NewPortMappingNumberOfEntries")) : 0;
  if (!count) {
    add(t, "%s\n", problem);
    return;
  }
  if (n > INDEX_MAX) n = INDEX_MAX;
  add(t, "Port forwardings (IPv4) on %s: %d\n", conn, n);
  for (int i = 0; i < n; i++) {
    XNode *e = call_index(conn, "GetGenericPortMappingEntry", "NewPortMappingIndex", i);
    if (!e) continue;
    add(t, "  %s %s -> %s:%s%s", val(e, "NewProtocol"), val(e, "NewExternalPort"), val(e, "NewInternalClient"),
        val(e, "NewInternalPort"), atoi(val(e, "NewEnabled")) == 1 ? "" : " (off)");
    const char *d = val(e, "NewPortMappingDescription");
    if (*d) add(t, "  \"%s\"", d);
    const char *remote = val(e, "NewRemoteHost");
    if (*remote && strcmp(remote, "0.0.0.0")) add(t, "  only from %s", remote);
    add(t, "\n");
  }
  add(t, "Not shown here, because TR-064 does not offer them: shares set per device in the FRITZ!Box (Internet, Permit "
         "Access), above all an Exposed Host, which forwards every port to one device (often the second router of a "
         "double NAT). Zero forwardings here does not mean the box forwards nothing; look in the FRITZ!Box under "
         "Internet, Permit Access.\n");
}

static void area_dect(Text *t, const JValue *in) {
  (void)in;
  XNode *count = call0("X_AVM-DE_Dect1", "GetNumberOfDectEntries");
  if (!count) {
    add(t, "%s\n", fault_code == -1 ? "This FRITZ!Box has no DECT." : problem);
    return;
  }
  int n = atoi(val(count, "NewNumberOfEntries"));
  if (n > INDEX_MAX) n = INDEX_MAX;
  add(t, "DECT handsets: %d\n", n);
  for (int i = 0; i < n; i++) {
    XNode *e = call_index("X_AVM-DE_Dect1", "GetGenericDectEntry", "NewIndex", i);
    if (!e) continue;
    add(t, "  %s (%s)%s%s\n", val(e, "NewName"), val(e, "NewModel"), atoi(val(e, "NewActive")) == 1 ? "" : ", not registered",
        atoi(val(e, "NewUpdateAvailable")) == 1 ? ", update available" : "");
  }
}

static void tenths(Text *t, const char *label, double v, const char *unit) {
  add(t, ", %s %.1f %s", label, v / 10, unit);
}

static void area_smarthome(Text *t, const JValue *in) {
  const char *query = json_str(in, "query", "");
  int shown = 0;
  for (int i = 0; i < INDEX_MAX; i++) {
    XNode *d = call_index("X_AVM-DE_Homeauto1", "GetGenericDeviceInfos", "NewIndex", i);
    if (!d) {
      if (i == 0 && fault_code == -1) add(t, "This FRITZ!Box offers no smart home.\n");
      else if (i == 0 && fault_code != 713 && fault_code != 714) add(t, "%s\n", problem);
      break;
    }
    const char *name = val(d, "NewDeviceName");
    const char *ain = val(d, "NewAIN");
    if (*query && !contains(name, query) && !contains(ain, query) && !contains(val(d, "NewProductName"), query))
      continue;
    shown++;
    add(t, "%s (%s, AIN %s)", name, val(d, "NewProductName"), ain);
    const char *present = val(d, "NewPresent");
    if (!same_text(present, "CONNECTED")) add(t, ", %s", *present ? present : "unknown");
    if (same_text(val(d, "NewSwitchIsEnabled"), "ENABLED")) {
      add(t, ", switch %s", val(d, "NewSwitchState"));
      if (same_text(val(d, "NewSwitchLock"), "1") || same_text(val(d, "NewSwitchLock"), "true")) add(t, " (locked)");
    }
    if (same_text(val(d, "NewMultimeterIsEnabled"), "ENABLED") && same_text(val(d, "NewMultimeterIsValid"), "VALID"))
      add(t, ", power %.2f W, energy %.3f kWh", num(d, "NewMultimeterPower") / 100,
          num(d, "NewMultimeterEnergy") / 1000);
    if (same_text(val(d, "NewTemperatureIsEnabled"), "ENABLED") &&
        same_text(val(d, "NewTemperatureIsValid"), "VALID"))
      tenths(t, "temperature", num(d, "NewTemperatureCelsius"), "°C");
    if (same_text(val(d, "NewHkrIsEnabled"), "ENABLED") && same_text(val(d, "NewHkrIsValid"), "VALID")) {
      tenths(t, "radiator now", num(d, "NewHkrIsTemperature"), "°C");
      const char *vent = val(d, "NewHkrSetVentilStatus");
      if (same_text(vent, "TEMP")) tenths(t, "set", num(d, "NewHkrSetTemperature"), "°C");
      else add(t, ", set %s", vent);
      tenths(t, "comfort", num(d, "NewHkrComfortTemperature"), "°C");
      tenths(t, "reduced", num(d, "NewHkrReduceTemperature"), "°C");
    }
    add(t, "\n");
  }
  if (!shown && t->len == 0) add(t, "No smart home device fits.\n");
}

static void area_phone(Text *t, const JValue *in) {
  (void)in;
  section(t, "X_VoIP1", "X_AVM-DE_GetNumbers", NULL, 0);
  section(t, "X_VoIP1", "X_AVM-DE_GetClients", NULL, 0);
  section(t, "X_AVM-DE_OnTel1", "GetDeflections", NULL, 0);
  add(t, "Passwords of telephony are never shown.\n");
}

static const char *call_kind(int type) {
  switch (type) {
    case 1: return "incoming";
    case 2: return "missed";
    case 3: return "outgoing";
    case 9: return "incoming, active";
    case 10: return "rejected";
    case 11: return "outgoing, active";
    default: return "call";
  }
}

static void area_calls(Text *t, const JValue *in) {
  int days = input_int(in, "days", 7, 1, 365);
  int limit = input_int(in, "limit", 50, 1, 500);
  const char *kind = json_str(in, "kind", "");
  const char *query = json_str(in, "query", "");
  XNode *a = call0("X_AVM-DE_OnTel1", "GetCallList");
  const char *url = val(a, "NewCallListURL");
  if (!*url) {
    add(t, "%s\n", *problem ? problem : "The FRITZ!Box names no call list.");
    return;
  }
  Text u = {.max = 1500};
  add(&u, "%s%cdays=%d", url, strchr(url, '?') ? '&' : '?', days);
  size_t got = 0;
  char *text = fetch(u.s, &got);
  XNode *doc = text ? xml_parse(text, got) : NULL;
  XNode *root = doc ? xml_find(doc, "root") : NULL;
  if (!root) {
    add(t, "%s\n", *problem ? problem : "The call list of the FRITZ!Box is not readable.");
    return;
  }
  int shown = 0, total = 0;
  for (XNode *c = root->child; c; c = c->next) {
    if (strcmp(c->name, "Call")) continue;
    int type = atoi(field(c, "Type"));
    const char *k = call_kind(type);
    if (*kind && strcmp(kind, "all") && !starts_with(k, kind)) continue;
    int out = type == 3 || type == 11;
    const char *other = out ? field(c, "Called") : field(c, "Caller");
    const char *own = out ? field(c, "Caller") : field(c, "Called");
    const char *name = field(c, "Name");
    if (*query && !contains(other, query) && !contains(name, query) && !contains(field(c, "Device"), query))
      continue;
    total++;
    if (shown >= limit) continue;
    shown++;
    add(t, "%s  %s  %s %s", field(c, "Date"), k, out ? "to" : "from", *other ? other : "(number withheld)");
    if (*name) add(t, " (%s)", name);
    if (*own) add(t, "  on %s", own);
    const char *dev = field(c, "Device");
    if (*dev) add(t, "  via %s", dev);
    const char *dur = field(c, "Duration");
    if (*dur && strcmp(dur, "0:00")) add(t, "  %s", dur);
    add(t, "\n");
  }
  if (!total) add(t, "No calls in the last %d day%s fit.\n", days, days == 1 ? "" : "s");
  else if (total > shown) add(t, "(%d more; narrow with kind, query or days, or raise limit)\n", total - shown);
}

static void area_answering_machine(Text *t, const JValue *in) {
  int limit = input_int(in, "limit", 50, 1, 500);
  XNode *list = call0("X_AVM-DE_TAM1", "GetList");
  const char *x = val(list, "NewTAMList");
  XNode *doc = *x ? xml_parse(x, strlen(x)) : NULL;
  int indexes[5] = {0}, n = 0;
  const char *names[5] = {0};
  for (XNode *i = doc ? xml_find(doc, "Item") : NULL; i && n < 5; i = i->next) {
    if (strcmp(i->name, "Item")) continue;
    if (atoi(field(i, "Display")) != 1 && atoi(field(i, "Enable")) != 1) continue;
    names[n] = field(i, "Name");
    indexes[n++] = atoi(field(i, "Index"));
  }
  if (!list) {
    add(t, "%s\n", fault_code == -1 ? "This FRITZ!Box has no answering machine." : problem);
    return;
  }
  if (!n) {
    add(t, "No answering machine is set up.\n");
    return;
  }
  for (int k = 0; k < n; k++) {
    add(t, "%s:\n", *names[k] ? names[k] : "Answering machine");
    XNode *m = call_index("X_AVM-DE_TAM1", "GetMessageList", "NewIndex", indexes[k]);
    const char *url = val(m, "NewURL");
    size_t got = 0;
    char *text = *url ? fetch(url, &got) : NULL;
    XNode *mdoc = text ? xml_parse(text, got) : NULL;
    XNode *root = mdoc ? xml_find(mdoc, "Root") : NULL;
    int shown = 0;
    for (XNode *c = root ? root->child : NULL; c; c = c->next) {
      if (strcmp(c->name, "Message") || shown >= limit) continue;
      shown++;
      const char *number = field(c, "Number"), *name = field(c, "Name");
      add(t, "  %s  from %s", field(c, "Date"), *number ? number : "(number withheld)");
      if (*name) add(t, " (%s)", name);
      add(t, "  %s%s\n", field(c, "Duration"), atoi(field(c, "New")) == 1 ? "  new" : "");
    }
    if (!root) add(t, "  %s\n", *problem ? problem : "The list is not readable.");
    else if (!shown) add(t, "  no messages\n");
  }
}

static void area_log(Text *t, const JValue *in) {
  int limit = input_int(in, "limit", 40, 1, 400);
  const char *query = json_str(in, "query", "");
  XNode *a = call0("DeviceInfo1", "GetDeviceLog");
  if (!a) {
    add(t, "%s\n", problem);
    return;
  }
  const char *log = val(a, "NewDeviceLog");
  int shown = 0;
  for (const char *p = log; *p && shown < limit;) {
    const char *e = strchr(p, '\n');
    size_t n = e ? (size_t)(e - p) : strlen(p);
    char line[1000];
    snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line - 1 ? n : sizeof line - 1), p);
    if (*line && contains(line, query)) {
      add(t, "%s\n", line);
      shown++;
    }
    p += n + (e ? 1 : 0);
  }
  if (!shown) add(t, "No entry of the event log fits.\n");
}

static void area_firmware(Text *t, const JValue *in) {
  (void)in;
  section(t, "UserInterface1", "GetInfo", NULL, 0);
  Hosts h = load_hosts();
  int any = 0;
  for (int i = 0; i < h.n; i++) {
    if (atoi(field(h.items[i], "X_AVM-DE_UpdateAvailable")) != 1) continue;
    if (!any) add(t, "Devices of the home network with an update (mesh):\n");
    any = 1;
    add(t, "  %s %s\n", host_name(h.items[i]), field(h.items[i], "X_AVM-DE_Model"));
  }
  XNode *count = call0("X_AVM-DE_Dect1", "GetNumberOfDectEntries");
  int n = count ? atoi(val(count, "NewNumberOfEntries")) : 0;
  for (int i = 0; i < n && i < INDEX_MAX; i++) {
    XNode *e = call_index("X_AVM-DE_Dect1", "GetGenericDectEntry", "NewIndex", i);
    if (e && atoi(val(e, "NewUpdateAvailable")) == 1) add(t, "DECT handset %s: update available\n", val(e, "NewName"));
  }
}

/* ---- The descriptions of the services (SCPD), for find and the generic calls ---- */

static XNode *actions_of(Service *s) {
  if (s->actions) return s->actions;
  if (!*s->scpd || *s->scpd != '/') return NULL;
  int32_t status;
  size_t got = 0;
  char *text = http("GET", s->scpd, NULL, NULL, NULL, &status, &got);
  if (!text || status != 200) return NULL;
  XNode *doc = xml_parse(text, got);
  s->actions = xml_find(doc, "actionList");
  return s->actions;
}

static XNode *action_of(Service *s, const char *name) {
  XNode *list = actions_of(s);
  for (XNode *a = list ? list->child : NULL; a; a = a->next)
    if (!strcmp(a->name, "action") && !strcmp(trimmed(xml_text(a, "name", "")), name)) return a;
  return NULL;
}

/* Reading actions change nothing: Get…, X_AVM-DE_Get…, X_Get…. */
static int read_action(const char *name) {
  return starts_with(name, "Get") || starts_with(name, "X_AVM-DE_Get") || starts_with(name, "X_Get");
}

static void arguments_text(Text *t, XNode *action, const char *direction) {
  XNode *list = xml_child(action, "argumentList");
  int first = 1;
  for (XNode *a = list ? list->child : NULL; a; a = a->next) {
    if (strcmp(a->name, "argument") || strcmp(trimmed(xml_text(a, "direction", "")), direction)) continue;
    add(t, "%s%s", first ? "" : ", ", trimmed(xml_text(a, "name", "")));
    first = 0;
  }
  if (first) add(t, "-");
}

static int words_fit(const char *query, const char *a, const char *b, const char *c) {
  char word[100];
  const char *p = query;
  while (*p) {
    while (*p == ' ') p++;
    size_t n = 0;
    while (p[n] && p[n] != ' ') n++;
    if (!n) break;
    snprintf(word, sizeof word, "%.*s", (int)(n < 99 ? n : 99), p);
    if (!contains(a, word) && !contains(b, word) && !contains(c, word)) return 0;
    p += n;
  }
  return 1;
}

static int32_t find_actions(const JValue *in) {
  const char *query = json_str(in, "find", "");
  const char *only = json_str(in, "service", "");
  int details = json_true(in, "details");
  int limit = input_int(in, "limit", 25, 1, 80);
  Text t = {0};
  int hits = 0, more = 0;
  for (int i = 0; i < n_services; i++) {
    Service *s = &services[i];
    if (*only && !same_text(s->id, only) && !same_text(s->name, only)) continue;
    XNode *list = actions_of(s);
    for (XNode *a = list ? list->child : NULL; a; a = a->next) {
      if (strcmp(a->name, "action")) continue;
      const char *name = trimmed(xml_text(a, "name", ""));
      Text args = {.max = 4000};
      arguments_text(&args, a, "in");
      add(&args, " ");
      arguments_text(&args, a, "out");
      if (!words_fit(query, s->id, name, args.s)) continue;
      if (hits >= limit) {
        more++;
        continue;
      }
      hits++;
      add(&t, "%s %s (%s)\n  in: ", s->id, name, read_action(name) ? "read: fritzbox.box.read" : "change: fritzbox.box.change");
      arguments_text(&t, a, "in");
      if (details || hits <= 5) {
        add(&t, "\n  out: ");
        arguments_text(&t, a, "out");
      }
      add(&t, "\n");
    }
  }
  if (!hits) add(&t, "No action of this FRITZ!Box fits \"%s\". Services: ", query);
  if (!hits)
    for (int i = 0; i < n_services; i++) add(&t, "%s%s", i ? ", " : "", services[i].id);
  if (!hits) add(&t, "\n");
  if (more) add(&t, "(%d more; add words or raise limit)\n", more);
  return finish(&t);
}

/* The arguments of a generic call from an object of names and values; 0 with `problem` set. */
static int generic_args(const JValue *object, Arg *args, int *n) {
  *n = 0;
  for (const JValue *m = object && object->type == J_OBJECT ? object->child : NULL; m; m = m->next) {
    if (*n >= ARGS_MAX) {
      snprintf(problem, sizeof problem, "At most %d arguments.", ARGS_MAX);
      return 0;
    }
    if (!safe_name(m->key)) {
      snprintf(problem, sizeof problem, "\"%s\" is no name of an argument.", m->key ? m->key : "");
      return 0;
    }
    char *v;
    if (m->type == J_STRING) v = m->string;
    else if (m->type == J_TRUE) v = "1";
    else if (m->type == J_FALSE) v = "0";
    else if (m->type == J_NUMBER) {
      v = malloc(32);
      if (!v) return 0;
      snprintf(v, 32, "%.0f", m->number);
    } else {
      snprintf(problem, sizeof problem, "The argument %s needs a text, number or yes/no.", m->key);
      return 0;
    }
    if (strstr(v, "(hidden)")) {
      snprintf(problem, sizeof problem,
               "The argument %s holds \"(hidden)\": that is no value, only where a secret was left out. Ask the "
               "person for the real value or leave the argument out.",
               m->key);
      return 0;
    }
    args[(*n)++] = (Arg){m->key, v};
  }
  return 1;
}

/* Checks a generic call against the description of the service; 0 with `problem` set. */
static int generic_check(const char *service, const char *action, const Arg *args, int n, Service **out,
                         XNode **act) {
  if (!safe_name(service) || !safe_name(action)) {
    snprintf(problem, sizeof problem, "Name service and soap_action as fritzbox.box.read with find shows them.");
    return 0;
  }
  Service *s = service_of(service);
  if (!s) {
    snprintf(problem, sizeof problem, "This FRITZ!Box offers no service %s (fritzbox.box.read with find lists them).",
             service);
    return 0;
  }
  XNode *a = action_of(s, action);
  if (!a && actions_of(s)) {
    snprintf(problem, sizeof problem, "%s has no action %s (fritzbox.box.read with find and service lists them).",
             s->id, action);
    return 0;
  }
  if (a) {
    XNode *list = xml_child(a, "argumentList");
    for (int i = 0; i < n; i++) {
      int known = 0;
      for (XNode *x = list ? list->child : NULL; x; x = x->next)
        if (!strcmp(x->name, "argument") && !strcmp(trimmed(xml_text(x, "name", "")), args[i].name) &&
            !strcmp(trimmed(xml_text(x, "direction", "")), "in"))
          known = 1;
      if (!known) {
        Text names = {.max = 400};
        arguments_text(&names, a, "in");
        snprintf(problem, sizeof problem, "%s %s takes no argument %s; it takes: %s.", s->id, action, args[i].name,
                 names.s ? names.s : "-");
        return 0;
      }
    }
  }
  *out = s;
  *act = a;
  return 1;
}

static int32_t generic_read(const JValue *in) {
  const char *service = json_str(in, "service", "");
  const char *action = json_str(in, "soap_action", "");
  if (!read_action(action))
    return say("fritzbox.box.read calls only reading actions (Get…, X_AVM-DE_Get…). For any other action use "
               "fritzbox.box.change with action call.");
  Arg args[ARGS_MAX];
  int n;
  Service *s;
  XNode *a;
  if (!generic_args(json_get(in, "arguments"), args, &n) || !generic_check(service, action, args, n, &s, &a))
    return say(problem);
  XNode *answer = soap(s->id, action, args, n);
  if (!answer) return say(problem);
  Text t = {0};
  add(&t, "%s %s\n", s->id, action);
  render_answer(&t, s->id, answer, 2);
  return finish(&t);
}

typedef struct {
  const char *name;
  void (*run)(Text *, const JValue *);
} Area;

static const Area AREAS[] = {
    {"system", area_system},       {"internet", area_internet},
    {"wlan", area_wlan},           {"lan", area_lan},
    {"mesh", area_mesh},           {"ports", area_ports},
    {"dect", area_dect},           {"smarthome", area_smarthome},
    {"phone", area_phone},         {"calls", area_calls},
    {"answering_machine", area_answering_machine}, {"log", area_log},
    {"firmware", area_firmware},
};

static int32_t box_read(const JValue *in) {
  if (*json_str(in, "find", "") || (json_get(in, "find") && !*json_str(in, "soap_action", "")))
    return find_actions(in);
  if (*json_str(in, "soap_action", "")) return generic_read(in);
  const char *area = json_str(in, "area", "");
  for (size_t i = 0; i < sizeof AREAS / sizeof *AREAS; i++) {
    if (strcmp(area, AREAS[i].name)) continue;
    Text t = {0};
    AREAS[i].run(&t, in);
    if (!t.len) add(&t, "(nothing)\n");
    return finish(&t);
  }
  return say("Name an area (system, internet, wlan, lan, mesh, ports, dect, smarthome, phone, calls, "
             "answering_machine, log, firmware), or find to search the actions of TR-064, or service and "
             "soap_action to call one reading action.");
}

/* ---- Tools: box.change ---- */

static int preview_mode;

/* The Wi-Fi networks a wish names: a number (1-4), "guest", or the SSID (all bands with it). */
static int pick_wlans(const char *wanted, int picked[8]) {
  int n = 0;
  if (!load_wlans()) {
    snprintf(problem, sizeof problem, "This FRITZ!Box has no Wi-Fi.");
    return 0;
  }
  if (!wanted || !*wanted) {
    snprintf(problem, sizeof problem, "Name the Wi-Fi network (wlan): its name, guest, or its number 1 to %d.", n_wlans);
    return 0;
  }
  int number = atoi(wanted);
  for (int i = 0; i < n_wlans; i++) {
    const char *id = wlans[i].s->id;
    if ((number > 0 && id[strlen(id) - 1] - '0' == number && strlen(wanted) == 1) || same_text(id, wanted) ||
        (same_text(wanted, "guest") && wlans[i].guest) || same_text(val(wlans[i].info, "NewSSID"), wanted))
      picked[n++] = i;
  }
  if (!n)
    for (int i = 0; i < n_wlans; i++)
      if (contains(val(wlans[i].info, "NewSSID"), wanted)) picked[n++] = i;
  if (!n) snprintf(problem, sizeof problem, "No Wi-Fi network of the FRITZ!Box fits \"%s\".", wanted);
  return n;
}

static int32_t change_wlan(const JValue *in, int on) {
  int picked[8];
  int n = pick_wlans(json_str(in, "wlan", ""), picked);
  if (!n) return say(problem);
  Text t = {0};
  for (int k = 0; k < n; k++) {
    Wlan *w = &wlans[picked[k]];
    int now = atoi(val(w->info, "NewEnable"));
    if (preview_mode) {
      add(&t, "Would switch %s: ", on ? "on" : "off");
      wlan_line(&t, w);
      if (!on && now && w->clients > 0)
        add(&t, ". %d device%s lose%s the connection", w->clients, w->clients == 1 ? "" : "s",
            w->clients == 1 ? "s" : "");
      if (now == on) add(&t, " (it is %s already)", on ? "on" : "off");
      add(&t, "\n");
      continue;
    }
    XNode *a = call1(w->s->id, "SetEnable", "NewEnable", on ? "1" : "0");
    if (!a) add(&t, "\"%s\" %s: %s\n", val(w->info, "NewSSID"), w->band, problem);
    else add(&t, "Switched %s: \"%s\" %s%s\n", on ? "on" : "off", val(w->info, "NewSSID"), w->band, w->guest ? " (guest)" : "");
  }
  if (preview_mode && !on)
    add(&t, "If the assistant reaches CustosHome over this Wi-Fi, it can no longer switch it back on.\n");
  return finish(&t);
}

static XNode *target_host(const JValue *in, Hosts *h) {
  const char *wanted = json_str(in, "device", "");
  if (!*wanted) {
    snprintf(problem, sizeof problem, "Name the device (device): its name, IP or MAC address.");
    return NULL;
  }
  *h = load_hosts();
  if (!h->n) {
    if (!*problem) snprintf(problem, sizeof problem, "The FRITZ!Box lists no devices.");
    return NULL;
  }
  return find_host(h, wanted);
}

static int32_t change_wake(const JValue *in) {
  Hosts h;
  XNode *x = target_host(in, &h);
  if (!x) return say(problem);
  const char *mac = field(x, "MACAddress");
  Text t = {0};
  if (preview_mode) {
    add(&t, "Would send a wake-up packet (Wake on LAN) to %s (%s)%s.\n", host_name(x), mac,
        host_active(x) ? "; it is online already" : "");
    return finish(&t);
  }
  if (!call1("Hosts1", "X_AVM-DE_WakeOnLANByMACAddress", "NewMACAddress", mac)) return say(problem);
  add(&t, "Sent a wake-up packet to %s (%s). Whether it starts depends on the device (Wake on LAN on).\n", host_name(x), mac);
  return finish(&t);
}

static int32_t change_rename(const JValue *in) {
  const char *name = json_str(in, "name", "");
  if (!*name) return say("Give the new name (name).");
  Hosts h;
  XNode *x = target_host(in, &h);
  if (!x) return say(problem);
  const char *mac = field(x, "MACAddress");
  Text t = {0};
  if (preview_mode) {
    add(&t, "Would rename %s (%s, %s) to \"%s\" in the home network of the FRITZ!Box.\n", host_name(x),
        field(x, "IPAddress"), mac, name);
    return finish(&t);
  }
  Arg a[2] = {{"NewMACAddress", mac}, {"NewHostName", name}};
  if (!soap("Hosts1", "X_AVM-DE_SetHostNameByMACAddress", a, 2)) return say(problem);
  add(&t, "Renamed %s to \"%s\".\n", host_name(x), name);
  return finish(&t);
}

static int32_t change_internet(const JValue *in, int block) {
  Hosts h;
  XNode *x = target_host(in, &h);
  if (!x) return say(problem);
  const char *ip = field(x, "IPAddress");
  if (!*ip) return say("The FRITZ!Box knows no IPv4 address of this device.");
  XNode *now = call1("X_AVM-DE_HostFilter1", "GetWANAccessByIP", "NewIPv4Address", ip);
  int denied = now && (atoi(val(now, "NewDisallow")) == 1 || same_text(val(now, "NewWANAccess"), "denied"));
  Text t = {0};
  if (preview_mode) {
    add(&t, "Would %s the internet for %s (%s)", block ? "block" : "allow", host_name(x), ip);
    if (now) add(&t, "; now it is %s", denied ? "blocked" : "allowed");
    add(&t, ". The home network stays reachable for it.\n");
    return finish(&t);
  }
  Arg a[2] = {{"NewIPv4Address", ip}, {"NewDisallow", block ? "1" : "0"}};
  if (!soap("X_AVM-DE_HostFilter1", "DisallowWANAccessByIP", a, 2)) return say(problem);
  add(&t, "Internet %s for %s (%s).\n", block ? "blocked" : "allowed", host_name(x), ip);
  return finish(&t);
}

static int32_t change_switch(const JValue *in, const char *state) {
  const char *wanted = json_str(in, "switch", json_str(in, "device", ""));
  if (!*wanted) return say("Name the smart home switch (switch): its name or AIN.");
  XNode *found = NULL;
  int hits = 0;
  Text names = {.max = 600};
  for (int i = 0; i < INDEX_MAX; i++) {
    XNode *d = call_index("X_AVM-DE_Homeauto1", "GetGenericDeviceInfos", "NewIndex", i);
    if (!d) {
      if (i == 0 && fault_code != 713 && fault_code != 714) return say(problem);
      break;
    }
    if (!same_text(val(d, "NewSwitchIsEnabled"), "ENABLED")) continue;
    const char *name = val(d, "NewDeviceName"), *ain = val(d, "NewAIN");
    if (same_text(name, wanted) || same_text(ain, wanted)) {
      found = d;
      hits = 1;
      break;
    }
    if (contains(name, wanted)) {
      add(&names, "%s%s", hits ? ", " : "", name);
      found = d;
      hits++;
    }
  }
  if (!hits) return say("No smart home switch of the FRITZ!Box fits.");
  if (hits > 1) {
    snprintf(problem, sizeof problem, "Several switches fit: %s. Name one exactly.", names.s);
    return say(problem);
  }
  const char *name = val(found, "NewDeviceName"), *ain = val(found, "NewAIN");
  Text t = {0};
  if (preview_mode) {
    add(&t, "Would switch %s %s (AIN %s); now %s%s.\n", name, !strcmp(state, "TOGGLE") ? "over" : same_text(state, "ON") ? "on" : "off", ain,
        val(found, "NewSwitchState"),
        atoi(val(found, "NewSwitchLock")) == 1 ? ", locked on the device" : "");
    return finish(&t);
  }
  Arg a[2] = {{"NewAIN", ain}, {"NewSwitchState", state}};
  if (!soap("X_AVM-DE_Homeauto1", "SetSwitch", a, 2)) return say(problem);
  add(&t, "Switched %s %s.\n", name, !strcmp(state, "TOGGLE") ? "over" : !strcmp(state, "ON") ? "on" : "off");
  return finish(&t);
}

static int32_t change_reconnect(const JValue *in) {
  (void)in;
  const char *conn = connection_service();
  if (!conn) return say("The FRITZ!Box names no internet connection.");
  XNode *c = call0(conn, "GetInfo");
  Text t = {0};
  if (preview_mode) {
    add(&t, "Would end the internet connection so the FRITZ!Box connects anew (%s). The internet drops for some "
            "seconds; the provider usually gives a new public IP address",
        conn);
    const char *ip = val(c, "NewExternalIPAddress");
    if (*ip) add(&t, " (now %s)", ip);
    add(&t, ". Calls over the internet end.\n");
    return finish(&t);
  }
  /* The box often ends the answer itself while it drops the line: no answer is no failure here. */
  if (!call0(conn, "ForceTermination") && fault_code > 0) return say(problem);
  add(&t, "The FRITZ!Box connects to the internet anew. It takes some seconds.\n");
  return finish(&t);
}

static int32_t change_reboot(const JValue *in) {
  (void)in;
  Text t = {0};
  if (preview_mode) {
    add(&t, "Would restart %s. Internet, Wi-Fi, telephone and smart home are off for about two to three minutes; "
            "CustosHome itself may lose its connection meanwhile.\n",
        model);
    return finish(&t);
  }
  if (!call0("DeviceConfig1", "Reboot")) return say(problem);
  add(&t, "%s restarts now; back in about two to three minutes.\n", model);
  return finish(&t);
}

static int32_t change_call(const JValue *in) {
  const char *service = json_str(in, "service", "");
  const char *action = json_str(in, "soap_action", "");
  if (contains(action, "FactoryReset"))
    return say("A factory reset is never done through the assistant: it deletes every setting of the FRITZ!Box, "
               "and the connection to CustosHome with it. Do it on the FRITZ!Box itself.");
  Arg args[ARGS_MAX];
  int n;
  Service *s;
  XNode *a;
  if (!generic_args(json_get(in, "arguments"), args, &n) || !generic_check(service, action, args, n, &s, &a))
    return say(problem);
  Text t = {0};
  if (preview_mode) {
    add(&t, "Would call %s %s", s->id, action);
    if (n) {
      add(&t, " with ");
      for (int i = 0; i < n; i++)
        add(&t, "%s%s=%s", i ? ", " : "", args[i].name, secret_name(s->id, args[i].name) ? "(hidden)" : args[i].value);
    }
    add(&t, ".\n");
    if (a) {
      add(&t, "It takes: ");
      arguments_text(&t, a, "in");
      add(&t, "; it answers: ");
      arguments_text(&t, a, "out");
      add(&t, ".\n");
    }
    if (read_action(action)) add(&t, "This only reads; fritzbox.box.read does it without a confirmation.\n");
    return finish(&t);
  }
  XNode *answer = soap(s->id, action, args, n);
  if (!answer) return say(problem);
  add(&t, "Done: %s %s\n", s->id, action);
  render_answer(&t, s->id, answer, 2);
  return finish(&t);
}

static int32_t box_change(const JValue *in) {
  const char *action = json_str(in, "action", "");
  if (!strcmp(action, "wlan_on")) return change_wlan(in, 1);
  if (!strcmp(action, "wlan_off")) return change_wlan(in, 0);
  if (!strcmp(action, "device_wake")) return change_wake(in);
  if (!strcmp(action, "device_rename")) return change_rename(in);
  if (!strcmp(action, "internet_block")) return change_internet(in, 1);
  if (!strcmp(action, "internet_allow")) return change_internet(in, 0);
  if (!strcmp(action, "switch_on")) return change_switch(in, "ON");
  if (!strcmp(action, "switch_off")) return change_switch(in, "OFF");
  if (!strcmp(action, "switch_toggle")) return change_switch(in, "TOGGLE");
  if (!strcmp(action, "reconnect")) return change_reconnect(in);
  if (!strcmp(action, "reboot")) return change_reboot(in);
  if (!strcmp(action, "call")) return change_call(in);
  return say("Unknown action.");
}

/* ---- How the box is doing (service 1, ADR 0004 of CustosHome) ---- */

#define BOX "fritzbox:box"
#define INTERNET "fritzbox:internet"
#define TELEPHONY "fritzbox:telephony"
#define NUMBERS_MAX 40

/* Puts the reason of the last failed call into the item; the texts are those of `problem`. */
static void service_trouble(ServiceItem *it) {
  if (contains(problem, "does not accept the user") || contains(problem, "lacks the right"))
    service_because(it, "unknown", "access_denied", NULL);
  else if (contains(problem, "certificate")) service_because(it, "unknown", "certificate_changed", NULL);
  else if (contains(problem, "cannot be reached") || contains(problem, "refuses the connection") ||
           contains(problem, "No answer from") || contains(problem, "cannot be resolved"))
    service_because(it, "down", "not_reachable", NULL);
  else service_because(it, "unknown", "answer_unusable", NULL);
}

/* The web interface for the browser: at home always plain http on port 80, whatever port TR-064 uses. Only for an IP
 * address or fritz.box; whether another name leads to the web interface is not sure. */
static const char *surface(void) {
  const char *host = strstr(address, "://") + 3;
  size_t n = strcspn(host, ":/");
  if (strspn(host, "0123456789.") < n && !(n == 9 && !strncmp(host, "fritz.box", 9))) return NULL;
  char url[80];
  if (n > 60) return NULL;
  snprintf(url, sizeof url, "http://%.*s", (int)n, host);
  return service_browser(url);
}

static int32_t service_unreadable(const char *question) {
  service_begin_at(question, surface());
  if (strcmp(question, "items")) return service_send(1);
  ServiceItem it = service_item(BOX, "FRITZ!Box", "device");
  service_trouble(&it);
  service_put(&it);
  return service_send(1);
}

/* "226.08.02" as people know it: 8.02. Anything else stays as it is. */
static const char *fritz_os(const char *v) {
  const char *dot = strchr(v, '.');
  if (!dot || dot - v < 2 || !strchr(dot + 1, '.')) return v;
  return dot[1] == '0' ? dot + 2 : dot + 1;
}

/* The numbers of internet telephony and whether each is registered at its provider. */
typedef struct {
  const char *number, *name;
  int registered; /* 1, 0, or -1: unknown */
} PhoneNumber;
static PhoneNumber numbers[NUMBERS_MAX];

/* How many there are; -1: this box has no internet telephony, -2: it did not tell (see `problem`). */
static int load_numbers(void) {
  XNode *a = call0("X_VoIP1", "X_AVM-DE_GetNumbers");
  if (!a) return fault_code == -1 ? -1 : -2;
  const char *text = val(a, "NewNumberList");
  XNode *list = *text ? xml_find(xml_parse(text, strlen(text)), "List") : NULL;
  int n = 0;
  for (XNode *c = list ? list->child : NULL; c && n < NUMBERS_MAX; c = c->next) {
    if (strcmp(c->name, "Item") || !contains(field(c, "Type"), "VoIP")) continue;
    XNode *s = call_index("X_VoIP1", "X_AVM-DE_GetVoIPStatus", "NewVoIPAccountIndex", atoi(field(c, "Index")));
    const char *status = val(s, "NewX_AVM-DE_VoIPStatus");
    if (same_text(status, "disabled")) continue;
    numbers[n].number = field(c, "Number");
    numbers[n].name = field(c, "Name");
    numbers[n].registered = !*status || same_text(status, "unknown")                          ? -1
                            : same_text(status, "registered") || same_text(status, "connected") ? 1
                                                                                                : 0;
    n++;
  }
  return n;
}

static int32_t service_items(const JValue *in) {
  (void)in;
  XNode *info = call0("DeviceInfo1", "GetInfo");
  if (!info) return service_unreadable("items");
  service_begin_at("items", surface());
  const char *name = val(info, "NewModelName");
  ServiceItem it = service_item(BOX, *name ? name : model, "device");
  it.version = fritz_os(val(info, "NewSoftwareVersion"));
  XNode *ui = call0("UserInterface1", "GetInfo");
  if (ui && *val(ui, "NewUpgradeAvailable")) {
    it.reported = 1;
    it.update = atoi(val(ui, "NewUpgradeAvailable")) == 1;
    if (it.update) it.newest = fritz_os(val(ui, "NewX_AVM-DE_Version"));
  }
  service_put(&it);

  XNode *link = call0("WANCommonInterfaceConfig1", "GetCommonLinkProperties");
  const char *conn = connection_service();
  ServiceItem net = service_item(INTERNET, "Internet", "other");
  XNode *c = conn ? call0(conn, "GetInfo") : NULL;
  const char *line = val(link, "NewPhysicalLinkStatus"), *state = val(c, "NewConnectionStatus");
  if (*line && !same_text(line, "Up")) service_because(&net, "down", "line_down", NULL);
  else if (*state && !same_text(state, "Connected")) service_because(&net, "down", "internet_down", state);
  else if (!*state && conn) service_trouble(&net);
  else if (!*state) service_because(&net, "unknown", "answer_unusable", NULL);
  service_put(&net);

  int n = load_numbers();
  if (n > 0 || n == -2) {
    ServiceItem phone = service_item(TELEPHONY, "Telephony", "other");
    int off = 0, unknown = 0;
    for (int i = 0; i < n; i++) {
      off += numbers[i].registered == 0;
      unknown += numbers[i].registered < 0;
    }
    /* Only how many: the numbers themselves are a right of their own (service.phones). */
    char detail[40];
    if (n == -2) service_trouble(&phone);
    if (off) {
      snprintf(detail, sizeof detail, "%d of %d", off, n);
      service_because(&phone, off == n ? "down" : "degraded", "number_not_registered", detail);
    }
    if (unknown) {
      snprintf(detail, sizeof detail, "%d of %d", unknown, n);
      service_because(&phone, "unknown", "number_unknown", detail);
    }
    service_put(&phone);
  }
  return service_send(0);
}

static int32_t service_sensors(const JValue *in) {
  (void)in;
  XNode *info = call0("DeviceInfo1", "GetInfo");
  if (!info) return service_unreadable("sensors");
  service_begin_at("sensors", surface());
  service_number("fritzbox:uptime", BOX, "Running since the last start", "Laufzeit seit dem letzten Start",
                 *val(info, "NewUpTime") != 0, num(info, "NewUpTime"), "s", NULL);
  const char *conn = connection_service();
  XNode *c = conn ? call0(conn, "GetInfo") : NULL;
  const char *state = val(c, "NewConnectionStatus");
  service_flag("fritzbox:internet/connected", INTERNET, "Internet connected", "Internet verbunden",
               *state ? same_text(state, "Connected") : -1, 1);
  service_number("fritzbox:internet/uptime", INTERNET, "Connected for", "Verbunden seit", *val(c, "NewUptime") != 0,
                 num(c, "NewUptime"), "s", NULL);
  /* DSL names the speed the line runs at now (kbit/s); other lines only the one they can reach (bit/s). */
  XNode *link = call0("WANCommonInterfaceConfig1", "GetCommonLinkProperties");
  XNode *dsl = same_text(val(link, "NewWANAccessType"), "DSL") ? call0("WANDSLInterfaceConfig1", "GetInfo") : NULL;
  double down = num(dsl, "NewDownstreamCurrRate") / 1e3, up = num(dsl, "NewUpstreamCurrRate") / 1e3;
  if (down <= 0) down = num(link, "NewLayer1DownstreamMaxBitRate") / 1e6;
  if (up <= 0) up = num(link, "NewLayer1UpstreamMaxBitRate") / 1e6;
  service_number("fritzbox:internet/download", INTERNET, "Speed of the line, download",
                 "Geschwindigkeit der Leitung, Download", down > 0, down, "Mbit/s", NULL);
  service_number("fritzbox:internet/upload", INTERNET, "Speed of the line, upload",
                 "Geschwindigkeit der Leitung, Upload", up > 0, up, "Mbit/s", NULL);
  if (dsl) {
    service_number("fritzbox:internet/noise_margin_down", INTERNET, "DSL noise margin, download",
                   "DSL-Störabstand, Download", *val(dsl, "NewDownstreamNoiseMargin") != 0,
                   num(dsl, "NewDownstreamNoiseMargin") / 10, "dB", NULL);
    service_number("fritzbox:internet/noise_margin_up", INTERNET, "DSL noise margin, upload",
                   "DSL-Störabstand, Upload", *val(dsl, "NewUpstreamNoiseMargin") != 0,
                   num(dsl, "NewUpstreamNoiseMargin") / 10, "dB", NULL);
  }
  Hosts h = load_hosts();
  int online = 0;
  for (int i = 0; i < h.n; i++) online += host_active(h.items[i]);
  service_number("fritzbox:devices_online", BOX, "Devices online", "Geräte online", h.n > 0, online, NULL, NULL);
  return service_send(0);
}

static int32_t service_wifi(const JValue *in) {
  (void)in;
  if (!load_wlans() && *problem) return service_unreadable("sensors");
  service_begin_at("sensors", surface());
  for (int i = 0; i < n_wlans; i++) {
    const Wlan *w = &wlans[i];
    char id[100], name[200], de[200];
    const char *ssid = val(w->info, "NewSSID"), *on = val(w->info, "NewEnable");
    snprintf(id, sizeof id, "fritzbox:wifi/%s/on", w->s->id);
    snprintf(name, sizeof name, "%s%s%s switched on", ssid, *w->band ? " " : "", w->band);
    snprintf(de, sizeof de, "%s%s%s eingeschaltet", ssid, *w->band ? " " : "", w->band);
    service_flag(id, BOX, name, de, *on ? atoi(on) == 1 : -1, -1);
    snprintf(id, sizeof id, "fritzbox:wifi/%s/clients", w->s->id);
    snprintf(name, sizeof name, "Devices in %s%s%s", ssid, *w->band ? " " : "", w->band);
    snprintf(de, sizeof de, "Geräte in %s%s%s", ssid, *w->band ? " " : "", w->band);
    service_number(id, BOX, name, de, w->clients >= 0, w->clients, NULL, NULL);
  }
  return service_send(0);
}

static int32_t service_phones(const JValue *in) {
  (void)in;
  int n = load_numbers();
  if (n == -2) return service_unreadable("sensors");
  service_begin_at("sensors", surface());
  for (int i = 0; i < n; i++) {
    char id[120], name[200], de[200], who[130];
    const char *label = numbers[i].name;
    snprintf(id, sizeof id, "fritzbox:number/%s", numbers[i].number);
    if (*label) snprintf(who, sizeof who, "%s (%s)", numbers[i].number, label);
    else snprintf(who, sizeof who, "%s", numbers[i].number);
    snprintf(name, sizeof name, "Number %s registered", who);
    snprintf(de, sizeof de, "Rufnummer %s angemeldet", who);
    service_flag(id, TELEPHONY, name, de, numbers[i].registered, 1);
  }
  XNode *count = call0("X_AVM-DE_Dect1", "GetNumberOfDectEntries");
  int handsets = count ? atoi(val(count, "NewNumberOfEntries")) : 0;
  for (int i = 0; i < handsets && i < INDEX_MAX; i++) {
    XNode *e = call_index("X_AVM-DE_Dect1", "GetGenericDectEntry", "NewIndex", i);
    if (!e) continue;
    char id[120], name[200], de[200];
    snprintf(id, sizeof id, "fritzbox:handset/%s", val(e, "NewID"));
    snprintf(name, sizeof name, "Handset %s connected", val(e, "NewName"));
    snprintf(de, sizeof de, "Mobilteil %s verbunden", val(e, "NewName"));
    service_flag(id, BOX, name, de, *val(e, "NewActive") ? atoi(val(e, "NewActive")) == 1 : -1, 1);
  }
  return service_send(0);
}

/* ---- Exports ---- */

EXPORT("buffer") void *buffer(int32_t len) { return malloc((size_t)len + 1); }

/* No events: CustosHome sends the package none. */
EXPORT("event") int32_t event(char *input, int32_t len) {
  (void)input;
  (void)len;
  return 0;
}

EXPORT("action") int32_t action(char *input, int32_t len) {
  JValue *request = json_parse(input, (size_t)len);
  if (!request) return fail("The call is not JSON.");
  if (strcmp(json_str(request, "action", ""), "tool") != 0) return fail("Unknown action.");
  JValue *settings = json_get(request, "settings");
  address = json_str(settings, "address", NULL);
  user_setting = json_str(settings, "user", "");
  password = json_str(settings, "password", "");
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of the FRITZ!Box is missing in the settings of the connection.");
  if (!*password) return say("The password of the FRITZ!Box user is missing in the settings of the connection.");
  if (strlen(user_setting) >= sizeof user || strpbrk(user_setting, "\"\\"))
    return say("The user name in the settings of the connection is not usable.");
  strcpy(user, user_setting);
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;
  const char *tool = json_str(request, "tool", "");
  if (!load_services()) {
    if (!strcmp(tool, "service.items")) return service_unreadable("items");
    return strncmp(tool, "service.", 8) ? say(problem) : service_unreadable("sensors");
  }

  const JValue *in = json_get(request, "input");
  preview_mode = json_true(request, "preview");
  static const struct {
    const char *name;
    int32_t (*run)(const JValue *);
  } TOOLS[] = {
      {"overview", overview},
      {"devices.list", devices_list},
      {"box.read", box_read},
      {"box.change", box_change},
      {"service.items", service_items},
      {"service.sensors", service_sensors},
      {"service.wifi", service_wifi},
      {"service.phones", service_phones},
  };
  for (size_t i = 0; i < sizeof TOOLS / sizeof *TOOLS; i++)
    if (!strcmp(tool, TOOLS[i].name)) return TOOLS[i].run(in);
  return fail("Unknown tool.");
}
