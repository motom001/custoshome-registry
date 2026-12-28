/*
 * The jellyfin package of CustosHome: reads a Jellyfin media server in the home network through its REST API, with
 * an API key, never through a cloud. Every tool is kind "read" and every request is a GET.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"sessions.list","input":{...},"preview":false,
 *    "settings":{"address":"http://192.168.1.50:8096","api_key":"…"}}
 * and gets {"text": "…", "data": {…}} through `result`: the same content for the assistant and as data.
 *
 * The key goes in the header `Authorization: MediaBrowser Token="…"`, the way Jellyfin 10.11 and 12 expect; the
 * older X-Emby-Token is off by default since Jellyfin 12. Jellyfin counts durations in ticks of 100 ns.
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

/* Sends {"text": text, "data": data}. failed: the tool could not do its job, the text says why
 * ("failed": true, ABI of @basis-app/packages). */
static int32_t send_answer(Text *text, Text *data, int failed) {
  if (text->cut) {
    static const char more[] = "\n… (shortened: search by name or kind)";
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

/* ---- The REST API of Jellyfin ---- */

static const char *address;
static const char *api_key;

/* GET <address><path> with the API key; the parsed answer, or NULL with *status set (0: not JSON). */
static JValue *get(const char *path, int32_t *status) {
  Text request = {0}, url = {0}, auth = {0};
  add(&url, "%s%s", address, path);
  add(&auth, "MediaBrowser Token=\"%s\"", api_key);
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"method\":\"GET\",\"headers\":{\"Accept\":\"application/json\",\"Authorization\":");
  jstr(&request, auth.s);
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
  if (status == 401) return say("Jellyfin does not accept the API key (401). Check it under Settings of the package.");
  if (status == 403) return say("Jellyfin refuses this (403). The API key must come from the dashboard, API Keys.");
  if (status == 404) return say("Jellyfin does not know this (404). Is the address the one of Jellyfin?");
  if (status == 0) return say("Jellyfin answered something that is not JSON. Is the address the one of Jellyfin?");
  if (status < 0) return say("Jellyfin cannot be reached at the address in the settings.");
  char m[80];
  snprintf(m, sizeof m, "Jellyfin answered %d.", (int)status);
  return say(m);
}

/* A duration in ticks (100 ns) as "1:42" (hours:minutes) or "42 min". */
static void ticks_text(Text *t, double ticks) {
  long minutes = (long)(ticks / 600000000.0);
  if (minutes >= 60) add(t, "%ld:%02ld h", minutes / 60, minutes % 60);
  else add(t, "%ld min", minutes);
}

static void null_or_str(Text *d, const char *s) {
  if (s && *s) jstr(d, s);
  else put(d, "null", 4);
}

/* Kinds of item the tools know, and Jellyfin's name for them. */
typedef struct {
  const char *kind, *jellyfin;
} Kind;
static const Kind KINDS[] = {
    {"movie", "Movie"}, {"series", "Series"},     {"episode", "Episode"}, {"album", "MusicAlbum"},
    {"song", "Audio"},  {"book", "Book"},         {"video", "Video"},     {"artist", "MusicArtist"},
    {"photo", "Photo"}, {"recording", "Recording"},
};
#define KIND_COUNT (sizeof KINDS / sizeof KINDS[0])

static const char *jellyfin_kind(const char *kind) {
  for (size_t i = 0; i < KIND_COUNT; i++)
    if (!strcmp(KINDS[i].kind, kind)) return KINDS[i].jellyfin;
  return NULL;
}

static const char *kind_of(const char *jellyfin) {
  for (size_t i = 0; i < KIND_COUNT; i++)
    if (!strcmp(KINDS[i].jellyfin, jellyfin)) return KINDS[i].kind;
  return "other";
}

/* "Series – S2E4 Name" for an episode, "Name (2019)" for others. */
static void item_name(Text *t, const JValue *item) {
  const char *type = json_str(item, "Type", "");
  const char *series = json_str(item, "SeriesName", NULL);
  if (!strcmp(type, "Episode") && series) {
    add(t, "%s – ", series);
    double season = json_num(item, "ParentIndexNumber", -1), episode = json_num(item, "IndexNumber", -1);
    if (season >= 0 && episode >= 0) add(t, "S%.0fE%.0f ", season, episode);
  } else if (!strcmp(type, "Audio") && json_str(item, "AlbumArtist", NULL)) {
    add(t, "%s – ", json_str(item, "AlbumArtist", ""));
  }
  add(t, "%s", json_str(item, "Name", "?"));
  double year = json_num(item, "ProductionYear", 0);
  if (year > 0 && strcmp(type, "Episode")) add(t, " (%.0f)", year);
}

static void item_json(Text *d, const JValue *item, int first) {
  add(d, first ? "{\"id\":" : ",{\"id\":");
  jstr(d, json_str(item, "Id", "?"));
  add(d, ",\"name\":");
  jstr(d, json_str(item, "Name", "?"));
  add(d, ",\"kind\":");
  jstr(d, kind_of(json_str(item, "Type", "")));
  add(d, ",\"series\":");
  null_or_str(d, json_str(item, "SeriesName", NULL));
  add(d, ",\"season\":");
  JValue *s = json_get(item, "ParentIndexNumber");
  if (s && s->type == J_NUMBER && !strcmp(json_str(item, "Type", ""), "Episode")) jnum(d, s->number);
  else put(d, "null", 4);
  add(d, ",\"episode\":");
  JValue *e = json_get(item, "IndexNumber");
  if (e && e->type == J_NUMBER && !strcmp(json_str(item, "Type", ""), "Episode")) jnum(d, e->number);
  else put(d, "null", 4);
  add(d, ",\"year\":");
  JValue *y = json_get(item, "ProductionYear");
  if (y && y->type == J_NUMBER) jnum(d, y->number);
  else put(d, "null", 4);
  add(d, ",\"minutes\":");
  double ticks = json_num(item, "RunTimeTicks", -1);
  if (ticks >= 0) jnum(d, floor(ticks / 600000000.0));
  else put(d, "null", 4);
  add(d, ",\"rating\":");
  JValue *r = json_get(item, "CommunityRating");
  if (r && r->type == J_NUMBER) jnum(d, round(r->number * 10) / 10);
  else put(d, "null", 4);
  const char *added = json_str(item, "DateCreated", NULL);
  if (added) {
    add(d, ",\"added\":");
    jstr(d, added);
  }
  add(d, "}");
}

/* Lists items of an /Items answer as text and data. */
static int32_t items_answer(const JValue *page, const char *heading, const char *none, int with_added) {
  JValue *items = json_get(page, "Items");
  Text t = {0}, d = {0}, lines = {0};
  int count = 0;
  add(&d, "{\"items\":[");
  for (JValue *i = items ? items->child : NULL; i; i = i->next) {
    item_json(&d, i, !count);
    add(&lines, "- ");
    item_name(&lines, i);
    add(&lines, ", %s", kind_of(json_str(i, "Type", "")));
    double ticks = json_num(i, "RunTimeTicks", -1);
    if (ticks > 0) {
      add(&lines, ", ");
      ticks_text(&lines, ticks);
    }
    const char *added = json_str(i, "DateCreated", NULL);
    if (with_added && added) add(&lines, ", added %.10s", added);
    add(&lines, "\n");
    count++;
  }
  double total = json_num(page, "TotalRecordCount", count);
  add(&d, "],\"total\":");
  jnum(&d, total);
  add(&d, "}");
  if (!count) add(&t, "%s", none);
  else {
    add(&t, "%s: %d", heading, count);
    if (total > count) add(&t, " of %.0f", total);
    add(&t, "\n");
    put(&t, lines.s, lines.len);
    if (lines.cut) t.cut = 1;
  }
  return answer(&t, &d);
}

/* Adds "&includeItemTypes=…" for a kind, or the default list. 0 if the kind is unknown. */
static int add_types(Text *path, const char *kind, const char *fallback) {
  if (!kind || !*kind) {
    add(path, "&includeItemTypes=%s", fallback);
    return 1;
  }
  const char *j = jellyfin_kind(kind);
  if (!j) return 0;
  add(path, "&includeItemTypes=%s", j);
  return 1;
}

static int limit_of(const JValue *input, int fallback) {
  double limit = json_num(input, "limit", fallback);
  if (limit < 1) limit = 1;
  if (limit > 100) limit = 100;
  return (int)limit;
}

#define ITEM_FIELDS "&fields=ProductionYear,DateCreated"

/* ---- Tools ---- */

static int32_t items_search(const JValue *input) {
  const char *query = json_str(input, "query", NULL);
  if (!query || !*query) return say("Give part of a name to search for.");
  Text path = {0};
  add(&path, "/Items?recursive=true&limit=%d&sortBy=SortName&searchTerm=", limit_of(input, 20));
  query_part(&path, query);
  if (!add_types(&path, json_str(input, "kind", NULL), "Movie,Series,Episode,MusicAlbum,Audio,MusicArtist,Book"))
    return say("Unknown kind.");
  add(&path, ITEM_FIELDS);
  int32_t status;
  JValue *page = get(path.s, &status);
  if (!page) return explain(status);
  return items_answer(page, "Found", "Nothing in the library fits.", 0);
}

static int32_t items_latest(const JValue *input) {
  Text path = {0};
  add(&path, "/Items?recursive=true&limit=%d&sortBy=DateCreated&sortOrder=Descending", limit_of(input, 20));
  if (!add_types(&path, json_str(input, "kind", NULL), "Movie,Episode,MusicAlbum")) return say("Unknown kind.");
  add(&path, ITEM_FIELDS);
  int32_t status;
  JValue *page = get(path.s, &status);
  if (!page) return explain(status);
  return items_answer(page, "Added last", "Nothing added yet.", 1);
}

static int32_t libraries_list(void) {
  int32_t status;
  JValue *folders = get("/Library/VirtualFolders", &status);
  if (!folders) return explain(status);
  Text t = {0}, d = {0}, lines = {0};
  int count = 0;
  add(&d, "{\"libraries\":[");
  for (JValue *f = folders->child; f; f = f->next) {
    const char *type = json_str(f, "CollectionType", "mixed");
    const char *refresh = json_str(f, "RefreshStatus", NULL);
    JValue *locations = json_get(f, "Locations");
    add(&lines, "- %s (%s): ", json_str(f, "Name", "?"), type);
    add(&d, count ? ",{\"id\":" : "{\"id\":");
    jstr(&d, json_str(f, "ItemId", "?"));
    add(&d, ",\"name\":");
    jstr(&d, json_str(f, "Name", "?"));
    add(&d, ",\"type\":");
    jstr(&d, type);
    add(&d, ",\"folders\":[");
    int n = 0;
    for (JValue *l = locations ? locations->child : NULL; l; l = l->next) {
      if (l->type != J_STRING) continue;
      add(&lines, n ? ", %s" : "%s", l->string);
      add(&d, n ? "," : "");
      jstr(&d, l->string);
      n++;
    }
    if (!n) add(&lines, "no folder");
    if (refresh && strcmp(refresh, "Idle")) add(&lines, ", scan: %s", refresh);
    add(&lines, "\n");
    add(&d, "],\"scan\":");
    null_or_str(&d, refresh);
    add(&d, "}");
    count++;
  }
  add(&d, "]}");
  if (!count) add(&t, "Jellyfin has no libraries yet.");
  else {
    add(&t, "%d %s:\n", count, count == 1 ? "library" : "libraries");
    put(&t, lines.s, lines.len);
    if (lines.cut) t.cut = 1;
  }
  return answer(&t, &d);
}

static int32_t sessions_list(void) {
  int32_t status;
  JValue *sessions = get("/Sessions?activeWithinSeconds=960", &status);
  if (!sessions) return explain(status);
  Text t = {0}, d = {0}, lines = {0};
  int count = 0, playing = 0;
  add(&d, "{\"sessions\":[");
  for (JValue *s = sessions->child; s; s = s->next) {
    JValue *item = json_get(s, "NowPlayingItem");
    JValue *state = json_get(s, "PlayState");
    const char *user = json_str(s, "UserName", NULL);
    const char *client = json_str(s, "Client", "?");
    const char *device = json_str(s, "DeviceName", "?");
    int paused = json_true(state, "IsPaused");
    const char *method = json_str(state, "PlayMethod", NULL);
    add(&d, count ? ",{\"user\":" : "{\"user\":");
    null_or_str(&d, user);
    add(&d, ",\"client\":");
    jstr(&d, client);
    add(&d, ",\"device\":");
    jstr(&d, device);
    add(&d, ",\"playing\":");
    if (item) {
      playing++;
      double position = json_num(state, "PositionTicks", 0), length = json_num(item, "RunTimeTicks", 0);
      add(&lines, "- %s on %s (%s): ", user ? user : "someone", device, client);
      item_name(&lines, item);
      if (length > 0) add(&lines, ", %.0f%%", position * 100 / length);
      if (paused) add(&lines, ", paused");
      if (method && !strcmp(method, "Transcode")) add(&lines, ", transcoding");
      add(&lines, "\n");
      item_json(&d, item, 1);
      add(&d, ",\"position_minutes\":");
      jnum(&d, floor(position / 600000000.0));
      add(&d, ",\"paused\":%s,\"method\":", paused ? "true" : "false");
      null_or_str(&d, method);
    } else {
      put(&d, "null", 4);
    }
    add(&d, "}");
    count++;
  }
  add(&d, "]}");
  if (!playing) add(&t, "Nothing is playing. %d %s connected.", count, count == 1 ? "client is" : "clients are");
  else {
    add(&t, "%d playing, %d %s connected:\n", playing, count, count == 1 ? "client" : "clients");
    put(&t, lines.s, lines.len);
    if (lines.cut) t.cut = 1;
  }
  return answer(&t, &d);
}

static int32_t tasks_list(void) {
  int32_t status;
  JValue *tasks = get("/ScheduledTasks?isHidden=false", &status);
  if (!tasks) return explain(status);
  Text t = {0}, d = {0}, lines = {0};
  int count = 0, failed = 0, running = 0;
  add(&d, "{\"tasks\":[");
  for (JValue *k = tasks->child; k; k = k->next) {
    const char *state = json_str(k, "State", "Idle");
    JValue *last = json_get(k, "LastExecutionResult");
    const char *result = json_str(last, "Status", NULL);
    const char *ended = json_str(last, "EndTimeUtc", NULL);
    int bad = result && strcmp(result, "Completed") && strcmp(result, "Cancelled");
    int is_running = !strcmp(state, "Running");
    failed += bad;
    running += is_running;
    add(&lines, "- %s (%s): ", json_str(k, "Name", "?"), json_str(k, "Category", "?"));
    if (is_running) add(&lines, "running, %.0f%%", json_num(k, "CurrentProgressPercentage", 0));
    else if (result) add(&lines, "last %s %.16s", result, ended ? ended : "");
    else add(&lines, "never ran");
    add(&lines, "\n");
    add(&d, count ? ",{\"name\":" : "{\"name\":");
    jstr(&d, json_str(k, "Name", "?"));
    add(&d, ",\"category\":");
    jstr(&d, json_str(k, "Category", "?"));
    add(&d, ",\"state\":");
    jstr(&d, state);
    add(&d, ",\"last\":");
    null_or_str(&d, result);
    add(&d, ",\"ended\":");
    null_or_str(&d, ended);
    add(&d, "}");
    count++;
  }
  add(&d, "]}");
  add(&t, "%d tasks, %d running, %d failed last time:\n", count, running, failed);
  put(&t, lines.s ? lines.s : "", lines.len);
  if (lines.cut) t.cut = 1;
  return answer(&t, &d);
}

static int32_t system_info(void) {
  int32_t status;
  JValue *info = get("/System/Info", &status);
  if (!info) return explain(status);
  JValue *counts = get("/Items/Counts", &status);
  JValue *sessions = get("/Sessions?activeWithinSeconds=960", &status);
  const char *name = json_str(info, "ServerName", "Jellyfin");
  const char *version = json_str(info, "Version", "?");
  Text t = {0}, d = {0};
  add(&t, "%s, Jellyfin %s, reachable.", name, version);
  if (json_true(info, "HasUpdateAvailable")) add(&t, " An update is available.");
  if (json_true(info, "HasPendingRestart")) add(&t, " Waits for a restart.");
  add(&t, "\n");
  add(&d, "{\"system\":\"Jellyfin\",\"name\":");
  jstr(&d, name);
  add(&d, ",\"version\":");
  jstr(&d, version);
  add(&d, ",\"reachable\":true,\"update\":%s,\"restart\":%s", json_true(info, "HasUpdateAvailable") ? "true" : "false",
      json_true(info, "HasPendingRestart") ? "true" : "false");
  if (counts) {
    static const char *const keys[][2] = {{"MovieCount", "movies"}, {"SeriesCount", "series"},
                                          {"EpisodeCount", "episodes"}, {"AlbumCount", "albums"},
                                          {"SongCount", "songs"},     {"BookCount", "books"}};
    add(&t, "Library:");
    add(&d, ",\"counts\":{");
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
      double n = json_num(counts, keys[i][0], 0);
      add(&t, "%s %.0f %s", i ? "," : "", n, keys[i][1]);
      add(&d, "%s\"%s\":", i ? "," : "", keys[i][1]);
      jnum(&d, n);
    }
    add(&t, ".\n");
    add(&d, "}");
  }
  if (sessions) {
    int count = 0, playing = 0;
    for (JValue *s = sessions->child; s; s = s->next) {
      count++;
      playing += json_get(s, "NowPlayingItem") != NULL;
    }
    add(&t, "Clients: %d connected, %d playing.\n", count, playing);
    add(&d, ",\"clients\":%d,\"playing\":%d", count, playing);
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
  api_key = json_str(settings, "api_key", NULL);
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of Jellyfin is missing in the settings of the package.");
  if (!api_key || !*api_key) return say("The API key of Jellyfin is missing in the settings of the package.");
  for (const char *p = api_key; *p; p++)
    if (*p == '"' || *p == '\\' || (unsigned char)*p < 0x21)
      return say("The API key of Jellyfin in the settings holds characters a key never has.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;

  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "sessions.list")) return sessions_list();
  if (!strcmp(tool, "libraries.list")) return libraries_list();
  if (!strcmp(tool, "items.search")) return items_search(in);
  if (!strcmp(tool, "items.latest")) return items_latest(in);
  if (!strcmp(tool, "tasks.list")) return tasks_list();
  if (!strcmp(tool, "system.info")) return system_info();
  return fail("Unknown tool.");
}
