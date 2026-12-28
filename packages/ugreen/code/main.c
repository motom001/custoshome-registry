/*
 * The ugreen package of CustosHome: reads a UGREEN NAS (UGOS Pro) in the home network through the API its own web
 * interface uses, never through the cloud. Every tool is kind "read".
 *
 * Sign-in as UGOS does it: the NAS hands out a public key in the header x-rsa-token, the package encrypts the
 * password with it (RSA, PKCS #1 v1.5) and gets a token, which it keeps until the NAS no longer accepts it.
 * Paths and fields follow what the web interface uses; UGREEN documents none of them.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"storage.list","input":{},"preview":false,
 *    "settings":{"address":"http://192.168.1.40:9999","username":"…","password":"…"}}
 * and gets plain text through `result`.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "json.h"
#include "rsa.h"

#define IMPORT(name) __attribute__((import_module("basis"), import_name(name)))
#define EXPORT(name) __attribute__((export_name(name)))

IMPORT("net") int32_t basis_net(const char *json, int32_t len, const char *body, int32_t body_len);
IMPORT("net_header") int32_t basis_net_header(const char *name, int32_t len);
IMPORT("answer_length") int32_t basis_answer_length(void);
IMPORT("answer_read") int32_t basis_answer_read(char *to, int32_t max);
IMPORT("result") int32_t basis_result(const char *text, int32_t len);
IMPORT("log") int32_t basis_log(int32_t level, const char *text, int32_t len);
IMPORT("store_read") int32_t basis_store_read(const char *key, int32_t key_len);
IMPORT("store_write") int32_t basis_store_write(const char *key, int32_t key_len, const char *value, int32_t len);

/* The result may hold at most 64,000 characters; keep room for the closing line. */
#define RESULT_MAX 60000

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

static int32_t fail(const char *message) {
  basis_log(2, message, (int32_t)strlen(message));
  return 1;
}

/* ---- The API of UGOS ---- */

static const char *address, *username, *password;
static char token[400];
/* Why the last call failed, in plain words for the assistant. */
static char problem[300];

/* Calls <address><path>; the parsed answer with code 200, or NULL with `problem` set (*code: UGOS' code). */
static JValue *call(const char *method, const char *path, const char *body, double *code) {
  *code = 0;
  Text url = {.max = 2000};
  add(&url, "%s%s", address, path);
  if (*token) add(&url, "%stoken=%s", strchr(path, '?') ? "&" : "?", token);
  Text request = {.max = 3000};
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"method\":\"%s\",\"headers\":{\"Content-Type\":\"application/json\",\"Accept-Language\":\"en-US\"}}",
      method);
  if (url.cut || request.cut) {
    snprintf(problem, sizeof problem, "The request got too long.");
    return NULL;
  }
  int32_t status = basis_net(request.s, (int32_t)request.len, body, body ? (int32_t)strlen(body) : 0);
  if (status == -2) {
    snprintf(problem, sizeof problem,
             "The NAS was refused: for https, check and trust its certificate in the settings of the package.");
    return NULL;
  }
  if (status < 0) {
    snprintf(problem, sizeof problem, "The NAS cannot be reached at the address in the settings.");
    return NULL;
  }
  int32_t len = basis_answer_length();
  char *text = malloc((size_t)len + 1);
  if (!text) return NULL;
  size_t got = (size_t)basis_answer_read(text, len);
  text[got] = 0;
  JValue *answer = json_parse(text, got);
  if (status != 200 || !answer) {
    snprintf(problem, sizeof problem, "The NAS answered %d%s.", (int)status,
             status == 404 ? " (is the address the one of UGOS, with its port, often 9999?)" : "");
    return NULL;
  }
  *code = json_num(answer, "code", 0);
  if (*code != 200) {
    snprintf(problem, sizeof problem, "The NAS refused: %s (%.0f).",
             json_str(answer, "msg", json_str(answer, "debug", "?")), *code);
    return NULL;
  }
  return answer;
}

/* The kept token, one per instance of the package (several NAS, ADR 0004 of basis-app): "token", "token.<id>". */
static char token_key[64] = "token";

