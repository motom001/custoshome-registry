/*
 * The go2rtc package of CustosHome: reads and looks after the streams of a go2rtc in the home network through its own
 * HTTP API (/api/…), never through a cloud.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"streams.list","input":{...},"preview":false,
 *    "settings":{"address":"http://192.168.1.3:1984","username":"…","password":"…",
 *                "camera_user":"…","camera_password":"…"}}
 * and gets plain text through `result`.
 *
 * Two rules hold everywhere:
 * - Sources hold passwords. go2rtc hides only those in front of an @; everything read goes through add_clean, which
 *   also hides query values such as password=…, headers and commands. The configuration file is never read.
 * - A source can run a command on the server. New sources pass check_source, which lets only known kinds through.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "kit.h"

/* The app keeps 64,000 characters of a result (KIT_RESULT_MAX); keep room for the closing line. */
#define ANSWER_MAX 60000
#define SOURCES_MAX 8

static const char LETTERS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
static const char DIGITS[] = "0123456789";

/* ---- Results ---- */

static int32_t finish(kit_text *t) {
  if (t->cut) {
    t->cut = 0;
    t->max = KIT_RESULT_MAX;
    kit_add(t, "\n… (shortened)");
  }
  kit_result(t->data);
  return 0;
}

/* Why the tool could not do its job: {"text": message, "failed": true} (ABI of @basis-app/packages). */
static int32_t say(const char *message) {
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_add(&t, "{\"text\":");
  kit_add_quoted(&t, message);
  kit_add(&t, ",\"failed\":true}");
  kit_result(t.data);
  return 0;
}

/* ---- Small helpers ---- */

static const char *json_str(const kit_json *object, const char *key) {
  return kit_json_text(kit_json_get(object, key), "");
}

static double json_num(const kit_json *object, const char *key) {
  return kit_json_number(kit_json_get(object, key), 0);
}

static int is_in(char c, const char *set) { return c && strchr(set, c) != NULL; }

static int is_alnum(char c) { return is_in(c, LETTERS) || is_in(c, DIGITS); }

static int starts(const char *s, const char *with) { return !strncmp(s, with, strlen(with)); }

static int one_of(const char *s, size_t len, const char *const *list) {
  for (; *list; list++)
    if (strlen(*list) == len && !strncmp(s, *list, len)) return 1;
  return 0;
}

static int contains(const char *text, const char *part) {
  size_t n = strlen(part);
  for (; *text; text++)
    if (!strncasecmp(text, part, n)) return 1;
  return n == 0;
}

static char *copy(const char *s, size_t len) {
  char *c = malloc(len + 1);
  if (!c) abort();
  memcpy(c, s, len);
  c[len] = 0;
  return c;
}

/* Percent-encoded, for a query value or a part of a URL. */
static void add_encoded(kit_text *t, const char *s) {
  for (; *s; s++) {
    if (is_alnum(*s) || is_in(*s, "-._~")) kit_add_bytes(t, s, 1);
    else kit_addf(t, "%%%02X", (unsigned char)*s);
  }
}

static const char *encoded(const char *s) {
  kit_text t = kit_text_new(SIZE_MAX);
  add_encoded(&t, s);
  return t.data;
}

static void add_bytes(kit_text *t, double n) {
  if (n >= 1e9) kit_addf(t, "%.1f GB", n / 1e9);
  else if (n >= 1e6) kit_addf(t, "%.1f MB", n / 1e6);
  else if (n >= 1e3) kit_addf(t, "%.0f kB", n / 1e3);
  else kit_addf(t, "%.0f B", n);
}

/* ---- Secrets ---- */

static const char *camera_user, *camera_password;

/* Is the word that ends before `end` the name of something secret (password=, admin_pwd=, header=)? */
static int secret_name(const char *text, const char *end) {
  static const char *const names[] = {"password", "passwd", "pwd",  "psw",    "pass", "loginpas", "token", "secret",
                                      "key",      "auth",   "sign", "sig",    "pin",  "private",  "header", "signature",
                                      "credential", "credentials", "session", NULL};
  size_t word = 0;
  while (end - word > text && (is_alnum(end[-1 - (long)word]) || is_in(end[-1 - (long)word], "_-"))) word++;
  for (int i = 0; names[i]; i++) {
    size_t n = strlen(names[i]);
    if (word >= n && !strncasecmp(end - n, names[i], n)) return 1;
  }
  return 0;
}

/* The end of a secret value: a header reaches to the next #, everything else to the next part of the URL. */
static const char *value_end(const char *text, const char *equals) {
  int header = equals - text >= 6 && !strncasecmp(equals - 6, "header", 6);
  return equals + 1 + strcspn(equals + 1, header ? "#\"" : "&?#/ \"'<>,;)");
}

/* Adds a text of go2rtc without the passwords, keys and tokens in it. */
static void add_clean(kit_text *t, const char *s) {
  const char *start = s;
  const char *secret_encoded = encoded(camera_password);
  while (*s) {
    /* A command may hold anything, so only its kind is told; "exec: …" with a space is a message of go2rtc. */
    if ((starts(s, "exec:") || starts(s, "echo:") || starts(s, "expr:")) && s[5] && !is_in(s[5], " \n") &&
        (s == start || !is_alnum(s[-1]))) {
      kit_add_bytes(t, s, 5);
      kit_add(t, "(command not shown)");
      return;
    }
    if (!strncmp(s, "://", 3)) {
      size_t authority = strcspn(s + 3, "/?# \"'<>");
      size_t at = authority;
      while (at > 0 && s[3 + at - 1] != '@') at--;
      kit_add(t, "://");
      s += 3;
      if (at > 0) {
        if (!strncmp(s, "user:pass@", at)) kit_add(t, "{user}:{password}@"); /* go2rtc's own placeholder */
        else kit_add(t, "***@");
        s += at;
      }
      continue;
    }
    if (*s == '=' && s - start >= 3 && secret_name(start, s)) {
      const char *end = value_end(start, s);
      kit_add(t, end > s + 1 ? "=***" : "=");
      s = end;
      continue;
    }
    if (strlen(camera_password) >= 4) {
      const char *hit = starts(s, camera_password) ? camera_password : starts(s, secret_encoded) ? secret_encoded : NULL;
      if (hit) {
        kit_add(t, "***");
        s += strlen(hit);
        continue;
      }
    }
    size_t n = 1;
    while (((unsigned char)s[n] & 0xC0) == 0x80) n++; /* whole characters */
    kit_add_bytes(t, s, n);
    s += n;
  }
}

