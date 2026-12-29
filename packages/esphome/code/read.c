/* The tools that only read. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esphome.h"

static const char *span(double seconds) {
  static char out[40];
  if (seconds < 5400) snprintf(out, sizeof out, "%.0f min", seconds / 60);
  else if (seconds < 172800) snprintf(out, sizeof out, "%.0f h", seconds / 3600);
  else snprintf(out, sizeof out, "%.0f days", seconds / 86400);
  return out;
}

static const char *stamp(double seconds) {
  static char out[24];
  time_t t = (time_t)seconds;
  struct tm *p = gmtime(&t);
  if (!p || !strftime(out, sizeof out, "%Y-%m-%d %H:%M UTC", p)) return "?";
  return out;
}

static void add_state(kit_text *t, const kit_json *d) {
  const kit_json *r = kit_json_get(d, "runtime_state");
  double offline = number_of(r, "offline_seconds", -1);
  kit_add(t, device_state(d));
  if (offline >= 0 && strcmp(device_state(d), "online")) kit_addf(t, " for %s", span(offline));
}

static const char *firmware(const kit_json *d) {
  return text_of(kit_json_get(d, "runtime_state"), "deployed_version", "");
}

/* What is open for a device: a newer version, changes, a waiting update, a broken file. */
static void add_open(kit_text *t, const kit_json *d) {
  const char *error = text_of(d, "load_error", "");
  if (bool_of(d, "update_available", 0)) kit_addf(t, ", update to %s available", esphome_version);
  if (bool_of(d, "has_pending_changes", 0))
    kit_add(t, *firmware(d) ? ", configuration changed since the last install" : ", not installed yet as far as ESPHome knows");
  if (bool_of(kit_json_get(d, "runtime_state"), "queued_update", 0)) kit_add(t, ", an update waits until it is online");
  if (*error) {
    kit_text h = hide(error);
    kit_addf(t, ", PROBLEM: %s", h.data);
    kit_text_free(&h);
  }
}

static int32_t devices_list(const kit_json *in) {
  const char *query = text_of(in, "query", ""), *state = text_of(in, "state", "");
  int open = bool_of(in, "updates", 0), all = 0, hits = 0;
  const kit_json *list = devices_load();
  if (!list) return refuse("%s", problem);
  kit_text rows = kit_text_new(KIT_RESULT_MAX - 1000), t = kit_text_new(KIT_RESULT_MAX);
  for (const kit_json *d = kit_json_first(list); d; d = kit_json_next(d)) {
    all++;
    if (*state && strcmp(state, device_state(d))) continue;
    if (open && !bool_of(d, "update_available", 0) && !bool_of(d, "has_pending_changes", 0)) continue;
    if (*query && !contains(device_name(d), query) && !contains(device_file(d), query) &&
        !contains(text_of(d, "area", ""), query) && !contains(text_of(d, "comment", ""), query) &&
        !contains(text_of(d, "target_platform", ""), query))
      continue;
    hits++;
    kit_addf(&rows, "- %s (%s): ", device_name(d), device_file(d));
    add_state(&rows, d);
    if (*text_of(d, "area", "")) kit_addf(&rows, ", area %s", text_of(d, "area", ""));
    if (*text_of(d, "ip", "")) kit_addf(&rows, ", %s", text_of(d, "ip", ""));
    if (*text_of(d, "target_platform", "")) kit_addf(&rows, ", %s", text_of(d, "target_platform", ""));
    if (*firmware(d)) kit_addf(&rows, ", firmware %s", firmware(d));
    add_open(&rows, d);
    kit_add(&rows, "\n");
  }
  if (hits == all) kit_addf(&t, "%d device%s, ESPHome %s:\n", all, all == 1 ? "" : "s", esphome_version);
  else kit_addf(&t, "%d of %d devices, ESPHome %s:\n", hits, all, esphome_version);
  kit_add(&t, rows.data);
  t.cut |= rows.cut;
  if (!*query && !*state && !open)
    for (const kit_json *d = kit_json_first(devices_new()); d; d = kit_json_next(d))
      if (!bool_of(d, "ignored", 0))
        kit_addf(&t, "- New in the network, not taken over yet: %s\n", device_name(d));
  return finish(&t);
}

static void add_line(kit_text *t, const char *label, const char *value) {
  if (*value) kit_addf(t, "%s: %s\n", label, value);
}

