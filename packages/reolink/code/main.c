/*
 * The reolink package of CustosHome: reads Reolink cameras, NVRs and Home Hubs in the home network through their local
 * HTTP API (/cgi-bin/api.cgi), never through the Reolink cloud. Device, channels, motion and AI detection, recordings
 * with their triggers, storage and stream addresses; every tool is kind "read".
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"device.info","input":{...},"preview":false,
 *    "settings":{"address":"http://192.168.1.50","username":"…","password":"…"}}
 * and gets plain text through `result`.
 *
 * Every call runs in a fresh module instance, so every call signs in (Login, a token), sends one POST with the Get
 * commands it needs and signs out again (Logout), so that no session of the device stays taken. The package only
 * ever sends Login, Logout, Search and the Get commands named in ALLOWED: nothing that could change a setting, move a
 * camera or delete a recording. No picture or video ever leaves the device through this package.
 */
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

/* The result may hold at most 64,000 characters; keep room for the closing line. */
#define RESULT_MAX 60000
/* Channels asked in one call at most (Reolink NVRs have up to 36). */
#define MAX_CHANNELS 64

/* ---- Text built piece by piece ---- */

typedef struct {
  char *s;
  size_t len, cap;
  int cut;
} Text;

static void put(Text *t, const char *s, size_t n) {
  if (t->cut) return;
  if (t->len + n > RESULT_MAX) {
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

/* A value for a URL query: everything but letters, digits and -._~ percent-encoded. */
static void query_part(Text *t, const char *s) {
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    unsigned char c = *p;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
        c == '.' || c == '_' || c == '~')
      put(t, (const char *)p, 1);
    else
      add(t, "%%%02X", c);
  }
}

static int32_t finish(Text *t) {
  if (t->cut) {
    static const char more[] = "\n… (shortened)";
    t->cut = 0;
    t->len = t->len > RESULT_MAX - sizeof more ? RESULT_MAX - sizeof more : t->len;
    put(t, more, sizeof more - 1);
  }
  basis_result(t->s ? t->s : "", (int32_t)t->len);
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

static int count(const JValue *array) {
  int n = 0;
  for (JValue *v = array && array->type == J_ARRAY ? array->child : NULL; v; v = v->next) n++;
  return n;
}

static JValue *nth(const JValue *array, int i) {
  for (JValue *v = array && array->type == J_ARRAY ? array->child : NULL; v; v = v->next)
    if (i-- == 0) return v;
  return NULL;
}

/* ---- The HTTP API of Reolink ---- */

static const char *address;
static const char *username;
static const char *password;
static char *token;

/* The only commands the package sends besides Login and Logout. */
static const char *const ALLOWED[] = {"GetDevInfo", "GetChannelstatus", "GetTime",  "GetNetPort",
                                      "GetHddInfo", "GetMdState",       "GetAiState", "GetEnc",
                                      "GetRecV20",  "GetUser",          "Search"};

static int allowed(const char *cmd) {
  if (!strcmp(cmd, "Login") || !strcmp(cmd, "Logout")) return 1;
  for (size_t i = 0; i < sizeof ALLOWED / sizeof ALLOWED[0]; i++)
    if (!strcmp(ALLOWED[i], cmd)) return 1;
  return 0;
}

/* Commands of one POST, built up as a JSON array. */
typedef struct {
  Text body;
  const char *first;
  int n;
} Batch;

/* Adds a command; param is a JSON object as text. */
static void cmd(Batch *b, const char *name, const char *param) {
  if (!allowed(name)) return; /* never reached: every caller names an allowed command */
  add(&b->body, "%s{\"cmd\":\"%s\",\"action\":0,\"param\":%s}", b->n ? "," : "[", name, param);
  if (!b->first) b->first = name;
  b->n++;
}

static void cmd_channel(Batch *b, const char *name, int channel) {
  char param[40];
  snprintf(param, sizeof param, "{\"channel\":%d}", channel);
  cmd(b, name, param);
}

/* POSTs the batch to <address>/cgi-bin/api.cgi; the parsed answer (an array, one entry per command), or NULL. */
static JValue *send(Batch *b, int32_t *status) {
  if (!b->n) {
    *status = -100;
    return NULL;
  }
  put(&b->body, "]", 1);
  Text url = {0};
  add(&url, "%s/cgi-bin/api.cgi?cmd=%s", address, b->first);
  if (token) {
    add(&url, "&token=");
    query_part(&url, token);
  }
  Text request = {0};
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"method\":\"POST\",\"headers\":{\"Content-Type\":\"application/json\"}}");
  *status = basis_net(request.s, (int32_t)request.len, b->body.s, (int32_t)b->body.len);
  if (*status != 200) return NULL;
  int32_t len = basis_answer_length();
  char *body = malloc((size_t)len + 1);
  if (!body) return NULL;
  size_t got = (size_t)basis_answer_read(body, len);
  body[got] = 0;
  JValue *v = json_parse(body, got);
  if (!v || v->type != J_ARRAY) {
    *status = -100;
    return NULL;
  }
  return v;
}