/* Signs in: the kept token, or a new one with the encrypted password. */
static int sign_in(int fresh) {
  token[0] = 0;
  if (!fresh) {
    int32_t len = basis_store_read(token_key, (int32_t)strlen(token_key));
    if (len > 0 && len < 1000) {
      char kept[1000];
      size_t got = (size_t)basis_answer_read(kept, len);
      kept[got] = 0;
      JValue *k = json_parse(kept, got);
      const char *t = json_str(k, "token", NULL);
      if (t && !strcmp(json_str(k, "user", ""), username) && strlen(t) < sizeof token) {
        strcpy(token, t);
        return 1;
      }
    }
  }
  double code;
  Text body = {.max = 1000};
  add(&body, "{\"username\":");
  jstr(&body, username);
  add(&body, "}");
  call("POST", "/ugreen/v1/verify/check?token=", body.s, &code);
  int32_t key_len = basis_net_header("x-rsa-token", 11);
  if (key_len <= 0) {
    if (!*problem || code == 200)
      snprintf(problem, sizeof problem, "The NAS gave no key for the sign-in. Is the address the one of UGOS?");
    return 0;
  }
  char *key = malloc((size_t)key_len + 1);
  if (!key) return 0;
  size_t got = (size_t)basis_answer_read(key, key_len);
  key[got] = 0;
  char cipher[800];
  if (rsa_encrypt_base64(key, got, password, cipher, sizeof cipher)) {
    snprintf(problem, sizeof problem, "The key of the NAS for the sign-in cannot be read, or the password is too long.");
    return 0;
  }
  Text login = {.max = 3000};
  add(&login, "{\"is_simple\":true,\"keepalive\":true,\"otp\":true,\"username\":");
  jstr(&login, username);
  add(&login, ",\"password\":");
  jstr(&login, cipher);
  add(&login, "}");
  JValue *answer = call("POST", "/ugreen/v1/verify/login", login.s, &code);
  if (!answer) {
    if (code && code != 200)
      snprintf(problem, sizeof problem,
               "The NAS does not accept the user name and password. Check them under Settings of the package.");
    return 0;
  }
  JValue *data = json_get(answer, "data");
  const char *t = json_str(data, "token", NULL);
  if (!t || !*t) {
    snprintf(problem, sizeof problem,
             json_true(data, "enable_otp")
                 ? "This user has two-factor sign-in switched on. Give the package its own user without it."
                 : "The NAS signed in but gave no token.");
    return 0;
  }
  if (strlen(t) >= sizeof token) return 0;
  strcpy(token, t);
  Text kept = {.max = 1000};
  add(&kept, "{\"token\":");
  jstr(&kept, token);
  add(&kept, ",\"user\":");
  jstr(&kept, username);
  add(&kept, "}");
  if (!kept.cut) basis_store_write(token_key, (int32_t)strlen(token_key), kept.s, (int32_t)kept.len);
  return 1;
}

/* A GET with the token; signs in once more when the NAS no longer accepts the kept one. */
static JValue *get(const char *path) {
  double code;
  JValue *answer = call("GET", path, NULL, &code);
  if (!answer && code != 0 && code != 200 && sign_in(1)) answer = call("GET", path, NULL, &code);
  return answer ? json_get(answer, "data") : NULL;
}

/* ---- Words for figures ---- */

static void size_text(Text *t, double bytes) {
  const char *unit[] = {"B", "KB", "MB", "GB", "TB", "PB"};
  int u = 0;
  while (bytes >= 1000 && u < 5) {
    bytes /= 1000;
    u++;
  }
  add(t, u ? "%.1f %s" : "%.0f %s", bytes, unit[u]);
}

/* A value as UGOS gives it: text, number or yes/no. */
static void value_text(Text *t, const JValue *v) {
  if (!v || v->type == J_NULL) add(t, "?");
  else if (v->type == J_STRING) add(t, "%s", v->string);
  else if (v->type == J_NUMBER && v->number == (double)(long long)v->number && v->number < 1e15 && v->number > -1e15)
    add(t, "%lld", (long long)v->number);
  else if (v->type == J_NUMBER) add(t, "%g", v->number);
  else if (v->type == J_TRUE) add(t, "yes");
  else if (v->type == J_FALSE) add(t, "no");
  else add(t, "?");
}

static JValue *first(const JValue *list) { return list && list->type == J_ARRAY ? list->child : NULL; }