static void add_job(kit_text *t, const kit_json *j) {
  const char *type = text_of(j, "job_type", ""), *file = text_of(j, "configuration", "");
  const kit_json *progress = kit_json_get(j, "progress");
  kit_addf(t, "- %s %s%s%s, %s", text_of(j, "job_id", "?"), strcmp(type, "upload") ? type : "install on the device",
           *file ? " " : "", file, text_of(j, "status", ""));
  if (!strcmp(text_of(j, "status", ""), "running") && kit_json_kind_of(progress) == KIT_JSON_NUMBER)
    kit_addf(t, " (%.0f %%)", kit_json_number(progress, 0));
  kit_addf(t, ", from %s", when(text_of(j, "created_at", "")));
  if (*text_of(j, "completed_at", "")) kit_addf(t, " to %s", when(text_of(j, "completed_at", "")));
  if (*text_of(j, "depends_on", "")) kit_addf(t, ", after %s", text_of(j, "depends_on", ""));
  if (bool_of(j, "is_deferred_install", 0)) kit_add(t, ", goes onto the device when it is online");
  if (*text_of(j, "error", "")) {
    kit_text h = hide(text_of(j, "error", ""));
    kit_addf(t, ", error: %s", h.data);
    kit_text_free(&h);
  }
  kit_add(t, "\n");
}

/* The newest `most` jobs, of one file and status if given; the number of all that fit. */
static int add_jobs(kit_text *t, const kit_json *jobs, const char *file, const char *status, int most) {
  int fit = 0, count = (int)kit_json_count(jobs);
  const kit_json **list = calloc((size_t)count + 1, sizeof *list);
  if (!list) return 0;
  for (const kit_json *j = kit_json_first(jobs); j; j = kit_json_next(j)) {
    if (*file && strcmp(text_of(j, "configuration", ""), file)) continue;
    if (*status && strcmp(text_of(j, "status", ""), status)) continue;
    int at = fit++;
    for (; at && strcmp(text_of(list[at - 1], "created_at", ""), text_of(j, "created_at", "")) < 0; at--)
      list[at] = list[at - 1];
    list[at] = j;
  }
  for (int i = 0; i < fit && i < most; i++) add_job(t, list[i]);
  free(list);
  return fit;
}

static int32_t devices_get(const kit_json *in) {
  const kit_json *d = device_find(text_of(in, "device", ""));
  if (!d) return refuse("%s", problem);
  const kit_json *r = kit_json_get(d, "runtime_state");
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_addf(&t, "%s\nFile: %s\nHost name: %s\nState: ", device_name(d), device_file(d), text_of(d, "name", ""));
  add_state(&t, d);
  add_open(&t, d);
  kit_add(&t, "\n");
  add_line(&t, "Seen through", strcmp(text_of(r, "active_source", ""), "unknown") ? text_of(r, "active_source", "") : "");
  add_line(&t, "Area", text_of(d, "area", ""));
  add_line(&t, "Comment", text_of(d, "comment", ""));
  add_line(&t, "Address", text_of(d, "address", ""));
  add_line(&t, "IP", text_of(d, "ip", ""));
  add_line(&t, "MAC", text_of(d, "mac_address", ""));
  add_line(&t, "Network", text_of(r, "network", ""));
  add_line(&t, "Platform", text_of(d, "target_platform", ""));
  add_line(&t, "Board", text_of(d, "board_id", ""));
  add_line(&t, "Firmware on the device", firmware(d));
  add_line(&t, "ESPHome here", esphome_version);
  if (kit_json_kind_of(kit_json_get(d, "web_port")) == KIT_JSON_NUMBER)
    kit_addf(&t, "Web page of the device: port %.0f\n", number_of(d, "web_port", 0));
  kit_addf(&t, "Native API: %s\n",
           !bool_of(d, "api_enabled", 0) ? "no" : bool_of(d, "api_encrypted", 0) ? "yes, encrypted" : "yes, NOT encrypted");
  if (bool_of(d, "uses_mqtt", 0)) kit_add(&t, "Uses MQTT\n");
  if (bool_of(d, "uses_deep_sleep", 0)) kit_add(&t, "Uses deep sleep: often offline on purpose\n");
  if (bool_of(d, "migration_available", 0)) kit_add(&t, "The configuration has old spellings that ESPHome can bring up to date\n");
  const kit_json *parts = kit_json_get(d, "directly_referenced_integrations");
  if (kit_json_count(parts)) {
    kit_add(&t, "Components:");
    for (const kit_json *p = kit_json_first(parts); p; p = kit_json_next(p)) kit_addf(&t, " %s", kit_json_text(p, ""));
    kit_add(&t, "\n");
  }
  const kit_json *jobs = ws_call("firmware/get_jobs", NULL);
  if (jobs) {
    kit_text rows = kit_text_new(8000);
    if (add_jobs(&rows, jobs, device_file(d), "", 5)) kit_addf(&t, "Last jobs:\n%s", rows.data);
    kit_text_free(&rows);
  }
  return finish(&t);
}

