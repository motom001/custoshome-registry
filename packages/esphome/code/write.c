/* The tools that change something. With `preview` they only tell what would happen. */
#include <stdio.h>
#include <string.h>

#include "esphome.h"

int check_text(const char *file, const char *yaml, kit_text *out) {
  kit_text a = arg("configuration", file);
  kit_add(&a, ",\"content\":");
  kit_add_quoted(&a, yaml);
  kit_add(&a, "}");
  const kit_json *j = a.cut ? NULL : ws_call("editor/validate_yaml", a.data);
  kit_text_free(&a);
  if (!j) return -1;
  int errors = 0;
  static const char *const kinds[] = {"yaml_errors", "validation_errors"};
  for (int k = 0; k < 2; k++)
    for (const kit_json *e = kit_json_first(kit_json_get(j, kinds[k])); e; e = kit_json_next(e)) {
      const kit_json *line = kit_json_get(kit_json_get(e, "range"), "start_line");
      kit_text words = hide(text_of(e, "message", ""));
      if (++errors > 20) continue;
      if (line) kit_addf(out, "- line %.0f: %s\n", kit_json_number(line, 0) + 1, words.data);
      else kit_addf(out, "- %s\n", words.data);
      kit_text_free(&words);
    }
  if (errors > 20) kit_addf(out, "- … and %d more\n", errors - 20);
  return !errors;
}

static void add_check(kit_text *t, const char *file, const char *yaml) {
  kit_text errors = kit_text_new(8000);
  int good = check_text(file, yaml, &errors);
  if (good == 1) kit_add(t, "ESPHome finds the result valid.\n");
  else if (!good) kit_addf(t, "ATTENTION, ESPHome finds errors in the result:\n%s", errors.data);
  else kit_addf(t, "The result could not be checked. %s\n", problem);
  kit_text_free(&errors);
}

/* How often `part` occurs, and where first. */
static int occurs(const char *text, const char *part, const char **at) {
  int n = 0;
  *at = NULL;
  for (const char *p = text; (p = strstr(p, part)); p++)
    if (!n++) *at = p;
  return n;
}

static kit_text replaced(const char *text, const char *at, size_t old, const char *with) {
  kit_text t = kit_text_new(4 * 1048576);
  kit_add_bytes(&t, text, (size_t)(at - text));
  kit_add(&t, with);
  kit_add(&t, at + old);
  return t;
}

static void add_marked(kit_text *t, const char *text, char mark) {
  while (*text) {
    const char *end = strchr(text, '\n');
    kit_addf(t, "  %c ", mark);
    kit_add_bytes(t, text, end ? (size_t)(end - text) : strlen(text));
    kit_add(t, "\n");
    if (!end) break;
    text = end + 1;
  }
}

/* Tells when a text writes a password or key openly; it is shown hidden in the preview. */
static int openly(const char *text) {
  kit_text h = hide(text);
  int yes = strcmp(h.data, text) != 0;
  kit_text_free(&h);
  return yes;
}