/*
 * A state as UGOS gives it: mostly a code, which the web interface turns into words. The words follow its language
 * file as the community read it (home-assistant_ugreen-nas); a code nobody has named yet shows as "code N".
 */
static void state_text(Text *t, const JValue *v, const char *const *names, int count) {
  if (v && v->type == J_NUMBER && v->number >= 0 && v->number < count && v->number == (int)v->number &&
      names[(int)v->number])
    add(t, "%s", names[(int)v->number]);
  else if (v && v->type == J_NUMBER) add(t, "code %g", v->number);
  else value_text(t, v);
}
#define STATE(t, v, names) state_text(t, v, names, (int)(sizeof names / sizeof *names))

/* The overall states of the desktop widgets: 0 is normal; other codes come with a message. */
static const char *const NORMAL[] = {"normal"};
static const char *const POOL[] = {"normal",
                                   "syncing",
                                   "warning",
                                   "degraded",
                                   "corrupted",
                                   "organizing data",
                                   "being created",
                                   "being deleted",
                                   "being repaired",
                                   "rebuilding",
                                   "replacing a disk",
                                   "adding a disk",
                                   "upgrading its RAID",
                                   "upgrading",
                                   "waiting to sync"};
static const char *const VOLUME[] = {"normal", "warning", "in danger", "faulty"};
static const char *const DISK[] = {"not detected", "normal", "warning", "critical", "failing", "locked"};
static const char *const TEST[] = {NULL, "passed"};

/* ---- Tools ---- */

static int32_t system_info(void) {
  Text t = {0};
  JValue *machine = get("/ugreen/v1/sysinfo/machine/common");
  if (!machine) return say(problem);
  JValue *common = json_get(machine, "common");
  add(&t, "%s, UGOS %s\n", json_str(common, "model", "UGREEN NAS"), json_str(common, "system_version", "?"));
  JValue *cpu = first(json_get(json_get(machine, "hardware"), "cpu"));
  if (cpu) add(&t, "CPU: %s, %.0f cores\n", json_str(cpu, "model", "?"), json_num(cpu, "core", 0));

  JValue *status = get("/ugreen/v1/desktop/components/data?id=desktop.component.SystemStatus");
  if (status) {
    add(&t, "System: ");
    STATE(&t, json_get(status, "status"), NORMAL);
    const char *message = json_str(status, "message", "");
    if (*message) add(&t, " (%s)", message);
    add(&t, "\n");
    const char *boot = json_str(status, "last_boot_date", "");
    if (*boot) add(&t, "Running since %s %s\n", boot, json_str(status, "last_boot_time", ""));
  }
  JValue *temp = get("/ugreen/v1/desktop/components/data?id=desktop.component.TemperatureMonitoring");
  if (temp) {
    add(&t, "Temperature: ");
    STATE(&t, json_get(temp, "status"), NORMAL);
    const char *message = json_str(temp, "message", "");
    if (*message) add(&t, " (%s)", message);
    add(&t, "; fans: ");
    STATE(&t, json_get(temp, "fan_status"), NORMAL);
    add(&t, "\n");
  }
  JValue *stat = get("/ugreen/v1/taskmgr/stat/get_all");
  JValue *overview = json_get(stat, "overview");
  JValue *load = first(json_get(overview, "cpu"));
  JValue *mem = first(json_get(overview, "mem"));
  if (load) {
    add(&t, "CPU load %.0f%%", json_num(load, "used_percent", 0));
    if (json_get(load, "temp")) add(&t, ", CPU at %.0f °C", json_num(load, "temp", 0));
    add(&t, "\n");
  }
  if (mem) {
    add(&t, "Memory %.0f%% used", json_num(mem, "used_percent", 0));
    JValue *structure = json_get(json_get(stat, "mem"), "structure");
    if (json_get(structure, "total")) {
      add(&t, " of ");
      size_text(&t, json_num(structure, "total", 0));
    }
    add(&t, "\n");
  }
  return finish(&t);
}

static int contains(const char *text, const char *part) {
  for (; text && *text; text++) {
    size_t k = 0;
    while (part[k] && text[k] && (text[k] | 0x20) == (part[k] | 0x20)) k++;
    if (!part[k]) return 1;
  }
  return 0;
}