static int32_t configs_read(const kit_json *in) {
  const kit_json *d = device_find(text_of(in, "device", ""));
  if (!d) return refuse("%s", problem);
  const char *version = text_of(in, "version", "");
  int from = (int)number_of(in, "from_line", 1), line = 1;
  kit_text a = arg("configuration", device_file(d));
  if (*version) {
    kit_add(&a, ",\"sha\":");
    kit_add_quoted(&a, version);
  }
  kit_add(&a, "}");
  const kit_json *j = ws_call(*version ? "version_history/get_version" : "devices/get_config", a.data);
  if (!j) return refuse("%s", problem);
  kit_text yaml = hide(*version ? text_of(j, "content", "") : kit_json_text(j, ""));
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_addf(&t, "%s%s%s of %s", device_file(d), *version ? ", version " : "", version, device_name(d));
  if (strstr(yaml.data, HIDDEN)) kit_add(&t, "; " HIDDEN " stands for a password or key");
  if (from > 1) kit_addf(&t, "; from line %d", from);
  kit_add(&t, ":\n\n");
  const char *p = yaml.data;
  for (; line < from && (p = strchr(p, '\n')); line++) p++;
  if (!p) return refuse("The configuration has only %d lines.", line);
  while (*p) {
    const char *end = strchr(p, '\n');
    size_t n = end ? (size_t)(end - p + 1) : strlen(p);
    if (t.len + n + 100 > t.max) {
      kit_addf(&t, "… goes on: from_line %d", line);
      break;
    }
    kit_add_bytes(&t, p, n);
    p += n;
    line++;
  }
  return say(t.data);
}

static int32_t configs_history(const kit_json *in) {
  const kit_json *d = device_find(text_of(in, "device", ""));
  if (!d) return refuse("%s", problem);
  kit_text a = arg("configuration", device_file(d)), t = kit_text_new(KIT_RESULT_MAX);
  kit_add(&a, "}");
  const kit_json *list = ws_call("version_history/list_versions", a.data);
  if (!list) return refuse("%s", problem);
  if (!kit_json_count(list)) return say("ESPHome has no earlier version of this configuration, or its version history is off.");
  int n = 0;
  kit_addf(&t, "Versions of %s, newest first:\n", device_file(d));
  for (const kit_json *v = kit_json_first(list); v; v = kit_json_next(v)) {
    if (++n > 100) {
      kit_addf(&t, "… and %d older ones\n", (int)kit_json_count(list) - 100);
      break;
    }
    kit_addf(&t, "- %s, %s, %s\n", text_of(v, "short_sha", "?"), stamp(number_of(v, "timestamp", 0)),
             text_of(v, "message", ""));
  }
  return finish(&t);
}

/*
 * ESPHome names the files; the lines are searched here again in the text without secrets. Otherwise the answer would
 * tell whether a password contains the text.
 */
static int32_t configs_search(const kit_json *in) {
  const char *query = text_of(in, "query", "");
  kit_text a = arg("query", query), t = kit_text_new(KIT_RESULT_MAX);
  kit_add(&a, ",\"max_results\":500}");
  const kit_json *files = ws_call("yaml/search", a.data);
  if (!files) return refuse("%s", problem);
  int hits = 0, asked = 0;
  for (const kit_json *f = kit_json_first(files); f && asked < 60; f = kit_json_next(f), asked++) {
    kit_text c = arg("configuration", text_of(f, "configuration", ""));
    kit_add(&c, "}");
    const kit_json *yaml = ws_call("devices/get_config", c.data);
    kit_text_free(&c);
    if (!yaml) continue;
    kit_text text = hide(kit_json_text(yaml, ""));
    int line = 0, here = 0;
    for (char *p = (char *)text.data, *end; p; p = end) {
      if ((end = strchr(p, '\n'))) *end++ = 0;
      line++;
      if (!contains(p, query)) continue;
      hits++;
      if (!here++) kit_addf(&t, "%s:\n", text_of(f, "configuration", ""));
      if (here <= 20) kit_addf(&t, "  line %d: %s\n", line, p);
    }
    if (here > 20) kit_addf(&t, "  … and %d more\n", here - 20);
    kit_text_free(&text);
  }
  if (!hits) return say("No configuration contains this. Passwords and keys are not searched.");
  if ((int)kit_json_count(files) > asked) kit_add(&t, "… and more files; search for something rarer\n");
  return finish(&t);
}