/* The value of the i-th answer if its code is 0, else NULL. */
static JValue *value_at(const JValue *answers, int i) {
  JValue *a = nth(answers, i);
  if (!a || json_num(a, "code", -1) != 0) return NULL;
  return json_get(a, "value");
}

/* Why the i-th command failed, from the device's own words. */
static const char *error_at(const JValue *answers, int i) {
  JValue *a = nth(answers, i);
  return json_str(json_get(a, "error"), "detail", "");
}

static int32_t explain(int32_t status) {
  if (status == -2)
    return say("The certificate of the Reolink device changed. Check and trust it again under Settings of the "
               "package.");
  if (status == -100) return say("The Reolink device sent an answer that is not its API. Is the address right?");
  if (status == 401 || status == 403) return say("The Reolink device refused the request (401).");
  if (status == 404)
    return say("The Reolink device does not know /cgi-bin/api.cgi (404). Is the address right, and is HTTP or "
               "HTTPS switched on under Network > Advanced > Port settings?");
  if (status < 0) return say("The Reolink device cannot be reached at the address in the settings.");
  char m[80];
  snprintf(m, sizeof m, "The Reolink device answered %d.", (int)status);
  return say(m);
}

/* Signs in; 0 and a token, or a result already given. */
static int login(int32_t *done) {
  Batch b = {0};
  Text param = {0};
  add(&param, "{\"User\":{\"Version\":\"0\",\"userName\":");
  jstr(&param, username);
  add(&param, ",\"password\":");
  jstr(&param, password);
  add(&param, "}}");
  cmd(&b, "Login", param.s);
  int32_t status;
  JValue *answers = send(&b, &status);
  if (!answers) {
    *done = explain(status);
    return -1;
  }
  JValue *value = value_at(answers, 0);
  const char *name = json_str(json_get(value, "Token"), "name", NULL);
  if (name && *name) {
    token = (char *)name;
    return 0;
  }
  const char *detail = error_at(answers, 0);
  if (strstr(detail, "locked"))
    *done = say("The Reolink device has locked sign-ins after too many wrong passwords. Wait a few minutes, then "
                "check the user name and password under Settings of the package.");
  else if (strstr(detail, "max session") || strstr(detail, "session"))
    *done = say("The Reolink device has no free session left (too many apps signed in). Close the Reolink app or "
                "client elsewhere, or wait an hour until old sessions run out.");
  else
    *done = say("The Reolink device does not accept the user name or password. Check them under Settings of the "
                "package.");
  return -1;
}

static void logout(void) {
  if (!token) return;
  Batch b = {0};
  cmd(&b, "Logout", "{}");
  int32_t status;
  send(&b, &status);
  token = NULL;
}

/* ---- What every tool needs: the device and its channels ---- */

typedef struct {
  int number;
  const char *name;
  int online;
  const char *model;
} Channel;

static JValue *dev;          /* value.DevInfo */
static Channel channels[MAX_CHANNELS];
static int channels_len;

/* Reads GetDevInfo and GetChannelstatus; 0, or a result already given. */
static int load_channels(int32_t *done) {
  Batch b = {0};
  cmd(&b, "GetDevInfo", "{}");
  cmd(&b, "GetChannelstatus", "{}");
  int32_t status;
  JValue *answers = send(&b, &status);
  if (!answers) {
    *done = explain(status);
    return -1;
  }
  dev = json_get(value_at(answers, 0), "DevInfo");
  if (!dev) {
    *done = say("The Reolink device does not tell this user what it is (GetDevInfo). Does the user have the right to "
                "see the device?");
    return -1;
  }
  int n = (int)json_num(dev, "channelNum", 1);
  JValue *list = json_get(value_at(answers, 1), "status");
  if (n > 1 && list && list->type == J_ARRAY) {
    for (JValue *c = list->child; c && channels_len < MAX_CHANNELS; c = c->next) {
      channels[channels_len] = (Channel){(int)json_num(c, "channel", channels_len), json_str(c, "name", ""),
                                         json_num(c, "online", 1) != 0, json_str(c, "typeInfo", "")};
      channels_len++;
    }
  } else {
    channels[channels_len++] = (Channel){0, json_str(dev, "name", ""), 1, json_str(dev, "model", "")};
  }
  return 0;
}