static const char *clean(const char *s) {
  kit_text t = kit_text_new(ANSWER_MAX);
  add_clean(&t, s);
  return t.data;
}

/* ---- The API of go2rtc ---- */

static const char *address;
static int address_length; /* without slashes at the end */
static const char *authorization;

static const char *basic(const char *user, const char *password) {
  static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  kit_text plain = kit_text_new(SIZE_MAX), t = kit_text_new(SIZE_MAX);
  kit_addf(&plain, "%s:%s", user, password);
  kit_add(&t, "Basic ");
  const unsigned char *p = (const unsigned char *)plain.data;
  for (size_t i = 0; i < plain.len; i += 3) {
    size_t left = plain.len - i;
    unsigned v = (unsigned)p[i] << 16 | (left > 1 ? (unsigned)p[i + 1] << 8 : 0) | (left > 2 ? p[i + 2] : 0);
    char four[4] = {alphabet[v >> 18], alphabet[v >> 12 & 63], left > 1 ? alphabet[v >> 6 & 63] : '=',
                    left > 2 ? alphabet[v & 63] : '='};
    kit_add_bytes(&t, four, 4);
  }
  return t.data;
}

/* A request to <address>/api<path>; returns the HTTP status, the body stays as the answer. */
static int32_t request(const char *method, const char *path) {
  kit_text url = kit_text_new(SIZE_MAX), json = kit_text_new(SIZE_MAX);
  kit_addf(&url, "%.*s/api%s", address_length, address, path);
  kit_add(&json, "{\"url\":");
  kit_add_quoted(&json, url.data);
  kit_addf(&json, ",\"method\":\"%s\",\"headers\":{\"Accept\":\"*/*\"", method);
  if (authorization) {
    kit_add(&json, ",\"Authorization\":");
    kit_add_quoted(&json, authorization);
  }
  kit_add(&json, "}}");
  return basis_net(json.data, json.len, NULL, 0);
}

/* What go2rtc said about an error, cleaned and on one line. */
static const char *reason(void) {
  char *body = kit_answer(NULL);
  if (!body) return "";
  size_t n = strlen(body);
  while (n && is_in(body[n - 1], "\r\n ")) body[--n] = 0;
  if (n > 500) body[500] = 0;
  return clean(body);
}

static int32_t explain(int32_t status) {
  kit_text t = kit_text_new(2000);
  if (status == 401) {
    kit_add(&t, authorization ? "go2rtc refuses the user name or password. Check both in the settings of the package."
                              : "go2rtc wants a user name and password (api: username and password in go2rtc.yaml). "
                                "Enter them in the settings of the package.");
  } else if (status == -2) {
    kit_add(&t, "CustosHome may not reach this address, or its certificate is not trusted yet. Check the address in "
                "the settings of the package.");
  } else if (status == -100) {
    kit_add(&t, "What answers there is not go2rtc. Check the address in the settings of the package, usually port 1984.");
  } else if (status < 0) {
    kit_add(&t, "go2rtc is not reachable. Is it running, and is the address in the settings right (usually port 1984)?");
  } else if (status == 404) {
    kit_add(&t, "go2rtc does not know this path. Check the address (with base_path, if one is set) and allow_paths.");
  } else {
    const char *why = reason();
    kit_addf(&t, "go2rtc answered %d%s%s", (int)status, *why ? ": " : ".", why);
  }
  return say(t.data);
}

/* An object of the API, or NULL with *status set. */
static const kit_json *get(const char *path, int32_t *status) {
  *status = request("GET", path);
  if (*status != 200) return NULL;
  const kit_json *answer = kit_answer_json();
  if (kit_json_kind_of(answer) == KIT_JSON_OBJECT) return answer;
  *status = -100;
  return NULL;
}

/* ---- Streams ---- */

/* A producer with a connection says more about itself than its URL. */
static int connected(const kit_json *producer) { return *json_str(producer, "format_name") != 0; }

static int is_preload(const kit_json *consumer) { return !strcmp(json_str(consumer, "format_name"), "preload"); }

static int is_probe(const kit_json *consumer) { return !strcmp(json_str(consumer, "format_name"), "probe"); }

static int running(const kit_json *stream) {
  for (const kit_json *p = kit_json_first(kit_json_get(stream, "producers")); p; p = kit_json_next(p))
    if (connected(p)) return 1;
  return 0;
}

static int viewers(const kit_json *stream) {
  int n = 0;
  for (const kit_json *c = kit_json_first(kit_json_get(stream, "consumers")); c; c = kit_json_next(c))
    if (!is_preload(c) && !is_probe(c)) n++;
  return n;
}

static int preloaded(const kit_json *stream) {
  for (const kit_json *c = kit_json_first(kit_json_get(stream, "consumers")); c; c = kit_json_next(c))
    if (is_preload(c)) return 1;
  return 0;
}

static const char *source_of(const kit_json *producer) {
  const char *url = json_str(producer, "url");
  return *url ? clean(url) : "(sent to go2rtc from outside)";
}

static void add_viewers(kit_text *t, int n) {
  if (n) kit_addf(t, "%d viewer%s", n, n == 1 ? "" : "s");
  else kit_add(t, "no viewers");
}

static void add_sources(kit_text *t, const kit_json *stream) {
  for (const kit_json *p = kit_json_first(kit_json_get(stream, "producers")); p; p = kit_json_next(p))
    kit_addf(t, "- %s\n", source_of(p));
}