static void date_text(Text *t, double unix_seconds) {
  time_t when = (time_t)unix_seconds;
  struct tm *tm = gmtime(&when);
  if (tm) add(t, "%04d-%02d-%02d", tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday);
}

/*
 * The SMART report of a disk that is awake: the readings the web interface shows under "S.M.A.R.T.", with the wear
 * and the amount written of an NVMe SSD in words. Asked only for a disk that does not sleep, since UGOS runs smartctl
 * for it, which would wake a sleeping disk.
 */
static void smart_text(Text *t, const JValue *d) {
  const char *dev = json_str(d, "dev_name", "");
  const char *name = json_str(d, "name", "");
  if (!*dev && !*name) return;
  if (json_get(d, "is_support_smart") && !json_true(d, "is_support_smart")) return;
  Text path = {.max = 300};
  add(&path, "/ugreen/v1/storage/disk/smart/info?disk=%s%s", strncmp(dev, "/dev/", 5) ? "/dev/" : "",
      strncmp(dev, "/dev/", 5) ? name : dev);
  if (path.cut) return;
  /* Without a new sign-in on refusal: the disk list just before was accepted, so a refusal is about this disk. */
  double code;
  JValue *smart = json_get(call("GET", path.s, NULL, &code), "data");
  if (!smart) return;
  add(t, "  SMART:");
  int items = 0;
  JValue *last = json_get(smart, "last");
  if (json_true(smart, "is_testing")) {
    add(t, " test running (%.0f%%)", json_num(smart, "progress", 0));
    items++;
  } else if (json_num(last, "last_time", 0) > 0) {
    add(t, " last test ");
    STATE(t, json_get(last, "status"), TEST);
    add(t, " on ");
    date_text(t, json_num(last, "last_time", 0));
    items++;
  }
  for (JValue *r = first(json_get(smart, "report")); r; r = r->next) {
    const char *key = json_str(r, "name", "");
    const char *label = json_str(r, "label", key);
    JValue *v = json_get(r, "value");
    if (!*label || !v) continue;
    add(t, "%s %s: ", items++ ? ";" : "", label);
    /* NVMe counts data in units of 1000 blocks of 512 bytes. */
    if (v->type == J_NUMBER && (contains(key, "data_units_") || contains(label, "data units"))) {
      size_text(t, v->number * 512000);
      continue;
    }
    if (v->type == J_ARRAY) {
      for (JValue *x = v->child; x; x = x->next) {
        value_text(t, x);
        if (x->next) add(t, "/");
      }
    } else value_text(t, v);
    if (v->type != J_NUMBER) continue;
    /* NVMe: the wear in percent of the rated life. */
    if (contains(key, "percentage_used") || contains(label, "percentage used"))
      add(t, "%% (about %.0f%% of its life left)", v->number < 100 ? 100 - v->number : 0);
    else if (contains(key, "available_spare") || contains(label, "available spare"))
      add(t, "%%");
  }
  if (!items) add(t, " no readings");
  add(t, "\n");
}