static Channel *channel_of(int number) {
  for (int i = 0; i < channels_len; i++)
    if (channels[i].number == number) return &channels[i];
  return NULL;
}

static void channel_text(Text *t, const Channel *c) {
  add(t, "channel %d", c->number);
  if (*c->name) add(t, " \"%s\"", c->name);
}

/* The channel asked for in input, or every channel (wanted < 0). 0, or a result already given. */
static int pick(const JValue *in, int *wanted, int32_t *done) {
  JValue *ch = json_get(in, "channel");
  *wanted = ch && ch->type == J_NUMBER ? (int)ch->number : -1;
  if (*wanted >= 0 && !channel_of(*wanted)) {
    Text t = {0};
    add(&t, "This device has no channel %d. Channels:", *wanted);
    for (int i = 0; i < channels_len; i++) add(&t, " %d%s", channels[i].number, i + 1 < channels_len ? "," : ".");
    *done = finish(&t);
    return -1;
  }
  return 0;
}

static const char *kind_of_device(void) {
  const char *type = json_str(dev, "exactType", json_str(dev, "type", ""));
  if (strstr(type, "NVR")) return "NVR";
  if (strstr(type, "HUB") || strstr(type, "Hub")) return "Home Hub";
  if (json_num(dev, "channelNum", 1) > 1) return "recorder";
  return "camera";
}

/* ---- Tools ---- */

static void ports_text(Text *t, const JValue *ports) {
  static const struct {
    const char *label, *port, *enable;
  } P[] = {{"HTTP", "httpPort", "httpEnable"},  {"HTTPS", "httpsPort", "httpsEnable"},
           {"RTSP", "rtspPort", "rtspEnable"},  {"RTMP", "rtmpPort", "rtmpEnable"},
           {"ONVIF", "onvifPort", "onvifEnable"}};
  int on = 0, off = 0;
  for (size_t i = 0; i < sizeof P / sizeof P[0]; i++) {
    if (!json_get(ports, P[i].port)) continue;
    if (json_get(ports, P[i].enable) && !json_num(ports, P[i].enable, 1)) continue;
    add(t, "%s%s %.0f", on++ ? ", " : "Ports on: ", P[i].label, json_num(ports, P[i].port, 0));
  }
  for (size_t i = 0; i < sizeof P / sizeof P[0]; i++) {
    if (!json_get(ports, P[i].port) || !json_get(ports, P[i].enable) || json_num(ports, P[i].enable, 1)) continue;
    add(t, "%s%s", off++ ? ", " : (on ? "; off: " : "Ports off: "), P[i].label);
  }
  if (on || off) add(t, ".\n");
}

static void time_value(Text *t, const JValue *time) {
  add(t, "%04.0f-%02.0f-%02.0f %02.0f:%02.0f:%02.0f", json_num(time, "year", 0), json_num(time, "mon", 0),
      json_num(time, "day", 0), json_num(time, "hour", 0), json_num(time, "min", 0), json_num(time, "sec", 0));
}

static int32_t device_info(void) {
  int32_t done;
  if (load_channels(&done)) return done;
  Batch b = {0};
  cmd(&b, "GetTime", "{}");
  cmd(&b, "GetNetPort", "{}");
  cmd(&b, "GetHddInfo", "{}");
  cmd(&b, "GetUser", "{}");
  int32_t status;
  JValue *answers = send(&b, &status);

  Text t = {0};
  add(&t, "Reolink %s %s", json_str(dev, "model", "?"), kind_of_device());
  if (*json_str(dev, "name", "")) add(&t, " \"%s\"", json_str(dev, "name", ""));
  add(&t, ", hardware %s, firmware %s.\n", json_str(dev, "hardVer", "?"), json_str(dev, "firmVer", "?"));
  int online = 0;
  for (int i = 0; i < channels_len; i++) online += channels[i].online;
  add(&t, "%d %s", channels_len, channels_len == 1 ? "channel" : "channels");
  if (channels_len > 1) add(&t, " (%d online)", online);
  JValue *hdds = json_get(value_at(answers, 2), "HddInfo");
  int disks = count(hdds);
  if (disks) add(&t, ", %d %s", disks, disks == 1 ? "storage" : "storages");
  else add(&t, ", no storage");
  add(&t, ".\n");
  JValue *time = json_get(value_at(answers, 0), "Time");
  if (time) {
    add(&t, "Time on the device: ");
    time_value(&t, time);
    add(&t, ".\n");
  }
  ports_text(&t, json_get(value_at(answers, 1), "NetPort"));
  JValue *users = json_get(value_at(answers, 3), "User");
  for (JValue *u = users && users->type == J_ARRAY ? users->child : NULL; u; u = u->next)
    if (!strcmp(json_str(u, "userName", ""), username) && !strcmp(json_str(u, "level", ""), "admin"))
      add(&t, "Note: the user of this package is an admin of the device. A user with the level \"guest\" is enough "
              "and safer.\n");
  return finish(&t);
}

