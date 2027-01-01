/*
 * The docker package of CustosHome: reads containers, their logs and resources, compose stacks, volumes, networks,
 * images and the engine's state through a
 * read-only socket proxy. Updating a container goes in narrow steps CustosHome offers for it (images.pull,
 * containers.replace, containers.restore, containers.forget; updates.list says how far they are): the package names a
 * container and a tag, CustosHome checks and does the rest. The other change is images.remove (kind "write"): it removes images no container uses, first
 * with "preview": true, where it only says what would go. The manifest locks it for AI assistants until the owner of
 * CustosHome allows it in the tool's own row under Rights.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"containers.list","input":{...},"preview":false,"settings":{"proxy":"http://127.0.0.1:2375"}}
 * and gets plain text through `result`.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "json.h"

#define IMPORT(name) __attribute__((import_module("basis"), import_name(name)))
#define EXPORT(name) __attribute__((export_name(name)))

IMPORT("net") int32_t basis_net(const char *json, int32_t len, const char *body, int32_t body_len);
IMPORT("answer_length") int32_t basis_answer_length(void);
IMPORT("answer_read") int32_t basis_answer_read(char *to, int32_t max);
IMPORT("result") int32_t basis_result(const char *text, int32_t len);
IMPORT("log") int32_t basis_log(int32_t level, const char *text, int32_t len);

#include "service.h"
#include "service_affected.h"

/* The result may hold at most 64,000 characters; keep room for the closing line. */
#define RESULT_MAX 60000

/* ---- Text built piece by piece ---- */

typedef struct {
  char *s;
  size_t len, cap;
  int cut;
} Text;

