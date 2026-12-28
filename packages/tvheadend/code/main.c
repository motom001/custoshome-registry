/*
 * The tvheadend package of CustosHome: reads a TVHeadend server in the home network through its HTTP API (JSON,
 * port 9981), never through a cloud. Every tool is kind "read" and every request is a GET.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"epg.now","input":{...},"preview":false,
 *    "settings":{"address":"http://192.168.1.40:9981","username":"…","password":"…"}}
 * and gets {"text": "…", "data": {…}} through `result`: the same content for the assistant and as data.
 *
 * TVHeadend checks either digest or plain (Basic) authentication. The runner shows a package no answer headers, so
 * the package cannot answer a digest challenge: it sends Basic, or nothing when no user name is set (an access entry
 * for the address of CustosHome then lets it in). Times come as Unix seconds and go out in UTC.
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

/* Part of a query string: everything but unreserved characters percent-encoded. */
static void query_part(Text *t, const char *s) {
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
        *p == '_' || *p == '.' || *p == '~')
      put(t, (const char *)p, 1);
    else
      add(t, "%%%02X", *p);
  }
}

/* Unix seconds as "2026-12-13 20:15" (UTC). */
static void time_text(Text *t, double seconds) {
  time_t s = (time_t)seconds;
  struct tm tm;
  if (seconds <= 0 || !gmtime_r(&s, &tm)) {
    add(t, "?");
    return;
  }
  add(t, "%04d-%02d-%02d %02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
}

/* Unix seconds as JSON: "2026-12-13T20:15:00Z", or null. */
static void time_json(Text *t, double seconds) {
  time_t s = (time_t)seconds;
  struct tm tm;
  if (seconds <= 0 || !gmtime_r(&s, &tm)) {
    put(t, "null", 4);
    return;
  }
  add(t, "\"%04d-%02d-%02dT%02d:%02d:%02dZ\"", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min,
      tm.tm_sec);
}

/* Sends {"text": text, "data": data}. failed: the tool could not do its job, the text says why
 * ("failed": true, ABI of @basis-app/packages). */
static int32_t send_answer(Text *text, Text *data, int failed) {
  if (text->cut) {
    static const char more[] = "\n… (shortened: filter by channel or title)";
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

/* ---- The HTTP API of TVHeadend ---- */

static const char *address;
static const char *authorization; /* "Basic …", or NULL without a user name */

static void base64(Text *t, const unsigned char *s, size_t n) {
  static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)s[i] << 16 | (i + 1 < n ? (uint32_t)s[i + 1] << 8 : 0) | (i + 2 < n ? s[i + 2] : 0);
    char o[4] = {abc[v >> 18 & 63], abc[v >> 12 & 63], i + 1 < n ? abc[v >> 6 & 63] : '=', i + 2 < n ? abc[v & 63] : '='};
    put(t, o, 4);
  }
}

/* GET <address>/api/<path>; the parsed answer, or NULL with *status set. */
static JValue *get(const char *path, int32_t *status) {
  Text request = {0}, url = {0};
  add(&url, "%s/api/%s", address, path);
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"method\":\"GET\",\"headers\":{\"Accept\":\"application/json\"");
  if (authorization) {
    add(&request, ",\"Authorization\":");
    jstr(&request, authorization);
  }
  add(&request, "}}");
  *status = basis_net(request.s, (int32_t)request.len, NULL, 0);
  if (*status != 200) return NULL;
  int32_t len = basis_answer_length();
  char *body = malloc((size_t)len + 1);
  if (!body) return NULL;
  size_t got = (size_t)basis_answer_read(body, len);
  body[got] = 0;
  JValue *v = json_parse(body, got);
  if (!v) *status = 0;
  return v;
}