static int32_t channels_list(void) {
  int32_t done;
  if (load_channels(&done)) return done;
  Text t = {0};
  add(&t, "%d %s:\n", channels_len, channels_len == 1 ? "channel" : "channels");
  for (int i = 0; i < channels_len; i++) {
    Channel *c = &channels[i];
    add(&t, "- %d", c->number);
    if (*c->name) add(&t, " \"%s\"", c->name);
    if (*c->model) add(&t, ", %s", c->model);
    add(&t, ", %s\n", c->online ? "online" : "offline");
  }
  return finish(&t);
}

/* AI types of GetAiState in words, in the order they are shown. */
static const struct {
  const char *key, *text;
} AI[] = {{"people", "person"}, {"vehicle", "vehicle"}, {"dog_cat", "animal"},
          {"face", "face"},     {"package", "package"}, {"other", "other"}};

static int32_t detection_state(const JValue *in) {
  int32_t done;
  if (load_channels(&done)) return done;
  int wanted;
  if (pick(in, &wanted, &done)) return done;
  Batch b = {0};
  int asked[MAX_CHANNELS], n = 0;
  for (int i = 0; i < channels_len; i++) {
    if ((wanted >= 0 && channels[i].number != wanted) || (wanted < 0 && !channels[i].online)) continue;
    cmd_channel(&b, "GetMdState", channels[i].number);
    cmd_channel(&b, "GetAiState", channels[i].number);
    asked[n++] = i;
  }
  if (!n) return none("No channel is online.");
  int32_t status;
  JValue *answers = send(&b, &status);
  if (!answers) return explain(status);
  Text t = {0};
  add(&t, "Detection right now:\n");
  for (int k = 0; k < n; k++) {
    Channel *c = &channels[asked[k]];
    add(&t, "- ");
    channel_text(&t, c);
    add(&t, ": ");
    JValue *md = value_at(answers, 2 * k);
    if (md) add(&t, "motion %s", json_num(md, "state", 0) ? "yes" : "no");
    else add(&t, "motion unknown");
    JValue *ai = value_at(answers, 2 * k + 1);
    int shown = 0;
    for (size_t a = 0; a < sizeof AI / sizeof AI[0]; a++) {
      JValue *v = json_get(ai, AI[a].key);
      if (!v) continue;
      int supported, state;
      if (v->type == J_NUMBER) { /* firmware before 3.0.0-494: a plain number */
        supported = 1;
        state = v->number != 0;
      } else {
        supported = json_num(v, "support", 0) != 0;
        state = json_num(v, "alarm_state", 0) != 0;
      }
      if (!supported) continue;
      add(&t, "%s %s %s", shown++ ? "," : "; AI:", AI[a].text, state ? "yes" : "no");
    }
    if (!ai) add(&t, "; no AI detection");
    add(&t, "\n");
  }
  return finish(&t);
}

/* ---- Recordings ---- */

/* Bits of the flags in a recording's file name, counted from the left of the hex value. */
enum { T_PERSON, T_VEHICLE, T_ANIMAL, T_TIMER, T_MOTION, T_DOORBELL, T_PACKAGE, T_COUNT };
static const char *const TRIGGER[T_COUNT] = {"person", "vehicle", "animal", "timer", "motion", "doorbell", "package"};

static int bit_at(const char *hex, size_t len, int position) {
  if (position < 0 || (size_t)position >= len * 4) return 0;
  char c = hex[position / 4];
  int v = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 0;
  return (v >> (3 - position % 4)) & 1;
}

/*
 * What triggered a recording, from its file name, e.g. "Mp4Record/2026-12-13/RecM02_20261213_145918_150032_6D28808_1A2B3C.mp4".
 * Reolink does not document this; the layout of the flags follows what the community found (the ReolinkLinux wiki,
 * "Figuring out the file names", and the reolink_aio library). Returns a bit set of T_*, or -1 if the name is unknown.
 */