static int important(const char *line) {
  return strstr(line, "WARNING") || strstr(line, "ERROR") || strstr(line, "deprecated");
}

static void add_output(kit_text *t, const kit_json *lines, int all) {
  kit_text whole = kit_text_new(4 * 1048576);
  for (const kit_json *l = kit_json_first(lines); l; l = kit_json_next(l)) {
    const char *s = kit_json_text(l, "");
    if (all || important(s)) kit_addf(&whole, "%s\n", s);
  }
  kit_text safe = hide(whole.data);
  kit_add(t, safe.data);
  kit_text_free(&whole);
  kit_text_free(&safe);
}

static int32_t configs_validate(const kit_json *in) {
  const kit_json *d = device_find(text_of(in, "device", ""));
  if (!d) return refuse("%s", problem);
  kit_text a = arg("configuration", device_file(d)), t = kit_text_new(KIT_RESULT_MAX);
  kit_add(&a, ",\"tail_lines\":1000}");
  const kit_json *j = mcp_call("validate_config", a.data);
  if (!j) return refuse("%s", problem);
  int good = bool_of(j, "success", 0);
  kit_addf(&t, "%s is %s for ESPHome %s.\n", device_file(d), good ? "valid" : "NOT valid", esphome_version);
  add_output(&t, kit_json_get(j, "output"), !good);
  return finish(&t);
}

static int32_t devices_logs(const kit_json *in) {
  const kit_json *d = device_find(text_of(in, "device", ""));
  if (!d) return refuse("%s", problem);
  int seconds = (int)number_of(in, "seconds", 8);
  const char *level = text_of(in, "level", "");
  const kit_json *tags = kit_json_get(in, "tags");
  kit_text a = arg("configuration", device_file(d)), t = kit_text_new(KIT_RESULT_MAX);
  kit_addf(&a, ",\"duration\":%d,\"tail_lines\":400", seconds);
  if (*level) kit_addf(&a, ",\"level\":\"%s\"", level);
  if (kit_json_count(tags)) {
    kit_add(&a, ",\"tags\":");
    kit_add_json(&a, tags);
  }
  kit_add(&a, "}");
  const kit_json *j = mcp_call("get_logs", a.data);
  if (!j) return refuse("%s", problem);
  int all = (int)number_of(j, "device_lines", 0), matched = (int)number_of(j, "matched", 0);
  const kit_json *lines = kit_json_get(j, "output");
  if (!all) {
    kit_addf(&t, "%s sent no log line within %d seconds. ESPHome says:\n", device_name(d), seconds);
    add_output(&t, kit_json_get(j, "connection"), 1);
    return finish(&t);
  }
  kit_addf(&t, "%s, %d seconds, %d of %d lines", device_name(d), seconds, matched, all);
  if ((int)kit_json_count(lines) < matched) kit_addf(&t, ", the last %d", (int)kit_json_count(lines));
  kit_add(&t, ":\n");
  add_output(&t, lines, 1);
  return finish(&t);
}

static int32_t jobs_list(const kit_json *in) {
  const char *wanted = text_of(in, "device", ""), *file = "";
  if (*wanted) {
    const kit_json *d = device_find(wanted);
    if (!d) return refuse("%s", problem);
    file = device_file(d);
  }
  const kit_json *jobs = ws_call("firmware/get_jobs", NULL);
  if (!jobs) return refuse("%s", problem);
  kit_text rows = kit_text_new(KIT_RESULT_MAX - 200), t = kit_text_new(KIT_RESULT_MAX);
  int fit = add_jobs(&rows, jobs, file, text_of(in, "status", ""), 50);
  if (!fit) return say("No firmware job fits.");
  kit_addf(&t, "%d firmware job%s, newest first:\n%s", fit, fit == 1 ? "" : "s", rows.data);
  if (fit > 50) kit_addf(&t, "… and %d older ones\n", fit - 50);
  return finish(&t);
}