static int32_t edit(const kit_json *d, const kit_json *in, int preview) {
  const char *file = device_file(d);
  const kit_json *edits = kit_json_get(in, "edits");
  if (!kit_json_count(edits)) return refuse("Give edits: old_text as it stands in configs.read, and new_text.");
  kit_text a = arg("configuration", file);
  kit_add(&a, ",\"with_hash\":true}");
  const kit_json *now = mcp_call("get_config", a.data);
  if (!now) return refuse("%s", problem);
  const char *hash = text_of(now, "sha256", "");
  /* Changes are looked up in the text as the assistant sees it: a match inside a hidden value would give it away. */
  kit_text seen = hide(text_of(now, "yaml", "")), real = kit_text_new(4 * 1048576), t = kit_text_new(KIT_RESULT_MAX);
  kit_add(&real, text_of(now, "yaml", ""));
  int n = 0, whole = 1, open = 0;
  kit_addf(&t, "Changes %s (%s):\n", file, device_name(d));
  for (const kit_json *e = kit_json_first(edits); e; e = kit_json_next(e)) {
    const char *old = text_of(e, "old_text", ""), *new = text_of(e, "new_text", ""), *at;
    n++;
    if (!*old) return refuse("Edit %d has no old_text. Nothing was changed.", n);
    if (strstr(old, HIDDEN) || strstr(new, HIDDEN))
      return refuse("Edit %d contains " HIDDEN ". That stands for a password or key only a person can see in ESPHome; choose an "
                    "old_text around it, the value itself stays as it is. Nothing was changed.", n);
    int found = occurs(seen.data, old, &at);
    if (found != 1)
      return refuse(found ? "Edit %d: old_text occurs %d times in %s; add more lines around it. Nothing was changed."
                          : "Edit %d: old_text is not in the configuration (found %d times in %s). It must match exactly, spaces too; read it again "
                            "with configs.read. Nothing was changed.", n, found, file);
    int line = 1;
    for (const char *p = seen.data; p < at; p++) line += *p == '\n';
    kit_addf(&t, "Line %d:\n", line);
    add_marked(&t, old, '-');
    kit_text shown = hide(new);
    add_marked(&t, shown.data, '+');
    open |= openly(new);
    kit_text next = replaced(seen.data, at, strlen(old), shown.data);
    kit_text_free(&seen);
    kit_text_free(&shown);
    seen = next;
    if (whole && occurs(real.data, old, &at) == 1) {
      next = replaced(real.data, at, strlen(old), new);
      kit_text_free(&real);
      real = next;
    } else whole = 0;
  }
  if (open) kit_add(&t, "This writes a password or key openly into the file. Better: put it into secrets.yaml in ESPHome and write !secret <name>.\n");
  if (preview) {
    if (whole) add_check(&t, file, real.data);
    kit_add(&t, "Only the file changes; the device keeps its firmware until firmware.run installs it.");
    return finish(&t);
  }
  kit_text w = arg("configuration", file);
  kit_add(&w, ",\"expected_hash\":");
  kit_add_quoted(&w, hash);
  kit_add(&w, ",\"edits\":[");
  n = 0;
  for (const kit_json *e = kit_json_first(edits); e; e = kit_json_next(e)) {
    kit_add(&w, n++ ? ",{\"old_text\":" : "{\"old_text\":");
    kit_add_quoted(&w, text_of(e, "old_text", ""));
    kit_add(&w, ",\"new_text\":");
    kit_add_quoted(&w, text_of(e, "new_text", ""));
    kit_add(&w, "}");
  }
  kit_add(&w, "]}");
  if (w.cut || !mcp_call("edit_config", w.data)) return refuse("Nothing was changed. %s", w.cut ? "The text is too long." : problem);
  kit_add(&t, "Saved.\n");
  if (whole) add_check(&t, file, real.data);
  kit_add(&t, "The device keeps its firmware until firmware.run installs it.");
  return finish(&t);
}

static int host_name(const char *s) {
  size_t n = strlen(s);
  if (!n || n > 31 || s[0] == '-' || s[n - 1] == '-') return 0;
  return strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789-_") == n;
}