static int triggers_of(const char *path) {
  const char *name = strrchr(path, '/');
  name = name ? name + 1 : path;
  if (strncmp(name, "Rec", 3) || strlen(name) < 7) return -1;
  char *copy = strdup(name);
  if (!copy) return -1;
  char *dot = strrchr(copy, '.');
  if (dot) *dot = 0;
  char *parts[12];
  int n = 0;
  for (char *p = strtok(copy, "_"); p && n < 12; p = strtok(NULL, "_")) parts[n++] = p;
  if (strlen(parts[0]) != 6) return -1;
  int version = (int)strtol(parts[0] + 4, NULL, 16);
  const char *hex;
  int hub = 0;
  if (n == 6) hex = parts[4];
  else if (n == 7) hex = parts[5];
  else if (n == 9) {
    hex = parts[7];
    hub = 1;
  } else
    return -1;
  size_t len = strlen(hex);
  /* person, vehicle, animal, timer, motion, doorbell, package */
  static const int CAM[T_COUNT] = {17, 19, 20, 23, 24, 26, -1};
  static const int HUB_OLD[T_COUNT] = {17, 19, 20, 23, 24, 26, 37};
  static const int HUB_V2[T_COUNT] = {17, 19, 20, 24, 25, 27, 37};
  const int *at = !hub ? CAM : version >= 2 ? HUB_V2 : HUB_OLD;
  int set = 0;
  for (int k = 0; k < T_COUNT; k++)
    if (bit_at(hex, len, at[k])) set |= 1 << k;
  return set;
}

static void size_text(Text *t, double bytes) {
  if (bytes >= 1e9) add(t, "%.1f GB", bytes / 1e9);
  else if (bytes >= 1e6) add(t, "%.1f MB", bytes / 1e6);
  else add(t, "%.0f kB", bytes / 1e3);
}

static double seconds_of(const JValue *time) {
  return json_num(time, "day", 0) * 86400 + json_num(time, "hour", 0) * 3600 + json_num(time, "min", 0) * 60 +
         json_num(time, "sec", 0);
}

static void duration_text(Text *t, double s) {
  if (s < 0) s = 0;
  if (s >= 3600) add(t, "%.0f h %.0f min", (double)((long)s / 3600), (double)(((long)s % 3600) / 60));
  else if (s >= 60) add(t, "%.0f min %.0f s", (double)((long)s / 60), (double)((long)s % 60));
  else add(t, "%.0f s", s);
}