static int32_t jobs_get(const kit_json *in) {
  const char *id = text_of(in, "job", "");
  kit_text a = arg("job_id", id), t = kit_text_new(KIT_RESULT_MAX);
  kit_addf(&a, ",\"tail_lines\":%d}", (int)number_of(in, "lines", 40));
  const kit_json *j = mcp_call("get_job", a.data);
  if (!j) return refuse("%s", problem);
  add_job(&t, j);
  const kit_json *jobs = ws_call("firmware/get_jobs", NULL);
  for (const kit_json *next = kit_json_first(jobs); next; next = kit_json_next(next))
    if (!strcmp(text_of(next, "depends_on", ""), id)) {
      kit_add(&t, "Belongs to it:\n");
      add_job(&t, next);
    }
  if (bool_of(j, "queued_update_armed", 0)) kit_add(&t, "The update waits until the device is online.\n");
  if (kit_json_count(kit_json_get(j, "output"))) {
    kit_add(&t, "Last lines:\n");
    add_output(&t, kit_json_get(j, "output"), 1);
  }
  return finish(&t);
}

static int32_t catalog_search(const kit_json *in) {
  int boards = !strcmp(text_of(in, "kind", ""), "boards");
  kit_text a = arg("query", text_of(in, "query", "")), t = kit_text_new(KIT_RESULT_MAX);
  kit_add(&a, ",\"limit\":25}");
  const kit_json *j = ws_call(boards ? "boards/get_boards" : "components/get_components", a.data);
  if (!j) return refuse("%s", problem);
  const kit_json *list = kit_json_get(j, boards ? "boards" : "components");
  int total = (int)number_of(j, "total", 0), shown = (int)kit_json_count(list);
  if (!shown) return say("The catalogue of ESPHome has nothing like this.");
  kit_addf(&t, "%d hit%s%s:\n", total, total == 1 ? "" : "s", total > shown ? ", the first 25" : "");
  for (const kit_json *c = kit_json_first(list); c; c = kit_json_next(c)) {
    const char *about = text_of(c, "description", "");
    kit_addf(&t, "- %s: %s", text_of(c, "id", ""), text_of(c, "name", ""));
    if (boards) kit_addf(&t, " (%s)", text_of(kit_json_get(c, "esphome"), "platform", ""));
    kit_text brief = kit_text_new(300);
    kit_add(&brief, about);
    end_cut(&brief, " …");
    if (*about) kit_addf(&t, ". %s", brief.data);
    kit_text_free(&brief);
    if (*text_of(c, "docs_url", "")) kit_addf(&t, " %s", text_of(c, "docs_url", ""));
    kit_add(&t, "\n");
  }
  return finish(&t);
}

static void add_fields(kit_text *t, const kit_json *fields, int advanced, int depth) {
  for (const kit_json *f = kit_json_first(fields); f && depth < 6; f = kit_json_next(f)) {
    if (!advanced && (bool_of(f, "advanced", 0) || bool_of(f, "hidden", 0))) continue;
    const kit_json *standard = kit_json_get(f, "default_value"), *options = kit_json_get(f, "options");
    for (int i = 0; i < depth; i++) kit_add(t, "  ");
    kit_addf(t, "- %s (%s%s)", text_of(f, "key", ""), text_of(f, "type", ""), bool_of(f, "required", 0) ? ", required" : "");
    kit_text about = kit_text_new(400);
    kit_add(&about, text_of(f, "description", ""));
    end_cut(&about, " …");
    if (about.len) kit_addf(t, ": %s", about.data);
    kit_text_free(&about);
    if (kit_json_kind_of(standard) > KIT_JSON_NULL) {
      kit_add(t, " Default ");
      kit_add_json(t, standard);
    }
    if (kit_json_count(options)) {
      int n = 0;
      kit_add(t, " One of:");
      for (const kit_json *o = kit_json_first(options); o; o = kit_json_next(o)) {
        if (++n > 40) {
          kit_addf(t, " … and %d more", (int)kit_json_count(options) - 40);
          break;
        }
        const kit_json *v = kit_json_kind_of(o) == KIT_JSON_OBJECT ? kit_json_get(o, "value") : o;
        kit_add(t, n > 1 ? ", " : " ");
        if (kit_json_kind_of(v) == KIT_JSON_TEXT) kit_add(t, kit_json_text(v, ""));
        else kit_add_json(t, v);
      }
    }
    kit_add(t, "\n");
    add_fields(t, kit_json_get(f, "config_entries"), advanced, depth + 1);
  }
}