static int32_t streams_list(const kit_json *input) {
  int32_t status;
  const kit_json *all = get("/streams", &status);
  if (!all) return explain(status);
  const char *query = json_str(input, "query");
  int only_active = kit_json_bool(kit_json_get(input, "active"), 0);
  kit_text rows = kit_text_new(ANSWER_MAX);
  int shown = 0;
  for (const kit_json *s = kit_json_first(all); s; s = kit_json_next(s)) {
    const kit_json *first = kit_json_first(kit_json_get(s, "producers"));
    const char *name = clean(kit_json_key(s));
    int found = contains(name, query);
    for (const kit_json *p = first; p && !found; p = kit_json_next(p)) found = contains(source_of(p), query);
    if (!found || (only_active && !running(s))) continue;
    shown++;
    kit_addf(&rows, "- %s: %s, ", name, running(s) ? "running" : "idle");
    add_viewers(&rows, viewers(s));
    if (preloaded(s)) kit_add(&rows, ", kept connected");
    kit_addf(&rows, "; %s", first ? source_of(first) : "no source");
    size_t more = kit_json_count(kit_json_get(s, "producers"));
    if (more > 1) kit_addf(&rows, " (+%zu more)", more - 1);
    kit_add(&rows, "\n");
  }
  if (!shown) {
    kit_result(kit_json_count(all) ? "No stream fits." : "go2rtc has no streams yet.");
    return 0;
  }
  kit_text t = kit_text_new(ANSWER_MAX);
  kit_addf(&t, "%d stream%s:\n%s", shown, shown == 1 ? "" : "s", rows.data);
  t.cut |= rows.cut;
  return finish(&t);
}

/* go2rtc writes a codec as an object like FFprobe, older versions as a text such as "H264" or "OPUS/48000/2". */
static void add_codec(kit_text *t, const kit_json *codec) {
  if (kit_json_kind_of(codec) == KIT_JSON_TEXT) {
    kit_add(t, kit_json_text(codec, ""));
    return;
  }
  const char *name = json_str(codec, "codec_name");
  kit_add(t, *name ? name : "unknown codec");
  if (json_num(codec, "width") > 0) kit_addf(t, " %.0fx%.0f", json_num(codec, "width"), json_num(codec, "height"));
  if (json_num(codec, "sample_rate") > 0) kit_addf(t, " %.0f Hz", json_num(codec, "sample_rate"));
}

static void add_tracks(kit_text *t, const char *label, const kit_json *list) {
  const kit_json *track = kit_json_first(list);
  if (!track) return;
  kit_addf(t, "  %s: ", label);
  for (int first = 1; track; track = kit_json_next(track), first = 0) {
    if (!first) kit_add(t, ", ");
    add_codec(t, kit_json_get(track, "codec"));
    if (json_num(track, "bytes") > 0) {
      kit_add(t, " (");
      add_bytes(t, json_num(track, "bytes"));
      if (json_num(track, "drops") > 0) kit_addf(t, ", %.0f packets dropped", json_num(track, "drops"));
      kit_add(t, ")");
    }
  }
  kit_add(t, "\n");
}

/* The host of the address in the settings, for the RTSP link. */
static const char *own_host(void) {
  const char *host = strstr(address, "://");
  host = host ? host + 3 : address;
  size_t n = *host == '[' ? strcspn(host, "]") + 1 : strcspn(host, ":/");
  return copy(host, n);
}

static int32_t streams_get(const kit_json *input) {
  const char *name = json_str(input, "name");
  int check = kit_json_bool(kit_json_get(input, "check"), 0);
  int32_t status;
  kit_text path = kit_text_new(SIZE_MAX);
  kit_addf(&path, "/streams?src=%s", encoded(name));
  const kit_json *plain = get(path.data, &status);
  if (status == 404) return say("No stream with this name. streams.list shows them.");
  if (!plain) return explain(status);
  const kit_json *stream = plain;
  const char *trouble = NULL;
  if (check) {
    kit_add(&path, "&video=all&audio=all");
    const kit_json *probed = get(path.data, &status);
    if (probed) stream = probed;
    else if (status == 500) trouble = reason();
    else return explain(status);
  }
  kit_text t = kit_text_new(ANSWER_MAX);
  kit_addf(&t, "Stream %s: %s, ", clean(name), running(plain) ? "running" : "idle");
  add_viewers(&t, viewers(plain));
  if (preloaded(plain)) kit_add(&t, ", kept connected");
  kit_add(&t, "\n");
  if (trouble) kit_addf(&t, "Check: FAILED, no picture and no sound: %s\n", *trouble ? trouble : "no reason given");
  else if (check) kit_add(&t, "Check: the source answers\n");
  else if (!running(plain)) kit_add(&t, "go2rtc connects only while somebody watches; check: true tries it now.\n");

  kit_add(&t, "\nSources:\n");
  const kit_json *p = kit_json_first(kit_json_get(stream, "producers"));
  if (!p) kit_add(&t, "- none\n");
  for (; p; p = kit_json_next(p)) {
    kit_addf(&t, "- %s: ", source_of(p));
    if (!connected(p)) {
      kit_add(&t, "not connected\n");
      continue;
    }
    kit_addf(&t, "connected (%s", json_str(p, "format_name"));
    if (*json_str(p, "protocol")) kit_addf(&t, ", %s", json_str(p, "protocol"));
    if (*json_str(p, "remote_addr")) kit_addf(&t, ", %s", clean(json_str(p, "remote_addr")));
    kit_add(&t, ")\n");
    const kit_json *media = kit_json_first(kit_json_get(p, "medias"));
    if (media) kit_add(&t, "  offers: ");
    for (int first = 1; media; media = kit_json_next(media), first = 0) {
      const char *m = kit_json_text(media, "");
      kit_addf(&t, "%s%s%s", first ? "" : "; ", clean(m), strstr(m, "audio, sendonly") ? " (speaker)" : "");
    }
    if (kit_json_count(kit_json_get(p, "medias"))) kit_add(&t, "\n");
    add_tracks(&t, "receives", kit_json_get(p, "receivers"));
  }
  if (viewers(plain)) {
    kit_add(&t, "\nViewers:\n");
    for (const kit_json *c = kit_json_first(kit_json_get(plain, "consumers")); c; c = kit_json_next(c)) {
      if (is_preload(c) || is_probe(c)) continue;
      kit_addf(&t, "- %s", json_str(c, "format_name"));
      if (*json_str(c, "protocol")) kit_addf(&t, ", %s", json_str(c, "protocol"));
      if (*json_str(c, "remote_addr")) kit_addf(&t, ", %s", clean(json_str(c, "remote_addr")));
      if (*json_str(c, "user_agent")) kit_addf(&t, ", %s", clean(json_str(c, "user_agent")));
      kit_add(&t, "\n");
      add_tracks(&t, "gets", kit_json_get(c, "senders"));
    }
  }
  kit_addf(&t, "\nWatch in the browser: %.*s/stream.html?src=%s\n", address_length, address, encoded(name));
  const kit_json *info = get("", &status);
  const char *listen = json_str(kit_json_get(info, "rtsp"), "listen");
  const char *port = strrchr(listen, ':');
  if (port) kit_addf(&t, "RTSP: rtsp://%s%s/%s\n", own_host(), port, encoded(name));
  return finish(&t);
}