static int32_t recordings_list(const JValue *in) {
  int32_t done;
  if (load_channels(&done)) return done;
  int wanted;
  if (pick(in, &wanted, &done)) return done;
  if (wanted < 0) wanted = channels[0].number;
  Channel *c = channel_of(wanted);
  const char *stream = json_str(in, "stream", "main");
  int limit = (int)json_num(in, "limit", 50);
  int year, mon, day;
  const char *date = json_str(in, "date", NULL);
  if (date) {
    if (sscanf(date, "%4d-%2d-%2d", &year, &mon, &day) != 3 || mon < 1 || mon > 12 || day < 1 || day > 31)
      return say("The date must look like 2026-12-13.");
  } else {
    Batch b = {0};
    cmd(&b, "GetTime", "{}");
    int32_t status;
    JValue *answers = send(&b, &status);
    JValue *time = json_get(value_at(answers, 0), "Time");
    if (!time) return say("The Reolink device does not tell its date. Ask with a date, e.g. 2026-12-13.");
    year = (int)json_num(time, "year", 0);
    mon = (int)json_num(time, "mon", 0);
    day = (int)json_num(time, "day", 0);
  }
  char param[400];
  snprintf(param, sizeof param,
           "{\"Search\":{\"channel\":%d,\"onlyStatus\":0,\"streamType\":\"%s\",\"StartTime\":{\"year\":%d,\"mon\":%d,"
           "\"day\":%d,\"hour\":0,\"min\":0,\"sec\":0},\"EndTime\":{\"year\":%d,\"mon\":%d,\"day\":%d,\"hour\":23,"
           "\"min\":59,\"sec\":59}}}",
           wanted, strcmp(stream, "sub") ? "main" : "sub", year, mon, day, year, mon, day);
  Batch b = {0};
  cmd(&b, "Search", param);
  int32_t status;
  JValue *answers = send(&b, &status);
  if (!answers) return explain(status);
  JValue *found = value_at(answers, 0);
  if (!found) {
    Text t = {0};
    add(&t, "The Reolink device cannot search recordings");
    if (*error_at(answers, 0)) add(&t, " (%s)", error_at(answers, 0));
    add(&t, ". Is there a storage, and may the user play back recordings?");
    return finish(&t);
  }
  JValue *result = json_get(found, "SearchResult");
  JValue *files = json_get(result, "File");
  int n = count(files);

  Text t = {0};
  add(&t, "Recordings of ");
  channel_text(&t, c);
  add(&t, " on %04d-%02d-%02d (%s stream): ", year, mon, day, strcmp(stream, "sub") ? "main" : "sub");
  if (!n) add(&t, "none.\n");
  else {
    int per[T_COUNT] = {0}, unknown = 0;
    for (JValue *f = files->child; f; f = f->next) {
      int set = triggers_of(json_str(f, "name", ""));
      if (set < 0) unknown++;
      for (int k = 0; k < T_COUNT; k++)
        if (set > 0 && (set & (1 << k))) per[k]++;
    }
    add(&t, "%d.", n);
    if (unknown < n) {
      int first = 1;
      for (int k = 0; k < T_COUNT; k++)
        if (per[k]) {
          add(&t, "%s%s %d", first ? " Triggered by " : ", ", TRIGGER[k], per[k]);
          first = 0;
        }
      if (!first) add(&t, ".");
    }
    add(&t, "\n");
    if (n > limit) add(&t, "The newest %d:\n", limit);
    /* The device lists them oldest first; show the newest first. */
    JValue **list = calloc((size_t)n, sizeof *list);
    if (!list) return fail("Out of memory.");
    int i = 0;
    for (JValue *f = files->child; f; f = f->next) list[i++] = f;
    for (int k = n - 1, shown = 0; k >= 0 && shown < limit; k--, shown++) {
      JValue *f = list[k];
      JValue *start = json_get(f, "StartTime"), *end = json_get(f, "EndTime");
      add(&t, "- %02.0f:%02.0f:%02.0f–%02.0f:%02.0f:%02.0f (", json_num(start, "hour", 0), json_num(start, "min", 0),
          json_num(start, "sec", 0), json_num(end, "hour", 0), json_num(end, "min", 0), json_num(end, "sec", 0));
      duration_text(&t, seconds_of(end) - seconds_of(start));
      add(&t, ")");
      int set = triggers_of(json_str(f, "name", ""));
      for (int b2 = 0, first = 1; set > 0 && b2 < T_COUNT; b2++)
        if (set & (1 << b2)) {
          add(&t, "%s%s", first ? ", " : " and ", TRIGGER[b2]);
          first = 0;
        }
      JValue *size = json_get(f, "size");
      double bytes = !size ? 0 : size->type == J_STRING ? strtod(size->string, NULL) : size->number;
      if (bytes > 0) {
        add(&t, ", ");
        size_text(&t, bytes);
      }
      add(&t, "\n");
    }
  }
  /* Days of the month with recordings: one character per day, "1" if there are any. */
  JValue *months = json_get(result, "Status");
  for (JValue *m = months && months->type == J_ARRAY ? months->child : NULL; m; m = m->next) {
    const char *table = json_str(m, "table", "");
    int first = 1;
    add(&t, "Days with recordings in %04.0f-%02.0f:", json_num(m, "year", 0), json_num(m, "mon", 0));
    for (int d = 0; table[d]; d++)
      if (table[d] == '1') {
        add(&t, "%s %d", first ? "" : ",", d + 1);
        first = 0;
      }
    add(&t, first ? " none.\n" : ".\n");
  }
  return finish(&t);
}

/* ---- Storage ---- */

static void megabytes_text(Text *t, double mb) {
  if (mb >= 1024 * 1024) add(t, "%.1f TB", mb / 1024 / 1024);
  else if (mb >= 1024) add(t, "%.1f GB", mb / 1024);
  else add(t, "%.0f MB", mb);
}

