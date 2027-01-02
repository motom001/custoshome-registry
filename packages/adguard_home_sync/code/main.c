/*
 * The adguard_home_sync package of CustosHome: watches AdGuard Home Sync (bakito/adguardhome-sync) in the home
 * network through the HTTP API of its web interface (port 8080), and starts a sync. Never through a cloud.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"status.get","input":{},"preview":false,
 *    "settings":{"address":"http://192.168.1.4:8080","username":"…","password":"…"}}
 * and gets {"text": "…", "data": {…}} through `result`: the same content for the assistant and as data.
 *
 * The API: GET /api/v1/status, /api/v1/logs, /metrics; POST /api/v1/sync, /api/v1/clear-logs. Its settings cannot be
 * read or changed. POST /sync answers 200 when the sync is over, whether it worked or not: only the log says how it
 * went. The log holds the last 50 entries, tab-separated, an error with a stack trace on the lines below it.
 *
 * Secrets: debug entries may hold the settings of AdGuard Home Sync, so they never go out; a user and password inside
 * a URL are cut out of every answer before it is read.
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

#include "service.h"
#include "service_address.h"
#include "service_affected.h"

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

/* Sends {"text": text, "data": data}. failed: the tool could not do its job, the text says why
 * ("failed": true, ABI of @basis-app/packages). */