/* ---- Overview, log, cameras ---- */

static int32_t system_info(void) {
  int32_t status;
  const kit_json *info = get("", &status);
  if (!info) return explain(status);
  const char *version = json_str(info, "version");
  if (!*version) return explain(-100);
  const kit_json *all = get("/streams", &status);
  if (!all) return explain(status);
  int active = 0, watching = 0, kept = 0;
  for (const kit_json *s = kit_json_first(all); s; s = kit_json_next(s)) {
    active += running(s);
    watching += viewers(s);
    kept += preloaded(s);
  }
  kit_text t = kit_text_new(ANSWER_MAX);
  kit_addf(&t, "go2rtc %s\nStreams: %zu, %d running, ", version, kit_json_count(all), active);
  add_viewers(&t, watching);
  kit_addf(&t, "\nKept connected: %d\n", kept);
  const char *listen = json_str(kit_json_get(info, "rtsp"), "listen");
  if (*listen) kit_addf(&t, "RTSP server: %s\n", listen);
  else kit_add(&t, "RTSP server: off\n");
  if (*json_str(info, "config_path")) kit_addf(&t, "Configuration: %s\n", json_str(info, "config_path"));
  else kit_add(&t, "Configuration: no file, changes last only until go2rtc restarts\n");
  return finish(&t);
}

static int level_rank(const char *level) {
  static const char *const levels[] = {"trace", "debug", "info", "warn", "error", "fatal", "panic"};
  for (int i = 0; i < 7; i++)
    if (!strcmp(level, levels[i])) return i;
  return 2;
}

static int32_t log_list(const kit_json *input) {
  int32_t status = request("GET", "/log");
  if (status != 200) return explain(status);
  char *log = kit_answer(NULL);
  if (!log) return say("The log is too large.");
  const char *query = json_str(input, "query");
  const char *level = json_str(input, "level");
  int least = *level ? level_rank(level) : 0;
  int limit = (int)kit_json_number(kit_json_get(input, "limit"), 50);
  char *end = log + strlen(log);
  /* From the newest line on, so that what is cut is the oldest. */
  kit_text t = kit_text_new(ANSWER_MAX);
  int shown = 0;
  while (end > log && shown < limit && !t.cut) {
    while (end > log && end[-1] == '\n') end--;
    char *start = end;
    while (start > log && start[-1] != '\n') start--;
    kit_json *line = kit_json_read(start, (size_t)(end - start));
    end = start;
    if (kit_json_kind_of(line) != KIT_JSON_OBJECT) continue;
    if (level_rank(json_str(line, "level")) < least) continue;
    kit_text row = kit_text_new(2000);
    const kit_json *time = kit_json_get(line, "time");
    if (kit_json_kind_of(time) == KIT_JSON_NUMBER) {
      double ms = kit_json_number(time, 0);
      while (ms > 1e14) ms /= 1000; /* micro- or nanoseconds */
      time_t seconds = (time_t)(ms / 1000);
      struct tm utc;
      char text[32] = "";
      if (gmtime_r(&seconds, &utc)) strftime(text, sizeof text, "%Y-%m-%d %H:%M:%S UTC", &utc);
      kit_addf(&row, "%s ", text);
    } else if (time) {
      kit_addf(&row, "%s ", kit_json_text(time, ""));
    }
    kit_addf(&row, "%s:", json_str(line, "level"));
    if (*json_str(line, "message")) kit_addf(&row, " %s", clean(json_str(line, "message")));
    for (const kit_json *e = kit_json_first(line); e; e = kit_json_next(e)) {
      const char *key = kit_json_key(e);
      if (!strcmp(key, "time") || !strcmp(key, "level") || !strcmp(key, "message") || !strcmp(key, "caller")) continue;
      kit_text value = kit_text_new(1500);
      if (kit_json_kind_of(e) == KIT_JSON_TEXT) kit_add(&value, kit_json_text(e, ""));
      else kit_add_json(&value, e);
      kit_addf(&row, " %s=%s", key, secret_name(key, key + strlen(key)) ? "***" : clean(value.data));
    }
    kit_json_free(line);
    if (!contains(row.data, query)) continue;
    kit_addf(&t, "%s\n", row.data);
    shown++;
  }
  if (!shown) {
    kit_result("No line of the log fits.");
    return 0;
  }
  kit_text all = kit_text_new(KIT_RESULT_MAX);
  kit_addf(&all, "%d line%s of the log, newest first:\n%s", shown, shown == 1 ? "" : "s", t.data);
  all.cut |= t.cut;
  return finish(&all);
}

/* ---- What a new source may be ---- */