static int32_t storage_info(void) {
  int32_t done;
  if (load_channels(&done)) return done;
  Batch b = {0};
  cmd(&b, "GetHddInfo", "{}");
  for (int i = 0; i < channels_len; i++) cmd_channel(&b, "GetRecV20", channels[i].number);
  int32_t status;
  JValue *answers = send(&b, &status);
  if (!answers) return explain(status);
  Text t = {0};
  JValue *hdds = json_get(value_at(answers, 0), "HddInfo");
  int n = count(hdds);
  if (!n) add(&t, "No storage: no SD card or hard disk is in the device, or the user may not see it.\n");
  else add(&t, "%d %s:\n", n, n == 1 ? "storage" : "storages");
  for (JValue *h = n ? hdds->child : NULL; h; h = h->next) {
    double type = json_num(h, "storageType", 0);
    double capacity = json_num(h, "capacity", 0), free = json_num(h, "size", 0);
    add(&t, "- %s %.0f: ", type == 1 ? "hard disk" : type == 2 ? "SD card" : "storage", json_num(h, "number", 0));
    if (json_num(h, "format", 1) != 1) add(&t, "not formatted");
    else if (json_num(h, "mount", 1) != 1) add(&t, "not mounted");
    else {
      megabytes_text(&t, capacity);
      add(&t, ", ");
      megabytes_text(&t, free);
      add(&t, " free");
      if (capacity > 0) add(&t, " (%.0f%% used)", 100 * (1 - free / capacity));
    }
    add(&t, "\n");
  }
  int shown = 0;
  for (int i = 0; i < channels_len; i++) {
    JValue *rec = json_get(value_at(answers, 1 + i), "Rec");
    if (!rec) continue;
    if (!shown++) add(&t, "Recording:\n");
    add(&t, "- ");
    channel_text(&t, &channels[i]);
    add(&t, ": %s", json_num(rec, "enable", 0) ? "on" : "off");
    if (json_get(rec, "overwrite"))
      add(&t, ", %s", json_num(rec, "overwrite", 0) ? "overwrites the oldest when full" : "stops when full");
    if (json_num(rec, "saveDay", 0) > 0) add(&t, ", keeps %.0f days", json_num(rec, "saveDay", 0));
    add(&t, "\n");
  }
  return finish(&t);
}

/* ---- Streams ---- */

/* The host of the address, without scheme, user and port. */
static void host_of(Text *t, const char *url) {
  const char *p = strstr(url, "://");
  p = p ? p + 3 : url;
  const char *at = strchr(p, '@');
  const char *slash = strchr(p, '/');
  if (at && (!slash || at < slash)) p = at + 1;
  const char *end = p;
  if (*p == '[') { /* IPv6 */
    while (*end && *end != ']') end++;
    if (*end) end++;
  } else
    while (*end && *end != ':' && *end != '/') end++;
  put(t, p, (size_t)(end - p));
}

/* A name for go2rtc: lower case letters, digits and _. */
static void slug(Text *t, const Channel *c) {
  int any = 0, under = 0;
  for (const unsigned char *p = (const unsigned char *)c->name; *p; p++) {
    char ch = (char)*p;
    if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
    if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
      if (under && any) put(t, "_", 1);
      put(t, &ch, 1);
      any = 1;
      under = 0;
    } else
      under = 1;
  }
  if (!any) add(t, "reolink_%d", c->number);
}

static void stream_text(Text *t, const char *label, const JValue *s) {
  if (!s) return;
  add(t, "  %s: %s %s, %.0f fps, %.0f kbit/s\n", label, json_str(s, "size", "?"), json_str(s, "vType", "h264"),
      json_num(s, "frameRate", 0), json_num(s, "bitRate", 0));
}