static int32_t explain(int32_t status) {
  if (status == 401)
    return say("TVHeadend does not let the package in (401). Check user name and password, and set the "
               "authentication type of TVHeadend to \"Both plain and digest\" (README of the package).");
  if (status == 403)
    return say("TVHeadend refuses this (403). In the access entry of the user, \"Change parameters\" must include \"Rights\", "
               "otherwise the ticked rights do not count; tuners and clients also need \"Admin\".");
  if (status == 404) return say("TVHeadend does not know this (404). Is the address the one of TVHeadend?");
  if (status == 0) return say("TVHeadend answered something that is not JSON. Is the address the one of TVHeadend?");
  if (status < 0) return say("TVHeadend cannot be reached at the address in the settings.");
  char m[80];
  snprintf(m, sizeof m, "TVHeadend answered %d.", (int)status);
  return say(m);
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

static int count_of(const JValue *list) {
  int n = 0;
  for (JValue *e = list ? list->child : NULL; e; e = e->next) n++;
  return n;
}

/* ---- Channels ---- */

static int32_t channels_list(const JValue *input) {
  const char *query = json_str(input, "query", NULL);
  int32_t status;
  JValue *grid = get("channel/grid?limit=5000&sort=number&dir=ASC", &status);
  if (!grid) return explain(status);
  JValue *entries = json_get(grid, "entries");
  Text t = {0}, d = {0}, lines = {0};
  int count = 0, off = 0;
  add(&d, "{\"channels\":[");
  for (JValue *c = entries ? entries->child : NULL; c; c = c->next) {
    const char *name = json_str(c, "name", "?");
    if (!contains(name, query)) continue;
    int enabled = !json_get(c, "enabled") || json_true(c, "enabled");
    off += !enabled;
    JValue *number = json_get(c, "number");
    add(&lines, "- ");
    if (number && number->type == J_NUMBER && number->number > 0) add(&lines, "%g ", number->number);
    else if (number && number->type == J_STRING) add(&lines, "%s ", number->string);
    add(&lines, "%s%s\n", name, enabled ? "" : " (off)");
    add(&d, count ? ",{\"id\":" : "{\"id\":");
    jstr(&d, json_str(c, "uuid", "?"));
    add(&d, ",\"number\":");
    if (number && number->type == J_NUMBER) jnum(&d, number->number);
    else if (number && number->type == J_STRING) jstr(&d, number->string);
    else put(&d, "null", 4);
    add(&d, ",\"name\":");
    jstr(&d, name);
    add(&d, ",\"enabled\":%s}", enabled ? "true" : "false");
    count++;
  }
  add(&d, "]}");
  if (!count) add(&t, query && *query ? "No channel fits." : "TVHeadend has no channels yet.");
  else {
    add(&t, "%d %s", count, count == 1 ? "channel" : "channels");
    if (off) add(&t, ", %d of them off", off);
    add(&t, ":\n");
    put(&t, lines.s, lines.len);
    if (lines.cut) t.cut = 1;
  }
  return answer(&t, &d);
}

/* ---- Programme guide ---- */

static void event_json(Text *d, const JValue *e, int first) {
  add(d, first ? "{\"channel\":" : ",{\"channel\":");
  jstr(d, json_str(e, "channelName", "?"));
  add(d, ",\"number\":");
  JValue *number = json_get(e, "channelNumber");
  if (number && number->type == J_NUMBER) jnum(d, number->number);
  else if (number && number->type == J_STRING) jstr(d, number->string);
  else put(d, "null", 4);
  add(d, ",\"title\":");
  jstr(d, json_str(e, "title", "?"));
  add(d, ",\"subtitle\":");
  const char *sub = json_str(e, "subtitle", NULL);
  if (sub) jstr(d, sub);
  else put(d, "null", 4);
  add(d, ",\"start\":");
  time_json(d, json_num(e, "start", 0));
  add(d, ",\"stop\":");
  time_json(d, json_num(e, "stop", 0));
  add(d, "}");
}

static void event_line(Text *t, const JValue *e, int with_date) {
  add(t, "- %s: ", json_str(e, "channelName", "?"));
  Text when = {0};
  time_text(&when, json_num(e, "start", 0));
  add(t, "%s", with_date || !when.s ? (when.s ? when.s : "?") : when.s + 11);
  Text until = {0};
  time_text(&until, json_num(e, "stop", 0));
  add(t, "–%s %s", until.s && strlen(until.s) > 11 ? until.s + 11 : "?", json_str(e, "title", "?"));
  const char *sub = json_str(e, "subtitle", NULL);
  if (sub && *sub) add(t, " (%s)", sub);
  add(t, "\n");
}

static int32_t epg_now(const JValue *input) {
  const char *channel = json_str(input, "channel", NULL);
  Text path = {0};
  add(&path, "epg/events/grid?mode=now&limit=1000");
  if (channel && *channel) {
    add(&path, "&channel=");
    query_part(&path, channel);
  }
  int32_t status;
  JValue *grid = get(path.s, &status);
  if (!grid) return explain(status);
  JValue *entries = json_get(grid, "entries");
  Text t = {0}, d = {0}, lines = {0};
  int count = 0;
  add(&d, "{\"now\":[");
  for (JValue *e = entries ? entries->child : NULL; e; e = e->next) {
    event_json(&d, e, !count);
    event_line(&lines, e, 0);
    count++;
  }
  add(&d, "]}");
  if (!count) add(&t, channel && *channel ? "Nothing on this channel in the guide now." : "The guide is empty now.");
  else {
    add(&t, "On now (UTC):\n");
    put(&t, lines.s, lines.len);
    if (lines.cut) t.cut = 1;
  }
  return answer(&t, &d);
}

static int32_t epg_search(const JValue *input) {
  const char *title = json_str(input, "title", NULL);
  const char *channel = json_str(input, "channel", NULL);
  if ((!title || !*title) && (!channel || !*channel)) return say("Give a title, a channel or both.");
  double limit = json_num(input, "limit", 20);
  if (limit < 1) limit = 1;
  if (limit > 100) limit = 100;
  Text path = {0};
  add(&path, "epg/events/grid?limit=%d&sort=start&dir=ASC", (int)limit);
  if (title && *title) {
    add(&path, "&title=");
    query_part(&path, title);
  }
  if (channel && *channel) {
    add(&path, "&channel=");
    query_part(&path, channel);
  }
  int32_t status;
  JValue *grid = get(path.s, &status);
  if (!grid) return explain(status);
  JValue *entries = json_get(grid, "entries");
  Text t = {0}, d = {0}, lines = {0};
  int count = 0;
  add(&d, "{\"events\":[");
  for (JValue *e = entries ? entries->child : NULL; e; e = e->next) {
    event_json(&d, e, !count);
    event_line(&lines, e, 1);
    count++;
  }
  add(&d, "],\"total\":");
  jnum(&d, json_num(grid, "totalCount", count));
  add(&d, "}");
  if (!count) add(&t, "Nothing in the guide fits.");
  else {
    double total = json_num(grid, "totalCount", count);
    add(&t, "%d %s in the guide (UTC)", count, count == 1 ? "programme" : "programmes");
    if (total > count) add(&t, ", %.0f in all", total);
    add(&t, ":\n");
    put(&t, lines.s, lines.len);
    if (lines.cut) t.cut = 1;
  }
  return answer(&t, &d);
}

/* ---- Recordings ---- */

static int32_t recordings_list(const JValue *input) {
  const char *which = json_str(input, "status", "upcoming");
  const char *grid_name = !strcmp(which, "finished") ? "grid_finished" : !strcmp(which, "failed") ? "grid_failed" : "grid_upcoming";
  if (strcmp(grid_name, "grid_finished") && strcmp(grid_name, "grid_failed")) which = "upcoming";
  Text path = {0};
  add(&path, "dvr/entry/%s?limit=200&sort=start&dir=%s", grid_name, strcmp(which, "upcoming") ? "DESC" : "ASC");
  int32_t status;
  JValue *grid = get(path.s, &status);
  if (!grid) return explain(status);
  JValue *entries = json_get(grid, "entries");
  Text t = {0}, d = {0}, lines = {0};
  int count = 0;
  add(&d, "{\"status\":");
  jstr(&d, which);
  add(&d, ",\"recordings\":[");
  for (JValue *e = entries ? entries->child : NULL; e; e = e->next) {
    const char *title = json_str(e, "disp_title", json_str(e, "title", "?"));
    const char *sub = json_str(e, "disp_subtitle", NULL);
    const char *channel = json_str(e, "channelname", "?");
    const char *state = json_str(e, "status", NULL);
    double size = json_num(e, "filesize", -1);
    add(&lines, "- ");
    time_text(&lines, json_num(e, "start", 0));
    add(&lines, ", %s: %s", channel, title);
    if (sub && *sub) add(&lines, " (%s)", sub);
    if (state && *state) add(&lines, ", %s", state);
    if (size > 0) add(&lines, ", %.1f GB", size / 1e9);
    add(&lines, "\n");
    add(&d, count ? ",{\"id\":" : "{\"id\":");
    jstr(&d, json_str(e, "uuid", "?"));
    add(&d, ",\"title\":");
    jstr(&d, title);
    add(&d, ",\"subtitle\":");
    if (sub && *sub) jstr(&d, sub);
    else put(&d, "null", 4);
    add(&d, ",\"channel\":");
    jstr(&d, channel);
    add(&d, ",\"start\":");
    time_json(&d, json_num(e, "start", 0));
    add(&d, ",\"stop\":");
    time_json(&d, json_num(e, "stop", 0));
    add(&d, ",\"state\":");
    if (state) jstr(&d, state);
    else put(&d, "null", 4);
    add(&d, ",\"bytes\":");
    if (size >= 0) jnum(&d, size);
    else put(&d, "null", 4);
    add(&d, "}");
    count++;
  }
  add(&d, "]}");
  if (!count) add(&t, "No %s recordings.", which);
  else {
    add(&t, "%d %s %s (UTC):\n", count, which, count == 1 ? "recording" : "recordings");
    put(&t, lines.s, lines.len);
    if (lines.cut) t.cut = 1;
  }
  return answer(&t, &d);
}

/* ---- Tuners and clients (admin) ---- */

/* Signal or SNR after its scale: 1 relative (0–65535) → %, 2 decibel × 1000. */
static void level_text(Text *t, const char *what, double value, double scale) {
  if (scale == 1) add(t, ", %s %.0f%%", what, value * 100 / 65535);
  else if (scale == 2) add(t, ", %s %.1f %s", what, value / 1000, !strcmp(what, "signal") ? "dBm" : "dB");
}

static void level_json(Text *d, const char *key, double value, double scale) {
  add(d, ",\"%s\":", key);
  if (scale == 1) add(d, "{\"value\":%.0f,\"unit\":\"%%\"}", value * 100 / 65535);
  else if (scale == 2) {
    add(d, "{\"value\":");
    jnum(d, value / 1000);
    add(d, ",\"unit\":\"%s\"}", !strcmp(key, "signal") ? "dBm" : "dB");
  } else put(d, "null", 4);
}

static int32_t tuners_list(void) {
  int32_t status;
  JValue *inputs = get("status/inputs", &status);
  if (!inputs) return explain(status);
  JValue *entries = json_get(inputs, "entries");
  Text t = {0}, d = {0}, lines = {0};
  int count = 0, busy = 0;
  add(&d, "{\"tuners\":[");
  for (JValue *e = entries ? entries->child : NULL; e; e = e->next) {
    const char *stream = json_str(e, "stream", "");
    int subs = (int)json_num(e, "subs", 0);
    int in_use = *stream != 0;
    busy += in_use;
    double unc = json_num(e, "unc", 0), cc = json_num(e, "cc", 0), te = json_num(e, "te", 0);
    add(&lines, "- %s: ", json_str(e, "input", "?"));
    if (!in_use) add(&lines, "idle");
    else {
      add(&lines, "%s, %d %s", stream, subs, subs == 1 ? "subscription" : "subscriptions");
      level_text(&lines, "signal", json_num(e, "signal", 0), json_num(e, "signal_scale", 0));
      level_text(&lines, "SNR", json_num(e, "snr", 0), json_num(e, "snr_scale", 0));
      double bps = json_num(e, "bps", 0);
      if (bps > 0) add(&lines, ", %.1f Mbit/s", bps / 1e6);
    }
    if (unc + cc + te > 0) add(&lines, ", errors: %.0f uncorrected, %.0f continuity, %.0f transport", unc, cc, te);
    add(&lines, "\n");
    add(&d, count ? ",{\"id\":" : "{\"id\":");
    jstr(&d, json_str(e, "uuid", "?"));
    add(&d, ",\"name\":");
    jstr(&d, json_str(e, "input", "?"));
    add(&d, ",\"stream\":");
    if (in_use) jstr(&d, stream);
    else put(&d, "null", 4);
    add(&d, ",\"subscriptions\":%d", subs);
    level_json(&d, "signal", json_num(e, "signal", 0), in_use ? json_num(e, "signal_scale", 0) : 0);
    level_json(&d, "snr", json_num(e, "snr", 0), in_use ? json_num(e, "snr_scale", 0) : 0);
    add(&d, ",\"bitrate\":");
    jnum(&d, json_num(e, "bps", 0));
    add(&d, ",\"errors\":{\"uncorrected\":");
    jnum(&d, unc);
    add(&d, ",\"continuity\":");
    jnum(&d, cc);
    add(&d, ",\"transport\":");
    jnum(&d, te);
    add(&d, "}}");
    count++;
  }
  add(&d, "]}");
  if (!count) add(&t, "TVHeadend has no tuners.");
  else {
    add(&t, "%d %s, %d in use:\n", count, count == 1 ? "tuner" : "tuners", busy);
    put(&t, lines.s, lines.len);
    if (lines.cut) t.cut = 1;
  }
  return answer(&t, &d);
}

static int32_t clients_list(void) {
  int32_t status;
  JValue *subs = get("status/subscriptions", &status);
  if (!subs) return explain(status);
  JValue *entries = json_get(subs, "entries");
  Text t = {0}, d = {0}, lines = {0};
  int count = 0;
  add(&d, "{\"clients\":[");
  for (JValue *e = entries ? entries->child : NULL; e; e = e->next) {
    const char *who = json_str(e, "title", "?");
    const char *user = json_str(e, "username", NULL);
    const char *channel = json_str(e, "channel", json_str(e, "service", "?"));
    const char *state = json_str(e, "state", "?");
    double errors = json_num(e, "errors", 0);
    add(&lines, "- %s", who);
    if (user && *user) add(&lines, " (%s)", user);
    add(&lines, ": %s, %s, since ", channel, state);
    time_text(&lines, json_num(e, "start", 0));
    if (errors > 0) add(&lines, ", %.0f errors", errors);
    add(&lines, "\n");
    add(&d, count ? ",{\"client\":" : "{\"client\":");
    jstr(&d, who);
    add(&d, ",\"user\":");
    if (user && *user) jstr(&d, user);
    else put(&d, "null", 4);
    add(&d, ",\"channel\":");
    jstr(&d, channel);
    add(&d, ",\"state\":");
    jstr(&d, state);
    add(&d, ",\"since\":");
    time_json(&d, json_num(e, "start", 0));
    add(&d, ",\"errors\":");
    jnum(&d, errors);
    add(&d, "}");
    count++;
  }
  add(&d, "]}");
  if (!count) add(&t, "Nobody is watching or recording.");
  else {
    add(&t, "%d %s (UTC):\n", count, count == 1 ? "stream" : "streams");
    put(&t, lines.s, lines.len);
    if (lines.cut) t.cut = 1;
  }
  return answer(&t, &d);
}

/* ---- Overview ---- */

static int32_t system_info(void) {
  int32_t status;
  JValue *info = get("serverinfo", &status);
  if (!info) return explain(status);
  JValue *upcoming = get("dvr/entry/grid_upcoming?limit=1", &status);
  JValue *failed = get("dvr/entry/grid_failed?limit=1", &status);
  JValue *inputs = get("status/inputs", &status);
  const char *name = json_str(info, "name", "TVHeadend");
  const char *version = json_str(info, "sw_version", "?");
  Text t = {0}, d = {0};
  add(&t, "%s, version %s, API %g, reachable.\n", name, version, json_num(info, "api_version", 0));
  add(&d, "{\"system\":\"TVHeadend\",\"name\":");
  jstr(&d, name);
  add(&d, ",\"version\":");
  jstr(&d, version);
  add(&d, ",\"reachable\":true");
  if (upcoming) {
    double n = json_num(upcoming, "total", json_num(upcoming, "totalCount", count_of(json_get(upcoming, "entries"))));
    add(&t, "Recordings planned: %.0f.\n", n);
    add(&d, ",\"upcoming\":");
    jnum(&d, n);
  }
  if (failed) {
    double n = json_num(failed, "total", json_num(failed, "totalCount", count_of(json_get(failed, "entries"))));
    add(&t, "Recordings failed: %.0f.\n", n);
    add(&d, ",\"failed\":");
    jnum(&d, n);
  }
  if (inputs) {
    int count = 0, busy = 0;
    for (JValue *e = json_get(inputs, "entries") ? json_get(inputs, "entries")->child : NULL; e; e = e->next) {
      count++;
      busy += *json_str(e, "stream", "") != 0;
    }
    add(&t, "Tuners: %d, %d in use.\n", count, busy);
    add(&d, ",\"tuners\":%d,\"tuners_in_use\":%d", count, busy);
  }
  add(&d, "}");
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
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of TVHeadend is missing in the settings of the package.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;
  const char *user = json_str(settings, "username", NULL);
  const char *password = json_str(settings, "password", "");
  authorization = NULL;
  if (user && *user) {
    Text pair = {0}, header = {0};
    add(&pair, "%s:%s", user, password);
    add(&header, "Basic ");
    base64(&header, (const unsigned char *)pair.s, pair.len);
    authorization = header.s;
  }

  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "channels.list")) return channels_list(in);
  if (!strcmp(tool, "epg.now")) return epg_now(in);
  if (!strcmp(tool, "epg.search")) return epg_search(in);
  if (!strcmp(tool, "recordings.list")) return recordings_list(in);
  if (!strcmp(tool, "tuners.list")) return tuners_list();
  if (!strcmp(tool, "clients.list")) return clients_list();
  if (!strcmp(tool, "system.info")) return system_info();
  return fail("Unknown tool.");
}