static int32_t storage_list(void) {
  Text t = {0};
  JValue *pools = json_get(get("/ugreen/v1/storage/pool/list"), "result");
  if (!pools) return say(problem);
  int count = 0;
  for (JValue *p = first(pools); p; p = p->next) count++;
  add(&t, "%d storage %s:\n", count, count == 1 ? "pool" : "pools");
  for (JValue *p = first(pools); p; p = p->next) {
    double total = json_num(p, "total", 0), used = json_num(p, "used", 0);
    add(&t, "- %s (%s, %.0f disks): ", json_str(p, "label", json_str(p, "name", "?")),
        json_str(p, "level", "?"), json_num(p, "total_disk_num", 0));
    STATE(&t, json_get(p, "status"), POOL);
    add(&t, ", ");
    size_text(&t, used);
    add(&t, " of ");
    size_text(&t, total);
    if (total > 0) add(&t, " used (%.0f%%)", used * 100 / total);
    add(&t, "\n");
    for (JValue *v = first(json_get(p, "volumes")); v; v = v->next) {
      double vt = json_num(v, "total", 0), vu = json_num(v, "used", 0);
      add(&t, "  - volume %s (%s): ", json_str(v, "label", json_str(v, "name", "?")),
          json_str(v, "filesystem", "?"));
      STATE(&t, json_get(v, "status"), VOLUME);
      if (json_get(v, "health")) {
        add(&t, ", health ");
        STATE(&t, json_get(v, "health"), NORMAL);
      }
      add(&t, ", ");
      size_text(&t, vu);
      add(&t, " of ");
      size_text(&t, vt);
      if (vt > 0) add(&t, " used (%.0f%%)", vu * 100 / vt);
      add(&t, ", ");
      size_text(&t, json_num(v, "available", 0));
      add(&t, " free\n");
    }
  }

  JValue *disks = json_get(get("/ugreen/v2/storage/disk/list"), "result");
  /* Temperatures from the task manager: reading them wakes no disk, unlike SMART. */
  JValue *series = json_get(json_get(get("/ugreen/v1/taskmgr/stat/get_all"), "disk"), "series");
  int n = 0;
  for (JValue *d = first(disks); d; d = d->next) n++;
  if (disks) add(&t, "%d %s:\n", n, n == 1 ? "disk" : "disks");
  int i = 0;
  for (JValue *d = first(disks); d; d = d->next, i++) {
    add(&t, "- %s", json_str(d, "label", json_str(d, "name", "?")));
    /* UGOS names the slot ("sata1", "nvme1"); older answers gave a number. */
    JValue *slot = json_get(d, "slot");
    if (slot && slot->type == J_STRING && *slot->string) add(&t, " (slot %s)", slot->string);
    else if (slot && slot->type == J_NUMBER && slot->number > 0) add(&t, " (slot %g)", slot->number);
    add(&t, ": %s %s", json_str(d, "brand", ""), json_str(d, "model", "?"));
    const char *bus = json_str(d, "interface_type", "");
    if (*bus) add(&t, " (%s)", bus);
    add(&t, ", ");
    size_text(&t, json_num(d, "size", 0));
    add(&t, ", ");
    STATE(&t, json_get(d, "status"), DISK);
    if (json_get(d, "power_on_hours")) add(&t, ", %.0f hours on", json_num(d, "power_on_hours", 0));
    int asleep = json_true(d, "is_standby");
    /* The temperature: from the disk list, else from the series of the task manager (by name, else position). */
    double celsius = json_num(d, "temperature", 0);
    if (celsius <= 0) {
      const char *names[] = {json_str(d, "name", NULL), json_str(d, "dev_name", NULL), json_str(d, "label", NULL)};
      JValue *s = NULL;
      for (JValue *x = first(series); x && !s; x = x->next)
        for (int k = 0; k < 3 && !s; k++) {
          const char *name = json_str(x, "name", "");
          const char *bare = strrchr(name, '/') ? strrchr(name, '/') + 1 : name;
          if (names[k] && *name && (!strcmp(name, names[k]) || !strcmp(bare, names[k]))) s = x;
        }
      if (!s) {
        s = first(series);
        for (int k = 0; s && k < i; k++) s = s->next;
      }
      celsius = json_num(s, "temperature", 0);
    }
    if (asleep) add(&t, ", asleep");
    else if (celsius > 0) add(&t, ", %.0f °C", celsius);
    add(&t, "\n");
    if (!asleep) smart_text(&t, d);
  }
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

EXPORT("action") int32_t action(char *input, int32_t len) {
  JValue *request = json_parse(input, (size_t)len);
  if (!request) return fail("The call is not JSON.");
  if (strcmp(json_str(request, "action", ""), "tool") != 0) return fail("Unknown action.");
  JValue *settings = json_get(request, "settings");
  const char *instance = json_str(json_get(request, "instance"), "id", "default");
  if (strcmp(instance, "default") && strlen(instance) < 40) snprintf(token_key, sizeof token_key, "token.%s", instance);
  address = json_str(settings, "address", NULL);
  username = json_str(settings, "username", "");
  password = json_str(settings, "password", "");
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of the NAS is missing in the settings of the package.");
  if (!*username || !*password)
    return say("User name and password for the NAS are missing in the settings of the package.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;
  if (!sign_in(0)) return say(problem);

  const char *tool = json_str(request, "tool", "");
  if (!strcmp(tool, "system.info")) return system_info();
  if (!strcmp(tool, "storage.list")) return storage_list();
  return fail("Unknown tool.");
}