static int32_t streams_list(const JValue *in) {
  int32_t done;
  if (load_channels(&done)) return done;
  int wanted;
  if (pick(in, &wanted, &done)) return done;
  Batch b = {0};
  cmd(&b, "GetNetPort", "{}");
  int asked[MAX_CHANNELS], n = 0;
  for (int i = 0; i < channels_len; i++) {
    if (wanted >= 0 && channels[i].number != wanted) continue;
    cmd_channel(&b, "GetEnc", channels[i].number);
    asked[n++] = i;
  }
  int32_t status;
  JValue *answers = send(&b, &status);
  if (!answers) return explain(status);
  JValue *ports = json_get(value_at(answers, 0), "NetPort");
  int rtsp_on = !json_get(ports, "rtspEnable") || json_num(ports, "rtspEnable", 1);
  int rtmp_on = !json_get(ports, "rtmpEnable") || json_num(ports, "rtmpEnable", 1);
  int rtsp = (int)json_num(ports, "rtspPort", 554), rtmp = (int)json_num(ports, "rtmpPort", 1935);
  int https = !strncmp(address, "https://", 8);
  int web = (int)json_num(ports, https ? "httpsPort" : "httpPort", https ? 443 : 80);
  Text host = {0};
  host_of(&host, address);

  Text t = {0};
  add(&t, "Streams (user and password are placeholders; the package never shows them):\n");
  const char *main_codec[MAX_CHANNELS];
  for (int k = 0; k < n; k++) {
    Channel *c = &channels[asked[k]];
    JValue *enc = json_get(value_at(answers, 1 + k), "Enc");
    JValue *main = json_get(enc, "mainStream"), *sub = json_get(enc, "subStream");
    main_codec[k] = json_str(main, "vType", "h264");
    add(&t, "- ");
    channel_text(&t, c);
    add(&t, "%s\n", c->online ? "" : " (offline)");
    stream_text(&t, "main", main);
    stream_text(&t, "sub", sub);
    if (rtsp_on) {
      add(&t, "  RTSP: rtsp://<user>:<password>@%s:%d/%sPreview_%02d_main", host.s, rtsp, main_codec[k],
          c->number + 1);
      add(&t, " and …/%sPreview_%02d_sub\n", json_str(sub, "vType", "h264"), c->number + 1);
    }
    if (rtmp_on) {
      add(&t, "  FLV: %s://%s:%d/flv?port=%d&app=bcs&stream=channel%d_main.bcs&user=<user>&password=<password>",
          https ? "https" : "http", host.s, web, rtmp, c->number);
      add(&t, " (and channel%d_sub.bcs)\n", c->number);
    }
  }
  if (!rtsp_on) add(&t, "RTSP is off on the device: switch it on under Network > Advanced > Port settings.\n");
  if (!rtmp_on) add(&t, "RTMP (and so FLV) is off on the device.\n");
  if (!rtsp_on && !rtmp_on) return finish(&t);

  /* A block for go2rtc.yaml, the bridge to WebRTC: the sub stream is H.264, which every browser plays. */
  add(&t, "\nFor go2rtc (WebRTC in the browser), go2rtc.yaml:\nstreams:\n");
  for (int k = 0; k < n; k++) {
    Channel *c = &channels[asked[k]];
    for (int s = 0; s < 2; s++) {
      const char *kind = s ? "sub" : "main";
      add(&t, "  ");
      slug(&t, c);
      add(&t, "%s:\n", s ? "_sub" : "");
      if (rtmp_on && (s || !strcmp(main_codec[k], "h264")))
        add(&t, "    - %s://%s:%d/flv?port=%d&app=bcs&stream=channel%d_%s.bcs&user=<user>&password=<password>\n",
            https ? "https" : "http", host.s, web, rtmp, c->number, kind);
      if (rtsp_on)
        add(&t, "    - rtsp://<user>:<password>@%s:%d/%sPreview_%02d_%s\n", host.s, rtsp,
            s ? "h264" : main_codec[k], c->number + 1, kind);
    }
  }
  int h265 = 0;
  for (int k = 0; k < n; k++) h265 |= !strcmp(main_codec[k], "h265");
  if (h265) add(&t, "The main stream is H.265: most browsers play it over WebRTC only with go2rtc transcoding; use the "
                    "sub stream for WebRTC.\n");
  return finish(&t);
}

/* ---- ABI ---- */

EXPORT("buffer") void *buffer(int32_t len) { return malloc((size_t)len + 1); }

/* The package reacts to no event of the app. */
EXPORT("event") int32_t event(char *input, int32_t len) {
  (void)input;
  (void)len;
  return 0;
}

static int32_t run(const char *tool, const JValue *in) {
  if (!strcmp(tool, "device.info")) return device_info();
  if (!strcmp(tool, "channels.list")) return channels_list();
  if (!strcmp(tool, "detection.state")) return detection_state(in);
  if (!strcmp(tool, "recordings.list")) return recordings_list(in);
  if (!strcmp(tool, "storage.info")) return storage_info();
  if (!strcmp(tool, "streams.list")) return streams_list(in);
  return fail("Unknown tool.");
}

EXPORT("action") int32_t action(char *input, int32_t len) {
  JValue *call = json_parse(input, (size_t)len);
  if (!call) return fail("The call is not JSON.");
  if (strcmp(json_str(call, "action", ""), "tool") != 0) return fail("Unknown action.");
  JValue *settings = json_get(call, "settings");
  address = json_str(settings, "address", NULL);
  username = json_str(settings, "username", "");
  password = json_str(settings, "password", "");
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of the Reolink device is missing in the settings of the package.");
  if (!*username) return say("The user name for the Reolink device is missing in the settings of the package.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;

  const char *tool = json_str(call, "tool", "");
  int32_t done;
  if (login(&done)) return done;
  int32_t code = run(tool, json_get(call, "input"));
  logout();
  return code;
}