static int32_t send_answer(Text *text, Text *data, int failed) {
  if (text->cut) {
    static const char more[] = "\n… (shortened: ask for less, with a filter or a limit)";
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

/* ---- The HTTP API of AdGuard Home Sync ---- */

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

/* Cuts "user:password@" out of every URL in the text, in place. */
static void cut_logins(char *s) {
  char *to = s;
  while (*s) {
    if (strncmp(s, "://", 3)) {
      *to++ = *s++;
      continue;
    }
    memmove(to, s, 3);
    to += 3;
    s += 3;
    char *end = s + strcspn(s, "/?# \t\r\n\"\\");
    for (char *at = end; at > s; at--)
      if (at[-1] == '@') {
        s = at;
        break;
      }
  }
  *to = 0;
}

/* Sends a request to <address><path>; the answer as text without logins, or NULL unless *status is 200. */
static char *ask(const char *method, const char *path, int32_t *status) {
  Text request = {0}, url = {0};
  add(&url, "%s%s", address, path);
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"method\":\"%s\",\"headers\":{\"Accept\":\"application/json, text/plain\"", method);
  if (authorization) {
    add(&request, ",\"Authorization\":");
    jstr(&request, authorization);
  }
  add(&request, "}}");
  *status = basis_net(request.s, (int32_t)request.len, NULL, 0);
  if (*status != 200) return NULL;
  int32_t len = basis_answer_length();
  char *body = malloc((size_t)(len > 0 ? len : 0) + 1);
  if (!body) return NULL;
  int32_t got = len > 0 ? basis_answer_read(body, len) : 0;
  body[got > 0 ? got : 0] = 0;
  cut_logins(body);
  return body;
}

static int32_t explain(int32_t status) {
  if (status == 401)
    return say("AdGuard Home Sync does not let the package in (401). Check user name and password: they are "
               "API_USERNAME and API_PASSWORD of AdGuard Home Sync, not those of AdGuard Home.");
  if (status == 403) return say("AdGuard Home Sync, or a proxy in front of it, refuses this (403).");
  if (status == 404)
    return say("Nothing answers for the API of AdGuard Home Sync here (404). Is the address right? Newer versions "
               "offer it only once API_USERNAME and API_PASSWORD are set.");
  if (status == 0 || status == 200)
    return say("The answer does not come from AdGuard Home Sync. Is the address the one of its web interface?");
  if (status < 0) return say("AdGuard Home Sync cannot be reached at the address in the settings.");
  char m[80];
  snprintf(m, sizeof m, "AdGuard Home Sync answered %d.", (int)status);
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

static const char *or_null(const char *s) { return s && *s ? s : NULL; }

/* ,"key":"value" or ,"key":null */
static void jfield(Text *d, const char *key, const char *value) {
  add(d, ",\"%s\":", key);
  if (value) jstr(d, value);
  else put(d, "null", 4);
}

/* ---- The log ---- */

typedef enum { L_DEBUG, L_INFO, L_WARN, L_ERROR } Level;

typedef struct {
  const char *time, *source, *message;
  Level level;
  const char *context; /* the JSON object as text, or NULL */
  JValue *fields;      /* the same, parsed */
} Entry;

#define ENTRIES_MAX 400

static Entry entries[ENTRIES_MAX];
static int entry_count, debug_count;

static const char *level_name(Level l) { return l == L_ERROR ? "error" : l == L_WARN ? "warning" : "info"; }

static int is_time(const char *s) {
  static const char like[] = "0000-00-00T00:00:00";
  for (int i = 0; like[i]; i++)
    if (like[i] == '0' ? s[i] < '0' || s[i] > '9' : s[i] != like[i]) return 0;
  return 1;
}

/* The next field of a line, cut off at the tab. */
static char *field(char **rest) {
  char *s = *rest;
  if (!s) return NULL;
  char *tab = strchr(s, '\t');
  if (tab) *tab++ = 0;
  *rest = tab;
  return s;
}

/* Whether the text ends like "sync/sync.go:229", the place in the source. */
static int is_caller(const char *s) {
  const char *go = strstr(s, ".go:");
  return go && go[4] && !go[4 + strspn(go + 4, "0123456789")];
}

/* time \t LEVEL \t logger \t caller \t message [\t {fields}]; other lines belong to a stack trace. */
static void read_log(char *text) {
  entry_count = debug_count = 0;
  while (text && *text) {
    char *line = text, *end = strchr(text, '\n');
    text = end ? end + 1 : NULL;
    if (end) *end = 0;
    size_t n = strlen(line);
    if (n && line[n - 1] == '\r') line[n - 1] = 0;
    if (!is_time(line)) continue;
    char *rest = line;
    Entry e = {0};
    e.time = field(&rest);
    const char *level = field(&rest);
    e.source = field(&rest);
    e.message = field(&rest);
    if (e.message && is_caller(e.message)) e.message = field(&rest);
    if (!level || !e.message) continue;
    if (!strcmp(level, "DEBUG")) {
      debug_count++;
      continue;
    }
    e.level = !strcmp(level, "INFO") ? L_INFO : !strcmp(level, "WARN") ? L_WARN : L_ERROR;
    if (rest && *rest == '{') {
      e.fields = json_parse(rest, strlen(rest));
      if (e.fields && e.fields->type == J_OBJECT) e.context = rest;
      else e.fields = NULL;
    }
    if (entry_count == ENTRIES_MAX) {
      memmove(entries, entries + 1, sizeof entries - sizeof entries[0]);
      entry_count--;
    }
    entries[entry_count++] = e;
  }
}

static const char *of(const Entry *e, const char *key) { return e->fields ? json_str(e->fields, key, "") : ""; }

/* 0, or the status that explains why the log could not be read (never 0). */
static int32_t get_log(void) {
  int32_t status;
  char *text = ask("GET", "/api/v1/logs", &status);
  if (!text) return status ? status : -1;
  read_log(text);
  return 0;
}

/* The error of the replica's sync that ended at `done`: the last one since its start. */
static const Entry *error_before(int done, const char *to) {
  for (int i = done - 1; i >= 0; i--) {
    if (strcmp(of(&entries[i], "to"), to)) continue;
    if (!strcmp(entries[i].message, "Start sync")) break;
    if (entries[i].level == L_ERROR) return &entries[i];
  }
  return NULL;
}

/* "9.050825952s" */
static double seconds_of(const Entry *e) {
  double s = strtod(of(e, "duration"), NULL);
  return s > 0 ? s : 0;
}

/* The newest finished sync of every replica since entry `from`, as lines and as JSON objects. */
static int syncs_since(int from, Text *t, Text *d, int *failed) {
  int count = 0;
  *failed = 0;
  for (int i = from; i < entry_count; i++) {
    const Entry *e = &entries[i];
    const char *to = of(e, "to");
    if (strcmp(e->message, "Sync done") || !*to) continue;
    int newer = 0;
    for (int k = i + 1; k < entry_count && !newer; k++)
      newer = !strcmp(entries[k].message, "Sync done") && !strcmp(of(&entries[k], "to"), to);
    if (newer) continue;
    int ok = e->level != L_ERROR;
    const Entry *why = ok ? NULL : error_before(i, to);
    *failed += !ok;
    add(t, "- %s: %s, %s, %.1f s", to, ok ? "worked" : "FAILED", e->time, seconds_of(e));
    add(d, count++ ? ",{\"replica\":" : "{\"replica\":");
    jstr(d, to);
    add(d, ",\"ok\":%s", ok ? "true" : "false");
    jfield(d, "finished", e->time);
    add(d, ",\"duration_ms\":%.0f", seconds_of(e) * 1000);
    if (why) {
      const char *error = of(why, "error");
      error += strspn(error, ": ");
      add(t, " (%s%s%s)", why->message, *error ? ": " : "", error);
      jfield(d, "failed_at", why->message);
      jfield(d, "error", or_null(error));
    }
    add(t, "\n");
    add(d, "}");
  }
  return count;
}

/* ---- State ---- */

static JValue *get_status(int32_t *status) {
  char *text = ask("GET", "/api/v1/status", status);
  if (!text) return NULL;
  JValue *v = json_parse(text, strlen(text));
  JValue *origin = v ? json_get(v, "origin") : NULL;
  if (origin && origin->type == J_OBJECT) return v;
  *status = 0;
  return NULL;
}

/* "success", "warning" (not set up yet), "danger" (not reachable), "info" (a sync runs). */
static int is_state(const JValue *instance, const char *state) {
  return !strcmp(json_str(instance, "status", ""), state);
}

/* While a sync runs, the replicas' state says only that; an error still shows. */
static const char *state_of(const JValue *i) {
  if (is_state(i, "success")) return "reachable";
  if (is_state(i, "warning")) return "not_set_up";
  if (is_state(i, "info") && !*json_str(i, "error", "")) return "syncing";
  return "unreachable";
}

static void instance_line(Text *t, const JValue *i) {
  const char *state = state_of(i), *error = json_str(i, "error", "");
  add(t, "%s: %s", json_str(i, "host", "?"),
      !strcmp(state, "not_set_up") ? "not set up yet" : !strcmp(state, "unreachable") ? "NOT reachable" : state);
  const JValue *p = json_get(i, "protection_enabled");
  if (p && (p->type == J_TRUE || p->type == J_FALSE)) add(t, ", protection %s", p->type == J_TRUE ? "on" : "OFF");
  if (*error) add(t, " (%s)", error + strspn(error, ": "));
  add(t, "\n");
}

static void instance_data(Text *d, const JValue *i) {
  const char *error = json_str(i, "error", "");
  add(d, "{\"host\":");
  jstr(d, json_str(i, "host", "?"));
  jfield(d, "url", or_null(json_str(i, "url", "")));
  jfield(d, "state", state_of(i));
  const JValue *p = json_get(i, "protection_enabled");
  add(d, ",\"protection\":%s", p && p->type == J_TRUE ? "true" : p && p->type == J_FALSE ? "false" : "null");
  jfield(d, "error", or_null(error + strspn(error, ": ")));
  add(d, "}");
}

static JValue *replicas_of(const JValue *status) {
  JValue *list = json_get(status, "replicas");
  return list && list->type == J_ARRAY ? list->child : NULL;
}

static int32_t status_get(void) {
  int32_t status;
  JValue *s = get_status(&status);
  if (!s) return explain(status);
  int running = json_true(s, "syncRunning");
  Text t = {0}, d = {0};
  add(&t, "Origin ");
  instance_line(&t, json_get(s, "origin"));
  add(&d, "{\"sync_running\":%s,\"origin\":", running ? "true" : "false");
  instance_data(&d, json_get(s, "origin"));
  add(&d, ",\"replicas\":[");
  int n = 0;
  for (JValue *r = replicas_of(s); r; r = r->next) {
    add(&t, "Replica ");
    instance_line(&t, r);
    if (n++) add(&d, ",");
    instance_data(&d, r);
  }
  add(&d, "]");
  add(&t, running ? "A sync is running now.\n" : "No sync is running now.\n");
  /* The state stands even when the log does not come. */
  if (get_log()) {
    add(&t, "The log cannot be read, so how the last sync went is unknown.\n");
    add(&d, ",\"last_syncs\":null}");
    return answer(&t, &d);
  }
  Text lines = {0}, list = {0};
  int failed, count = syncs_since(0, &lines, &list, &failed);
  if (count) add(&t, "Last sync of each replica, from the log:\n%s", lines.s);
  else add(&t, "The log (the last 50 entries) shows no finished sync.\n");
  add(&d, ",\"last_syncs\":[%s]", list.s ? list.s : "");
  /* The versions, when the newest sync that names them warns that they differ. */
  for (int i = entry_count - 1; i >= 0; i--) {
    if (!strcmp(entries[i].message, "Start sync")) break;
    if (strcmp(entries[i].message, "Versions do not match")) continue;
    const Entry *e = &entries[i];
    add(&t, "The versions of AdGuard Home differ: origin %s, %s %s.\n", of(e, "originVersion"), of(e, "to"),
        of(e, "replicaVersion"));
    add(&d, ",\"versions_differ\":{\"origin\":");
    jstr(&d, of(e, "originVersion"));
    jfield(&d, "replica", of(e, "to"));
    jfield(&d, "replica_version", of(e, "replicaVersion"));
    add(&d, "}");
    break;
  }
  add(&d, "}");
  return answer(&t, &d);
}

/* ---- logs.list, logs.clear ---- */

/* "a → b, key: value"; nested values as they are. */
static void context_text(Text *t, const Entry *e) {
  const char *from = of(e, "from"), *to = of(e, "to");
  int first = 1;
  if (*from && *to) {
    add(t, " | %s → %s", from, to);
    first = 0;
  }
  for (JValue *v = e->fields ? e->fields->child : NULL; v; v = v->next) {
    if (*from && *to && (!strcmp(v->key, "from") || !strcmp(v->key, "to"))) continue;
    if (v->type == J_NULL) continue;
    add(t, "%s%s: ", first ? " | " : ", ", v->key);
    first = 0;
    if (v->type == J_STRING) add(t, "%s", v->string);
    else if (v->type == J_NUMBER) add(t, "%.15g", v->number);
    else if (v->type == J_TRUE || v->type == J_FALSE) add(t, v->type == J_TRUE ? "yes" : "no");
    else {
      int n = 0;
      for (JValue *c = v->child; c; c = c->next)
        if (c->type == J_STRING) add(t, "%s%s", n++ ? " " : "", c->string);
      if (!n) add(t, "…");
    }
  }
}

static int32_t logs_list(const JValue *input) {
  int32_t status = get_log();
  if (status) return explain(status);
  const char *level = json_str(input, "level", "all"), *search = json_str(input, "search", "");
  Level least = !strcmp(level, "errors") ? L_ERROR : !strcmp(level, "warnings") ? L_WARN : L_INFO;
  int limit = (int)json_num(input, "limit", 50), fits = 0, shown = 0;
  Text t = {0}, d = {0}, lines = {0}, list = {0};
  for (int i = entry_count - 1; i >= 0; i--) {
    const Entry *e = &entries[i];
    if (e->level < least || !(contains(e->message, search) || (e->context && contains(e->context, search)))) continue;
    if (fits++ >= limit) continue;
    /* Whole entries only: an entry that no longer fits leaves both parts as they were. */
    size_t line = lines.len, item = list.len;
    add(&lines, "- %s %s: %s", e->time, level_name(e->level), e->message);
    context_text(&lines, e);
    add(&lines, "\n");
    add(&list, shown ? ",{\"time\":" : "{\"time\":");
    jstr(&list, e->time);
    jfield(&list, "level", level_name(e->level));
    jfield(&list, "source", e->source);
    jfield(&list, "message", e->message);
    add(&list, ",\"fields\":%s}", e->context ? e->context : "null");
    if (lines.cut || list.cut || lines.len > PART_MAX - 400 || list.len > PART_MAX - 400) {
      lines.len = line;
      list.len = item;
      if (lines.s) lines.s[line] = 0;
      if (list.s) list.s[item] = 0;
      lines.cut = list.cut = 0;
      limit = 0;
      continue;
    }
    shown++;
  }
  if (!fits) add(&t, entry_count ? "No entry of the log fits.\n" : "The log is empty.\n");
  else if (!shown) add(&t, "The entries are too long to show; narrow them with search.\n");
  else {
    add(&t, "%d of %d entries, newest first:\n", shown, fits);
    put(&t, lines.s, lines.len);
  }
  if (debug_count) add(&t, "%d debug %s left out: debug may hold settings.\n", debug_count, debug_count == 1 ? "entry" : "entries");
  add(&d, "{\"total\":%d,\"truncated\":%s,\"debug_left_out\":%d,\"entries\":[", fits, shown < fits ? "true" : "false",
      debug_count);
  if (list.len) put(&d, list.s, list.len);
  add(&d, "]}");
  return answer(&t, &d);
}

static int32_t logs_clear(int preview) {
  int32_t status = get_log();
  if (status) return explain(status);
  int count = entry_count + debug_count;
  Text t = {0}, d = {0};
  if (!preview && count) {
    ask("POST", "/api/v1/clear-logs", &status);
    if (status != 200) return explain(status);
  }
  if (!count) add(&t, "The log is empty already.\n");
  else
    add(&t, "%s %d %s from the log of the web interface for good. The log of the container keeps them.\n",
        preview ? "Would clear" : "Cleared", count, count == 1 ? "entry" : "entries");
  add(&d, "{\"%s\":%d}", preview ? "would_clear" : "cleared", count);
  return answer(&t, &d);
}

/* ---- sync.run ---- */

static int32_t sync_run(int preview) {
  int32_t status;
  JValue *s = get_status(&status);
  if (!s) return explain(status);
  const JValue *origin = json_get(s, "origin");
  Text t = {0}, d = {0};
  if (json_true(s, "syncRunning")) {
    add(&t, "A sync is running already; AdGuard Home Sync starts no second one. status.get shows when it is over.\n");
    add(&d, "{\"started\":false,\"sync_running\":true}");
    return send_answer(&t, &d, !preview);
  }
  if (!is_state(origin, "success")) {
    add(&t, "The origin does not answer, so there is nothing to copy from. Nothing %s.\n- ",
        preview ? "would be synced" : "was started");
    instance_line(&t, origin);
    add(&d, "{\"started\":false,\"origin\":");
    instance_data(&d, origin);
    add(&d, "}");
    return send_answer(&t, &d, 1);
  }
  if (preview) {
    add(&t, "Would copy the settings of %s now to:\n", json_str(origin, "host", "?"));
    add(&d, "{\"origin\":");
    instance_data(&d, origin);
    add(&d, ",\"replicas\":[");
    int n = 0;
    for (JValue *r = replicas_of(s); r; r = r->next) {
      add(&t, "- ");
      instance_line(&t, r);
      if (n++) add(&d, ",");
      instance_data(&d, r);
    }
    add(&d, "]}");
    add(&t, "On these, settings that differ are overwritten, and lists, rules, rewrites and clients the origin does not "
            "have are removed, as far as AdGuard Home Sync is set to copy them. There is no way back but a backup.\n");
    return answer(&t, &d);
  }

  ask("POST", "/api/v1/sync", &status);
  if (status < 0) {
    /* No answer within the time for one request: the sync goes on without us. */
    s = get_status(&status);
    if (s && json_true(s, "syncRunning")) {
      add(&t, "The sync has started and is still running. status.get shows how it went.\n");
      add(&d, "{\"started\":true,\"sync_running\":true}");
      return answer(&t, &d);
    }
    return say("The connection broke while the sync was starting. status.get and logs.list show whether it ran.");
  }
  if (status != 200) return explain(status);

  int from = -1;
  if (!get_log())
    for (int i = 0; i < entry_count; i++)
      if (!strcmp(entries[i].message, "Starting sync from API")) from = i;
  if (from < 0) {
    add(&t, "The sync is over, but the log does not show how it went. status.get and logs.list may say more.\n");
    add(&d, "{\"started\":true,\"sync_running\":false,\"results\":null}");
    return answer(&t, &d);
  }
  for (int i = from; i < entry_count; i++)
    if (!strcmp(entries[i].message, "Sync already running")) {
      add(&t, "Another sync was running already; no second one was started. status.get shows when it is over.\n");
      add(&d, "{\"started\":false,\"sync_running\":true}");
      return send_answer(&t, &d, 1);
    }
  Text lines = {0}, list = {0};
  int failed, count = syncs_since(from, &lines, &list, &failed);
  if (count) {
    if (failed) add(&t, "The sync is over; %d of %d replicas failed:\n%s", failed, count, lines.s);
    else add(&t, "The sync worked:\n%s", lines.s);
  } else {
    add(&t, "The sync ended before it reached a replica.\n");
    for (int i = from; i < entry_count; i++)
      if (entries[i].level == L_ERROR) {
        add(&t, "- %s: %s", entries[i].time, entries[i].message);
        context_text(&t, &entries[i]);
        add(&t, "\n");
      }
  }
  add(&d, "{\"started\":true,\"sync_running\":false,\"results\":[%s]}", list.s ? list.s : "");
  return send_answer(&t, &d, failed || !count);
}

/* ---- The metrics, in the text format of Prometheus ---- */

#define HOSTS_MAX 64

/* The numbers of one AdGuard Home; below 0: unknown. */
typedef struct {
  const char *host;
  double running, protection, queries, blocked, average, browsing, parental, search, sync_ok, sync_seconds;
} Numbers;

/* A value with a second label: an upstream, a query type, a domain or a client of one AdGuard Home. */
typedef struct {
  const char *metric, *host, *label;
  double value;
} Sample;

static Numbers numbers[HOSTS_MAX];
static int numbers_count;
static Sample *samples;
static int sample_count, sample_room;
static double syncs_started = -1;

#define NO_NUMBERS(host) ((Numbers){host, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1})

static Numbers *numbers_of(const char *host, int make) {
  for (int i = 0; i < numbers_count; i++)
    if (!strcmp(numbers[i].host, host)) return &numbers[i];
  if (!make || numbers_count == HOSTS_MAX) return NULL;
  numbers[numbers_count] = NO_NUMBERS(host);
  return &numbers[numbers_count++];
}

/* Reads {name="value",…} in place, with the escapes of the format; the text behind it, or NULL. */
static char *read_labels(char *s, const char **host, const char **label) {
  s++;
  while (*s && *s != '}') {
    char *name = s, *eq = strchr(s, '=');
    if (!eq || eq[1] != '"') return NULL;
    *eq = 0;
    char *from = eq + 2, *to = from, *value = from;
    for (; *from && *from != '"'; from++) {
      if (*from == '\\' && from[1]) *to++ = *++from == 'n' ? ' ' : *from;
      else *to++ = *from;
    }
    if (!*from) return NULL;
    *to = 0;
    if (!strcmp(name, "hostname")) *host = value;
    else *label = value;
    s = from + 1;
    if (*s == ',') s++;
  }
  return *s ? s + 1 : NULL;
}

/* 200, or the status that explains why there are no metrics (0: another page answers; 404: they may be off). */
static int32_t read_metrics(void) {
  static const struct { const char *name; size_t at; } known[] = {
      {"adguard_running", offsetof(Numbers, running)},
      {"adguard_protection_enabled", offsetof(Numbers, protection)},
      {"adguard_num_dns_queries", offsetof(Numbers, queries)},
      {"adguard_num_blocked_filtering", offsetof(Numbers, blocked)},
      {"adguard_avg_processing_time", offsetof(Numbers, average)},
      {"adguard_num_replaced_safebrowsing", offsetof(Numbers, browsing)},
      {"adguard_num_replaced_parental", offsetof(Numbers, parental)},
      {"adguard_num_replaced_safesearch", offsetof(Numbers, search)},
      {"adguard_home_sync_sync_successful", offsetof(Numbers, sync_ok)},
      {"adguard_home_sync_sync_duration_seconds", offsetof(Numbers, sync_seconds)},
  };
  int32_t status;
  char *text = ask("GET", "/metrics", &status);
  if (!text) return status == 200 ? 0 : status;
  int ours = 0;
  for (char *line = text; line && *line;) {
    char *name = line, *end = strchr(line, '\n');
    if (end) *end++ = 0;
    line = end;
    if (strncmp(name, "adguard_", 8)) continue;
    char *rest = name + strcspn(name, "{ ");
    const char *host = NULL, *label = NULL;
    int labels = *rest == '{';
    if (!*rest) continue;
    *rest = 0;
    rest = labels ? read_labels(rest, &host, &label) : rest + 1;
    if (!rest) continue;
    double value = strtod(rest, NULL);
    if (!isfinite(value) || value < 0) continue;
    if (!labels) {
      if (strcmp(name, "adguard_home_sync_sync_count_total")) continue;
      syncs_started = value;
      ours = 1;
      continue;
    }
    if (!host || !*host) continue;
    if (label) {
      if (sample_count == sample_room) {
        sample_room = sample_room ? sample_room * 2 : 512;
        Sample *more = realloc(samples, (size_t)sample_room * sizeof *samples);
        if (!more) return 0;
        samples = more;
      }
      samples[sample_count++] = (Sample){name, host, label, value};
      continue;
    }
    for (size_t k = 0; k < sizeof known / sizeof *known; k++) {
      if (strcmp(known[k].name, name)) continue;
      ours = 1;
      Numbers *n = numbers_of(host, 1);
      if (n) *(double *)((char *)n + known[k].at) = value;
      break;
    }
  }
  /* An AdGuard Home that does not answer is exported with zeros: they are no measured values. */
  for (int i = 0; i < numbers_count; i++) {
    Numbers *n = &numbers[i];
    if (n->running != 0) continue;
    n->protection = n->queries = n->blocked = n->average = n->browsing = n->parental = n->search = -1;
  }
  return ours ? 200 : 0;
}

/* All AdGuard Home together. Unknown as soon as one of them is: a sum without it would look like a drop. */
static Numbers sum_of(const Numbers *const *list, int count) {
  Numbers t = NO_NUMBERS(NULL);
  static const size_t sums[] = {offsetof(Numbers, queries), offsetof(Numbers, blocked), offsetof(Numbers, browsing),
                                offsetof(Numbers, parental), offsetof(Numbers, search)};
  for (size_t k = 0; k < sizeof sums / sizeof *sums && count; k++) {
    double sum = 0;
    for (int i = 0; i < count && sum >= 0; i++) {
      double v = *(const double *)((const char *)list[i] + sums[k]);
      sum = v < 0 ? -1 : sum + v;
    }
    *(double *)((char *)&t + sums[k]) = sum;
  }
  /* The average counts each AdGuard Home by its queries. */
  double time = 0;
  for (int i = 0; i < count && time >= 0; i++)
    time = list[i]->average < 0 || list[i]->queries < 0 ? -1 : time + list[i]->average * list[i]->queries;
  if (time >= 0 && t.queries > 0) t.average = time / t.queries;
  return t;
}

/* ---- Upstreams and query types ---- */

typedef struct {
  const char *name;
  double responses, seconds; /* below 0: unknown */
} Upstream;

#define UPSTREAMS_MAX 10

/* The most used upstreams of one AdGuard Home; *all: the answers of all its upstreams. */
static int upstreams_of(const char *host, Upstream *out, double *all) {
  static Upstream found[200];
  int n = 0;
  *all = 0;
  for (int i = 0; i < sample_count; i++) {
    const Sample *s = &samples[i];
    int count = !strcmp(s->metric, "adguard_top_upstreams");
    if ((!count && strcmp(s->metric, "adguard_average_upstream_response_time")) || strcmp(s->host, host)) continue;
    int k = 0;
    while (k < n && strcmp(found[k].name, s->label)) k++;
    if (k == (int)(sizeof found / sizeof *found)) continue;
    if (k == n) found[n++] = (Upstream){s->label, -1, -1};
    if (count) *all += found[k].responses = s->value;
    else found[k].seconds = s->value;
  }
  int kept = 0;
  for (; kept < n && kept < UPSTREAMS_MAX; kept++) {
    int best = kept;
    for (int k = kept + 1; k < n; k++)
      if (found[k].responses > found[best].responses) best = k;
    Upstream u = found[best];
    found[best] = found[kept];
    out[kept] = found[kept] = u;
  }
  return kept;
}

/* The query types worth a number of their own; the last one is all others. */
static const struct { const char *type, *key, *name, *de; } TYPES[] = {
    {"A", "a", "share of type A (IPv4) in the query log", "Anteil Typ A (IPv4) im Anfrageprotokoll"},
    {"AAAA", "aaaa", "share of type AAAA (IPv6) in the query log", "Anteil Typ AAAA (IPv6) im Anfrageprotokoll"},
    {"CNAME", "cname", "share of type CNAME in the query log", "Anteil Typ CNAME im Anfrageprotokoll"},
    {"HTTPS", "https", "share of type HTTPS in the query log", "Anteil Typ HTTPS im Anfrageprotokoll"},
    {"PTR", "ptr", "share of type PTR in the query log", "Anteil Typ PTR im Anfrageprotokoll"},
    {NULL, "other", "share of other types in the query log", "Anteil anderer Typen im Anfrageprotokoll"},
};
#define TYPES_COUNT ((int)(sizeof TYPES / sizeof *TYPES))

/* Counts each of TYPES; the sum of all. */
static double types_of(const char *host, double *counts) {
  double all = 0;
  for (int k = 0; k < TYPES_COUNT; k++) counts[k] = 0;
  for (int i = 0; i < sample_count; i++) {
    if (strcmp(samples[i].metric, "adguard_query_types") || strcmp(samples[i].host, host)) continue;
    int k = 0;
    while (TYPES[k].type && strcmp(TYPES[k].type, samples[i].label)) k++;
    counts[k] += samples[i].value;
    all += samples[i].value;
  }
  return all;
}

/* ---- stats.get ---- */

static int32_t metrics_missing(int32_t status) {
  int32_t other = status;
  if (status == 404 && get_status(&other))
    return say("The metrics of AdGuard Home Sync are off. Set API_METRICS_ENABLED to true, or api.metrics.enabled in "
               "its file, and restart it; status.get and logs.list work without them.");
  return explain(status);
}

static void counts_text(Text *t, const Numbers *x) {
  const char *sep = "";
  if (x->queries >= 0) add(t, "%.0f queries", x->queries), sep = ", ";
  if (x->blocked >= 0) add(t, "%s%.0f blocked", sep, x->blocked), sep = ", ";
  if (x->queries > 0 && x->blocked >= 0) add(t, " (%.1f%%)", 100 * x->blocked / x->queries);
  if (x->average >= 0) add(t, "%s%.1f ms on average", sep, x->average * 1000);
}

#define FLAG(key, v) add(d, ",\"" key "\":%s", (v) < 0 ? "null" : (v) == 1 ? "true" : "false")
#define NUMBER(key, v) (add(d, ",\"" key "\":"), jnum(d, (v) < 0 ? NAN : (v)))

static void counts_data(Text *d, const Numbers *x) {
  NUMBER("queries", x->queries);
  NUMBER("blocked", x->blocked);
  NUMBER("average_ms", x->average < 0 ? -1 : x->average * 1000);
  NUMBER("blocked_safe_browsing", x->browsing);
  NUMBER("blocked_parental", x->parental);
  NUMBER("safe_search", x->search);
}

static int32_t stats_get(void) {
  int32_t status = read_metrics();
  if (status != 200) return metrics_missing(status);
  Text t = {0}, data = {0}, *d = &data;
  if (syncs_started >= 0)
    add(&t, "%.0f %s since AdGuard Home Sync started.\n", syncs_started, syncs_started == 1 ? "sync" : "syncs");
  add(d, "{\"syncs_started\":");
  jnum(d, syncs_started < 0 ? NAN : syncs_started);
  const Numbers *list[HOSTS_MAX];
  for (int h = 0; h < numbers_count; h++) list[h] = &numbers[h];
  Numbers all = sum_of(list, numbers_count);
  if (numbers_count > 1) {
    add(&t, "All %d together: ", numbers_count);
    if (all.queries >= 0) counts_text(&t, &all);
    else add(&t, "unknown, because the numbers of one are missing");
    add(&t, "\n");
  }
  add(d, ",\"total\":{\"instances\":%d", numbers_count);
  counts_data(d, &all);
  add(d, "},\"instances\":[");
  if (!numbers_count) add(&t, "No numbers of an instance yet.\n");
  for (int h = 0; h < numbers_count; h++) {
    const Numbers *x = &numbers[h];
    add(&t, "- %s: ", x->host);
    if (x->running == 0) add(&t, "no answer from AdGuard Home at the last look");
    else {
      add(&t, "protection %s", x->protection == 1 ? "on" : x->protection == 0 ? "OFF" : "unknown");
      if (x->queries >= 0) add(&t, ", ");
      counts_text(&t, x);
    }
    if (x->sync_ok >= 0) {
      add(&t, ", last sync %s", x->sync_ok == 1 ? "worked" : "FAILED");
      if (x->sync_seconds >= 0) add(&t, " (%.1f s)", x->sync_seconds);
    }
    add(&t, "\n");
    add(d, h ? ",{\"host\":" : "{\"host\":");
    jstr(d, x->host);
    FLAG("running", x->running);
    FLAG("protection", x->protection);
    counts_data(d, x);
    FLAG("last_sync_ok", x->sync_ok);
    NUMBER("last_sync_ms", x->sync_seconds < 0 ? -1 : floor(x->sync_seconds * 1000 + 0.5));
    Upstream ups[UPSTREAMS_MAX];
    double answers, counts[TYPES_COUNT];
    int n = upstreams_of(x->host, ups, &answers);
    add(d, ",\"upstreams\":[");
    for (int i = 0; i < n; i++) {
      add(&t, "  - upstream %s:", ups[i].name);
      if (ups[i].responses >= 0) add(&t, " %.0f answers", ups[i].responses);
      if (ups[i].seconds >= 0) add(&t, "%s %.1f ms", ups[i].responses >= 0 ? "," : "", ups[i].seconds * 1000);
      add(&t, "\n");
      add(d, i ? ",{\"upstream\":" : "{\"upstream\":");
      jstr(d, ups[i].name);
      NUMBER("responses", ups[i].responses);
      NUMBER("average_ms", ups[i].seconds < 0 ? -1 : ups[i].seconds * 1000);
      add(d, "}");
    }
    add(d, "],\"query_types\":{");
    if (types_of(x->host, counts) > 0) {
      add(&t, "  - types in the query log:");
      for (int k = 0, shown = 0; k < TYPES_COUNT; k++) {
        const char *type = TYPES[k].type ? TYPES[k].type : "other";
        if (counts[k]) add(&t, "%s %s %.0f", shown++ ? "," : "", type, counts[k]);
        add(d, "%s\"%s\":%.0f", k ? "," : "", type, counts[k]);
      }
      add(&t, "\n");
    }
    add(d, "}}");
  }
  add(d, "]}");
  return answer(&t, d);
}

/* ---- top.list: the rankings of all AdGuard Home together ---- */

typedef struct {
  const char *name;
  double count;
} Rank;

static int by_count(const void *a, const void *b) {
  const Rank *x = a, *y = b;
  return x->count < y->count ? 1 : x->count > y->count ? -1 : strcmp(x->name, y->name);
}

static int by_name(const void *a, const void *b) { return strcmp(((const Rank *)a)->name, ((const Rank *)b)->name); }

static int32_t top_list(const JValue *in) {
  static const struct { const char *key, *metric, *title; } LISTS[] = {
      {"queried", "adguard_top_queried_domains", "Most queried domains"},
      {"blocked", "adguard_top_blocked_domains", "Most blocked domains"},
      {"clients", "adguard_top_clients", "Clients with the most queries"},
      {"upstreams", "adguard_top_upstreams", "Upstreams with the most answers"},
  };
  const char *only = json_str(in, "list", ""), *host = json_str(in, "host", "");
  int limit = (int)json_num(in, "limit", 10);
  int32_t status = read_metrics();
  if (status != 200) return metrics_missing(status);
  if (*host && !numbers_of(host, 0)) return say("There is no AdGuard Home with this host; stats.get names them.");
  Text t = {0}, d = {0};
  add(&t, "From %s. Each AdGuard Home names only its top entries, so a sum can be too low.\n",
      *host ? host : "all AdGuard Home together");
  add(&d, "{\"lists\":{");
  Rank *ranks = malloc((size_t)(sample_count + 1) * sizeof *ranks);
  if (!ranks) return fail("Out of memory.");
  for (size_t l = 0, lists = 0; l < sizeof LISTS / sizeof *LISTS; l++) {
    if (*only && strcmp(only, LISTS[l].key)) continue;
    int n = 0, names = 0;
    for (int i = 0; i < sample_count; i++)
      if (!strcmp(samples[i].metric, LISTS[l].metric) && (!*host || !strcmp(samples[i].host, host)))
        ranks[n++] = (Rank){samples[i].label, samples[i].value};
    qsort(ranks, (size_t)n, sizeof *ranks, by_name);
    for (int i = 0; i < n; i++) {
      if (names && !strcmp(ranks[names - 1].name, ranks[i].name)) ranks[names - 1].count += ranks[i].count;
      else ranks[names++] = ranks[i];
    }
    qsort(ranks, (size_t)names, sizeof *ranks, by_count);
    add(&t, "%s:\n", LISTS[l].title);
    add(&d, "%s\"%s\":[", lists++ ? "," : "", LISTS[l].key);
    if (!names) add(&t, "- none\n");
    for (int i = 0; i < names && i < limit; i++) {
      add(&t, "- %s: %.0f", ranks[i].name, ranks[i].count);
      add(&d, i ? ",{\"name\":" : "{\"name\":");
      jstr(&d, ranks[i].name);
      add(&d, ",\"count\":%.0f,\"instances\":[", ranks[i].count);
      int parts = 0;
      for (int k = 0; k < sample_count; k++) {
        const Sample *s = &samples[k];
        if (strcmp(s->metric, LISTS[l].metric) || strcmp(s->label, ranks[i].name)) continue;
        if (*host && strcmp(s->host, host)) continue;
        if (!*host) add(&t, "%s%s %.0f", parts ? ", " : " (", s->host, s->value);
        add(&d, parts++ ? ",{\"host\":" : "{\"host\":");
        jstr(&d, s->host);
        add(&d, ",\"count\":%.0f}", s->value);
      }
      add(&t, *host ? "\n" : ")\n");
      add(&d, "]}");
    }
    add(&d, "]");
  }
  add(&d, "}}");
  return answer(&t, &d);
}

/* ---- How AdGuard Home Sync and each AdGuard Home are doing (service 1, ADR 0004 of CustosHome) ---- */

#define APP "adguard_home_sync:app"

/* One AdGuard Home with all that is known about it; flags below 0: unknown. */
typedef struct {
  const char *host, *error;
  int replica, reachable, set_up, protection;
  Numbers n;
  const Entry *done; /* its last finished sync in the log, or NULL */
  int done_at;
} Server;

static Server servers[HOSTS_MAX];
static int server_count, sync_running;
static int metrics_on; /* 1: read; 0: switched off; -1: could not be read */

static void add_server(const JValue *i, int replica) {
  const char *host = json_str(i, "host", "");
  if (!*host || server_count == HOSTS_MAX) return;
  for (int k = 0; k < server_count; k++)
    if (!strcmp(servers[k].host, host)) return;
  Server *s = &servers[server_count++];
  const char *state = state_of(i), *error = json_str(i, "error", "");
  const Numbers *n = numbers_of(host, 0);
  *s = (Server){.host = host, .error = or_null(error + strspn(error, ": ")), .replica = replica, .set_up = 1};
  s->n = n ? *n : NO_NUMBERS(host);
  s->set_up = strcmp(state, "not_set_up") != 0;
  s->reachable = !strcmp(state, "unreachable") ? 0 : !strcmp(state, "syncing") ? (int)s->n.running : 1;
  const JValue *p = json_get(i, "protection_enabled");
  s->protection = p && p->type == J_TRUE ? 1 : p && p->type == J_FALSE ? 0 : (int)s->n.protection;
  if (!s->reachable || !s->set_up) s->protection = -1;
  for (int k = entry_count - 1; k >= 0 && replica; k--)
    if (!strcmp(entries[k].message, "Sync done") && !strcmp(of(&entries[k], "to"), host)) {
      s->done = &entries[k];
      s->done_at = k;
      break;
    }
  if (s->n.sync_ok < 0 && s->done) {
    s->n.sync_ok = s->done->level != L_ERROR;
    s->n.sync_seconds = seconds_of(s->done);
  }
}

/* The state, and what metrics and log add to it. 0, or the status why there is none. */
static int load_servers(int32_t *status) {
  JValue *s = get_status(status);
  if (!s) return 0;
  int32_t other = read_metrics();
  metrics_on = other == 200 ? 1 : other == 404 ? 0 : -1;
  get_log();
  sync_running = json_true(s, "syncRunning");
  add_server(json_get(s, "origin"), 0);
  for (JValue *r = replicas_of(s); r; r = r->next) add_server(r, 1);
  return 1;
}

static int32_t service_unreadable(const char *question, int32_t status) {
  service_begin_at(question, service_browser(address));
  if (strcmp(question, "items")) return service_send(1);
  ServiceItem it = service_item(APP, "AdGuard Home Sync", "app");
  char detail[40];
  snprintf(detail, sizeof detail, "HTTP %d", (int)status);
  if (status == 401 || status == 403) service_because(&it, "unknown", "access_denied", NULL);
  else if (status == -2) service_because(&it, "unknown", "certificate_changed", NULL);
  else if (status < 0) service_because(&it, "down", "not_reachable", NULL);
  else service_because(&it, "unknown", "answer_unusable", status ? detail : NULL);
  service_put(&it);
  return service_send(1);
}

static void server_id(char *to, size_t size, const Server *s) {
  snprintf(to, size, "adguard_home_sync:server:%s", s->host);
}

static int32_t service_items(void) {
  int32_t status;
  if (!load_servers(&status)) return service_unreadable("items", status);
  service_begin_at("items", service_browser(address));
  ServiceItem app = service_item(APP, "AdGuard Home Sync", "app");
  service_put(&app);
  for (int i = 0; i < server_count; i++) {
    const Server *s = &servers[i];
    char id[300], name[200];
    server_id(id, sizeof id, s);
    snprintf(name, sizeof name, "AdGuard Home %s", s->host);
    ServiceItem it = service_item(id, name, "app");
    if (!s->set_up) service_because(&it, "degraded", "not_set_up", NULL);
    else if (!s->reachable) service_because(&it, "down", "server_unreachable", s->error);
    else if (!s->protection) service_because(&it, "degraded", "protection_off", NULL);
    if (s->n.sync_ok == 0) {
      const Entry *why = s->done && s->done->level == L_ERROR ? error_before(s->done_at, s->host) : NULL;
      service_because(&it, "degraded", "sync_failed", why ? why->message : NULL);
    }
    service_put(&it);
  }
  return service_send(0);
}

/* "2026-12-13T20:10:10.000+0100" as "2026-12-13T19:10:10Z"; NULL without a time zone. */
static const char *utc_of(const char *time) {
  static char out[32];
  int y, mo, d, h, mi, s, used = 0, zh = 0, zm = 0;
  if (sscanf(time, "%4d-%2d-%2dT%2d:%2d:%2d%n", &y, &mo, &d, &h, &mi, &s, &used) != 6) return NULL;
  const char *z = time + used;
  if (*z == '.') z += 1 + strspn(z + 1, "0123456789");
  if (*z == '+' || *z == '-') {
    if (sscanf(z + 1, "%2d%*[:]%2d", &zh, &zm) != 2 && sscanf(z + 1, "%2d%2d", &zh, &zm) != 2) return NULL;
  } else if (*z != 'Z') return NULL;
  int shift = (*z == '-' ? 1 : -1) * (zh * 60 + zm);
  /* Days since 1970 and back (civil calendar, years from March). */
  int yy = mo <= 2 ? y - 1 : y, doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  long long days = 365LL * yy + yy / 4 - yy / 100 + yy / 400 + doy - 719468;
  long long minutes = days * 1440 + h * 60 + mi + shift;
  days = minutes / 1440 + 719468;
  int left = (int)(minutes % 1440), era = (int)(days / 146097), doe = (int)(days % 146097);
  int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  int mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  mo = mp < 10 ? mp + 3 : mp - 9;
  y = yoe + era * 400 + (mo <= 2);
  snprintf(out, sizeof out, "%04d-%02d-%02dT%02d:%02d:%02dZ", y, mo, d, left / 60, left % 60, s);
  return out;
}

static const char ALL[] = "All servers", ALL_DE[] = "Alle Server";

/* A number of `item`; prefix (the host, or NULL) stands before both names, since a program may list sensors without
 * their item. Below 0: unknown. */
static void put_value(const char *item, const char *key, const char *prefix, const char *name, const char *de,
                      double value, const char *unit, const char *normal) {
  char id[700], en[600], german[600];
  snprintf(id, sizeof id, "%s/%s", item, key);
  snprintf(en, sizeof en, "%s%s%s", prefix ? prefix : "", prefix ? ": " : "", name);
  const char *of_whom = prefix == ALL ? ALL_DE : prefix;
  snprintf(german, sizeof german, "%s%s%s", of_whom ? of_whom : "", of_whom ? ": " : "", de);
  service_number(id, item, en, german, value >= 0, value, unit, normal);
}

static void put_flag(const char *item, const char *key, const char *prefix, const char *name, const char *de,
                     int value) {
  char id[400], en[400], german[400];
  snprintf(id, sizeof id, "%s/%s", item, key);
  snprintf(en, sizeof en, "%s: %s", prefix, name);
  snprintf(german, sizeof german, "%s: %s", prefix, de);
  service_flag(id, item, en, german, value, 1);
}

static double share(double part, double of_all) { return part < 0 || of_all <= 0 ? -1 : 100 * part / of_all; }

static void put_counts(const char *item, const char *prefix, const Numbers *n) {
  put_value(item, "queries", prefix, "DNS queries in the time of the statistics",
            "DNS-Anfragen im Zeitraum der Statistik", n->queries, NULL, NULL);
  put_value(item, "blocked_queries", prefix, "blocked queries in the time of the statistics",
            "geblockte Anfragen im Zeitraum der Statistik", n->blocked, NULL, NULL);
  put_value(item, "blocked", prefix, "share of blocked queries", "Anteil geblockter Anfragen",
            share(n->blocked, n->queries), "%", NULL);
  put_value(item, "answer_time", prefix, "average time of an answer", "mittlere Antwortzeit",
            n->average < 0 ? -1 : n->average * 1000, "ms", NULL);
  put_value(item, "safe_browsing", prefix, "queries blocked by safe browsing",
            "durch Safe Browsing geblockte Anfragen", n->browsing, NULL, NULL);
  put_value(item, "parental", prefix, "queries blocked by parental control",
            "durch die Kindersicherung geblockte Anfragen", n->parental, NULL, NULL);
  put_value(item, "safe_search", prefix, "queries changed by safe search", "durch Safe Search geänderte Anfragen",
            n->search, NULL, NULL);
}

/* How many servers have a fault, and which. state: 1 yes, 0 no, below 0 unknown, 2 does not count. */
static void put_faults(const char *key, const char *name, const char *de, int (*state)(const Server *)) {
  int count = 0;
  for (int i = 0; i < server_count; i++) {
    int s = state(&servers[i]);
    if (s < 0) {
      count = -1;
      break;
    }
    count += s == 1;
  }
  put_value(APP, key, NULL, name, de, count, NULL, "{\"max\":0}");
  if (count < 0) return;
  service_affected_begin();
  for (int i = 0; i < server_count; i++)
    if (state(&servers[i]) == 1) service_affect(servers[i].host, servers[i].host, NULL, NULL, NULL);
  service_affected_end();
}

static int is_silent(const Server *s) { return s->reachable < 0 ? -1 : !s->reachable; }
static int is_unprotected(const Server *s) { return !s->reachable || !s->set_up ? 2 : s->protection < 0 ? -1 : !s->protection; }
static int is_unsynced(const Server *s) { return !s->replica ? 2 : s->n.sync_ok < 0 ? -1 : s->n.sync_ok == 0; }

static int upstreams_shown, types_shown;

static void put_sensors(void) {
  service_begin_at("sensors", service_browser(address));
  service_flag(APP "/sync_running", APP, "A sync is running", "Ein Abgleich läuft", sync_running, -1);
  put_faults("servers_silent", "AdGuard Home servers that do not answer", "AdGuard-Home-Server, die nicht antworten",
             is_silent);
  put_faults("servers_unprotected", "AdGuard Home servers with protection off", "AdGuard-Home-Server mit Schutz aus",
             is_unprotected);
  put_faults("syncs_failed", "Replicas whose last sync failed", "Replikate, deren letzter Abgleich fehlschlug",
             is_unsynced);
  if (metrics_on) {
    put_value(APP, "syncs", NULL, "Syncs since AdGuard Home Sync started", "Abgleiche seit dem Start von AdGuard Home Sync",
              syncs_started, NULL, NULL);
    const Numbers *list[HOSTS_MAX];
    for (int i = 0; i < server_count; i++) list[i] = &servers[i].n;
    Numbers all = sum_of(list, server_count);
    put_counts(APP, ALL, &all);
  }
  for (int i = 0; i < server_count; i++) {
    const Server *s = &servers[i];
    char id[300];
    server_id(id, sizeof id, s);
    put_flag(id, "reachable", s->host, "answers", "antwortet", s->reachable);
    put_flag(id, "protection", s->host, "protection is on", "Schutz ist an", s->protection);
    if (s->replica) {
      put_flag(id, "last_sync_ok", s->host, "last sync worked", "letzter Abgleich erfolgreich", (int)s->n.sync_ok);
      put_value(id, "last_sync_duration", s->host, "duration of the last sync", "Dauer des letzten Abgleichs",
                s->n.sync_seconds, "s", NULL);
      char sensor[340], name[300], de[300];
      snprintf(sensor, sizeof sensor, "%s/last_sync", id);
      snprintf(name, sizeof name, "%s: last sync", s->host);
      snprintf(de, sizeof de, "%s: letzter Abgleich", s->host);
      service_sensor(sensor, id, name, de);
      service_raw(",\"value\":");
      service_str(s->done ? utc_of(s->done->time) : NULL);
      service_raw(",\"unit\":null}");
    }
    if (metrics_on) put_counts(id, s->host, &s->n);
  }
  /* What depends on the setup of each AdGuard Home comes last and goes first when the answer gets too long. */
  for (int i = 0; i < server_count && metrics_on; i++) {
    const Server *s = &servers[i];
    char id[300], key[330], name[330], de[330];
    server_id(id, sizeof id, s);
    int silent = s->n.running == 0;
    double counts[TYPES_COUNT], all = types_of(s->host, counts);
    for (int k = 0; k < TYPES_COUNT && types_shown; k++) {
      snprintf(key, sizeof key, "type_%s", TYPES[k].key);
      put_value(id, key, s->host, TYPES[k].name, TYPES[k].de, silent ? -1 : share(counts[k], all), "%", NULL);
    }
    Upstream ups[UPSTREAMS_MAX];
    int n = upstreams_of(s->host, ups, &all);
    for (int k = 0; k < n && k < upstreams_shown; k++) {
      snprintf(key, sizeof key, "upstream_time:%.300s", ups[k].name);
      snprintf(name, sizeof name, "answer time of %.290s", ups[k].name);
      snprintf(de, sizeof de, "Antwortzeit von %.290s", ups[k].name);
      put_value(id, key, s->host, name, de, silent || ups[k].seconds < 0 ? -1 : ups[k].seconds * 1000, "ms", NULL);
      snprintf(key, sizeof key, "upstream_share:%.300s", ups[k].name);
      snprintf(name, sizeof name, "share of answers from %.290s", ups[k].name);
      snprintf(de, sizeof de, "Anteil der Antworten von %.290s", ups[k].name);
      put_value(id, key, s->host, name, de, silent ? -1 : share(ups[k].responses, all), "%", NULL);
    }
  }
}

static int32_t service_sensors(void) {
  int32_t status;
  if (!load_servers(&status)) return service_unreadable("sensors", status);
  types_shown = 1;
  for (upstreams_shown = UPSTREAMS_MAX;; upstreams_shown /= 2) {
    service_fit(put_sensors);
    if (!service_out.cut) break;
    if (!upstreams_shown && !types_shown) break;
    if (!upstreams_shown) types_shown = 0;
  }
  return service_send(0);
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
    return say("The address of AdGuard Home Sync is missing in the settings of the package.");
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
  int preview = json_true(call, "preview");
  if (!strcmp(tool, "status.get")) return status_get();
  if (!strcmp(tool, "logs.list")) return logs_list(in);
  if (!strcmp(tool, "stats.get")) return stats_get();
  if (!strcmp(tool, "top.list")) return top_list(in);
  if (!strcmp(tool, "service.items")) return service_items();
  if (!strcmp(tool, "service.sensors")) return service_sensors();
  if (!strcmp(tool, "sync.run")) return sync_run(preview);
  if (!strcmp(tool, "logs.clear")) return logs_clear(preview);
  return fail("Unknown tool.");
}