static int32_t catalog_component(const kit_json *in) {
  const char *id = text_of(in, "component", "");
  kit_text a = kit_text_new(1000), t = kit_text_new(KIT_RESULT_MAX);
  kit_add(&a, "{\"component_ids\":[");
  kit_add_quoted(&a, id);
  kit_add(&a, "]");
  if (*text_of(in, "board", "")) {
    kit_add(&a, ",\"board_id\":");
    kit_add_quoted(&a, text_of(in, "board", ""));
  }
  kit_add(&a, "}");
  const kit_json *j = ws_call("components/get_component_bodies", a.data);
  if (!j) return refuse("%s", problem);
  const kit_json *c = kit_json_get(j, id);
  if (!c) return refuse("The catalogue has no component \"%.100s\". catalog.search finds the ids, such as sensor.dht.", id);
  int advanced = bool_of(in, "advanced", 0);
  kit_addf(&t, "%s: %s\n%s\n%s\n", id, text_of(c, "name", ""), text_of(c, "description", ""), text_of(c, "docs_url", ""));
  if (kit_json_count(kit_json_get(c, "dependencies"))) {
    kit_add(&t, "Needs:");
    for (const kit_json *n = kit_json_first(kit_json_get(c, "dependencies")); n; n = kit_json_next(n))
      kit_addf(&t, " %s", kit_json_text(n, ""));
    kit_add(&t, "\n");
  }
  kit_addf(&t, "Fields%s:\n", advanced ? "" : " (advanced: true shows rare ones too)");
  add_fields(&t, kit_json_get(c, "config_entries"), advanced, 0);
  return finish(&t);
}

static int32_t system_info(void) {
  const kit_json *list = devices_load();
  if (!list) return refuse("%s", problem);
  int all = 0, online = 0, offline = 0, updates = 0, changes = 0, broken = 0, fresh = 0, active = 0;
  for (const kit_json *d = kit_json_first(list); d; d = kit_json_next(d)) {
    all++;
    online += !strcmp(device_state(d), "online");
    offline += !strcmp(device_state(d), "offline");
    updates += bool_of(d, "update_available", 0);
    changes += bool_of(d, "has_pending_changes", 0);
    broken += *text_of(d, "load_error", "") != 0;
  }
  for (const kit_json *d = kit_json_first(devices_new()); d; d = kit_json_next(d)) fresh += !bool_of(d, "ignored", 0);
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_addf(&t, "ESPHome %s, Device Builder %s\n%d devices: %d online, %d offline, %d unknown\n", esphome_version, builder_version,
           all, online, offline, all - online - offline);
  kit_addf(&t, "%d with an update available, %d with changes not installed yet\n", updates, changes);
  if (broken) kit_addf(&t, "%d with a problem in the configuration\n", broken);
  if (fresh) kit_addf(&t, "%d new in the network, not taken over yet\n", fresh);
  const kit_json *jobs = ws_call("firmware/get_jobs", NULL), *names = ws_call("config/get_secrets", NULL);
  for (const kit_json *j = kit_json_first(jobs); j; j = kit_json_next(j))
    active += !strcmp(text_of(j, "status", ""), "running") || !strcmp(text_of(j, "status", ""), "queued");
  kit_addf(&t, "%d firmware job%s running or waiting\n", active, active == 1 ? "" : "s");
  if (kit_json_count(names)) {
    int n = 0;
    kit_add(&t, "Names in secrets.yaml, to be used as !secret <name>:");
    for (const kit_json *s = kit_json_first(names); s; s = kit_json_next(s)) kit_addf(&t, "%s %s", n++ ? "," : "", kit_json_text(s, ""));
    kit_add(&t, "\n");
  }
  return finish(&t);
}

int32_t read_tool(const char *tool, const kit_json *in, int *known) {
  if (!strcmp(tool, "system.info")) return system_info();
  if (!strcmp(tool, "devices.list")) return devices_list(in);
  if (!strcmp(tool, "devices.get")) return devices_get(in);
  if (!strcmp(tool, "devices.logs")) return devices_logs(in);
  if (!strcmp(tool, "configs.read")) return configs_read(in);
  if (!strcmp(tool, "configs.history")) return configs_history(in);
  if (!strcmp(tool, "configs.search")) return configs_search(in);
  if (!strcmp(tool, "configs.validate")) return configs_validate(in);
  if (!strcmp(tool, "jobs.list")) return jobs_list(in);
  if (!strcmp(tool, "jobs.get")) return jobs_get(in);
  if (!strcmp(tool, "catalog.search")) return catalog_search(in);
  if (!strcmp(tool, "catalog.component")) return catalog_component(in);
  *known = 0;
  return 0;
}