static void add(Text *t, const char *fmt, ...) {
  if (t->cut) return;
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if (t->len + (size_t)n > RESULT_MAX) {
    t->cut = 1;
    return;
  }
  if (t->len + (size_t)n + 1 > t->cap) {
    size_t cap = (t->cap ? t->cap * 2 : 4096);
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

static int32_t finish(Text *t) {
  if (t->cut) {
    static const char more[] = "\n… (shortened)";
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

static int32_t fail(const char *message) {
  basis_log(2, message, (int32_t)strlen(message));
  return 1;
}

/* ---- The Docker API through the proxy ---- */

static const char *proxy;
static char *body;
static size_t body_len;

/* <method> <proxy><path>; the answer ends up in body. Returns the HTTP status, or < 0. */
static int32_t ask(const char *method, const char *path) {
  char url[512];
  int n = snprintf(url, sizeof url, "%s%s", proxy, path);
  if (n < 0 || (size_t)n >= sizeof url) return -1;
  char request[700];
  /* The URL holds only the confirmed address and checked parts: no quotes or backslashes. */
  n = snprintf(request, sizeof request, "{\"url\":\"%s\",\"method\":\"%s\",\"headers\":{}}", url, method);
  if (n < 0 || (size_t)n >= sizeof request) return -1;
  int32_t status = basis_net(request, n, NULL, 0);
  int32_t len = basis_answer_length();
  body = malloc((size_t)len + 1);
  if (!body) return -1;
  body_len = (size_t)basis_answer_read(body, len);
  body[body_len] = 0;
  return status;
}

static int32_t get(const char *path) { return ask("GET", path); }

static JValue *get_json(const char *path, int32_t *status) {
  *status = get(path);
  if (*status != 200) return NULL;
  return json_parse(body, body_len);
}


/* A container name or id as Docker allows it; nothing else ever goes into a path. */
static int valid_name(const char *s) {
  size_t n = s ? strlen(s) : 0;
  if (n == 0 || n > 128) return 0;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
             (i > 0 && (c == '_' || c == '.' || c == '-'));
    if (!ok) return 0;
  }
  return 1;
}

static const char *first_name(const JValue *c) {
  JValue *names = json_get(c, "Names");
  if (names && names->type == J_ARRAY && names->child && names->child->type == J_STRING) {
    const char *n = names->child->string;
    return n[0] == '/' ? n + 1 : n;
  }
  return "?";
}

static void size_text(Text *t, double bytes) {
  const char *unit[] = {"B", "KB", "MB", "GB", "TB"};
  int u = 0;
  while (bytes >= 1000 && u < 4) {
    bytes /= 1000;
    u++;
  }
  add(t, u ? "%.1f %s" : "%.0f %s", bytes, unit[u]);
}

static void date_text(Text *t, double seconds) {
  time_t s = (time_t)seconds;
  struct tm tm;
  gmtime_r(&s, &tm);
  add(t, "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

/* A JSON string of s: quotes, backslashes and control characters escaped. */
static void add_json(Text *t, const char *s) {
  add(t, "\"");
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    if (*p == '"' || *p == '\\') add(t, "\\%c", *p);
    else if (*p < 0x20) add(t, "\\u%04x", *p);
    else add(t, "%c", *p);
  }
  add(t, "\"");
}

/* Seconds since 1970 as an ISO 8601 string. */
static void iso_time(Text *t, double seconds) {
  time_t s = (time_t)seconds;
  struct tm tm;
  gmtime_r(&s, &tm);
  add(t, "\"%04d-%02d-%02dT%02d:%02d:%02dZ\"", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min,
      tm.tm_sec);
}

/* ---- Data: every tool also answers as JSON (ABI.md, "MCP tools": {"text": …, "data": {…}}) ---- */

/* A comma before the next member or element, unless it is the first one. */
static void sep(Text *d) {
  if (!d->len) return;
  char last = d->s[d->len - 1];
  if (last != '{' && last != '[' && last != ':') add(d, ",");
}
static void jkey(Text *d, const char *k) {
  sep(d);
  add(d, "\"%s\":", k);
}
/* A string member; null when s is NULL. */
static void jks(Text *d, const char *k, const char *s) {
  jkey(d, k);
  if (s) add_json(d, s);
  else add(d, "null");
}
static void jkn(Text *d, const char *k, double n) {
  jkey(d, k);
  add(d, "%.0f", n);
}
static void jkb(Text *d, const char *k, int b) {
  jkey(d, k);
  add(d, b ? "true" : "false");
}
/* Opens an object or array, as a member (k) or as an element (k NULL). */
static void jopen(Text *d, const char *k, const char *bracket) {
  if (k) jkey(d, k);
  else sep(d);
  add(d, "%s", bracket);
}
static void jel(Text *d, const char *s) {
  sep(d);
  add_json(d, s);
}

/* The text with its data; plain text alone when both do not fit into one answer. failed: the tool could not do its
 * job, the text says why ("failed": true, ABI of @basis-app/packages). */
static int32_t send_data(Text *t, Text *d, int failed) {
  if (t->cut || d->cut || !d->s) return finish(t);
  const char *mark = failed ? ",\"failed\":true" : "";
  Text o = {0};
  add(&o, "{\"text\":");
  add_json(&o, t->s ? t->s : "");
  add(&o, ",\"data\":");
  if (!o.cut && o.len + d->len + strlen(mark) + 1 <= RESULT_MAX) add(&o, "%s%s}", d->s, mark);
  else o.cut = 1;
  if (o.cut) return finish(t);
  basis_result(o.s, (int32_t)o.len);
  return 0;
}

static int32_t finish_data(Text *t, Text *d) { return send_data(t, d, 0); }

/* Docker's time ("2026-12-12T08:00:00.123Z"); NULL for the zero time Docker uses for "never". */
static const char *when(const char *s) { return s && *s && strncmp(s, "0001-", 5) ? s : NULL; }

/* Explains a failed call in plain words, with the same as data: {"error": {"status": …, "message": …}}. */
static int32_t explain(Text *t, int32_t status, const char *what) {
  if (status == 404) add(t, "No %s with that name.", what);
  else if (status == 403) add(t, "The socket proxy does not allow this (403).");
  else if (status < 0) add(t, "The socket proxy cannot be reached.");
  else add(t, "Docker answered %d.", (int)status);
  Text d = {0};
  add(&d, "{");
  jopen(&d, "error", "{");
  if (status > 0) jkn(&d, "status", status);
  else jks(&d, "status", NULL);
  jks(&d, "message", t->s ? t->s : "");
  add(&d, "}}");
  return send_data(t, &d, 1);
}

/* The compose project of a container, or NULL. */
static const char *project_of(const JValue *c) {
  return json_str(json_get(c, "Labels"), "com.docker.compose.project", NULL);
}

/* ---- A name that fits no container: the ones that were probably meant ---- */

static int of_update(const JValue *c);

#define SIMILAR_MAX 5
#define NAME_MAX_LEN 128

/* Lower case, without what separates words: "Home-Assistant" and "home_assistant" read the same. */
static void plain_name(const char *s, char *to) {
  size_t n = 0;
  for (; s && *s && n < NAME_MAX_LEN; s++) {
    if (*s == '-' || *s == '_' || *s == '.') continue;
    to[n++] = *s >= 'A' && *s <= 'Z' ? (char)(*s + 32) : *s;
  }
  to[n] = 0;
}

/* The name of an image without registry, owner, tag and digest: "ghcr.io/example/garden:2" is "garden". */
static void image_short(const char *image, char *to) {
  const char *slash = strrchr(image, '/');
  const char *from = slash ? slash + 1 : image;
  snprintf(to, NAME_MAX_LEN + 1, "%.*s", (int)strcspn(from, ":@"), from);
}

/* How many letters to add, drop or change to get from a to b. */
static int distance(const char *a, const char *b) {
  int row[NAME_MAX_LEN + 1], m = (int)strlen(b);
  for (int j = 0; j <= m; j++) row[j] = j;
  for (int i = 1; a[i - 1]; i++) {
    int diagonal = row[0];
    row[0] = i;
    for (int j = 1; j <= m; j++) {
      int best = diagonal + (a[i - 1] != b[j - 1]);
      diagonal = row[j];
      if (row[j] + 1 < best) best = row[j] + 1;
      if (row[j - 1] + 1 < best) best = row[j - 1] + 1;
      row[j] = best;
    }
  }
  return row[m];
}

/* Whether both names share a word of at least four letters. */
static int shares_word(const char *a, const char *b) {
  while (*a) {
    size_t n = strcspn(a, "-_.");
    for (const char *w = b; n >= 4 && *w;) {
      size_t k = strcspn(w, "-_.");
      if (k == n && !strncasecmp(a, w, n)) return 1;
      w += k + (w[k] != 0);
    }
    a += n + (a[n] != 0);
  }
  return 0;
}

enum { SAME, SAME_ORIGIN, PART, TYPO, WORD, FOREIGN };

/* How close a container is to the wanted name, by its name, compose service, stack and image. */
static int closeness(const JValue *c, const char *wanted) {
  char want[NAME_MAX_LEN + 1], image[NAME_MAX_LEN + 1], have[4][NAME_MAX_LEN + 1];
  image_short(json_str(c, "Image", ""), image);
  plain_name(wanted, want);
  plain_name(first_name(c), have[0]);
  plain_name(json_str(json_get(c, "Labels"), "com.docker.compose.service", ""), have[1]);
  plain_name(project_of(c), have[2]);
  plain_name(image, have[3]);
  size_t n = strlen(want);
  int best = shares_word(wanted, first_name(c)) ? WORD : FOREIGN;
  for (int k = 0; k < 4; k++) {
    size_t m = strlen(have[k]);
    int is = FOREIGN;
    if (!m) continue;
    if (!strcmp(want, have[k])) is = k < 2 ? SAME : SAME_ORIGIN;
    else if ((n >= 3 && strstr(have[k], want)) || (m >= 4 && strstr(want, have[k]))) is = PART;
    else if (n >= 4 && distance(want, have[k]) <= (n >= 8 ? 2 : 1)) is = TYPO;
    if (is < best) best = is;
  }
  return best;
}

/* Adds the containers probably meant by a name Docker does not know, closest first, running ones before stopped ones.
 * A shared word alone counts only when nothing is closer. Nothing when the name does fit, or the list is refused. */
static void suggest(Text *t, Text *d, const char *wanted) {
  int32_t status;
  JValue *list = get_json("/containers/json?all=1", &status);
  if (!list || list->type != J_ARRAY) return;
  int count[FOREIGN + 1] = {0};
  for (JValue *c = list->child; c; c = c->next) {
    if (!strcmp(first_name(c), wanted)) return;
    if (!of_update(c)) count[closeness(c, wanted)]++;
  }
  int close = count[SAME] + count[SAME_ORIGIN] + count[PART] + count[TYPO];
  int from = close ? SAME : WORD, to = close ? TYPO : WORD, total = close ? close : count[WORD], shown = 0;
  jopen(d, "similar", "[");
  for (int rank = from; rank <= to; rank++)
    for (int running = 1; running >= 0; running--)
      for (JValue *c = list->child; c && shown < SIMILAR_MAX; c = c->next) {
        const char *state = json_str(c, "State", "?");
        if ((strcmp(state, "running") == 0) != running || of_update(c) || closeness(c, wanted) != rank) continue;
        add(t, "%s%s (%s)", shown++ ? ", " : " Did you mean: ", first_name(c), state);
        jopen(d, NULL, "{");
        jks(d, "name", first_name(c));
        jks(d, "state", state);
        add(d, "}");
      }
  add(d, "]");
  jkn(d, "similar_total", total);
  if (!shown) add(t, " None is similar either: containers.list with all true names every container.");
  else if (total > shown) add(t, " and %d more?", total - shown);
  else add(t, "?");
}

/* Explains a failed call for one container; when Docker does not know the name, with the ones probably meant. */
static int32_t explain_container(Text *t, int32_t status, const char *wanted) {
  if (status != 404) return explain(t, status, "container");
  Text d = {0};
  add(t, "No container with that name.");
  add(&d, "{");
  jopen(&d, "error", "{");
  jkn(&d, "status", status);
  jks(&d, "message", t->s);
  add(&d, "}");
  suggest(t, &d, wanted);
  add(&d, "}");
  return send_data(t, &d, 1);
}

/* ---- Tools ---- */

static int32_t containers_list(const JValue *input) {
  Text t = {0}, d = {0};
  int32_t status;
  int all = json_true(input, "all");
  JValue *list = get_json(all ? "/containers/json?all=1" : "/containers/json", &status);
  if (!list || list->type != J_ARRAY) return explain(&t, status, "list");
  int count = 0;
  for (JValue *c = list->child; c; c = c->next) count++;
  add(&d, "{");
  jopen(&d, "containers", "[");
  if (!count) add(&t, all ? "No containers." : "No running containers.");
  else add(&t, "%d %s%s:\n", count, count == 1 ? "container" : "containers", all ? "" : " running");
  for (JValue *c = list->child; c; c = c->next) {
    add(&t, "- %s: %s, %s (image %s)\n", first_name(c), json_str(c, "State", "?"),
        json_str(c, "Status", "?"), json_str(c, "Image", "?"));
    char id[13];
    snprintf(id, sizeof id, "%s", json_str(c, "Id", ""));
    jopen(&d, NULL, "{");
    jks(&d, "name", first_name(c));
    jks(&d, "id", *id ? id : NULL);
    jks(&d, "image", json_str(c, "Image", NULL));
    jks(&d, "state", json_str(c, "State", NULL));
    jks(&d, "status", json_str(c, "Status", NULL));
    jks(&d, "project", project_of(c));
    jks(&d, "service", json_str(json_get(c, "Labels"), "com.docker.compose.service", NULL));
    add(&d, "}");
  }
  add(&d, "]}");
  return finish_data(&t, &d);
}

static int32_t containers_inspect(const JValue *input) {
  Text t = {0}, d = {0};
  const char *name = json_str(input, "container", NULL);
  if (!valid_name(name)) {
    add(&t, "Give the name or id of a container.");
    return finish(&t);
  }
  char path[200];
  snprintf(path, sizeof path, "/containers/%s/json", name);
  int32_t status;
  JValue *c = get_json(path, &status);
  if (!c) return explain_container(&t, status, name);
  JValue *state = json_get(c, "State");
  JValue *config = json_get(c, "Config");
  JValue *host = json_get(c, "HostConfig");
  JValue *health = json_get(state, "Health");
  const char *n = json_str(c, "Name", "?");
  if (n[0] == '/') n++;
  const char *finished = when(json_str(state, "FinishedAt", NULL));
  const char *error = json_str(state, "Error", "");
  add(&t, "Container %s\n", n);
  add(&t, "Image: %s\n", json_str(config, "Image", "?"));
  add(&t, "State: %s", json_str(state, "Status", "?"));
  if (json_true(state, "Restarting")) add(&t, " (restarting)");
  add(&t, "\n");
  if (health) add(&t, "Health: %s\n", json_str(health, "Status", "?"));
  add(&t, "Started: %s\n", json_str(state, "StartedAt", "?"));
  if (finished) add(&t, "Finished: %s\n", finished);
  add(&t, "Exit code: %.0f\n", json_num(state, "ExitCode", 0));
  if (*error) add(&t, "Error: %s\n", error);
  add(&t, "Restarts: %.0f\n", json_num(c, "RestartCount", 0));
  add(&t, "Restart policy: %s\n", json_str(json_get(host, "RestartPolicy"), "Name", "?"));
  add(&t, "Network mode: %s\n", json_str(host, "NetworkMode", "?"));
  add(&d, "{");
  jopen(&d, "container", "{");
  jks(&d, "name", n);
  jks(&d, "image", json_str(config, "Image", NULL));
  jks(&d, "state", json_str(state, "Status", NULL));
  jkb(&d, "restarting", json_true(state, "Restarting"));
  jks(&d, "health", health ? json_str(health, "Status", NULL) : NULL);
  jks(&d, "started", when(json_str(state, "StartedAt", NULL)));
  jks(&d, "finished", finished);
  jkn(&d, "exit_code", json_num(state, "ExitCode", 0));
  jks(&d, "error", *error ? error : NULL);
  jkn(&d, "restarts", json_num(c, "RestartCount", 0));
  jks(&d, "restart_policy", json_str(json_get(host, "RestartPolicy"), "Name", NULL));
  jks(&d, "network_mode", json_str(host, "NetworkMode", NULL));
  JValue *labels = json_get(config, "Labels");
  jks(&d, "project", json_str(labels, "com.docker.compose.project", NULL));
  jks(&d, "service", json_str(labels, "com.docker.compose.service", NULL));
  jopen(&d, "networks", "[");
  JValue *nets = json_get(json_get(c, "NetworkSettings"), "Networks");
  for (JValue *x = nets && nets->type == J_OBJECT ? nets->child : NULL; x; x = x->next) {
    const char *ip = json_str(x, "IPAddress", ""), *ip6 = json_str(x, "GlobalIPv6Address", "");
    add(&t, "Network %s: %s%s%s\n", x->key ? x->key : "?", *ip ? ip : "no IPv4 address", *ip6 ? ", " : "", ip6);
    jopen(&d, NULL, "{");
    jks(&d, "name", x->key ? x->key : "");
    jks(&d, "ip", *ip ? ip : NULL);
    jks(&d, "ip6", *ip6 ? ip6 : NULL);
    add(&d, "}");
  }
  add(&d, "]");
  /* "8043/tcp": [{"HostIp":"0.0.0.0","HostPort":"8043"}], or null when the port is not published. */
  jopen(&d, "ports", "[");
  JValue *pm = json_get(json_get(c, "NetworkSettings"), "Ports");
  for (JValue *x = pm && pm->type == J_OBJECT ? pm->child : NULL; x; x = x->next) {
    const char *key = x->key ? x->key : "?";
    const char *slash = strchr(key, '/');
    add(&t, "Port %s: ", key);
    jopen(&d, NULL, "{");
    jkn(&d, "port", atof(key));
    jks(&d, "protocol", slash ? slash + 1 : "tcp");
    jopen(&d, "published", "[");
    if (x->type != J_ARRAY || !x->child) add(&t, "not published\n");
    else {
      int any = 0;
      for (JValue *b = x->child; b; b = b->next) {
        const char *hip = json_str(b, "HostIp", "");
        add(&t, "%s%s%s%s:%s", any ? ", " : "published on ", strchr(hip, ':') ? "[" : "", *hip ? hip : "0.0.0.0",
            strchr(hip, ':') ? "]" : "", json_str(b, "HostPort", "?"));
        any = 1;
        jopen(&d, NULL, "{");
        jks(&d, "host", *hip ? hip : "0.0.0.0");
        jkn(&d, "port", atof(json_str(b, "HostPort", "0")));
        add(&d, "}");
      }
      add(&t, "\n");
    }
    add(&d, "]}");
  }
  add(&d, "]}}");
  /* Environment variables and labels are left out on purpose: they often hold secrets. */
  return finish_data(&t, &d);
}

static int32_t containers_logs(const JValue *input) {
  Text t = {0};
  const char *name = json_str(input, "container", NULL);
  if (!valid_name(name)) {
    add(&t, "Give the name or id of a container.");
    return finish(&t);
  }
  int lines = (int)json_num(input, "lines", 100);
  if (lines < 1) lines = 1;
  if (lines > 500) lines = 500;
  char path[256];
  snprintf(path, sizeof path, "/containers/%s/logs?stdout=1&stderr=1&tail=%d", name, lines);
  int32_t status = get(path);
  if (status != 200) return explain_container(&t, status, name);
  if (!body_len) {
    add(&t, "No log lines.");
    return finish(&t);
  }
  /* Without a TTY Docker sends frames: 1 byte stream, 3 zero bytes, 4 bytes length (big endian), data. */
  int framed = body_len >= 8 && (body[0] == 0 || body[0] == 1 || body[0] == 2) && body[1] == 0 &&
               body[2] == 0 && body[3] == 0;
  if (!framed) {
    add(&t, "%s", body);
    return finish(&t);
  }
  size_t pos = 0;
  while (pos + 8 <= body_len) {
    uint32_t n = ((uint32_t)(unsigned char)body[pos + 4] << 24) |
                 ((uint32_t)(unsigned char)body[pos + 5] << 16) |
                 ((uint32_t)(unsigned char)body[pos + 6] << 8) | (uint32_t)(unsigned char)body[pos + 7];
    pos += 8;
    if (pos + n > body_len) n = (uint32_t)(body_len - pos);
    add(&t, "%.*s", (int)n, body + pos);
    pos += n;
  }
  return finish(&t);
}

/* ---- Images ---- */

static const char *image_id(const JValue *i) {
  const char *id = json_str(i, "Id", "");
  return strncmp(id, "sha256:", 7) ? id : id + 7;
}

/* Whether a container uses this image, running or stopped: by the image's id, else (an older proxy) by its name. */
static int uses(const JValue *c, const JValue *image) {
  const char *id = json_str(c, "ImageID", NULL);
  if (id) return !strcmp(id, json_str(image, "Id", ""));
  const char *name = json_str(c, "Image", "");
  JValue *tags = json_get(image, "RepoTags");
  for (JValue *t = tags && tags->type == J_ARRAY ? tags->child : NULL; t; t = t->next) {
    if (t->type != J_STRING) continue;
    size_t n = strlen(name);
    if (!strcmp(t->string, name) || (!strncmp(t->string, name, n) && !strcmp(t->string + n, ":latest"))) return 1;
  }
  return 0;
}

static int in_use(const JValue *containers, const JValue *image) {
  for (const JValue *c = containers->child; c; c = c->next)
    if (uses(c, image)) return 1;
  return 0;
}

/* Docker removes an image with several tags by its id only when forced, and nothing here is ever forced. */
static int tag_count(const JValue *i) {
  int n = 0;
  JValue *tags = json_get(i, "RepoTags");
  for (JValue *x = tags && tags->type == J_ARRAY ? tags->child : NULL; x; x = x->next) n += x->type == J_STRING;
  return n;
}

/* The tags of an image; 0 when it has none. */
static int image_tags(Text *t, const JValue *i) {
  JValue *tags = json_get(i, "RepoTags");
  int any = 0;
  for (JValue *x = tags && tags->type == J_ARRAY ? tags->child : NULL; x; x = x->next)
    if (x->type == J_STRING && strcmp(x->string, "<none>:<none>")) add(t, "%s%s", any++ ? ", " : "", x->string);
  return any;
}

/* The repository an image came from, which its digest still names without a tag; 0 when it came from none. */
static int image_repository(Text *t, const char *before, const JValue *i) {
  JValue *digests = json_get(i, "RepoDigests");
  JValue *first = digests && digests->type == J_ARRAY ? digests->child : NULL;
  const char *at = first && first->type == J_STRING ? strchr(first->string, '@') : NULL;
  if (!at || !strncmp(first->string, "<none>", 6)) return 0;
  add(t, "%s%.*s", before, (int)(at - first->string), first->string);
  return 1;
}

/* The tags of an image; without one "<none>" and its repository. */
static void image_name(Text *t, const JValue *i) {
  if (image_tags(t, i)) return;
  add(t, "<none>");
  image_repository(t, " from ", i);
}

/* "postgres:17, id 0123456789ab, 450.0 MB, created 2025-12-06" */
static void image_line(Text *t, const JValue *i) {
  image_name(t, i);
  if (*image_id(i)) add(t, ", id %.12s", image_id(i));
  add(t, ", ");
  size_text(t, json_num(i, "Size", 0));
  add(t, ", created ");
  date_text(t, json_num(i, "Created", 0));
}

/* The members of an image as data; the object stays open. */
static void image_data(Text *d, const JValue *i) {
  jopen(d, NULL, "{");
  jks(d, "id", *image_id(i) ? image_id(i) : NULL);
  jopen(d, "tags", "[");
  JValue *tags = json_get(i, "RepoTags");
  for (JValue *x = tags && tags->type == J_ARRAY ? tags->child : NULL; x; x = x->next)
    if (x->type == J_STRING) jel(d, x->string);
  add(d, "]");
  jkn(d, "size_bytes", json_num(i, "Size", 0));
  jkey(d, "created");
  iso_time(d, json_num(i, "Created", 0));
}

/* The names of the containers that use an image, as text and as data. */
static void image_users(Text *t, Text *d, const JValue *containers, const JValue *image) {
  int any = 0;
  if (d) jopen(d, "used_by", "[");
  for (const JValue *c = containers->child; c; c = c->next) {
    if (!uses(c, image)) continue;
    add(t, "%s%s", any++ ? ", " : "used by ", first_name(c));
    if (d) jel(d, first_name(c));
  }
  if (d) add(d, "]");
  if (!any) add(t, "unused");
}

/* All images and all containers; NULL with the status when Docker does not answer. */
static JValue *images_and_containers(JValue **containers, int32_t *status) {
  *containers = get_json("/containers/json?all=1", status);
  if (!*containers || (*containers)->type != J_ARRAY) return NULL;
  JValue *images = get_json("/images/json", status);
  return images && images->type == J_ARRAY ? images : NULL;
}

static int32_t images_list(const JValue *input) {
  Text t = {0}, d = {0};
  int32_t status;
  JValue *containers;
  JValue *list = images_and_containers(&containers, &status);
  if (!list) return explain(&t, status, "list");
  int only_unused = json_true(input, "unused");
  int count = 0, unused = 0;
  double total = 0, unused_total = 0;
  for (JValue *i = list->child; i; i = i->next) {
    count++;
    total += json_num(i, "Size", 0);
    if (in_use(containers, i)) continue;
    unused++;
    unused_total += json_num(i, "Size", 0);
  }
  add(&t, "%d %s, ", count, count == 1 ? "image" : "images");
  size_text(&t, total);
  add(&t, " together; %d unused by any container, ", unused);
  size_text(&t, unused_total);
  add(&t, " (less on disk: images share layers):\n");
  add(&d, "{");
  jkn(&d, "size_bytes", total);
  jkn(&d, "unused", unused);
  jkn(&d, "unused_size_bytes", unused_total);
  jopen(&d, "images", "[");
  for (JValue *i = list->child; i; i = i->next) {
    if (only_unused && in_use(containers, i)) continue;
    add(&t, "- ");
    image_line(&t, i);
    add(&t, ", ");
    image_data(&d, i);
    image_users(&t, &d, containers, i);
    add(&t, "\n");
    add(&d, "}");
  }
  add(&d, "]}");
  return finish_data(&t, &d);
}

/* At most this many images in one call, and no new one after this many seconds: a call may take 120 s. */
#define REMOVE_MAX 100
#define REMOVE_SECONDS 60

/* An id as images.list names it: 12 to 64 hex digits, with or without "sha256:". Returns the digits, or NULL. */
static const char *hex_id(const char *s) {
  if (!strncmp(s, "sha256:", 7)) s += 7;
  size_t n = strspn(s, "0123456789abcdef");
  return s[n] || n < 12 || n > 64 ? NULL : s;
}

/* What CustosHome or Docker said about a refused request. */
static const char *message_of_body(void) {
  JValue *answer = json_parse(body, body_len);
  return answer ? json_str(answer, "message", "") : "";
}

/* Removes the images named by id, never one a container uses and never forced. A preview says what would go. */
static int32_t images_remove(const JValue *input, int preview) {
  Text t = {0}, d = {0}, gone = {0}, kept = {0}, kept_data = {0};
  JValue *ids = json_get(input, "images");
  int wanted = 0;
  for (JValue *x = ids && ids->type == J_ARRAY ? ids->child : NULL; x; x = x->next) {
    wanted++;
    if (x->type != J_STRING || !hex_id(x->string)) wanted = REMOVE_MAX + 1;
    if (wanted > REMOVE_MAX) break;
  }
  if (!wanted || wanted > REMOVE_MAX) {
    add(&t, "Give 1 to %d ids of images, as images.list names them.", REMOVE_MAX);
    add(&d, "{}");
    return send_data(&t, &d, 1);
  }
  int32_t status;
  JValue *containers;
  JValue *list = images_and_containers(&containers, &status);
  if (!list) return explain(&t, status, "list");
  time_t start = time(NULL);
  int count = 0, left = 0;
  double total = 0;
  const JValue *seen[REMOVE_MAX];
  add(&d, "{");
  jopen(&d, preview ? "would_remove" : "removed", "[");
  for (JValue *x = ids->child; x; x = x->next) {
    const char *id = hex_id(x->string);
    JValue *image = NULL;
    int matches = 0, twice = 0;
    for (JValue *i = list->child; i; i = i->next)
      if (!strncmp(image_id(i), id, strlen(id))) {
        image = i;
        matches++;
      }
    for (int k = 0; matches == 1 && k < count; k++) twice |= seen[k] == image;
    if (twice) continue;
    Text why = {0};
    if (!matches) add(&why, "no image with this id");
    else if (matches > 1) add(&why, "more than one image starts with this id");
    else if (strlen(image_id(image)) != 64) add(&why, "Docker names no full id for it");
    else if (in_use(containers, image)) image_users(&why, NULL, containers, image);
    else if (tag_count(image) > 1) add(&why, "has several tags; Docker removes it only when forced");
    else if (!preview) {
      if (time(NULL) - start >= REMOVE_SECONDS) {
        left++;
        add(&why, "not reached in this call");
      } else {
        char path[100];
        snprintf(path, sizeof path, "/images/sha256:%s", image_id(image));
        status = ask("DELETE", path);
        if (status == 404) add(&why, "already gone");
        else if (status != 200) {
          const char *said = status > 0 ? message_of_body() : "Docker did not answer";
          add(&why, "%s", *said ? said : "Docker refused");
        }
      }
    }
    if (why.len) {
      add(&kept, "- ");
      if (matches == 1) image_line(&kept, image);
      else add(&kept, "%.12s", id);
      add(&kept, ": %s\n", why.s);
      jopen(&kept_data, NULL, "{");
      jks(&kept_data, "id", matches == 1 ? image_id(image) : id);
      jks(&kept_data, "reason", why.s);
      add(&kept_data, "}");
      continue;
    }
    seen[count++] = image;
    total += json_num(image, "Size", 0);
    add(&gone, "- ");
    image_line(&gone, image);
    add(&gone, "\n");
    image_data(&d, image);
    add(&d, "}");
  }
  add(&d, "],\"kept\":[%s]", kept_data.len ? kept_data.s : "");
  jkn(&d, "size_bytes", total);
  add(&d, "}");
  if (count) {
    add(&t, preview ? "Would remove %d %s for good, up to " : "Removed %d %s, up to ", count,
        count == 1 ? "image" : "images");
    size_text(&t, total);
    add(&t, " (less on disk: images share layers):\n%s", gone.s);
    if (preview)
      add(&t, "An image with a tag can usually be pulled again. One built here, or an old version without a tag, may "
              "not come back.\n");
  } else add(&t, preview ? "Nothing would be removed.\n" : "Nothing was removed.\n");
  if (kept.len) add(&t, preview ? "Would stay:\n%s" : "Not removed:\n%s", kept.s);
  if (left) add(&t, "The time for one call is over: call again with the %d not reached.\n", left);
  return send_data(&t, &d, !count);
}

/* ---- Updating a container: steps CustosHome offers at /custoshome (docs/deploy.md there) ---- */

/* A tag as Docker allows it. */
static int valid_tag(const char *s) {
  size_t n = strlen(s);
  if (n == 0 || n > 128 || *s == '.' || *s == '-') return 0;
  for (; *s; s++)
    if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || strchr("_.-", *s)))
      return 0;
  return 1;
}

/* The first twelve digits of an image id. */
static void add_id(Text *t, const char *id) {
  if (id) add(t, " (%.12s)", strncmp(id, "sha256:", 7) ? id : id + 7);
}

/* Takes one step for a container, or with preview only says what it would do. */
static int32_t update_step(const JValue *input, const char *step, int preview) {
  Text t = {0}, d = {0};
  const char *container = json_str(input, "container", ""), *tag = json_str(input, "tag", NULL);
  if (!valid_name(container) || (tag && !valid_tag(tag))) {
    add(&t, "That is not a valid container name or tag.");
    add(&d, "{}");
    return send_data(&t, &d, 1);
  }
  char path[340];
  snprintf(path, sizeof path, "/custoshome/containers/%s/%s%s%s", container, step, tag ? "?tag=" : "", tag ? tag : "");
  int32_t status = ask(preview ? "GET" : "POST", path);
  JValue *plan = status > 0 ? json_parse(body, body_len) : NULL;
  const char *name = json_str(plan, "container", NULL);
  if ((status != 200 && status != 202) || !name) {
    const char *said = json_str(plan, "message", "");
    if (status < 0) add(&t, "Docker cannot be reached.");
    else if (status == 403 && (strstr(said, "only GET") || strstr(said, "reading list")))
      add(&t, "This CustosHome cannot update containers yet: update CustosHome first.");
    else if (*said) add(&t, "%s", said);
    else add(&t, "Only Docker behind CustosHome's own socket can update containers (%d).", (int)status);
    add(&t, " Nothing was changed.");
    add(&d, "{");
    if (status == 404) suggest(&t, &d, container);
    add(&d, "}");
    return send_data(&t, &d, 1);
  }
  const char *from = json_str(plan, "image", "?"), *to = json_str(plan, "to", "?");
  const char *kept = json_str(plan, "kept", "?");
  if (!strcmp(step, "pull")) {
    add(&t, preview ? "Would pull the image %s" : "Pulling the image %s", to);
    add(&t, " for %s, which runs %s", name, from);
    add_id(&t, json_str(plan, "image_id", NULL));
    add(&t, ". The container keeps running as it is.\n");
  } else if (!strcmp(step, "replace")) {
    add(&t, preview ? "Would move %s from %s" : "Moving %s from %s", name, from);
    add_id(&t, json_str(plan, "image_id", NULL));
    add(&t, " to %s", to);
    add_id(&t, json_str(plan, "to_id", NULL));
    add(&t, ". It is away for a moment. All other settings and the volumes stay. The old container is kept, stopped, "
            "as %s.\n", kept);
    if (preview)
      add(&t, "If the new version changes its data, the old one may no longer read them: back up first.\n");
  } else if (!strcmp(step, "restore")) {
    add(&t, preview ? "Would bring back the old container of %s" : "Bringing back the old container of %s", name);
    add(&t, ": from %s to %s. The new container is removed. Data the new version changed stay changed.\n", from, to);
  } else {
    add(&t, preview ? "Would remove %s, the old container of %s" : "Removing %s, the old container of %s", kept, name);
    add(&t, " with %s. After that there is no way back. Its volumes and its image stay.\n", to);
  }
  if (!preview) add(&t, "This runs in the background: updates.list says when job %.0f is done.\n", json_num(plan, "job", 0));
  add(&d, "{");
  jks(&d, "container", name);
  jks(&d, "image", from);
  jks(&d, "to", to);
  jks(&d, "kept", json_str(plan, "kept", NULL));
  if (!preview) jkn(&d, "job", json_num(plan, "job", 0));
  add(&d, "}");
  return finish_data(&t, &d);
}

static int32_t updates_list(void) {
  Text t = {0}, d = {0};
  int32_t status;
  JValue *all = get_json("/custoshome/updates", &status);
  JValue *jobs = json_get(all, "jobs"), *kept = json_get(all, "kept");
  if (!jobs || jobs->type != J_ARRAY || !kept || kept->type != J_ARRAY) {
    add(&t, status < 0 ? "Docker cannot be reached."
                       : "Only a newer CustosHome with the Docker socket mounted can update containers.");
    add(&d, "{}");
    return send_data(&t, &d, 1);
  }
  add(&d, "{");
  jopen(&d, "jobs", "[");
  if (!jobs->child) add(&t, "No step was taken since CustosHome started.\n");
  for (JValue *j = jobs->child; j; j = j->next) {
    add(&t, "- job %.0f, %s %s: %s, %s\n", json_num(j, "id", 0), json_str(j, "step", "?"), json_str(j, "container", "?"),
        json_str(j, "state", "?"), json_str(j, "says", ""));
    jopen(&d, NULL, "{");
    jkn(&d, "id", json_num(j, "id", 0));
    static const char *const keys[] = {"step", "container", "image", "state", "says", "started", "ended"};
    for (size_t k = 0; k < sizeof keys / sizeof *keys; k++) jks(&d, keys[k], json_str(j, keys[k], NULL));
    add(&d, "}");
  }
  add(&d, "]");
  jopen(&d, "kept", "[");
  if (kept->child) add(&t, "Old containers that are kept:\n");
  for (JValue *k = kept->child; k; k = k->next) {
    add(&t, "- %s with %s, for %s, which now has %s: %s\n", json_str(k, "kept", "?"), json_str(k, "kept_image", "?"),
        json_str(k, "container", "?"), json_str(k, "image", "?"), json_str(k, "status", "?"));
    jopen(&d, NULL, "{");
    static const char *const keys[] = {"container", "image", "state", "status", "kept", "kept_image"};
    for (size_t i = 0; i < sizeof keys / sizeof *keys; i++) jks(&d, keys[i], json_str(k, keys[i], NULL));
    add(&d, "}");
  }
  add(&d, "]}");
  return finish_data(&t, &d);
}

static int32_t system_info(void) {
  Text t = {0}, d = {0};
  int32_t status;
  JValue *info = get_json("/info", &status);
  if (!info) return explain(&t, status, "answer");
  add(&t, "Docker %s on %s (%s)\n", json_str(info, "ServerVersion", "?"),
      json_str(info, "OperatingSystem", "?"), json_str(info, "Architecture", "?"));
  add(&t, "Containers: %.0f (%.0f running, %.0f paused, %.0f stopped)\n",
      json_num(info, "Containers", 0), json_num(info, "ContainersRunning", 0),
      json_num(info, "ContainersPaused", 0), json_num(info, "ContainersStopped", 0));
  add(&t, "Images: %.0f\n", json_num(info, "Images", 0));
  add(&t, "CPUs: %.0f, memory: ", json_num(info, "NCPU", 0));
  size_text(&t, json_num(info, "MemTotal", 0));
  add(&t, "\n");
  add(&d, "{");
  jks(&d, "version", json_str(info, "ServerVersion", NULL));
  jks(&d, "os", json_str(info, "OperatingSystem", NULL));
  jks(&d, "architecture", json_str(info, "Architecture", NULL));
  jopen(&d, "containers", "{");
  jkn(&d, "total", json_num(info, "Containers", 0));
  jkn(&d, "running", json_num(info, "ContainersRunning", 0));
  jkn(&d, "paused", json_num(info, "ContainersPaused", 0));
  jkn(&d, "stopped", json_num(info, "ContainersStopped", 0));
  add(&d, "}");
  jkn(&d, "images", json_num(info, "Images", 0));
  jkn(&d, "cpus", json_num(info, "NCPU", 0));
  jkn(&d, "memory_bytes", json_num(info, "MemTotal", 0));
  add(&d, "}");
  return finish_data(&t, &d);
}

/* Memory in use as `docker stats` counts it: without the page cache. */
static double memory_used(const JValue *mem) {
  JValue *stats = json_get(mem, "stats");
  double used = json_num(mem, "usage", 0);
  double cache = json_num(stats, "inactive_file", json_num(stats, "total_inactive_file", json_num(stats, "cache", 0)));
  return used > cache ? used - cache : used;
}

static int32_t container_stats(Text *t, Text *d, const char *name, int with_cpu) {
  char path[220];
  snprintf(path, sizeof path, "/containers/%s/stats?stream=false%s", name, with_cpu ? "" : "&one-shot=true");
  int32_t status;
  JValue *s = get_json(path, &status);
  if (!s) return status;
  JValue *mem = json_get(s, "memory_stats");
  double used = memory_used(mem), limit = json_num(mem, "limit", 0);
  add(t, "- %s: memory ", name);
  size_text(t, used);
  if (limit > 0) add(t, " (%.1f%% of the limit)", used * 100 / limit);
  jopen(d, NULL, "{");
  jks(d, "name", name);
  jopen(d, "memory", "{");
  jkn(d, "used_bytes", used);
  if (limit > 0) jkn(d, "limit_bytes", limit);
  else jks(d, "limit_bytes", NULL);
  add(d, "}");
  if (with_cpu) {
    JValue *cpu = json_get(s, "cpu_stats"), *pre = json_get(s, "precpu_stats");
    double dt = json_num(json_get(cpu, "cpu_usage"), "total_usage", 0) -
                json_num(json_get(pre, "cpu_usage"), "total_usage", 0);
    double sys = json_num(cpu, "system_cpu_usage", 0) - json_num(pre, "system_cpu_usage", 0);
    double cpus = json_num(cpu, "online_cpus", 1);
    jkey(d, "cpu_percent");
    if (sys > 0 && dt >= 0) {
      add(t, ", CPU %.1f%%", dt / sys * cpus * 100);
      add(d, "%.1f", dt / sys * cpus * 100);
    } else add(d, "null");
    double rx = 0, tx = 0;
    JValue *nets = json_get(s, "networks");
    for (JValue *n = nets ? nets->child : NULL; n; n = n->next) {
      rx += json_num(n, "rx_bytes", 0);
      tx += json_num(n, "tx_bytes", 0);
    }
    add(t, ", network in ");
    size_text(t, rx);
    add(t, " out ");
    size_text(t, tx);
    add(t, ", processes %.0f", json_num(json_get(s, "pids_stats"), "current", 0));
    jopen(d, "network", "{");
    jkn(d, "in_bytes", rx);
    jkn(d, "out_bytes", tx);
    add(d, "}");
    jkn(d, "processes", json_num(json_get(s, "pids_stats"), "current", 0));
  }
  add(d, "}");
  add(t, "\n");
  return 200;
}

/* At most this many containers get their memory read in one call. */
#define STATS_MAX 30

static int32_t containers_stats(const JValue *input) {
  Text t = {0}, d = {0};
  const char *name = json_str(input, "container", NULL);
  add(&d, "{");
  jopen(&d, "containers", "[");
  if (name) {
    if (!valid_name(name)) {
      add(&t, "Give the name or id of a container.");
      return finish(&t);
    }
    int32_t status = container_stats(&t, &d, name, 1);
    if (status != 200) return explain_container(&t, status, name);
    add(&d, "]}");
    return finish_data(&t, &d);
  }
  int32_t status;
  JValue *list = get_json("/containers/json", &status);
  if (!list || list->type != J_ARRAY) return explain(&t, status, "list");
  int count = 0;
  for (JValue *c = list->child; c; c = c->next) count++;
  if (!count) add(&t, "No running containers.");
  else
    add(&t, "Memory of %d running %s (CPU only for one container at a time):\n", count,
        count == 1 ? "container" : "containers");
  int done = 0;
  for (JValue *c = list->child; c && done < STATS_MAX; c = c->next, done++) {
    const char *n = first_name(c);
    if (!valid_name(n) || container_stats(&t, &d, n, 0) != 200) {
      add(&t, "- %s: no figures\n", n);
      jopen(&d, NULL, "{");
      jks(&d, "name", n);
      jks(&d, "memory", NULL);
      add(&d, "}");
    }
  }
  if (count > STATS_MAX) add(&t, "… and %d more; ask for one container by name.\n", count - STATS_MAX);
  add(&d, "]");
  jkn(&d, "total", count);
  jkb(&d, "truncated", count > STATS_MAX);
  add(&d, "}");
  return finish_data(&t, &d);
}

/* The compose files of a stack as compose names them in the label (paths on the Docker host, joined by commas). */
static void config_files(Text *t, Text *d, const JValue *labels) {
  const char *files = json_str(labels, "com.docker.compose.project.config_files", "");
  const char *dir = json_str(labels, "com.docker.compose.project.working_dir", "");
  if (t) {
    if (*files) add(t, "  compose file: %s\n", files);
    else add(t, "  compose file: unknown (no label com.docker.compose.project.config_files)\n");
  }
  jopen(d, "compose_files", "[");
  for (const char *p = files; *p;) {
    const char *comma = strchr(p, ',');
    size_t n = comma ? (size_t)(comma - p) : strlen(p);
    char *one = malloc(n + 1);
    if (!one) break;
    memcpy(one, p, n);
    one[n] = 0;
    if (n) jel(d, one);
    p += n + (comma ? 1 : 0);
  }
  add(d, "]");
  jks(d, "working_dir", *dir ? dir : NULL);
}

static int32_t projects_list(void) {
  Text t = {0}, d = {0};
  int32_t status;
  JValue *list = get_json("/containers/json?all=1", &status);
  if (!list || list->type != J_ARRAY) return explain(&t, status, "list");
  /* Projects in the order they first appear; a container without one counts as "no stack". */
  const char *names[64];
  int projects = 0;
  for (JValue *c = list->child; c; c = c->next) {
    const char *p = project_of(c);
    if (!p) continue;
    int known = 0;
    for (int i = 0; i < projects; i++) known |= !strcmp(names[i], p);
    if (!known && projects < 64) names[projects++] = p;
  }
  add(&d, "{");
  jopen(&d, "projects", "[");
  if (!projects) add(&t, "No compose stacks: no container carries the label com.docker.compose.project.");
  else add(&t, "%d compose %s:\n", projects, projects == 1 ? "stack" : "stacks");
  for (int i = 0; i < projects; i++) {
    int total = 0, running = 0;
    const JValue *labels = NULL;
    for (JValue *c = list->child; c; c = c->next) {
      const char *p = project_of(c);
      if (!p || strcmp(p, names[i])) continue;
      if (!labels) labels = json_get(c, "Labels");
      total++;
      running += !strcmp(json_str(c, "State", ""), "running");
    }
    add(&t, "- %s: %d of %d running%s\n", names[i], running, total, running < total ? ", not complete" : "");
    jopen(&d, NULL, "{");
    jks(&d, "name", names[i]);
    jkn(&d, "running", running);
    jkn(&d, "total", total);
    jkb(&d, "complete", running == total);
    config_files(&t, &d, labels);
    jopen(&d, "containers", "[");
    for (JValue *c = list->child; c; c = c->next) {
      const char *p = project_of(c);
      if (!p || strcmp(p, names[i])) continue;
      const char *service = json_str(json_get(c, "Labels"), "com.docker.compose.service", NULL);
      add(&t, "  - %s (%s): %s, %s\n", service ? service : "?", first_name(c), json_str(c, "State", "?"),
          json_str(c, "Status", "?"));
      jopen(&d, NULL, "{");
      jks(&d, "service", service);
      jks(&d, "name", first_name(c));
      jks(&d, "image", json_str(c, "Image", NULL));
      jks(&d, "state", json_str(c, "State", NULL));
      jks(&d, "status", json_str(c, "Status", NULL));
      jkb(&d, "running", !strcmp(json_str(c, "State", ""), "running"));
      add(&d, "}");
    }
    add(&d, "]}");
  }
  add(&d, "]");
  int alone = 0;
  for (JValue *c = list->child; c; c = c->next) alone += !project_of(c);
  if (alone) add(&t, "%d %s without a stack.\n", alone, alone == 1 ? "container" : "containers");
  jkn(&d, "without_project", alone);
  add(&d, "}");
  return finish_data(&t, &d);
}

/* A compose project name as compose allows it; nothing else is compared. */
static int valid_project(const char *s) {
  size_t n = s ? strlen(s) : 0;
  if (n == 0 || n > 128) return 0;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    int ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (i > 0 && (c == '_' || c == '-'));
    if (!ok) return 0;
  }
  return 1;
}

/* A YAML scalar in double quotes. */
static void add_yaml(Text *t, const char *s) { add_json(t, s); }

/* At most this many containers of one stack are inspected. */
#define COMPOSE_MAX 30

/* Variables nearly every image sets itself; CustosHome's reading list has no image inspect to tell them apart. */
static int own_env(const char *entry) {
  static const char *const base[] = {"PATH", "HOME", "HOSTNAME", "LANG", "LANGUAGE", "LC_ALL", "TERM", "container"};
  size_t n = strcspn(entry, "=");
  for (size_t i = 0; i < sizeof base / sizeof *base; i++)
    if (strlen(base[i]) == n && !strncmp(base[i], entry, n)) return 0;
  return 1;
}

/* The service of one container in compose form; values of environment variables never. */
static void compose_service(Text *t, Text *d, const JValue *summary, const JValue *c) {
  JValue *config = json_get(c, "Config"), *host = json_get(c, "HostConfig");
  JValue *labels = json_get(summary, "Labels");
  const char *service = json_str(labels, "com.docker.compose.service", first_name(summary));
  const char *name = first_name(summary);
  const char *image = json_str(config, "Image", json_str(summary, "Image", "?"));
  const char *restart = json_str(json_get(host, "RestartPolicy"), "Name", "");
  const char *mode = json_str(host, "NetworkMode", "");
  int own_mode = !strcmp(mode, "host") || !strcmp(mode, "none") || !strncmp(mode, "container:", 10) ||
                 !strncmp(mode, "service:", 8);
  add(t, "  %s:\n", service);
  add(t, "    # %s: %s\n", json_str(summary, "State", "?"), json_str(summary, "Status", "?"));
  add(t, "    image: ");
  add_yaml(t, image);
  add(t, "\n    container_name: ");
  add_yaml(t, name);
  add(t, "\n");
  if (*restart && strcmp(restart, "no")) add(t, "    restart: %s\n", restart);
  jopen(d, NULL, "{");
  jks(d, "service", service);
  jks(d, "name", name);
  jks(d, "image", image);
  jks(d, "state", json_str(summary, "State", NULL));
  jks(d, "status", json_str(summary, "Status", NULL));
  jkb(d, "running", !strcmp(json_str(summary, "State", ""), "running"));
  jks(d, "restart", *restart ? restart : NULL);
  /* "db:service_started:false,cache:service_healthy:true" */
  const char *deps = json_str(labels, "com.docker.compose.depends_on", "");
  jopen(d, "depends_on", "[");
  if (*deps) add(t, "    depends_on:\n");
  for (const char *p = deps; *p;) {
    const char *comma = strchr(p, ',');
    size_t n = comma ? (size_t)(comma - p) : strlen(p);
    const char *colon = memchr(p, ':', n);
    size_t k = colon ? (size_t)(colon - p) : n;
    char *dep = malloc(k + 1);
    if (!dep) break;
    memcpy(dep, p, k);
    dep[k] = 0;
    if (k) {
      add(t, "      - ");
      add_yaml(t, dep);
      add(t, "\n");
      jel(d, dep);
    }
    p += n + (comma ? 1 : 0);
  }
  add(d, "]");
  jks(d, "network_mode", own_mode ? mode : NULL);
  jopen(d, "networks", "[");
  if (own_mode) add(t, "    network_mode: \"%s\"\n", mode);
  else {
    JValue *nets = json_get(json_get(c, "NetworkSettings"), "Networks");
    int any = 0;
    for (JValue *x = nets && nets->type == J_OBJECT ? nets->child : NULL; x; x = x->next) {
      if (!x->key) continue;
      add(t, any ? "      - " : "    networks:\n      - ");
      add_yaml(t, x->key);
      add(t, "\n");
      jel(d, x->key);
      any = 1;
    }
  }
  add(d, "]");
  /* "5432/tcp": [{"HostIp":"","HostPort":"15432"}]: what compose asked for, also for a stopped container. */
  jopen(d, "ports", "[");
  JValue *pb = json_get(host, "PortBindings");
  int any = 0;
  for (JValue *x = pb && pb->type == J_OBJECT ? pb->child : NULL; x; x = x->next) {
    const char *key = x->key ? x->key : "";
    const char *slash = strchr(key, '/');
    const char *proto = slash ? slash + 1 : "tcp";
    for (JValue *b = x->type == J_ARRAY ? x->child : NULL; b; b = b->next) {
      const char *hip = json_str(b, "HostIp", ""), *hport = json_str(b, "HostPort", "");
      add(t, any ? "      - \"" : "    ports:\n      - \"");
      if (*hip) add(t, strchr(hip, ':') ? "[%s]:" : "%s:", hip);
      if (*hport) add(t, "%s:", hport);
      add(t, "%.0f%s%s\"\n", atof(key), strcmp(proto, "tcp") ? "/" : "", strcmp(proto, "tcp") ? proto : "");
      any = 1;
      jopen(d, NULL, "{");
      jks(d, "host", *hip ? hip : NULL);
      if (*hport) jkn(d, "published", atof(hport));
      else jks(d, "published", NULL);
      jkn(d, "target", atof(key));
      jks(d, "protocol", proto);
      add(d, "}");
    }
  }
  add(d, "]");
  jopen(d, "volumes", "[");
  JValue *mounts = json_get(c, "Mounts");
  any = 0;
  for (JValue *m = mounts && mounts->type == J_ARRAY ? mounts->child : NULL; m; m = m->next) {
    const char *type = json_str(m, "Type", "");
    const char *source = !strcmp(type, "volume") ? json_str(m, "Name", "") : json_str(m, "Source", "");
    const char *target = json_str(m, "Destination", "");
    int ro = json_get(m, "RW") && !json_true(m, "RW");
    add(t, any ? "      - \"" : "    volumes:\n      - \"");
    if (!strcmp(type, "tmpfs") || !*source) add(t, "%s", target);
    else add(t, "%s:%s%s", source, target, ro ? ":ro" : "");
    add(t, "\"\n");
    any = 1;
    jopen(d, NULL, "{");
    jks(d, "type", type);
    jks(d, "source", *source ? source : NULL);
    jks(d, "target", target);
    jkb(d, "read_only", ro);
    add(d, "}");
  }
  add(d, "]");
  /* Only the names of the variables, never their values; PATH and the like are left out. */
  jopen(d, "environment", "[");
  JValue *env = json_get(config, "Env");
  any = 0;
  for (JValue *e = env && env->type == J_ARRAY ? env->child : NULL; e; e = e->next) {
    if (e->type != J_STRING || !own_env(e->string)) continue;
    const char *eq = strchr(e->string, '=');
    size_t n = eq ? (size_t)(eq - e->string) : strlen(e->string);
    char *key = malloc(n + 1);
    if (!key) break;
    memcpy(key, e->string, n);
    key[n] = 0;
    add(t, any ? "      " : "    environment:\n      ");
    add_yaml(t, key);
    add(t, ": \"…\"\n");
    jel(d, key);
    any = 1;
  }
  add(d, "]}");
}

static int32_t projects_compose(const JValue *input) {
  Text t = {0}, d = {0};
  const char *project = json_str(input, "project", NULL);
  if (!valid_project(project)) {
    add(&t, "Give the name of a compose stack, as docker.projects.list names it.");
    return finish(&t);
  }
  int32_t status;
  JValue *list = get_json("/containers/json?all=1", &status);
  if (!list || list->type != J_ARRAY) return explain(&t, status, "list");
  const JValue *labels = NULL;
  int total = 0, running = 0;
  for (JValue *c = list->child; c; c = c->next) {
    const char *p = project_of(c);
    if (!p || strcmp(p, project)) continue;
    if (!labels) labels = json_get(c, "Labels");
    total++;
    running += !strcmp(json_str(c, "State", ""), "running");
  }
  if (!total) {
    add(&t, "No compose stack named %s.", project);
    return finish(&t);
  }
  const char *files = json_str(labels, "com.docker.compose.project.config_files", "");
  add(&t, "# Compose stack %s, rebuilt from its %d %s (%d running).\n", project, total,
      total == 1 ? "container" : "containers", running);
  if (*files) add(&t, "# The file itself lies on the Docker host: %s\n", files);
  add(&t, "# Values of environment variables, labels and commands are left out; names of volumes and\n"
          "# networks are the ones Docker uses (with the stack's prefix).\n");
  add(&t, "name: %s\nservices:\n", project);
  add(&d, "{");
  jks(&d, "project", project);
  jkn(&d, "running", running);
  jkn(&d, "total", total);
  jkb(&d, "complete", running == total);
  config_files(NULL, &d, labels);
  jopen(&d, "services", "[");
  int done = 0;
  for (JValue *c = list->child; c && done < COMPOSE_MAX; c = c->next) {
    const char *p = project_of(c);
    if (!p || strcmp(p, project)) continue;
    done++;
    const char *id = json_str(c, "Id", "");
    const char *n = valid_name(id) ? id : first_name(c);
    if (!valid_name(n)) continue;
    char path[220];
    snprintf(path, sizeof path, "/containers/%s/json", n);
    JValue *full = get_json(path, &status);
    if (!full) {
      add(&t, "  # %s: Docker answered %d\n", first_name(c), (int)status);
      continue;
    }
    compose_service(&t, &d, c, full);
  }
  add(&d, "]");
  if (total > COMPOSE_MAX) add(&t, "# … and %d more containers.\n", total - COMPOSE_MAX);
  jkb(&d, "truncated", total > COMPOSE_MAX);
  add(&d, "}");
  return finish_data(&t, &d);
}

static int32_t volumes_list(void) {
  Text t = {0}, d = {0};
  int32_t status;
  JValue *answer = get_json("/volumes", &status);
  JValue *volumes = json_get(answer, "Volumes");
  if (!answer) return explain(&t, status, "list");
  JValue *containers = get_json("/containers/json?all=1", &status);
  int count = 0;
  for (JValue *v = volumes ? volumes->child : NULL; v; v = v->next) count++;
  if (!count) add(&t, "No volumes.");
  else add(&t, "%d %s:\n", count, count == 1 ? "volume" : "volumes");
  add(&d, "{");
  jopen(&d, "volumes", "[");
  for (JValue *v = volumes ? volumes->child : NULL; v; v = v->next) {
    const char *name = json_str(v, "Name", "?");
    add(&t, "- %s (%s): ", name, json_str(v, "Driver", "?"));
    jopen(&d, NULL, "{");
    jks(&d, "name", name);
    jks(&d, "driver", json_str(v, "Driver", NULL));
    jks(&d, "project", json_str(json_get(v, "Labels"), "com.docker.compose.project", NULL));
    jopen(&d, "used_by", "[");
    int users = 0;
    for (JValue *c = containers ? containers->child : NULL; c; c = c->next) {
      JValue *mounts = json_get(c, "Mounts");
      for (JValue *m = mounts ? mounts->child : NULL; m; m = m->next)
        if (!strcmp(json_str(m, "Type", ""), "volume") && !strcmp(json_str(m, "Name", ""), name)) {
          add(&t, users ? ", %s" : "used by %s", first_name(c));
          jel(&d, first_name(c));
          users++;
          break;
        }
    }
    if (!users) add(&t, "used by no container");
    add(&t, "\n");
    add(&d, "]}");
  }
  add(&d, "]}");
  return finish_data(&t, &d);
}

static int32_t networks_list(void) {
  Text t = {0}, d = {0};
  int32_t status;
  JValue *list = get_json("/networks", &status);
  if (!list || list->type != J_ARRAY) return explain(&t, status, "list");
  JValue *containers = get_json("/containers/json", &status);
  int count = 0;
  for (JValue *n = list->child; n; n = n->next) count++;
  add(&t, "%d %s:\n", count, count == 1 ? "network" : "networks");
  add(&d, "{");
  jopen(&d, "networks", "[");
  for (JValue *n = list->child; n; n = n->next) {
    const char *name = json_str(n, "Name", "?");
    add(&t, "- %s (%s%s)", name, json_str(n, "Driver", "?"), json_true(n, "Internal") ? ", internal" : "");
    jopen(&d, NULL, "{");
    jks(&d, "name", name);
    jks(&d, "driver", json_str(n, "Driver", NULL));
    jkb(&d, "internal", json_true(n, "Internal"));
    jks(&d, "project", json_str(json_get(n, "Labels"), "com.docker.compose.project", NULL));
    JValue *ipam = json_get(json_get(n, "IPAM"), "Config");
    if (ipam && ipam->child) add(&t, ", %s", json_str(ipam->child, "Subnet", "?"));
    jopen(&d, "subnets", "[");
    for (JValue *x = ipam && ipam->type == J_ARRAY ? ipam->child : NULL; x; x = x->next) {
      const char *subnet = json_str(x, "Subnet", NULL);
      if (subnet) jel(&d, subnet);
    }
    add(&d, "]");
    jopen(&d, "containers", "[");
    int users = 0;
    for (JValue *c = containers ? containers->child : NULL; c; c = c->next)
      if (json_get(json_get(json_get(c, "NetworkSettings"), "Networks"), name)) {
        add(&t, users ? ", %s" : ": %s", first_name(c));
        jel(&d, first_name(c));
        users++;
      }
    add(&t, "\n");
    add(&d, "]}");
  }
  add(&d, "]}");
  return finish_data(&t, &d);
}

/* ---- Findings for CustosHome's page "Found" (ADR 0002 of CustosHome) ---- */


/* Every running container as a finding: its image, and the first published TCP port with the address it is bound
 * to ("" when it listens on all addresses of the host). Names nothing but image, name and ports. */
/* A name that looks like a domain (has a dot, only name characters): a container named after its address. */
static int domain_like(const char *s) {
  int dot = 0;
  size_t n = strlen(s);
  if (n < 4 || n > 200 || s[0] == '.' || s[n - 1] == '.') return 0;
  for (const char *p = s; *p; p++) {
    if (*p == '.') dot = 1;
    else if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-'))
      return 0;
  }
  return dot;
}

/* Adds one domain to a JSON list once; `n` counts what is in it. */
static void add_domain(Text *t, const char *d, const char **seen, int *n) {
  if (!domain_like(d) || *n >= 8) return;
  for (int i = 0; i < *n; i++)
    if (!strcmp(seen[i], d)) return;
  seen[(*n)++] = d;
  add(t, "%s", *n > 1 ? "," : "");
  add_json(t, d);
}

/*
 * Where else a container may be reached, for CustosHome to try (ADR 0002): its addresses on Docker networks, the
 * ports it listens on without publishing them, its network mode, and names that look like a domain (the container
 * name, VIRTUAL_HOST, a Traefik Host rule).
 */
static void add_reach(Text *t, const JValue *c) {
  JValue *hc = json_get(c, "HostConfig");
  /* "Up 2 hours (healthy)": state and health check in one line, for "can the package work?". */
  add(t, ",\"status\":");
  add_json(t, json_str(c, "Status", ""));
  add(t, ",\"mode\":");
  add_json(t, json_str(hc, "NetworkMode", ""));
  add(t, ",\"networks\":[");
  JValue *nets = json_get(json_get(c, "NetworkSettings"), "Networks");
  int any = 0;
  for (JValue *n = nets && nets->type == J_OBJECT ? nets->child : NULL; n; n = n->next) {
    const char *ip = json_str(n, "IPAddress", "");
    if (!*ip) continue;
    add(t, "%s{\"name\":", any ? "," : "");
    add_json(t, n->key ? n->key : "");
    add(t, ",\"ip\":");
    add_json(t, ip);
    add(t, "}");
    any = 1;
  }
  add(t, "],\"private\":[");
  any = 0;
  JValue *ports = json_get(c, "Ports");
  for (JValue *p = ports && ports->type == J_ARRAY ? ports->child : NULL; p; p = p->next) {
    double priv = json_num(p, "PrivatePort", 0);
    if (priv <= 0 || strcmp(json_str(p, "Type", "tcp"), "tcp")) continue;
    int seen = 0;
    for (JValue *q = ports->child; q != p; q = q->next)
      if (json_num(q, "PrivatePort", 0) == priv && !strcmp(json_str(q, "Type", "tcp"), "tcp")) seen = 1;
    if (seen) continue;
    add(t, "%s%.0f", any ? "," : "", priv);
    any = 1;
  }
  /* A container on the host's network (or one that lists no ports) names its ports only in its own settings: the
   * ports its image exposes, from the inspect call. Only the keys ("80/tcp"), never the environment. */
  const char *id = json_str(c, "Id", "");
  if (!any && valid_name(id)) {
    char path[200];
    snprintf(path, sizeof path, "/containers/%s/json", id);
    int32_t status;
    JValue *full = get_json(path, &status);
    JValue *exposed = json_get(json_get(full, "Config"), "ExposedPorts");
    int count = 0;
    for (JValue *e = exposed && exposed->type == J_OBJECT ? exposed->child : NULL; e && count < 16; e = e->next) {
      const char *k = e->key ? e->key : "";
      const char *slash = strchr(k, '/');
      if (!slash || strcmp(slash, "/tcp")) continue;
      int port = atoi(k);
      if (port <= 0 || port > 65535) continue;
      add(t, "%s%d", count ? "," : "", port);
      count++;
    }
  }
  add(t, "],\"domains\":[");
  const char *seen[8];
  int n = 0;
  add_domain(t, first_name(c), seen, &n);
  JValue *labels = json_get(c, "Labels");
  for (JValue *l = labels && labels->type == J_OBJECT ? labels->child : NULL; l; l = l->next) {
    if (!l->key || l->type != J_STRING) continue;
    if (!strcmp(l->key, "VIRTUAL_HOST")) add_domain(t, l->string, seen, &n);
    /* traefik.http.routers.<name>.rule = Host(`a.example.org`) */
    if (!strncmp(l->key, "traefik.http.routers.", 21) && strstr(l->key, ".rule")) {
      const char *h = strstr(l->string, "Host(`");
      if (!h) continue;
      const char *e = strchr(h + 6, '`');
      size_t len = e ? (size_t)(e - h - 6) : 0;
      char *one = len && len <= 200 ? malloc(len + 1) : NULL;
      if (!one) continue;
      memcpy(one, h + 6, len);
      one[len] = 0;
      add_domain(t, one, seen, &n);
    }
  }
  add(t, "]");
}

static int32_t discovery_findings(void) {
  Text t = {0};
  int32_t status;
  JValue *list = get_json("/containers/json", &status);
  if (!list || list->type != J_ARRAY) return explain(&t, status, "list");
  int count = 0, published = 0;
  for (JValue *c = list->child; c; c = c->next) {
    count++;
    JValue *ports = json_get(c, "Ports");
    for (JValue *p = ports && ports->type == J_ARRAY ? ports->child : NULL; p; p = p->next)
      if (json_num(p, "PublicPort", 0) > 0 && !strcmp(json_str(p, "Type", "tcp"), "tcp")) {
        published++;
        break;
      }
  }
  add(&t, "{\"text\":\"%d running %s, %d with a published port.\",\"data\":{\"findings\":[", count,
      count == 1 ? "container" : "containers", published);
  int first = 1;
  for (JValue *c = list->child; c; c = c->next) {
    const char *image = json_str(c, "Image", "");
    if (!*image) continue;
    const char *host = "";
    double port = 0;
    JValue *ports = json_get(c, "Ports");
    add(&t, "%s{\"type\":\"docker.image\",\"value\":", first ? "" : ",");
    first = 0;
    add_json(&t, image);
    add(&t, ",\"source\":");
    char source[160];
    snprintf(source, sizeof source, "container %s", first_name(c));
    add_json(&t, source);
    add(&t, ",\"ports\":[");
    int any = 0;
    for (JValue *p = ports && ports->type == J_ARRAY ? ports->child : NULL; p; p = p->next) {
      double pub = json_num(p, "PublicPort", 0);
      if (pub <= 0 || strcmp(json_str(p, "Type", "tcp"), "tcp")) continue;
      /* Docker lists IPv4 and IPv6 bindings of one port twice; keep each port once. */
      int seen = 0;
      for (JValue *q = ports->child; q != p; q = q->next)
        if (json_num(q, "PublicPort", 0) == pub && !strcmp(json_str(q, "Type", "tcp"), "tcp")) seen = 1;
      if (seen) continue;
      add(&t, "%s%.0f", any ? "," : "", pub);
      if (!any) {
        port = pub;
        const char *ip = json_str(p, "IP", "");
        host = (!strcmp(ip, "0.0.0.0") || !strcmp(ip, "::")) ? "" : ip;
      }
      any = 1;
    }
    add(&t, "]");
    if (port > 0) {
      add(&t, ",\"port\":%.0f,\"host\":", port);
      add_json(&t, host);
    }
    add_reach(&t, c);
    add(&t, "}");
  }
  add(&t, "]}}");
  if (t.cut) return fail("Too many containers for one answer.");
  return finish(&t);
}

/* ---- How Docker and its containers are doing (service 1, ADR 0004 of CustosHome) ---- */

#define ENGINE "docker:engine"

/* The engine as the one item when it cannot be read. */
static int32_t engine_unreadable(const char *question, int32_t status) {
  service_begin(question);
  if (strcmp(question, "items")) return service_send(1);
  ServiceItem it = service_item(ENGINE, "Docker", "app");
  char detail[40];
  snprintf(detail, sizeof detail, "Docker answered %d", (int)status);
  if (status < 0) service_because(&it, "down", "not_reachable", NULL);
  else if (status == 401 || status == 403) service_because(&it, "unknown", "access_denied", NULL);
  else service_because(&it, "unknown", "answer_unusable", detail);
  service_put(&it);
  return service_send(1);
}

static const char *label(const JValue *c, const char *name) { return json_str(json_get(c, "Labels"), name, NULL); }

/* The name of an image as it was asked for. The list names a container by the id of its image once the tag points to a
 * newer one; its own settings still hold the name. Only that name is taken from them. */
static const char *asked_image(const JValue *c) {
  const char *name = json_str(c, "Image", "");
  const char *id = json_str(c, "Id", "");
  if (strncmp(name, "sha256:", 7) || !valid_name(id)) return name;
  char path[200];
  snprintf(path, sizeof path, "/containers/%s/json", id);
  int32_t status;
  JValue *full = get_json(path, &status);
  return json_str(json_get(full, "Config"), "Image", name);
}

/* "ghcr.io/example/app:1.2@sha256:…" in its name and tag; the tag is "latest" when none is given. */
static void split_image(const char *s, char *name, size_t size, char *tag, size_t tag_size) {
  snprintf(name, size, "%s", s);
  char *at = strchr(name, '@');
  if (at) *at = 0;
  char *slash = strrchr(name, '/');
  char *colon = strchr(slash ? slash : name, ':');
  snprintf(tag, tag_size, "%s", colon ? colon + 1 : at ? "" : "latest");
  if (colon) *colon = 0;
}

/* The digest of an image under this name, or NULL: it was built here and is in no registry. */
static const char *digest_of(const JValue *image, const char *name) {
  JValue *list = json_get(image, "RepoDigests");
  size_t n = strlen(name);
  for (JValue *d = list && list->type == J_ARRAY ? list->child : NULL; d; d = d->next)
    if (d->type == J_STRING && !strncmp(d->string, name, n) && d->string[n] == '@') return d->string + n + 1;
  return NULL;
}

/* With its registry, as docker pull reads it: "postgres" is docker.io/library/postgres. 0: in no public place. */
static int with_registry(const char *name, char *to, size_t size) {
  const char *slash = strchr(name, '/');
  size_t host = slash ? (size_t)(slash - name) : 0;
  if (host && memchr(name, '.', host)) snprintf(to, size, "%s", name);
  else if (host && (memchr(name, ':', host) || !strncmp(name, "localhost/", 10))) return 0;
  else snprintf(to, size, "docker.io/%s%s", slash ? "" : "library/", name);
  return 1;
}

/* A tag that names a version: "17", "v4.8.3", "2026.12.2"; not "latest" or "next". */
static int is_version(const char *tag) {
  if (*tag == 'v') tag++;
  return *tag >= '0' && *tag <= '9';
}

/* Stays the same when the container is made anew: compose project and service, else its name. */
static void container_id(const JValue *c, char *to, size_t size) {
  const char *project = project_of(c), *service = label(c, "com.docker.compose.service");
  const char *number = label(c, "com.docker.compose.container-number");
  if (!project || !service) snprintf(to, size, "docker:%s", first_name(c));
  else if (number && strcmp(number, "1")) snprintf(to, size, "docker:%s/%s/%s", project, service, number);
  else snprintf(to, size, "docker:%s/%s", project, service);
}

static int one_off(const JValue *c) {
  const char *v = label(c, "com.docker.compose.oneoff");
  return v && !strcmp(v, "True");
}

/* The old container an update keeps, or one on its way: not a service of its own that is down. */
static int of_update(const JValue *c) {
  const char *n = first_name(c), *end = strstr(n, "-custoshome-");
  return end && (!strcmp(end, "-custoshome-old") || !strcmp(end, "-custoshome-new"));
}

static int unhealthy(const JValue *c) { return strstr(json_str(c, "Status", ""), "(unhealthy)") != NULL; }

/* The labels by which an app says who it is (basis-app docs/guides/container-labels.md). Never add one that is not
 * meant for everybody: labels can hold secrets. */
static const char *const APP_LABELS[] = {"de.basis-app.schema", "de.basis-app.id", "org.opencontainers.image.title",
                                         "org.opencontainers.image.source"};

/* Opens the item written last again and adds those of APP_LABELS the container has, unchanged. */
static void put_labels(const JValue *c) {
  int any = 0;
  for (size_t i = 0; i < sizeof APP_LABELS / sizeof *APP_LABELS; i++) {
    const char *value = label(c, APP_LABELS[i]);
    if (!value) continue;
    if (!any && !service_out.cut && service_out.len) service_out.s[--service_out.len] = 0;
    service_raw("%s\"%s\":", any ? "," : ",\"labels\":{", APP_LABELS[i]);
    service_str(value);
    any = 1;
  }
  if (any) service_raw("}}");
}

static void put_items(const JValue *list, const JValue *images, const JValue *info, int with_labels) {
  service_begin("items");
  ServiceItem engine = service_item(ENGINE, "Docker", "app");
  engine.version = json_str(info, "ServerVersion", NULL);
  service_put(&engine);
  for (JValue *c = list->child; c; c = c->next) {
    if (one_off(c) || of_update(c)) continue;
    char id[300], name[300], tag[140], full[340];
    container_id(c, id, sizeof id);
    ServiceItem it = service_item(id, first_name(c), "container");
    const char *state = json_str(c, "State", ""), *says = json_str(c, "Status", "");
    if (!strcmp(state, "running")) {
      if (unhealthy(c)) service_because(&it, "degraded", "unhealthy", NULL);
      else if (strstr(says, "(health: starting)")) service_because(&it, "unknown", "starting", NULL);
    } else if (!strcmp(state, "restarting")) service_because(&it, "down", "restarting", says);
    else if (!strcmp(state, "paused")) service_because(&it, "down", "paused", NULL);
    else if (*state) service_because(&it, "down", "stopped", says);
    else service_because(&it, "unknown", "answer_unusable", NULL);

    const char *asked = asked_image(c);
    const JValue *image = NULL;
    for (JValue *i = images && images->type == J_ARRAY ? images->child : NULL; i && !image; i = i->next)
      if (uses(c, i)) image = i;
    it.image = 1;
    if (strncmp(asked, "sha256:", 7)) {
      split_image(asked, name, sizeof name, tag, sizeof tag);
      it.image_name = name;
      it.image_tag = *tag ? tag : NULL;
      it.image_digest = digest_of(image, name);
      if (it.image_digest && with_registry(name, full, sizeof full)) {
        it.lookup_image = full;
        it.lookup_tag = it.image_tag;
      }
      if (is_version(tag)) it.version = tag;
    }
    /* Images on top of Ubuntu inherit the label with the version of Ubuntu: that is not the version of the app. */
    const char *base = label(c, "org.opencontainers.image.ref.name");
    if (!it.version && !(base && !strcmp(base, "ubuntu"))) it.version = label(c, "org.opencontainers.image.version");
    service_put(&it);
    if (with_labels) put_labels(c);
  }
}

static int32_t service_items(void) {
  int32_t status;
  JValue *list = get_json("/containers/json?all=1", &status);
  if (!list || list->type != J_ARRAY) return engine_unreadable("items", status);
  JValue *images = get_json("/images/json", &status);
  JValue *info = get_json("/info", &status);
  put_items(list, images, info, 1);
  /* The state of every container counts more than its labels, which are as long as a stranger made them. */
  if (service_out.cut) put_items(list, images, info, 0);
  return service_send(0);
}

static int is_running(const JValue *c) { return !strcmp(json_str(c, "State", ""), "running"); }
static int is_stopped(const JValue *c) { return !is_running(c); }
static int is_ill(const JValue *c) { return is_running(c) && unhealthy(c); }

/* All containers, for put_sensors. */
static JValue *every_container;

/* Names the containers a sensor counts, by the ids they have in service.items. Docker has no page to open. */
static void affected_containers(int (*counts)(const JValue *)) {
  service_affected_begin();
  for (JValue *c = every_container->child; c; c = c->next) {
    if (one_off(c) || of_update(c) || !counts(c)) continue;
    char id[300];
    container_id(c, id, sizeof id);
    service_affect(id, first_name(c), json_str(c, "Status", json_str(c, "State", NULL)), NULL, NULL);
  }
  service_affected_end();
}

/* The images no container uses, the largest first, for put_sensors; NULL when the images cannot be read. */
#define UNUSED_NAMED 20
static const JValue **unused_images;
static int unused_count;
static double unused_bytes;

/* By size, then by id, so that the order is the same from answer to answer. */
static int larger_first(const void *a, const void *b) {
  const JValue *x = *(const JValue *const *)a, *y = *(const JValue *const *)b;
  double sx = json_num(x, "Size", 0), sy = json_num(y, "Size", 0);
  return sx > sy ? -1 : sx < sy ? 1 : strcmp(image_id(x), image_id(y));
}

/* Counts like images.list: every container counts, also a stopped one and the one an update keeps. */
static void find_unused(const JValue *images) {
  int all = 0;
  for (JValue *i = images->child; i; i = i->next) all++;
  unused_images = malloc(((size_t)all + 1) * sizeof *unused_images);
  if (!unused_images) return;
  for (JValue *i = images->child; i; i = i->next) {
    if (in_use(every_container, i)) continue;
    unused_images[unused_count++] = i;
    unused_bytes += json_num(i, "Size", 0);
  }
  qsort(unused_images, (size_t)unused_count, sizeof *unused_images, larger_first);
}

/* Names the largest ones, by the ids they have in images.list; the detail is the same in every language. */
static void affected_images(void) {
  service_affected_begin();
  for (int n = 0; n < unused_count && n < UNUSED_NAMED; n++) {
    const JValue *i = unused_images[n];
    Text name = {0}, detail = {0};
    if (!image_tags(&name, i) && !image_repository(&name, "", i)) add(&name, "%.12s", image_id(i));
    size_text(&detail, json_num(i, "Size", 0));
    add(&detail, ", ");
    date_text(&detail, json_num(i, "Created", 0));
    service_affect(image_id(i), name.s, detail.s, NULL, NULL);
    free(name.s);
    free(detail.s);
  }
  service_affected_end();
}

static void put_sensors(void) {
  int running = 0, stopped = 0, ill = 0;
  for (JValue *c = every_container->child; c; c = c->next) {
    if (one_off(c) || of_update(c)) continue;
    running += is_running(c);
    stopped += is_stopped(c);
    ill += is_ill(c);
  }
  service_begin("sensors");
  service_number("docker:running", ENGINE, "Running containers", "Laufende Container", 1, running, NULL, NULL);
  service_number("docker:stopped", ENGINE, "Containers that do not run", "Container, die nicht laufen", 1, stopped, NULL,
                 NULL);
  affected_containers(is_stopped);
  service_number("docker:unhealthy", ENGINE, "Containers that report a problem", "Container, die ein Problem melden", 1,
                 ill, NULL, "{\"max\":0}");
  affected_containers(is_ill);
  /* No normal range: unused images are no fault. */
  int known = unused_images != NULL;
  service_number("docker:images_unused", ENGINE, "Images no container uses", "Images, die kein Container nutzt", known,
                 unused_count, NULL, NULL);
  if (known) affected_images();
  double gb = (double)(long long)(unused_bytes / 1e7 + 0.5) / 100;
  service_number("docker:images_unused_size", ENGINE, "Size of the unused images", "Speicher der ungenutzten Images",
                 known, gb, "GB", NULL);
}

static int32_t service_sensors(void) {
  int32_t status;
  every_container = get_json("/containers/json?all=1", &status);
  if (!every_container || every_container->type != J_ARRAY) return engine_unreadable("sensors", status);
  /* Without the images only their two numbers are unknown. */
  const JValue *images = get_json("/images/json", &status);
  if (images && images->type == J_ARRAY) find_unused(images);
  service_fit(put_sensors);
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
  proxy = json_str(json_get(call, "settings"), "proxy", NULL);
  if (!proxy || (strncmp(proxy, "http://", 7) && strncmp(proxy, "https://", 8)))
    return fail("Docker is not reachable: mount the Docker socket into CustosHome, or enter the address of Docker on another host.");
  for (const char *p = proxy; *p; p++)
    if (*p == '"' || *p == '\\' || *p < 0x20) return fail("The Docker address is not valid.");
  size_t n = strlen(proxy);
  if (n && proxy[n - 1] == '/') ((char *)proxy)[n - 1] = 0;

  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "containers.list")) return containers_list(in);
  if (!strcmp(tool, "containers.inspect")) return containers_inspect(in);
  if (!strcmp(tool, "containers.logs")) return containers_logs(in);
  if (!strcmp(tool, "containers.stats")) return containers_stats(in);
  if (!strcmp(tool, "projects.list")) return projects_list();
  if (!strcmp(tool, "projects.compose")) return projects_compose(in);
  if (!strcmp(tool, "volumes.list")) return volumes_list();
  if (!strcmp(tool, "networks.list")) return networks_list();
  if (!strcmp(tool, "images.list")) return images_list(in);
  if (!strcmp(tool, "images.remove")) return images_remove(in, json_true(call, "preview"));
  int preview = json_true(call, "preview");
  if (!strcmp(tool, "images.pull")) return update_step(in, "pull", preview);
  if (!strcmp(tool, "containers.replace")) return update_step(in, "replace", preview);
  if (!strcmp(tool, "containers.restore")) return update_step(in, "restore", preview);
  if (!strcmp(tool, "containers.forget")) return update_step(in, "forget", preview);
  if (!strcmp(tool, "updates.list")) return updates_list();
  if (!strcmp(tool, "system.info")) return system_info();
  if (!strcmp(tool, "service.items")) return service_items();
  if (!strcmp(tool, "service.sensors")) return service_sensors();
  if (!strcmp(tool, "discovery.findings")) return discovery_findings();
  return fail("Unknown tool.");
}