static int32_t create(const kit_json *in, int preview) {
  const char *name = text_of(in, "name", ""), *friendly = text_of(in, "friendly_name", "");
  const char *board = text_of(in, "board", ""), *yaml = text_of(in, "yaml", "");
  char file[48];
  if (!host_name(name))
    return refuse("name is the host name of the device: up to 31 small letters, digits, - and _, such as living-room-sensor.");
  snprintf(file, sizeof file, "%s.yaml", name);
  if (!strncmp(name, "secrets", 7)) return refuse("%s is not a name for a device.", name);
  if (!*board == !*yaml) return refuse("Give either board (an id from catalog.search) or yaml (the whole configuration).");
  if (strstr(yaml, HIDDEN)) return refuse("yaml contains " HIDDEN ", which stands for a password or key. Write !secret <name> there.");
  const kit_json *list = devices_load();
  if (!list) return refuse("%s", problem);
  for (const kit_json *d = kit_json_first(list); d; d = kit_json_next(d))
    if (same(device_file(d), file) || same(text_of(d, "name", ""), name))
      return refuse("There is a device %s already: %s (%s).", name, device_name(d), device_file(d));
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  if (*board) {
    kit_text b = arg("board_id", board);
    kit_add(&b, "}");
    const kit_json *found = ws_call("boards/get_board", b.data);
    if (!found || kit_json_kind_of(found) != KIT_JSON_OBJECT)
      return refuse("ESPHome has no board \"%.100s\". catalog.search with kind boards finds the ids.", board);
    kit_addf(&t, "Creates %s for %s (%s), as the assistant of ESPHome does: with logger, API with a new key, updates over the air "
                 "and Wi-Fi from the names wifi_ssid and wifi_password in secrets.yaml.\n",
             file, *friendly ? friendly : name, text_of(found, "name", board));
  } else {
    kit_text shown = hide(yaml);
    kit_addf(&t, "Creates %s:\n", file);
    add_marked(&t, shown.data, '+');
    if (openly(yaml)) kit_add(&t, "This writes a password or key openly into the file. Better: !secret <name>.\n");
    kit_text_free(&shown);
    if (preview) add_check(&t, file, yaml);
  }
  if (preview) {
    kit_add(&t, "The first install on a new device needs a cable; do it in ESPHome.");
    return finish(&t);
  }
  kit_text a = arg("name", name);
  kit_add(&a, ",\"friendly_name\":");
  kit_add_quoted(&a, *friendly ? friendly : name);
  if (*board) {
    kit_add(&a, ",\"board_id\":");
    kit_add_quoted(&a, board);
  } else {
    kit_add(&a, ",\"file_content\":");
    kit_add_quoted(&a, yaml);
  }
  kit_add(&a, "}");
  const kit_json *made = ws_call("devices/create", a.data);
  if (!made) return refuse("Nothing was created. %s", problem);
  kit_addf(&t, "Created: %s.\n", text_of(made, "configuration", file));
  if (*text_of(made, "warning", "")) {
    kit_text h = hide(text_of(made, "warning", ""));
    kit_addf(&t, "ESPHome says: %s\n", h.data);
  }
  if (*yaml) add_check(&t, file, yaml);
  kit_add(&t, "The first install on a new device needs a cable; do it in ESPHome.");
  return finish(&t);
}

/* The difference between an earlier version and now, turned round: what going back does. */
static void add_way_back(kit_text *t, const char *diff) {
  kit_text bare = kit_text_new(4 * 1048576), marks = kit_text_new(1048576);
  int body = 0;
  for (const char *p = diff; *p;) {
    const char *end = strchr(p, '\n');
    size_t n = end ? (size_t)(end - p) : strlen(p);
    if (!strncmp(p, "@@", 2)) {
      body = 1;
      kit_add(&marks, "@");
      kit_add(&bare, "\n");
    } else if (body && n && *p != '\\') {
      kit_add(&marks, *p == '+' ? "-" : *p == '-' ? "+" : " ");
      kit_add_bytes(&bare, p + 1, n - 1);
      kit_add(&bare, "\n");
    }
    p += n + (end != NULL);
  }
  kit_text safe = hide(bare.data);
  const char *p = safe.data;
  for (size_t i = 0; i < marks.len && *p; i++) {
    const char *end = strchr(p, '\n');
    size_t n = end ? (size_t)(end - p) : strlen(p);
    if (marks.data[i] == '@') kit_add(t, i ? "  …\n" : "");
    else {
      kit_addf(t, "  %c ", marks.data[i]);
      kit_add_bytes(t, p, n);
      kit_add(t, "\n");
    }
    p += n + (end != NULL);
  }
}

static int32_t restore(const kit_json *d, const kit_json *in, int preview) {
  const char *version = text_of(in, "version", "");
  if (!*version) return refuse("Which version? configs.history lists them.");
  kit_text a = arg("configuration", device_file(d)), t = kit_text_new(KIT_RESULT_MAX);
  kit_add(&a, ",\"sha\":");
  kit_add_quoted(&a, version);
  kit_add(&a, "}");
  const kit_json *j = ws_call("version_history/get_diff", a.data);
  if (!j) return refuse("%s", problem);
  if (!*text_of(j, "diff", "")) return say("The configuration is the same as in this version. There is nothing to change.");
  kit_addf(&t, "Takes %s (%s) back to version %s:\n", device_file(d), device_name(d), version);
  add_way_back(&t, text_of(j, "diff", ""));
  if (!preview) {
    if (!ws_call("version_history/restore", a.data)) return refuse("Nothing was changed. %s", problem);
    kit_add(&t, "Saved. ");
  }
  kit_add(&t, "The device keeps its firmware until firmware.run installs it.");
  return finish(&t);
}

