/*
 * The docker package of CustosHome: reads containers, their logs and resources, compose stacks, volumes, networks,
 * images and the engine's state through a
 * read-only socket proxy. Changes nothing; every tool is kind "read".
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
#include <time.h>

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

/* GET <proxy><path>; the answer ends up in body. Returns the HTTP status, or < 0. */
static int32_t get(const char *path) {
  char url[512];
  int n = snprintf(url, sizeof url, "%s%s", proxy, path);
  if (n < 0 || (size_t)n >= sizeof url) return -1;
  char request[700];
  /* The URL holds only the confirmed address and checked parts: no quotes or backslashes. */
  n = snprintf(request, sizeof request, "{\"url\":\"%s\",\"method\":\"GET\",\"headers\":{}}", url);
  if (n < 0 || (size_t)n >= sizeof request) return -1;
  int32_t status = basis_net(request, n, NULL, 0);
  int32_t len = basis_answer_length();
  body = malloc((size_t)len + 1);
  if (!body) return -1;
  body_len = (size_t)basis_answer_read(body, len);
  body[body_len] = 0;
  return status;
}

static JValue *get_json(const char *path, int32_t *status) {
  *status = get(path);
  if (*status != 200) return NULL;
  return json_parse(body, body_len);
}

/* Explains a failed call to the assistant in plain words. */
static int32_t explain(Text *t, int32_t status, const char *what) {
  if (status == 404) add(t, "No %s with that name.", what);
  else if (status == 403) add(t, "The socket proxy does not allow this (403).");
  else if (status < 0) add(t, "The socket proxy cannot be reached.");
  else add(t, "Docker answered %d.", (int)status);
  return finish(t);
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

/* ---- Tools ---- */

static int32_t containers_list(const JValue *input) {
  Text t = {0};
  int32_t status;
  int all = json_true(input, "all");
  JValue *list = get_json(all ? "/containers/json?all=1" : "/containers/json", &status);
  if (!list || list->type != J_ARRAY) return explain(&t, status, "list");
  int count = 0;
  for (JValue *c = list->child; c; c = c->next) count++;
  if (!count) {
    add(&t, all ? "No containers." : "No running containers.");
    return finish(&t);
  }
  add(&t, "%d %s%s:\n", count, count == 1 ? "container" : "containers", all ? "" : " running");
  for (JValue *c = list->child; c; c = c->next)
    add(&t, "- %s: %s, %s (image %s)\n", first_name(c), json_str(c, "State", "?"),
        json_str(c, "Status", "?"), json_str(c, "Image", "?"));
  return finish(&t);
}

static int32_t containers_inspect(const JValue *input) {
  Text t = {0};
  const char *name = json_str(input, "container", NULL);
  if (!valid_name(name)) {
    add(&t, "Give the name or id of a container.");
    return finish(&t);
  }
  char path[200];
  snprintf(path, sizeof path, "/containers/%s/json", name);
  int32_t status;
  JValue *c = get_json(path, &status);
  if (!c) return explain(&t, status, "container");
  JValue *state = json_get(c, "State");
  JValue *config = json_get(c, "Config");
  JValue *host = json_get(c, "HostConfig");
  const char *n = json_str(c, "Name", "?");
  add(&t, "Container %s\n", n[0] == '/' ? n + 1 : n);
  add(&t, "Image: %s\n", json_str(config, "Image", "?"));
  add(&t, "State: %s", json_str(state, "Status", "?"));
  if (json_true(state, "Restarting")) add(&t, " (restarting)");
  add(&t, "\n");
  JValue *health = json_get(state, "Health");
  if (health) add(&t, "Health: %s\n", json_str(health, "Status", "?"));
  add(&t, "Started: %s\n", json_str(state, "StartedAt", "?"));
  const char *finished = json_str(state, "FinishedAt", "");
  if (strncmp(finished, "0001-", 5) != 0 && *finished) add(&t, "Finished: %s\n", finished);
  add(&t, "Exit code: %.0f\n", json_num(state, "ExitCode", 0));
  const char *error = json_str(state, "Error", "");
  if (*error) add(&t, "Error: %s\n", error);
  add(&t, "Restarts: %.0f\n", json_num(c, "RestartCount", 0));
  add(&t, "Restart policy: %s\n", json_str(json_get(host, "RestartPolicy"), "Name", "?"));
  add(&t, "Network mode: %s\n", json_str(host, "NetworkMode", "?"));
  JValue *nets = json_get(json_get(c, "NetworkSettings"), "Networks");
  for (JValue *x = nets && nets->type == J_OBJECT ? nets->child : NULL; x; x = x->next) {
    const char *ip = json_str(x, "IPAddress", ""), *ip6 = json_str(x, "GlobalIPv6Address", "");
    add(&t, "Network %s: %s%s%s\n", x->key ? x->key : "?", *ip ? ip : "no IPv4 address", *ip6 ? ", " : "", ip6);
  }
  /* "8043/tcp": [{"HostIp":"0.0.0.0","HostPort":"8043"}], or null when the port is not published. */
  JValue *pm = json_get(json_get(c, "NetworkSettings"), "Ports");
  for (JValue *x = pm && pm->type == J_OBJECT ? pm->child : NULL; x; x = x->next) {
    add(&t, "Port %s: ", x->key ? x->key : "?");
    if (x->type != J_ARRAY || !x->child) {
      add(&t, "not published\n");
      continue;
    }
    int any = 0;
    for (JValue *b = x->child; b; b = b->next) {
      const char *hip = json_str(b, "HostIp", "");
      add(&t, "%s%s%s%s:%s", any ? ", " : "published on ", strchr(hip, ':') ? "[" : "", *hip ? hip : "0.0.0.0",
          strchr(hip, ':') ? "]" : "", json_str(b, "HostPort", "?"));
      any = 1;
    }
    add(&t, "\n");
  }
  /* Environment variables and labels are left out on purpose: they often hold secrets. */
  return finish(&t);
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
  if (status != 200) return explain(&t, status, "container");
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

static int32_t images_list(void) {
  Text t = {0};
  int32_t status;
  JValue *list = get_json("/images/json", &status);
  if (!list || list->type != J_ARRAY) return explain(&t, status, "list");
  int count = 0;
  double total = 0;
  for (JValue *i = list->child; i; i = i->next) {
    count++;
    total += json_num(i, "Size", 0);
  }
  add(&t, "%d %s, ", count, count == 1 ? "image" : "images");
  size_text(&t, total);
  add(&t, " together:\n");
  for (JValue *i = list->child; i; i = i->next) {
    JValue *tags = json_get(i, "RepoTags");
    const char *tag = tags && tags->child && tags->child->type == J_STRING ? tags->child->string
                                                                           : "<none>";
    add(&t, "- %s, ", tag);
    size_text(&t, json_num(i, "Size", 0));
    add(&t, ", created ");
    date_text(&t, json_num(i, "Created", 0));
    add(&t, "\n");
  }
  return finish(&t);
}

static int32_t system_info(void) {
  Text t = {0};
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
  return finish(&t);
}

/* The compose project of a container, or NULL. */
static const char *project_of(const JValue *c) {
  return json_str(json_get(c, "Labels"), "com.docker.compose.project", NULL);
}

/* Memory in use as `docker stats` counts it: without the page cache. */
static double memory_used(const JValue *mem) {
  JValue *stats = json_get(mem, "stats");
  double used = json_num(mem, "usage", 0);
  double cache = json_num(stats, "inactive_file", json_num(stats, "total_inactive_file", json_num(stats, "cache", 0)));
  return used > cache ? used - cache : used;
}

static int32_t container_stats(Text *t, const char *name, int with_cpu) {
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
  if (with_cpu) {
    JValue *cpu = json_get(s, "cpu_stats"), *pre = json_get(s, "precpu_stats");
    double d = json_num(json_get(cpu, "cpu_usage"), "total_usage", 0) -
               json_num(json_get(pre, "cpu_usage"), "total_usage", 0);
    double sys = json_num(cpu, "system_cpu_usage", 0) - json_num(pre, "system_cpu_usage", 0);
    double cpus = json_num(cpu, "online_cpus", 1);
    if (sys > 0 && d >= 0) add(t, ", CPU %.1f%%", d / sys * cpus * 100);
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
  }
  add(t, "\n");
  return 200;
}

/* At most this many containers get their memory read in one call. */
#define STATS_MAX 30

static int32_t containers_stats(const JValue *input) {
  Text t = {0};
  const char *name = json_str(input, "container", NULL);
  if (name) {
    if (!valid_name(name)) {
      add(&t, "Give the name or id of a container.");
      return finish(&t);
    }
    int32_t status = container_stats(&t, name, 1);
    if (status != 200) return explain(&t, status, "container");
    return finish(&t);
  }
  int32_t status;
  JValue *list = get_json("/containers/json", &status);
  if (!list || list->type != J_ARRAY) return explain(&t, status, "list");
  int count = 0;
  for (JValue *c = list->child; c; c = c->next) count++;
  if (!count) {
    add(&t, "No running containers.");
    return finish(&t);
  }
  add(&t, "Memory of %d running %s (CPU only for one container at a time):\n", count,
      count == 1 ? "container" : "containers");
  int done = 0;
  for (JValue *c = list->child; c && done < STATS_MAX; c = c->next, done++) {
    const char *n = first_name(c);
    if (!valid_name(n) || container_stats(&t, n, 0) != 200) add(&t, "- %s: no figures\n", n);
  }
  if (count > STATS_MAX) add(&t, "… and %d more; ask for one container by name.\n", count - STATS_MAX);
  return finish(&t);
}

static int32_t projects_list(void) {
  Text t = {0};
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
  if (!projects) {
    add(&t, "No compose stacks: no container carries the label com.docker.compose.project.");
    return finish(&t);
  }
  add(&t, "%d compose %s:\n", projects, projects == 1 ? "stack" : "stacks");
  for (int i = 0; i < projects; i++) {
    int total = 0, running = 0;
    for (JValue *c = list->child; c; c = c->next) {
      const char *p = project_of(c);
      if (!p || strcmp(p, names[i])) continue;
      total++;
      running += !strcmp(json_str(c, "State", ""), "running");
    }
    add(&t, "- %s: %d of %d running%s\n", names[i], running, total, running < total ? ", not complete" : "");
    for (JValue *c = list->child; c; c = c->next) {
      const char *p = project_of(c);
      if (!p || strcmp(p, names[i])) continue;
      add(&t, "  - %s (%s): %s, %s\n", json_str(json_get(c, "Labels"), "com.docker.compose.service", "?"),
          first_name(c), json_str(c, "State", "?"), json_str(c, "Status", "?"));
    }
  }
  int alone = 0;
  for (JValue *c = list->child; c; c = c->next) alone += !project_of(c);
  if (alone) add(&t, "%d %s without a stack.\n", alone, alone == 1 ? "container" : "containers");
  return finish(&t);
}

static int32_t volumes_list(void) {
  Text t = {0};
  int32_t status;
  JValue *answer = get_json("/volumes", &status);
  JValue *volumes = json_get(answer, "Volumes");
  if (!answer) return explain(&t, status, "list");
  JValue *containers = get_json("/containers/json?all=1", &status);
  int count = 0;
  for (JValue *v = volumes ? volumes->child : NULL; v; v = v->next) count++;
  if (!count) {
    add(&t, "No volumes.");
    return finish(&t);
  }
  add(&t, "%d %s:\n", count, count == 1 ? "volume" : "volumes");
  for (JValue *v = volumes->child; v; v = v->next) {
    const char *name = json_str(v, "Name", "?");
    add(&t, "- %s (%s): ", name, json_str(v, "Driver", "?"));
    int users = 0;
    for (JValue *c = containers ? containers->child : NULL; c; c = c->next) {
      JValue *mounts = json_get(c, "Mounts");
      for (JValue *m = mounts ? mounts->child : NULL; m; m = m->next)
        if (!strcmp(json_str(m, "Type", ""), "volume") && !strcmp(json_str(m, "Name", ""), name)) {
          add(&t, users ? ", %s" : "used by %s", first_name(c));
          users++;
          break;
        }
    }
    if (!users) add(&t, "used by no container");
    add(&t, "\n");
  }
  return finish(&t);
}

static int32_t networks_list(void) {
  Text t = {0};
  int32_t status;
  JValue *list = get_json("/networks", &status);
  if (!list || list->type != J_ARRAY) return explain(&t, status, "list");
  JValue *containers = get_json("/containers/json", &status);
  int count = 0;
  for (JValue *n = list->child; n; n = n->next) count++;
  add(&t, "%d %s:\n", count, count == 1 ? "network" : "networks");
  for (JValue *n = list->child; n; n = n->next) {
    const char *name = json_str(n, "Name", "?");
    add(&t, "- %s (%s%s)", name, json_str(n, "Driver", "?"), json_true(n, "Internal") ? ", internal" : "");
    JValue *ipam = json_get(json_get(n, "IPAM"), "Config");
    if (ipam && ipam->child) add(&t, ", %s", json_str(ipam->child, "Subnet", "?"));
    int users = 0;
    for (JValue *c = containers ? containers->child : NULL; c; c = c->next)
      if (json_get(json_get(json_get(c, "NetworkSettings"), "Networks"), name)) {
        add(&t, users ? ", %s" : ": %s", first_name(c));
        users++;
      }
    add(&t, "\n");
  }
  return finish(&t);
}

/* ---- Findings for CustosHome's page "Found" (ADR 0002 of CustosHome) ---- */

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
  if (!strcmp(tool, "volumes.list")) return volumes_list();
  if (!strcmp(tool, "networks.list")) return networks_list();
  if (!strcmp(tool, "images.list")) return images_list();
  if (!strcmp(tool, "system.info")) return system_info();
  if (!strcmp(tool, "discovery.findings")) return discovery_findings();
  return fail("Unknown tool.");
}