/* An address only the home network has: camera sign-ins go nowhere else. `host` without port. */
static int is_home_host(const char *host, size_t len) {
  if (!len) return 0;
  if (*host == '[') return len > 4 && (!strncasecmp(host, "[fd", 3) || !strncasecmp(host, "[fe80:", 6));
  char *h = copy(host, len);
  if (strspn(h, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-.") != len) return 0;
  char *last = strrchr(h, '.');
  last = last ? last + 1 : h;
  if (is_in(*last, DIGITS)) { /* a number at the end: an IPv4 address, written the usual way or refused */
    unsigned a, b, c, d;
    char again[24];
    if (sscanf(h, "%3u.%3u.%3u.%3u", &a, &b, &c, &d) != 4 || b > 255 || c > 255 || d > 255) return 0;
    snprintf(again, sizeof again, "%u.%u.%u.%u", a, b, c, d);
    if (strcmp(again, h)) return 0;
    return a == 10 || (a == 172 && b >= 16 && b < 32) || (a == 192 && b == 168);
  }
  if (last == h) return is_in(*h, LETTERS);
  static const char *const endings[] = {".local", ".lan", ".home", ".internal", ".home.arpa", ".fritz.box", NULL};
  for (int i = 0; endings[i]; i++) {
    size_t n = strlen(endings[i]);
    if (len > n && !strcasecmp(h + len - n, endings[i])) return 1;
  }
  return 0;
}

static const char USER[] = "{user}", PASSWORD[] = "{password}";

/* The options of an ffmpeg source after the first #. Everything go2rtc does not know lands as an argument on the
   command line of FFmpeg, so only what is listed here passes. */
static const char *check_ffmpeg_options(const char *options) {
  static const char *const video[] = {"copy", "h264", "h265", "mjpeg", NULL};
  static const char *const audio[] = {"copy",       "aac",        "aac/16000",  "opus",       "opus/16000", "mp3",
                                      "g722",       "pcma",       "pcma/8000",  "pcma/16000", "pcma/48000", "pcmu",
                                      "pcmu/8000",  "pcmu/16000", "pcmu/48000", "pcm",        "pcm/8000",   "pcm/16000",
                                      "pcm/48000",  "pcml",       "pcml/8000",  "pcml/16000", "pcml/44100", NULL};
  static const char *const hardware[] = {"", "vaapi", "cuda", "dxva2", "videotoolbox", "v4l2m2m", "rkmpp", NULL};
  static const char *const rotate[] = {"90", "180", "270", "-90", NULL};
  while (*options) {
    size_t len = strcspn(options, "#");
    const char *equals = memchr(options, '=', len);
    size_t key = equals ? (size_t)(equals - options) : len;
    const char *value = equals ? equals + 1 : options + len;
    size_t n = (size_t)(options + len - value);
    int ok = 0;
    if (key == 5 && starts(options, "video")) ok = one_of(value, n, video);
    else if (key == 5 && starts(options, "audio")) ok = one_of(value, n, audio);
    else if (key == 8 && starts(options, "hardware")) ok = one_of(value, n, hardware);
    else if (key == 6 && starts(options, "rotate")) ok = one_of(value, n, rotate);
    else if ((key == 5 && starts(options, "width")) || (key == 6 && starts(options, "height")))
      ok = n > 0 && n < 6 && strspn(value, DIGITS) >= n;
    else if (key == 5 && starts(options, "async")) ok = n == 0;
    if (!ok)
      return "This option of an ffmpeg source is not possible through the package. Allowed are video (copy, h264, "
             "h265, mjpeg), audio (copy, aac, opus, mp3, g722, pcma, pcmu, pcm, pcml, some with /8000, /16000 or "
             "/48000), width, height, rotate, hardware and async.";
    options += len;
    if (*options == '#') options++;
  }
  return NULL;
}

/* NULL when the source may be used, else why not. `own` is the name of the stream it is for. */
static const char *check_source(const char *source, const char *own, const kit_json *streams) {
  static const char *const kinds[] = {"rtsp",  "rtsps", "rtspx", "rtmp",       "rtmps",     "http",   "https",
                                      "onvif", "ffmpeg", "webrtc", "dvrip",    "bubble",    "tapo",   "vigi",
                                      "kasa",  "isapi", "doorbird", "multitrans", "eseecloud", "gopro", NULL};
  for (const char *c = source; *c; c++) {
    if (*c <= ' ' || *c > '~' || is_in(*c, "\"'\\`<>|^"))
      return "A source is one address without spaces, quotes or special characters; write them percent-encoded.";
    if (*c == '{') {
      if (starts(c, USER)) c += sizeof USER - 2;
      else if (starts(c, PASSWORD)) c += sizeof PASSWORD - 2;
      else return "In a source only the placeholders {user} and {password} are possible.";
    } else if (*c == '}') {
      return "In a source only the placeholders {user} and {password} are possible.";
    }
  }
  size_t scheme = strcspn(source, ":");
  if (!source[scheme] || !one_of(source, scheme, kinds))
    return "This kind of source is not possible through the package. Allowed are rtsp, rtsps, rtspx, rtmp, rtmps, "
           "http, https, onvif, ffmpeg, webrtc, dvrip, bubble, tapo, vigi, kasa, isapi, doorbird, multitrans, "
           "eseecloud and gopro. Sources that run commands (exec, echo, expr) or need a pairing are set up in go2rtc "
           "itself.";
  int placeholders = strstr(source, USER) || strstr(source, PASSWORD);
  if (strstr(source, USER) && !*camera_user)
    return "{user} needs the user name of the cameras in the settings of the package.";
  if (strstr(source, PASSWORD) && !*camera_password)
    return "{password} needs the password of the cameras in the settings of the package.";

  const char *host = strstr(source, "://");
  if (starts(source, "ffmpeg:")) {
    const char *input = source + 7;
    size_t n = strcspn(input, "#");
    if (input[n]) {
      const char *problem = check_ffmpeg_options(input + n + 1);
      if (problem) return problem;
    }
    static const char *const inputs[] = {"rtsp", "rtsps", "http", "https", "rtmp", NULL};
    if (!host || host > input + n) {
      const char *name = copy(input, n);
      if (n && (!strcmp(name, own) || kit_json_get(streams, name))) return NULL;
      return "After ffmpeg: comes the name of a stream or an address with rtsp, rtsps, http, https or rtmp. Files "
             "and devices of the server are not possible through the package.";
    }
    if (!one_of(input, (size_t)(host - input), inputs))
      return "After ffmpeg: comes the name of a stream or an address with rtsp, rtsps, http, https or rtmp.";
  }
  if (!host) return "The source needs an address, for example rtsp://192.168.1.20/stream1.";
  if (strstr(host + 3, "://")) return "A source has only one address.";

  host += 3;
  size_t authority = strcspn(host, "/?#");
  size_t at = authority;
  while (at > 0 && host[at - 1] != '@') at--;
  if (at > 0) {
    const char *sign_in = copy(host, at - 1);
    const char *colon = strchr(sign_in, ':');
    const char *secret = colon ? colon + 1 : sign_in;
    if (strcmp(secret, PASSWORD) && (colon || strcmp(secret, USER)))
      return "A source must not hold a password: it would end up in the conversation and the log. The person enters the "
             "sign-in of the cameras in the settings of the package; write rtsp://{user}:{password}@… here.";
  }
  for (const char *e = strchr(host + at, '='); e; e = strchr(e + 1, '=')) {
    if (!secret_name(source, e)) continue;
    size_t n = (size_t)(value_end(source, e) - e - 1);
    if (n && (n != sizeof PASSWORD - 1 || strncmp(e + 1, PASSWORD, n)))
      return "A source must not hold a password, key or header: it would end up in the conversation and the log. The "
             "person enters the sign-in of the cameras in the settings of the package; write {password} here.";
  }
  size_t host_end = authority;
  const char *name = host + at;
  size_t n = *name == '[' ? strcspn(name, "]") + 1 : strcspn(name, ":/?#");
  if (name + n > host + host_end || n == 0) return "The source needs an address, for example rtsp://192.168.1.20/stream1.";
  if (placeholders && !is_home_host(name, n))
    return "{user} and {password} go only to cameras in the home network: use the IP address of the camera (10.…, "
           "172.16.… to 172.31.…, 192.168.…) or a name such as camera.local.";
  return NULL;
}

/* The source with the sign-in of the settings in place of the placeholders. */
static const char *filled(const char *source) {
  kit_text t = kit_text_new(SIZE_MAX);
  while (*source) {
    if (starts(source, USER)) {
      add_encoded(&t, camera_user);
      source += sizeof USER - 1;
    } else if (starts(source, PASSWORD)) {
      add_encoded(&t, camera_password);
      source += sizeof PASSWORD - 1;
    } else {
      kit_add_bytes(&t, source++, 1);
    }
  }
  return t.data;
}

static int32_t cameras_find(const kit_json *input) {
  const char *kind = json_str(input, "kind");
  const char *camera = json_str(input, "address");
  const char *path = "/onvif";
  kit_text asked = kit_text_new(SIZE_MAX), known = kit_text_new(SIZE_MAX);
  if (*camera) {
    if (*kind && strcmp(kind, "onvif")) return say("address works only with onvif.");
    size_t n = *camera == '[' ? strcspn(camera, "]") + 1 : strcspn(camera, ":");
    const char *port = strlen(camera) > n ? camera + n : "";
    if (!is_home_host(camera, n) || (*port && (*port != ':' || !port[1] || strspn(port + 1, DIGITS) != strlen(port + 1))))
      return say("address is the IP address of a camera in the home network, with its ONVIF port if it is not 80, for "
                 "example 192.168.1.20:8000.");
    kit_addf(&known, "onvif://%s%s", *camera_user ? "{user}:{password}@" : "", camera);
    kit_text query = kit_text_new(SIZE_MAX);
    kit_add(&asked, filled(known.data));
    kit_addf(&query, "/onvif?src=%s", encoded(asked.data));
    path = query.data;
  } else if (!strcmp(kind, "homekit")) {
    path = "/discovery/homekit";
  } else if (!strcmp(kind, "dvrip")) {
    path = "/dvrip";
  }
  int32_t status;
  const kit_json *answer = get(path, &status);
  if (!answer && status == 404) {
    /* go2rtc answers 404 both for "nothing found" and for an unknown path. */
    if (strstr(reason(), "no sources")) {
      kit_result("go2rtc found no cameras. It sees only its own network; in Docker it needs the network mode host.");
      return 0;
    }
    return explain(status);
  }
  if (!answer && status == 500 && *camera) {
    kit_text t = kit_text_new(2000);
    kit_addf(&t, "The camera does not answer over ONVIF: %s", reason());
    return say(t.data);
  }
  if (!answer) return explain(status);
  const kit_json *sources = kit_json_get(answer, "sources");
  kit_text t = kit_text_new(ANSWER_MAX);
  kit_addf(&t, "%zu found:\n", kit_json_count(sources));
  for (const kit_json *s = kit_json_first(sources); s; s = kit_json_next(s)) {
    const char *url = json_str(s, "url");
    kit_addf(&t, "- %s", clean(json_str(s, "name")));
    if (*json_str(s, "info")) kit_addf(&t, " (%s)", clean(json_str(s, "info")));
    if (asked.len && starts(url, asked.data)) kit_addf(&t, ": %s%s", known.data, clean(url + asked.len));
    else if (*url) kit_addf(&t, ": %s", clean(url));
    if (strlen(json_str(s, "location")) > 1) kit_addf(&t, ", already the stream %s", clean(json_str(s, "location")));
    kit_add(&t, "\n");
  }
  return finish(&t);
}

/* ---- Changes ---- */

static int preview;

/* Puts "Would add"/"Added" at the start. */
static void headline(kit_text *t, const char *would, const char *did) { kit_add(t, preview ? would : did); }

/* What to tell when go2rtc took a change but answered with an error: it changes itself first, then its file. */
static int32_t not_saved(const char *what) {
  kit_text t = kit_text_new(2000);
  kit_addf(&t, "%s, but go2rtc could not write its configuration (%s). The change is gone when go2rtc restarts.", what,
           reason());
  return say(t.data);
}

static int32_t keep_connected(const char *name, const char *query) {
  kit_text path = kit_text_new(SIZE_MAX);
  kit_addf(&path, "/preload?src=%s&%s", encoded(name), query);
  return request("PUT", path.data);
}

static int32_t end_preload(const char *name) {
  kit_text path = kit_text_new(SIZE_MAX);
  kit_addf(&path, "/preload?src=%s", encoded(name));
  return request("DELETE", path.data);
}

static int32_t streams_change(const kit_json *input) {
  const char *action = json_str(input, "action");
  const char *name = json_str(input, "name");
  int adding = !strcmp(action, "add"), removing = !strcmp(action, "remove");
  const kit_json *list = kit_json_get(input, "sources");
  size_t count = kit_json_count(list);
  int32_t status;
  const kit_json *all = get("/streams", &status);
  if (!all) return explain(status);
  const kit_json *now = kit_json_get(all, name);
  if (adding && now) return say("There is already a stream with this name. Use update to change it.");
  if (!adding && !now) return say("No stream with this name. streams.list shows them.");
  if (adding && (!is_alnum(*name) || strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-.") !=
                                         strlen(name)))
    return say("The name of a stream has only letters, digits, _, - and . and starts with a letter or digit.");
  if (removing && count) return say("remove takes no sources; it removes the whole stream.");
  if (!removing && (count < 1 || count > SOURCES_MAX)) return say("sources needs 1 to 8 sources.");
  for (const kit_json *s = kit_json_first(list); s; s = kit_json_next(s)) {
    const char *problem = check_source(kit_json_text(s, ""), name, all);
    if (!problem) continue;
    kit_text t = kit_text_new(4000);
    kit_addf(&t, "Nothing was changed. Source %s: %s", clean(kit_json_text(s, "")), problem);
    return say(t.data);
  }
  const kit_json *preloads = get("/preload", &status); /* missing in old versions */
  const char *preload = kit_json_text(kit_json_get(kit_json_get(preloads, name), "query"), NULL);

  kit_text t = kit_text_new(ANSWER_MAX);
  if (adding) headline(&t, "Would add the stream ", "Added the stream ");
  else if (removing) headline(&t, "Would remove the stream ", "Removed the stream ");
  else headline(&t, "Would change the stream ", "Changed the stream ");
  kit_addf(&t, "%s.\n", name);
  if (now) {
    kit_add(&t, removing ? "Its sources:\n" : "Sources before:\n");
    add_sources(&t, now);
  }
  if (!removing) {
    kit_add(&t, adding ? "Sources:\n" : "Sources after:\n");
    for (const kit_json *s = kit_json_first(list); s; s = kit_json_next(s))
      kit_addf(&t, "- %s\n", kit_json_text(s, "")); /* checked: holds no secret, only placeholders */
  }
  if (now && viewers(now)) {
    kit_add(&t, "Right now: ");
    add_viewers(&t, viewers(now));
    kit_add(&t, removing ? "; nobody can connect again.\n" : "; they see the new sources after connecting again.\n");
  }
  if (removing) {
    if (preload) kit_add(&t, "It is no longer kept connected either.\n");
    if (preview) kit_add(&t, "Passwords in its sources are gone with it; apps and dashboards that use it lose the picture.\n");
  }
  if (preview) return finish(&t);

  if (removing && preload) {
    status = end_preload(name);
    if (status != 200 && status != 500) return explain(status);
  }
  kit_text path = kit_text_new(SIZE_MAX);
  if (removing) {
    kit_addf(&path, "/streams?src=%s", encoded(name));
  } else {
    kit_addf(&path, "/streams?name=%s", encoded(name));
    for (const kit_json *s = kit_json_first(list); s; s = kit_json_next(s))
      kit_addf(&path, "&src=%s", encoded(filled(kit_json_text(s, ""))));
  }
  status = request(removing ? "DELETE" : "PUT", path.data);
  if (status == 400) {
    const char *why = reason();
    if (starts(why, "streams:")) {
      kit_text no = kit_text_new(2000);
      kit_addf(&no, "go2rtc refused it, nothing was changed: %s", why);
      return say(no.data);
    }
    return not_saved(removing ? "The stream is removed" : adding ? "The stream is added" : "The stream is changed");
  }
  if (status != 200) return explain(status);
  const kit_json *after = get("/streams", &status);
  if (!after) return explain(status);
  int there = kit_json_get(after, name) != NULL;
  if (there == removing)
    return say("go2rtc took the change, but the streams did not change. Look at log.list.");
  if (now && !removing && preload && keep_connected(name, *preload ? preload : "video&audio") != 200)
    kit_addf(&t, "It could not be kept connected with the new sources: %s\n", reason());
  if (!removing) kit_add(&t, "Whether the camera answers shows streams.get with check: true.\n");
  return finish(&t);
}

static int32_t streams_keep(const kit_json *input) {
  const char *name = json_str(input, "name");
  int on = kit_json_bool(kit_json_get(input, "on"), 0);
  int32_t status;
  const kit_json *all = get("/streams", &status);
  if (!all) return explain(status);
  if (!kit_json_get(all, name)) return say("No stream with this name. streams.list shows them.");
  const kit_json *preloads = get("/preload", &status);
  if (!preloads) return status == 404 ? say("This go2rtc is too old to keep streams connected.") : explain(status);
  int already = kit_json_get(preloads, name) != NULL;
  kit_text t = kit_text_new(ANSWER_MAX);
  if (already == on) {
    kit_addf(&t, "The stream %s is %s kept connected; nothing to change.", clean(name), on ? "already" : "not");
    return finish(&t);
  }
  if (on) headline(&t, "Would keep the stream ", "Keeps the stream ");
  else headline(&t, "Would no longer keep the stream ", "No longer keeps the stream ");
  kit_addf(&t, "%s connected.%s", clean(name),
           on ? " The picture then comes at once, but the camera sends all the time." : " go2rtc connects only while somebody watches.");
  if (preview) return finish(&t);
  status = on ? keep_connected(name, "video&audio") : end_preload(name);
  if (status == 500) {
    const kit_json *after = get("/preload", &status);
    if (after && (kit_json_get(after, name) != NULL) == on)
      return say("Done, but go2rtc could not write its configuration. The change is gone when go2rtc restarts.");
    return say("Nothing was changed: the camera does not answer. streams.get with check: true shows why.");
  }
  if (status != 200) return explain(status);
  return finish(&t);
}

static int32_t streams_play(const kit_json *input) {
  const char *action = json_str(input, "action");
  const char *name = json_str(input, "name");
  const char *text = json_str(input, "text");
  const char *url = json_str(input, "url");
  int32_t status;
  const kit_json *all = get("/streams", &status);
  if (!all) return explain(status);
  if (!kit_json_get(all, name)) return say("No stream with this name. streams.list shows them.");
  kit_text t = kit_text_new(ANSWER_MAX), path = kit_text_new(SIZE_MAX);
  if (!strcmp(action, "say")) {
    if (!*text || *url) return say("say needs text and no url.");
    /* go2rtc refuses quotes and backslashes in the text. */
    char *spoken = copy(text, strlen(text));
    kit_text plain = kit_text_new(SIZE_MAX);
    for (char *c = spoken; *c; c++) {
      if (*c == '\\' || *c == '"') continue;
      if (*c == '\'') kit_add(&plain, "’");
      else kit_add_bytes(&plain, (unsigned char)*c < ' ' ? " " : c, 1);
    }
    headline(&t, "Would say on the camera ", "Says on the camera ");
    kit_addf(&t, "%s: %s", clean(name), plain.data);
    kit_addf(&path, "/ffmpeg?dst=%s&text=%s", encoded(name), encoded(plain.data));
  } else if (!strcmp(action, "play")) {
    if (!*url || *text) return say("play needs url and no text.");
    if (!starts(url, "http://") && !starts(url, "https://")) return say("url is an address with http or https.");
    for (const char *c = url; *c; c++)
      if (*c <= ' ' || *c > '~' || is_in(*c, "\"'\\`<>|^{}#"))
        return say("url must not hold spaces, quotes, # or special characters; write them percent-encoded.");
    headline(&t, "Would play on the camera ", "Plays on the camera ");
    kit_addf(&t, "%s: %s", clean(name), clean(url));
    kit_addf(&path, "/ffmpeg?dst=%s&file=%s", encoded(name), encoded(url));
  } else {
    if (*url || *text) return say("stop takes neither text nor url.");
    headline(&t, "Would stop what plays on the camera ", "Stopped what played on the camera ");
    kit_addf(&t, "%s.", clean(name));
    kit_addf(&path, "/streams?dst=%s&src=", encoded(name));
  }
  if (preview) return finish(&t);
  status = request("POST", path.data);
  if (status == 500) {
    const char *why = reason();
    kit_text no = kit_text_new(2000);
    if (strstr(why, "can't find consumer"))
      kit_add(&no, "Nothing was played: the camera does not answer or has no speaker go2rtc can use.");
    else kit_addf(&no, "Nothing was played: %s", why);
    return say(no.data);
  }
  if (status != 200) return explain(status);
  return finish(&t);
}

static int32_t app_restart(void) {
  int32_t status;
  const kit_json *all = get("/streams", &status);
  if (!all) return explain(status);
  int watching = 0;
  for (const kit_json *s = kit_json_first(all); s; s = kit_json_next(s)) watching += viewers(s);
  kit_text t = kit_text_new(ANSWER_MAX);
  headline(&t, "Would restart go2rtc. All streams break off for a few seconds; right now: ",
           "go2rtc restarts. All streams break off for a few seconds; before the restart: ");
  add_viewers(&t, watching);
  kit_add(&t, ".");
  if (preview) return finish(&t);
  status = request("POST", "/restart");
  if (status != 200 && status != -4) return explain(status); /* -4: it went down before it answered */
  if (status == -4) return say("go2rtc broke off the connection, probably because it restarts. Look at system.info in a moment.");
  return finish(&t);
}

/* ---- Calls ---- */

KIT_EVENT(json, len) {
  (void)json;
  (void)len;
  return 0;
}

KIT_ACTION(json, len) {
  const kit_json *call = kit_json_read(json, len);
  const kit_json *settings = kit_json_get(call, "settings");
  const kit_json *input = kit_json_get(call, "input");
  const char *tool = json_str(call, "tool");
  preview = kit_json_bool(kit_json_get(call, "preview"), 0);
  address = json_str(settings, "address");
  address_length = (int)strlen(address);
  while (address_length > 0 && address[address_length - 1] == '/') address_length--;
  camera_user = json_str(settings, "camera_user");
  camera_password = json_str(settings, "camera_password");
  if (!address_length) return say("Enter the address of go2rtc in the settings of the package first.");
  if (*json_str(settings, "username"))
    authorization = basic(json_str(settings, "username"), json_str(settings, "password"));

  if (!strcmp(tool, "system.info")) return system_info();
  if (!strcmp(tool, "streams.list")) return streams_list(input);
  if (!strcmp(tool, "streams.get")) return streams_get(input);
  if (!strcmp(tool, "cameras.find")) return cameras_find(input);
  if (!strcmp(tool, "log.list")) return log_list(input);
  if (!strcmp(tool, "streams.change")) return streams_change(input);
  if (!strcmp(tool, "streams.keep")) return streams_keep(input);
  if (!strcmp(tool, "streams.play")) return streams_play(input);
  if (!strcmp(tool, "app.restart")) return app_restart();
  return kit_fail(1, "unknown tool \"%s\"", tool);
}