static int32_t unarchive(const char *wanted, int preview) {
  const kit_json *list = ws_call("devices/list_archived", NULL), *hit = NULL;
  if (!list) return refuse("%s", problem);
  int hits = 0;
  kit_text names = kit_text_new(3000);
  for (const kit_json *d = kit_json_first(list); d; d = kit_json_next(d)) {
    kit_addf(&names, "\n- %s (%s)", device_name(d), device_file(d));
    if (!same(device_file(d), wanted) && !same(device_name(d), wanted) && !same(text_of(d, "name", ""), wanted)) continue;
    hit = d;
    hits++;
  }
  if (hits != 1)
    return refuse("%s \"%.100s\". In the archive:%s", hits ? "Several archived devices are called" : "The archive has no device",
                  wanted, names.len ? names.data : " nothing");
  kit_text a = arg("configuration", device_file(hit)), t = kit_text_new(2000);
  kit_add(&a, "}");
  if (!preview && !ws_call("devices/unarchive", a.data)) return refuse("Nothing was changed. %s", problem);
  kit_addf(&t, preview ? "Brings %s (%s) back from the archive." : "%s (%s) is back from the archive.", device_name(hit), device_file(hit));
  return finish(&t);
}

static int32_t configs_change(const kit_json *in, int preview) {
  const char *action = text_of(in, "action", ""), *wanted = text_of(in, "device", "");
  if (!strcmp(action, "create")) return create(in, preview);
  if (!*wanted) return refuse("Which device? devices.list shows them.");
  if (!strcmp(action, "unarchive")) return unarchive(wanted, preview);
  const kit_json *d = device_find(wanted);
  if (!d) return refuse("%s", problem);
  if (!strcmp(action, "edit")) return edit(d, in, preview);
  if (!strcmp(action, "restore")) return restore(d, in, preview);
  kit_text a = arg("configuration", device_file(d)), t = kit_text_new(4000);
  if (!strcmp(action, "archive")) {
    kit_add(&a, "}");
    if (!preview && !ws_call("devices/archive", a.data)) return refuse("Nothing was changed. %s", problem);
    kit_addf(&t, preview ? "Moves %s (%s) into the archive of ESPHome and removes what was built for it. The device itself keeps "
                           "running; unarchive brings the configuration back."
                         : "%s (%s) is in the archive. The device itself keeps running; unarchive brings the configuration back.",
             device_name(d), device_file(d));
    return finish(&t);
  }
  if (!strcmp(action, "friendly_name")) {
    const char *name = text_of(in, "friendly_name", "");
    if (!*name) return refuse("Give the new name as friendly_name.");
    kit_add(&a, ",\"new_friendly_name\":");
    kit_add_quoted(&a, name);
    kit_add(&a, "}");
    if (!preview && !ws_call("devices/edit_friendly_name", a.data)) return refuse("Nothing was changed. %s", problem);
    kit_addf(&t, "%s (%s) %s \"%s\" in the configuration. The device shows it after the next install.", device_name(d), device_file(d),
             preview ? "gets the name" : "now has the name", name);
    return finish(&t);
  }
  return refuse("Unknown action.");
}

/* ---------- Firmware ---------- */

static int32_t firmware_run(const kit_json *in, int preview) {
  const char *action = text_of(in, "action", ""), *job = text_of(in, "job", "");
  const kit_json *wanted = kit_json_get(in, "devices");
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  if (!strcmp(action, "cancel")) {
    if (!*job) return refuse("Which job? jobs.list shows them.");
    kit_text a = arg("job_id", job);
    if (preview) {
      kit_add(&a, ",\"tail_lines\":0}");
      const kit_json *j = mcp_call("get_job", a.data);
      if (!j) return refuse("%s", problem);
      const char *status = text_of(j, "status", "");
      if (strcmp(status, "running") && strcmp(status, "queued")) return refuse("Job %s is not running any more: %s.", job, status);
      kit_addf(&t, "Cancels job %s (%s %s, %s).", job, text_of(j, "job_type", ""), text_of(j, "configuration", ""), status);
      if (!strcmp(text_of(j, "job_type", ""), "upload") && !strcmp(status, "running"))
        kit_add(&t, " ATTENTION: it is writing to the device right now; the device then stays with its old firmware.");
      return finish(&t);
    }
    kit_add(&a, "}");
    const kit_json *j = mcp_call("cancel_job", a.data);
    if (!j) return refuse("%s", problem);
    kit_addf(&t, "Asked ESPHome to cancel job %s; it is now: %s.", job, text_of(j, "status", "gone"));
    return finish(&t);
  }
  int install = !strcmp(action, "install"), compile = !strcmp(action, "compile"), clean = !strcmp(action, "clean");
  if (!install && !compile && !clean && strcmp(action, "drop_waiting")) return refuse("Unknown action.");
  if (!kit_json_count(wanted)) return refuse("Which devices? devices.list shows them.");
  kit_text files = kit_text_new(20000);
  kit_add(&files, "{\"configurations\":[");
  kit_add(&t, install   ? preview ? "Builds the firmware and installs it over the air:\n" : "Installing:\n"
              : compile ? preview ? "Builds the firmware, installs nothing:\n" : "Building:\n"
              : clean   ? preview ? "Deletes what was built, so that the next build starts anew, and cancels running jobs of:\n" : "Cleaning:\n"
                        : preview ? "Drops the update that waits until the device is online:\n" : "Waiting update dropped:\n");
  const kit_json *chosen[50];
  int n = 0, risky = 0;
  for (const kit_json *w = kit_json_first(wanted); w && n < 50; w = kit_json_next(w)) {
    const kit_json *d = device_find(kit_json_text(w, "")), *r = kit_json_get(d, "runtime_state");
    if (!d) return refuse("%s Nothing was started.", problem);
    int twice = 0;
    for (int i = 0; i < n; i++) twice |= chosen[i] == d;
    if (twice) continue;
    if (*text_of(d, "load_error", "") && (install || compile)) {
      kit_text h = hide(text_of(d, "load_error", ""));
      return refuse("%s cannot be built: %s Nothing was started.", device_name(d), h.data);
    }
    chosen[n] = d;
    if (n++) kit_add(&files, ",");
    kit_add_quoted(&files, device_file(d));
    kit_addf(&t, "- %s (%s)", device_name(d), device_file(d));
    if (install && preview) {
      const char *now = text_of(r, "deployed_version", ""), *state = device_state(d);
      kit_addf(&t, ": %s", state);
      if (*now) kit_addf(&t, ", firmware %s → %s", now, esphome_version);
      else kit_addf(&t, ", firmware unknown → %s", esphome_version);
      if (bool_of(d, "has_pending_changes", 0)) kit_add(&t, ", with the changes of the configuration");
      if (!strcmp(state, "offline")) kit_add(&t, "; offline: built now, installed when it is online again");
      risky = 1;
    }
    kit_add(&t, "\n");
  }
  kit_add(&files, "]}");
  if (preview) {
    if (risky)
      kit_add(&t, "A configuration with errors is not installed. There is no way back over the air if the new firmware loses Wi-Fi: "
                  "then only a cable helps. Each device restarts and is away for a moment.");
    return finish(&t);
  }
  if (install || compile) {
    const kit_json *jobs = ws_call(install ? "firmware/install_bulk" : "firmware/compile_bulk", files.data);
    if (!jobs) return refuse("Nothing was started. %s", problem);
    int started = 0;
    kit_add(&t, "Jobs:\n");
    for (const kit_json *j = kit_json_first(jobs); j; j = kit_json_next(j), started++)
      kit_addf(&t, "- %s for %s%s\n", text_of(j, "job_id", "?"), text_of(j, "configuration", ""),
               bool_of(j, "is_deferred_install", 0) ? ", installs when the device is online" : "");
    if (!started) return refuse("ESPHome started no job. configs.validate may tell why.");
    if (started < n) kit_addf(&t, "ESPHome skipped %d device%s.\n", n - started, n - started == 1 ? "" : "s");
    kit_add(&t, "This takes minutes. jobs.get shows how it goes, and for an install also the job that writes to the device.");
    return finish(&t);
  }
  for (int i = 0; i < n; i++) {
    kit_text a = arg("configuration", device_file(chosen[i]));
    kit_add(&a, "}");
    if (!ws_call(clean ? "firmware/clean" : "firmware/clear_queued_update", a.data))
      return refuse("%s: %s %d of %d done.", device_name(chosen[i]), problem, i, n);
    kit_text_free(&a);
  }
  return finish(&t);
}

int32_t write_tool(const char *tool, const kit_json *in, int preview, int *known) {
  if (!strcmp(tool, "configs.change")) return configs_change(in, preview);
  if (!strcmp(tool, "firmware.run")) return firmware_run(in, preview);
  *known = 0;
  return 0;
}
