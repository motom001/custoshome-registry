/*
 * Part of main.c: setting up Home Assistant. setup.read, setup.change (many entries of one kind at once),
 * integrations.change (setup and options flows) and dashboards.change (what is on a dashboard).
 *
 * Every kind of entry is one row of KINDS: the commands of the WebSocket API are <prefix>/list, /create, /update and
 * /delete, the same way the interface of Home Assistant sends them.
 */

/* ---- Kinds of entries ---- */

typedef struct {
  const char *what;    /* as the assistant names it */
  const char *prefix;  /* of the commands */
  const char *id_out;  /* the id in a command */
  const char *id_in;   /* the id in the list */
  const char *name_in; /* the name in the list */
  int merge;           /* an update replaces every field: send the old ones along */
  const char *related; /* item_type of search/related */
} Kind;

static const Kind KINDS[] = {
    {"floor", "config/floor_registry", "floor_id", "floor_id", "name", 0, "floor"},
    {"area", "config/area_registry", "area_id", "area_id", "name", 0, "area"},
    {"label", "config/label_registry", "label_id", "label_id", "name", 0, "label"},
    {"category", "config/category_registry", "category_id", "category_id", "name", 0, NULL},
    {"input_boolean", "input_boolean", "input_boolean_id", "id", "name", 1, "entity"},
    {"input_button", "input_button", "input_button_id", "id", "name", 1, "entity"},
    {"input_datetime", "input_datetime", "input_datetime_id", "id", "name", 1, "entity"},
    {"input_number", "input_number", "input_number_id", "id", "name", 1, "entity"},
    {"input_select", "input_select", "input_select_id", "id", "name", 1, "entity"},
    {"input_text", "input_text", "input_text_id", "id", "name", 1, "entity"},
    {"counter", "counter", "counter_id", "id", "name", 1, "entity"},
    {"timer", "timer", "timer_id", "id", "name", 1, "entity"},
    {"schedule", "schedule", "schedule_id", "id", "name", 1, "entity"},
    {"zone", "zone", "zone_id", "id", "name", 0, "entity"},
    {"person", "person", "person_id", "id", "name", 1, "entity"},
    {"tag", "tag", "tag_id", "id", "name", 0, NULL},
    {"dashboard", "lovelace/dashboards", "dashboard_id", "id", "title", 0, NULL},
    {"resource", "lovelace/resources", "resource_id", "id", "url", 0, NULL},
    {"credential", "application_credentials", "application_credentials_id", "id", "name", 0, NULL},
    {"entity", "config/entity_registry", "entity_id", "entity_id", "name", 0, "entity"},
    {"device", "config/device_registry", "device_id", "id", "name_by_user", 0, "device"},
    {"integration", "config_entries", "entry_id", "entry_id", "title", 0, "config_entry"},
};

#define ITEMS_MAX 100

static const Kind *kind_row(const char *what) {
  for (size_t i = 0; i < sizeof KINDS / sizeof *KINDS; i++)
    if (is(KINDS[i].what, what)) return &KINDS[i];
  return NULL;
}

static int same_text(const char *a, const char *b) { return a && b && strlen(a) == strlen(b) && contains(a, b); }

/* The entries there are now, as a list; NULL with problem set. */
static JValue *kind_list(const Kind *k, const char *scope) {
  Text cmd = {.max = 400};
  add(&cmd, "{\"type\":\"%s/%s\"", k->prefix, is(k->what, "integration") ? "get" : "list");
  if (is(k->what, "category")) {
    add(&cmd, ",\"scope\":");
    jstr(&cmd, scope);
  }
  add(&cmd, "}");
  JValue *r = ws1(cmd.s);
  if (r && is(k->what, "person")) r = json_get(r, "storage");
  return r;
}

static const char *kind_name(const Kind *k, const JValue *e) {
  const char *second = is(k->what, "entity") ? "original_name" : is(k->what, "device") ? "name" : k->id_in;
  return json_str(e, k->name_in, json_str(e, second, json_str(e, k->id_in, "?")));
}

/* An entry by its id or whole name; NULL with problem set. */
static JValue *kind_find(const Kind *k, const JValue *list, const char *wanted) {
  if (!wanted || !*wanted) {
    snprintf(problem, sizeof problem, "Name it with id (its id or its whole name).");
    return NULL;
  }
  for (JValue *e = list ? list->child : NULL; e; e = e->next)
    if (is(json_str(e, k->id_in, NULL), wanted)) return e;
  JValue *found = NULL;
  int n = 0;
  for (JValue *e = list ? list->child : NULL; e; e = e->next) {
    /* A dashboard also goes by its address, an integration by its domain. */
    const char *also = is(k->what, "dashboard") ? json_str(e, "url_path", NULL)
                     : is(k->what, "integration") ? json_str(e, "domain", NULL) : NULL;
    if (same_text(kind_name(k, e), wanted) || is(also, wanted)) {
      found = e;
      n++;
    }
  }
  if (n == 1) return found;
  if (n) snprintf(problem, sizeof problem, "%d of kind %s are called \"%.80s\"; name one by its id.", n, k->what, wanted);
  else snprintf(problem, sizeof problem, "There is no %s \"%.80s\".", k->what, wanted);
  return NULL;
}

/* ---- setup.read ---- */

static int fits_query(const JValue *e, const char *query) {
  if (!query || !*query) return 1;
  Text j = {.max = 200000};
  jout(&j, e, NULL); /* never a secret */
  return contains(j.s, query);
}

/* One row of integration/descriptions, with the integrations of a brand below it. */
static void handler_rows(Text *t, const JValue *all, const char *query, int helper, int *n, int limit) {
  for (const JValue *i = all && all->type == J_OBJECT ? all->child : NULL; i; i = i->next) {
    const char *name = json_str(i, "name", i->key);
    if (json_true(i, "config_flow") && (!query || contains(i->key, query) || contains(name, query)) && (*n)++ < limit)
      add(t, "- %s: %s%s\n", i->key, name, helper ? ", helper" : "");
    handler_rows(t, json_get(i, "integrations"), query, helper, n, limit);
  }
}

static int32_t setup_handlers(const JValue *input) {
  JValue *r = ws1("{\"type\":\"integration/descriptions\"}");
  if (!r) return say_problem();
  const char *query = json_str(input, "query", NULL);
  int n = 0, limit = limit_of(input, 200);
  Text t = {.max = LONG_MAX_TEXT};
  add(&t, "Integrations that can be set up with integrations.change start:\n");
  static const char *const from[] = {"core", "custom"};
  for (int i = 0; i < 2; i++) {
    handler_rows(&t, json_get(json_get(r, from[i]), "integration"), query, 0, &n, limit);
    handler_rows(&t, json_get(json_get(r, from[i]), "helper"), query, 1, &n, limit);
  }
  if (!n) add(&t, "none fits\n");
  if (n > limit) add(&t, "… %d more: narrow with query\n", n - limit);
  return finish(&t);
}

static int32_t setup_blueprints(const JValue *input) {
  Text t = {.max = LONG_MAX_TEXT};
  static const char *const domains[] = {"automation", "script", "template"};
  const char *id = json_str(input, "id", NULL), *query = json_str(input, "query", NULL);
  for (int i = 0; i < 3; i++) {
    Text cmd = {.max = 200};
    add(&cmd, "{\"type\":\"blueprint/list\",\"domain\":\"%s\"}", domains[i]);
    JValue *r = ws1(cmd.s);
    if (!r) continue; /* a domain that is not loaded */
    for (JValue *b = r->child; b; b = b->next) {
      const JValue *m = json_get(b, "metadata");
      if (id ? !is(b->key, id) && !same_text(json_str(m, "name", ""), id) : !fits_query(m, query) && !contains(b->key, query))
        continue;
      add(&t, "- %s, %s: %s\n", domains[i], b->key, json_str(m, "name", json_str(b, "error", "?")));
      if (id) {
        jout(&t, m, NULL);
        add(&t, "\n");
      }
    }
  }
  if (!t.len) add(&t, "No blueprint%s.\n", id || query ? " fits" : "");
  return finish(&t);
}

/* The address of a dashboard by address, id or title: "" for the default one; NULL with problem set. */
static const char *dashboard_path(const char *wanted) {
  if (!wanted || !*wanted) return "";
  const Kind *k = kind_row("dashboard");
  JValue *list = kind_list(k, NULL);
  if (!list) return NULL;
  JValue *d = kind_find(k, list, wanted);
  return d ? json_str(d, "url_path", "") : NULL;
}

/* What is on a dashboard. An empty object when it has no content of its own yet; NULL with problem set. */
static JValue *dashboard_config(const char *path) {
  Text cmd = {.max = 1000};
  add(&cmd, "{\"type\":\"lovelace/config\",\"url_path\":");
  if (*path) jstr(&cmd, path);
  else add(&cmd, "null");
  add(&cmd, "}");
  const char *cmds[] = {cmd.s};
  if (!ws_run(cmds, 1)) return NULL;
  if (ws_ok(0)) return ws_res(0);
  if (is(json_str(json_get(ws_msg[0], "error"), "code", ""), "config_not_found") && contains(ws_err(0), "No config"))
    return json_parse("{}", 2);
  snprintf(problem, sizeof problem, "Home Assistant: %.500s", ws_err(0));
  return NULL;
}

/* A view by its path, title or place (0 is the first); NULL when there is none. */
static JValue *view_of(const JValue *config, const char *wanted, int *place) {
  const JValue *views = json_get(config, "views");
  int i = 0;
  for (JValue *v = views ? views->child : NULL; v; v = v->next, i++) {
    char nr[16];
    snprintf(nr, sizeof nr, "%d", i);
    if (is(json_str(v, "path", NULL), wanted) || same_text(json_str(v, "title", ""), wanted) || is(nr, wanted)) {
      *place = i;
      return v;
    }
  }
  return NULL;
}

static void views_text(Text *t, const JValue *config) {
  const JValue *views = json_get(config, "views");
  int i = 0;
  if (json_get(config, "strategy")) add(t, "  made by a strategy\n");
  for (const JValue *v = views ? views->child : NULL; v; v = v->next, i++) {
    int cards = 0, sections = 0;
    for (const JValue *c = json_get(v, "cards") ? json_get(v, "cards")->child : NULL; c; c = c->next) cards++;
    for (const JValue *s = json_get(v, "sections") ? json_get(v, "sections")->child : NULL; s; s = s->next) {
      sections++;
      for (const JValue *c = json_get(s, "cards") ? json_get(s, "cards")->child : NULL; c; c = c->next) cards++;
    }
    add(t, "  %d: %s", i, json_str(v, "title", "(no title)"));
    if (json_str(v, "path", NULL)) add(t, " [%s]", json_str(v, "path", ""));
    add(t, ", %d sections, %d cards\n", sections, cards);
  }
  if (!i && !json_get(config, "strategy")) add(t, "  no views of its own\n");
}

static int32_t setup_view(const JValue *input) {
  const char *path = dashboard_path(json_str(input, "id", NULL));
  if (!path) return say_problem();
  JValue *c = dashboard_config(path);
  if (!c) return say_problem();
  Text t = {.max = LONG_MAX_TEXT};
  const char *view = json_str(input, "view", NULL);
  add(&t, "Dashboard %s:\n", *path ? path : "(default)");
  if (view) {
    int place;
    JValue *v = view_of(c, view, &place);
    if (!v) return say("There is no such view; setup.read dashboard_content without view lists them.");
    add(&t, "View %d:\n", place);
    jout(&t, v, NULL);
  } else {
    views_text(&t, c);
    add(&t, "Content:\n");
    jout(&t, c, NULL);
  }
  if (t.cut) {
    Text s = {.max = LONG_MAX_TEXT};
    add(&s, "Dashboard %s is too large for one answer; read it view by view with view:\n", *path ? path : "(default)");
    views_text(&s, c);
    return finish(&s);
  }
  add(&t, "\n");
  return finish(&t);
}

static int32_t flow_read(const JValue *input);

static int32_t setup_read(const JValue *input) {
  const char *what = json_str(input, "what", "");
  if (is(what, "available_integrations")) return setup_handlers(input);
  if (is(what, "blueprint")) return setup_blueprints(input);
  if (is(what, "dashboard_content")) return setup_view(input);
  if (is(what, "open_setups")) return flow_read(input);
  const Kind *k = kind_row(what);
  if (!k) return say("Unknown what.");
  JValue *list = kind_list(k, json_str(input, "scope", "automation"));
  if (!list) return say_problem();
  Text t = {.max = LONG_MAX_TEXT};
  const char *id = json_str(input, "id", NULL);
  if (id) {
    JValue *e = kind_find(k, list, id);
    if (!e) return say_problem();
    jout(&t, e, NULL);
    add(&t, "\n");
    return finish(&t);
  }
  const char *query = json_str(input, "query", NULL);
  int n = 0, shown = 0, limit = limit_of(input, 200);
  for (JValue *e = list->child; e; e = e->next) {
    if (!fits_query(e, query)) continue;
    if (n++ >= limit) continue;
    shown++;
    add(&t, "- ");
    jout(&t, e, NULL);
    add(&t, "\n");
  }
  if (!n) add(&t, "None of kind %s%s.\n", what, query ? " fits" : " yet");
  if (n > shown) add(&t, "… %d more: narrow with query or limit\n", n - shown);
  return finish(&t);
}

/* ---- setup.change ---- */

/* Text or list of an item, read as the ids Home Assistant wants. 1 when *out holds JSON, 0 with problem set. */
static int field_json(const Kind *k, const JValue *f, const char **key, Text *out) {
  *key = f->key;
  int empty = f->type == J_STRING && !*f->string;
  int registry = is(k->what, "entity") || is(k->what, "device");
  if (is(f->key, "area") || is(f->key, "floor")) {
    int area = is(f->key, "area");
    *key = area ? "area_id" : "floor_id";
    if (empty || f->type == J_NULL) {
      add(out, "null");
      return 1;
    }
    const char *id = f->type == J_STRING ? reg_find(area ? area_reg : floor_reg, *key, f->string, f->key) : NULL;
    if (!id) return 0;
    jstr(out, id);
    return 1;
  }
  if (is(f->key, "labels") && f->type == J_ARRAY) {
    Text names = {.max = 4000};
    char *j = labels_json(f, &names);
    if (!j) return 0;
    add(out, "%s", j);
    return 1;
  }
  if (registry && (is(f->key, "disabled") || is(f->key, "hidden"))) {
    *key = is(f->key, "disabled") ? "disabled_by" : "hidden_by";
    add(out, f->type == J_TRUE ? "\"user\"" : "null");
    return 1;
  }
  if (is(f->key, "name")) {
    if (is(k->what, "device")) *key = "name_by_user";
    if (is(k->what, "dashboard") || is(k->what, "integration")) *key = "title";
  }
  if (is(k->what, "resource") && is(f->key, "type")) *key = "res_type";
  static const char *const clears[] = {"icon", "picture", "color", "description", "device_class", "temperature_entity_id",
                                       "humidity_entity_id"};
  int clear = registry && is(f->key, "name");
  for (size_t i = 0; i < sizeof clears / sizeof *clears; i++) clear |= is(f->key, clears[i]);
  if (empty && clear) add(out, "null");
  else jraw(out, f);
  return 1;
}

/* The commands of one call, sent together. */
typedef struct {
  char *cmd;   /* WebSocket command, or NULL: DELETE of path */
  char *path;
  char *label; /* what the answer says about it */
} Step;

static Step steps[2 * ITEMS_MAX];
static int step_count, step_failed;

static void step(char *cmd, char *path, const char *fmt, const char *a, const char *b, const char *c) {
  if (step_count >= 2 * ITEMS_MAX) return;
  Text l = {.max = 2000};
  add(&l, fmt, a, b, c);
  steps[step_count++] = (Step){.cmd = cmd, .path = path, .label = l.s};
}

static long seconds_now(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec;
}

/* Sends every step and says for each whether it worked. One that fails does not stop the others. */
static void run_steps(Text *t) {
  long begin = seconds_now();
  int done = 0;
  for (int at = 0; at < step_count;) {
    if (seconds_now() - begin > 60) {
      add(t, "- not reached in time, send these again:");
      for (; at < step_count; at++, step_failed++) add(t, " %s;", steps[at].label);
      add(t, "\n");
      break;
    }
    if (!steps[at].cmd) {
      int32_t status;
      char *raw;
      JValue *r = rest("DELETE", steps[at].path, NULL, &status, &raw);
      if (status == 200) {
        done++;
        add(t, "- %s: done%s\n", steps[at].label, json_true(r, "require_restart") ? ", needs a restart of Home Assistant" : "");
      } else {
        rest_problem(status, r, raw);
        step_failed++;
        add(t, "- %s: FAILED: %s\n", steps[at].label, problem);
      }
      at++;
      continue;
    }
    const char *cmds[10];
    int n = 0;
    while (n < 10 && at + n < step_count && steps[at + n].cmd) {
      cmds[n] = steps[at + n].cmd;
      n++;
    }
    int whole = ws_run(cmds, n);
    if (!whole && !ws_msg[0]) {
      /* Nothing came back: what was sent may or may not have arrived, so do not go on blindly. */
      add(t, "- stopped: %s Check with setup.read what arrived before sending these again:", problem);
      for (; at < step_count; at++, step_failed++) add(t, " %s;", steps[at].label);
      add(t, "\n");
      break;
    }
    for (int i = 0; i < n; i++) {
      const char *label = steps[at + i].label;
      if (!ws_msg[i]) {
        step_failed++;
        add(t, "- %s: no answer in time, check it with setup.read\n", label);
      } else if (!ws_ok(i)) {
        step_failed++;
        add(t, "- %s: FAILED: %.400s\n", label, ws_err(i));
      } else {
        const JValue *r = ws_res(i);
        const char *id = NULL;
        static const char *const ids[] = {"area_id", "floor_id", "label_id", "category_id", "id"};
        /* Only a new entry has an id the answer did not name yet. */
        for (size_t x = 0; x < sizeof ids / sizeof *ids && !id && !strchr(label, '[') && r && r->type == J_OBJECT; x++) id = json_str(r, ids[x], NULL);
        done++;
        add(t, "- %s: done", label);
        if (id) add(t, " [%s]", id);
        add(t, "%s\n", json_true(r, "require_restart") ? ", needs a restart of Home Assistant" : "");
      }
    }
    at += n;
  }
  add(t, "%d done, %d failed.\n", done, step_failed);
}

/* The end of a preview or run with many entries. */
static int32_t finish_many(Text *t, int planned) {
  if (preview_mode) {
    if (t->cut) return say("The preview of so many entries does not fit into one answer. Send fewer at once.");
    if (!planned) {
      add(t, "Nothing would change.\n");
      return say(t->s);
    }
    return finish(t);
  }
  return finish(t);
}

/* One change of a field: before and after, areas, floors and labels by name. 0 when it stays. */
static int show_change(Text *t, const char *key, const JValue *old, const char *json) {
  JValue *now = json_parse(json, strlen(json));
  Text a = {.max = 100000};
  jraw(&a, old);
  Text b = {.max = 100000};
  jraw(&b, now);
  if (is(a.s, b.s)) return 0;
  add(t, "    %s: ", key);
  const JValue *both[] = {old, now};
  for (int i = 0; i < 2; i++) {
    const JValue *v = both[i];
    if (i) add(t, " → ");
    if (!v || v->type == J_NULL) add(t, "-");
    else if (is(key, "area_id") && v->type == J_STRING) add(t, "%s", area_name_of(v->string));
    else if (is(key, "floor_id") && v->type == J_STRING) add(t, "%s", floor_name_of(v->string));
    else if (is(key, "labels")) labels_text(t, v);
    else jout(t, v, key);
  }
  add(t, "\n");
  return 1;
}

/* What names an automation, script or scene that uses something, for the preview of a deletion. */
static void related_text(Text *t, const JValue *r) {
  static const char *const uses[] = {"automation", "script", "scene", "group", "person"};
  int n = 0;
  for (size_t i = 0; i < sizeof uses / sizeof *uses; i++)
    for (const JValue *u = json_get(r, uses[i]) ? json_get(r, uses[i])->child : NULL; u; u = u->next)
      if (u->type == J_STRING) add(t, "%s%s", n++ ? ", " : "    used by: ", u->string);
  if (n) add(t, "\n");
  int entities = 0;
  for (const JValue *u = json_get(r, "entity") ? json_get(r, "entity")->child : NULL; u; u = u->next) entities++;
  if (entities) add(t, "    entities that belong to it: %d\n", entities);
}

static int32_t blueprint_change(const JValue *input, const char *action, const JValue *items);

static int32_t setup_change(const JValue *input) {
  const char *action = json_str(input, "action", ""), *what = json_str(input, "what", "");
  const JValue *items = json_get(input, "items");
  int count = 0;
  for (const JValue *i = items && items->type == J_ARRAY ? items->child : NULL; i; i = i->next) count++;
  if (!count || count > ITEMS_MAX) return say("items is a list of 1 to 100 entries.");
  if (holds_hidden(items)) return say("items hold (hidden): send the real value or leave that field out.");
  int create = is(action, "create"), update = is(action, "update"), del = is(action, "delete");
  if (!create && !update && !del) return say("action must be create, update or delete.");
  if (is(what, "blueprint")) return blueprint_change(input, action, items);
  const Kind *k = kind_row(what);
  if (!k) return say("Unknown what.");
  int entity = is(what, "entity"), device = is(what, "device"), integration = is(what, "integration");
  if (create && (entity || device))
    return say("Entities and devices come from integrations: set one up with integrations.change, or create a helper.");
  if (create && integration) return say("Set up an integration with integrations.change start.");
  if (update && is(what, "credential")) return say("Home Assistant cannot change credentials: delete them and create new ones.");
  const char *scope = json_str(input, "scope", "automation");

  JValue *list = kind_list(k, scope);
  if (!list) return say_problem();
  if (!del) {
    const char *cmds[] = {"{\"type\":\"config/area_registry/list\"}", "{\"type\":\"config/floor_registry/list\"}",
                          "{\"type\":\"config/label_registry/list\"}"};
    if (!ws_run(cmds, 3)) return say_problem();
    area_reg = ws_res(0);
    floor_reg = ws_res(1);
    label_reg = ws_res(2);
  }
  /* The list of entities leaves out aliases, options and more: read the whole entries for the comparison. */
  JValue *whole = NULL;
  if (entity && update) {
    Text cmd = {.max = 100000};
    int n = 0;
    add(&cmd, "{\"type\":\"config/entity_registry/get_entries\",\"entity_ids\":[");
    for (const JValue *i = items->child; i; i = i->next) {
      JValue *e = kind_find(k, list, json_str(i, "id", NULL));
      if (!e) continue;
      add(&cmd, "%s", n++ ? "," : "");
      jstr(&cmd, json_str(e, "entity_id", ""));
    }
    add(&cmd, "]}");
    whole = ws1(cmd.s);
    if (!whole) return say_problem();
  }

  Text t = {.max = LONG_MAX_TEXT};
  add(&t, "%s %s, %d %s:\n", preview_mode ? "Would" : "Did", action, count, count == 1 ? "entry" : "entries");
  Text bad = {.max = 20000};
  int planned = 0, kept = 0;
  const JValue *targets[ITEMS_MAX];
  for (const JValue *i = items->child; i; i = i->next) {
    const char *wanted = json_str(i, "id", create ? NULL : json_str(i, "name", NULL));
    if (create) {
      const char *name = is(what, "resource") ? json_str(i, "url", NULL)
                       : json_str(i, "name", json_str(i, "title", NULL));
      if (!name && !is(what, "tag")) {
        add(&bad, "- an entry without %s: left out\n", is(what, "resource") ? "url" : "name");
        step_failed++;
        continue;
      }
      if (!name) name = json_str(i, "id", "tag");
      /* Running the same list again must create nothing twice. */
      JValue *there = NULL;
      for (JValue *e = list->child; e && !there; e = e->next)
        if (same_text(kind_name(k, e), name)) there = e;
      if (there) {
        add(&bad, "- %s \"%s\": already there [%s], stays as it is\n", what, name, json_str(there, k->id_in, "?"));
        kept++;
        continue;
      }
      Text cmd = {.max = 100000}, shown = {.max = 100000};
      add(&cmd, "{\"type\":\"%s/create\"", k->prefix);
      if (is(what, "category")) {
        add(&cmd, ",\"scope\":");
        jstr(&cmd, scope);
      }
      int ok = 1;
      for (const JValue *f = i->child; f && ok; f = f->next) {
        Text v = {.max = 100000};
        const char *key;
        if (is(f->key, "type") && !is(what, "resource")) continue;
        ok = field_json(k, f, &key, &v);
        if (!ok || is(v.s, "null")) continue;
        if (is(f->key, "id")) {
          if (!is(what, "tag")) continue;
          key = "tag_id";
        }
        add(&cmd, ",");
        jstr(&cmd, key);
        add(&cmd, ":%s", v.s);
        if (!is(key, "name") && !is(key, "title")) show_change(&shown, key, NULL, v.s);
      }
      add(&cmd, "}");
      if (!ok || cmd.cut) {
        add(&bad, "- %s \"%s\": FAILED: %s\n", what, name, cmd.cut ? "It is too large." : problem);
        step_failed++;
        continue;
      }
      if (preview_mode) add(&t, "- new %s \"%s\"\n%s", what, name, shown.s ? shown.s : "");
      step(cmd.s, NULL, "%s \"%s\"%s", what, name, "");
      planned++;
      continue;
    }

    JValue *old = kind_find(k, list, wanted);
    if (!old) {
      add(&bad, "- %.120s: FAILED: %s\n", wanted ? wanted : "?", problem);
      step_failed++;
      continue;
    }
    const char *id = json_str(old, k->id_in, ""), *name = kind_name(k, old);
    if (del) {
      Text cmd = {.max = 2000};
      char *path = NULL;
      if (integration) {
        if (!safe_id(id)) continue;
        path = malloc(300);
        if (!path) continue;
        snprintf(path, 300, "/api/config/config_entries/entry/%s", id);
      } else {
        add(&cmd, "{\"type\":\"%s/%s\",\"%s\":", k->prefix, entity || device ? "remove" : "delete", k->id_out);
        jstr(&cmd, id);
        if (is(what, "category")) {
          add(&cmd, ",\"scope\":");
          jstr(&cmd, scope);
        }
        add(&cmd, "}");
      }
      targets[planned++] = old;
      step(path ? NULL : cmd.s, path, "%s \"%s\" [%s]", what, name, id);
      continue;
    }

    const JValue *full = whole ? json_get(whole, id) : old;
    if (!full || full->type != J_OBJECT) full = old;
    Text cmd = {.max = 100000}, changes = {.max = 100000};
    add(&cmd, "{\"type\":\"%s/update\",\"%s\":", k->prefix, k->id_out);
    jstr(&cmd, id);
    if (is(what, "category")) {
      add(&cmd, ",\"scope\":");
      jstr(&cmd, scope);
    }
    const JValue *domain = json_get(i, "options_domain");
    int ok = 1, n = 0;
    for (const JValue *f = i->child; f && ok; f = f->next) {
      if (is(f->key, "id") || is(f->key, "type") ? !(is(what, "resource") && is(f->key, "type")) : 0) continue;
      if (integration && is(f->key, "disabled")) {
        int off = f->type == J_TRUE, was = json_str(old, "disabled_by", NULL) != NULL;
        if (off == was) continue;
        Text dis = {.max = 400};
        add(&dis, "{\"type\":\"config_entries/disable\",\"entry_id\":");
        jstr(&dis, id);
        add(&dis, ",\"disabled_by\":%s}", off ? "\"user\"" : "null");
        if (preview_mode)
          add(&t, "- %s \"%s\" [%s]\n    disabled: %s → %s\n", what, name, id, was ? "yes" : "no", off ? "yes" : "no");
        step(dis.s, NULL, off ? "%s \"%s\" [%s], disable" : "%s \"%s\" [%s], enable", what, name, id);
        planned++;
        continue;
      }
      Text v = {.max = 100000};
      const char *key;
      ok = field_json(k, f, &key, &v);
      if (!ok) continue;
      const JValue *before = json_get(full, is(key, "res_type") ? "type" : key);
      if (is(key, "options") && domain && domain->type == J_STRING) before = json_get(json_get(full, "options"), domain->string);
      if (is(key, "new_entity_id")) before = json_get(full, "entity_id");
      if (!is(key, "options_domain")) n += show_change(&changes, key, before, v.s);
      /* A helper takes no null: a field that is left out is cleared. */
      if (k->merge && is(v.s, "null") && !is(what, "person")) continue;
      add(&cmd, ",");
      jstr(&cmd, key);
      add(&cmd, ":%s", v.s);
    }
    if (k->merge)
      for (const JValue *f = old->child; f; f = f->next) {
        if (is(f->key, "id") || json_get(i, f->key)) continue;
        add(&cmd, ",");
        jstr(&cmd, f->key);
        add(&cmd, ":");
        jraw(&cmd, f);
      }
    add(&cmd, "}");
    if (!ok || cmd.cut) {
      add(&bad, "- %s \"%s\": FAILED: %s\n", what, name, cmd.cut ? "It is too large." : problem);
      step_failed++;
      continue;
    }
    if (!n) {
      if (!integration || !json_get(i, "disabled")) {
        add(&bad, "- %s \"%s\": already so, stays as it is\n", what, name);
        kept++;
      }
      continue;
    }
    if (preview_mode) {
      add(&t, "- %s \"%s\" [%s]\n%s", what, name, id, changes.s);
      if (json_get(i, "new_entity_id")) add(&t, "    automations, scripts and dashboards that use %s must be changed too\n", id);
    }
    step(cmd.s, NULL, "%s \"%s\" [%s]", what, name, id);
    planned++;
  }

  if (del && preview_mode) {
    /* What hangs on each, ten at a time. */
    for (int at = 0; at < planned; at += 10) {
      const char *cmds[10];
      int n = 0;
      for (; n < 10 && at + n < planned && k->related; n++) {
        const char *id = json_str(targets[at + n], k->id_in, "");
        Text cmd = {.max = 1000}, full = {.max = 400};
        add(&full, "%s%s%s", is(k->related, "entity") && !entity ? what : "", is(k->related, "entity") && !entity ? "." : "", id);
        add(&cmd, "{\"type\":\"search/related\",\"item_type\":\"%s\",\"item_id\":", k->related);
        jstr(&cmd, full.s);
        add(&cmd, "}");
        cmds[n] = cmd.s;
      }
      int known = n && ws_run(cmds, n);
      for (int i = at; i < planned && i < at + 10; i++) {
        add(&t, "- delete %s \"%s\" [%s]\n", what, kind_name(k, targets[i]), json_str(targets[i], k->id_in, "?"));
        if (known && ws_ok(i - at)) related_text(&t, ws_res(i - at));
      }
    }
    if (planned) add(&t, "This cannot be undone here; a backup of Home Assistant brings it back.\n");
  }
  if (bad.s) add(&t, "%s", bad.s);
  if (preview_mode) return finish_many(&t, planned);
  if (!planned) {
    if (step_failed) return say(t.s);
    add(&t, "Nothing had to change.\n");
    return finish(&t);
  }
  int before = step_failed;
  run_steps(&t);
  /* Nothing at all worked: the call failed. */
  if (step_failed - before == step_count && !kept) return say(t.s);
  return finish(&t);
}

/* ---- Blueprints: imported from an address or given as YAML ---- */

static int32_t blueprint_change(const JValue *input, const char *action, const JValue *items) {
  (void)input;
  if (is(action, "update")) return say("Change a blueprint with action create and replace true.");
  Text t = {.max = LONG_MAX_TEXT};
  int planned = 0;
  add(&t, "%s %s:\n", preview_mode ? "Would" : "Did", is(action, "delete") ? "delete blueprints" : "save blueprints");
  for (const JValue *i = items->child; i; i = i->next) {
    const char *url = json_str(i, "url", NULL), *yaml = json_str(i, "yaml", NULL);
    const char *domain = json_str(i, "domain", NULL), *path = json_str(i, "path", json_str(i, "id", NULL));
    if (is(action, "delete")) {
      if (!path) return say("Name a blueprint to delete with path (setup.read blueprint lists them) and domain.");
      Text cmd = {.max = 2000};
      add(&cmd, "{\"type\":\"blueprint/delete\",\"domain\":");
      jstr(&cmd, domain ? domain : "automation");
      add(&cmd, ",\"path\":");
      jstr(&cmd, path);
      add(&cmd, "}");
      if (preview_mode) add(&t, "- delete the blueprint %s of %s\n", path, domain ? domain : "automation");
      step(cmd.s, NULL, "blueprint %s%s%s", path, "", "");
      planned++;
      continue;
    }
    if (url) {
      /* Home Assistant reads the address and checks it; nothing is saved yet. */
      Text cmd = {.max = 4000};
      add(&cmd, "{\"type\":\"blueprint/import\",\"url\":");
      jstr(&cmd, url);
      add(&cmd, "}");
      JValue *r = ws1(cmd.s);
      if (!r) {
        add(&t, "- %s: FAILED: %s\n", url, problem);
        step_failed++;
        continue;
      }
      yaml = json_str(r, "raw_data", NULL);
      const JValue *m = json_get(json_get(r, "blueprint"), "metadata");
      domain = json_str(m, "domain", domain);
      if (!path) path = json_str(r, "suggested_filename", NULL);
      if (preview_mode) add(&t, "- \"%s\" from %s\n", json_str(m, "name", "?"), url);
    }
    if (!yaml || !path) return say("Give each blueprint its url, or yaml with path and domain.");
    Text cmd = {.max = 150000};
    add(&cmd, "{\"type\":\"blueprint/save\",\"domain\":");
    jstr(&cmd, domain ? domain : "automation");
    add(&cmd, ",\"path\":");
    jstr(&cmd, path);
    add(&cmd, ",\"yaml\":");
    jstr(&cmd, yaml);
    if (url) {
      add(&cmd, ",\"source_url\":");
      jstr(&cmd, url);
    }
    add(&cmd, ",\"allow_override\":%s}", json_true(i, "replace") ? "true" : "false");
    if (cmd.cut) return say("A blueprint is too large.");
    if (preview_mode) {
      add(&t, "- save as %s of %s%s\n", path, domain ? domain : "automation", json_true(i, "replace") ? ", replacing the one there" : "");
      if (!url) add(&t, "%s\n", yaml);
    }
    step(cmd.s, NULL, "blueprint %s%s%s", path, "", "");
    planned++;
  }
  if (preview_mode) return finish_many(&t, planned);
  run_steps(&t);
  if (step_failed && step_failed >= step_count) return say(t.s);
  return finish(&t);
}

/* ---- integrations.change: the setup, options and subentry flows ---- */

static const char *flow_base(const char *of) {
  return is(of, "options") ? "/api/config/config_entries/options/flow"
       : is(of, "subentry") ? "/api/config/config_entries/subentries/flow" : "/api/config/config_entries/flow";
}

/* One field of a form as text: its name, what it takes, what stands in it. */
static void flow_field(Text *t, const JValue *f, int depth) {
  const char *name = json_str(f, "name", "?");
  if (json_get(f, "schema")) { /* a section */
    add(t, "%*s- %s: a group, send it as an object\n", depth, "", name);
    for (const JValue *c = json_get(f, "schema")->child; c; c = c->next) flow_field(t, c, depth + 2);
    return;
  }
  add(t, "%*s- %s%s", depth, "", name, json_true(f, "required") ? " (required)" : "");
  const JValue *kind = json_get(f, "selector") ? json_get(f, "selector") : json_get(f, "type");
  Text k = {.max = 3000};
  if (kind) jout(&k, kind, NULL);
  if (json_get(f, "options")) {
    add(&k, " one of ");
    jout(&k, json_get(f, "options"), NULL);
  }
  if (k.s) add(t, ": %s%s", k.s, k.cut ? " …" : "");
  const JValue *now = json_get(json_get(f, "description"), "suggested_value");
  if (!now) now = json_get(f, "default");
  if (now) {
    add(t, ", now ");
    jout(t, now, name); /* a password shows as (hidden) */
  }
  add(t, "\n");
}

/* The answer of a flow. 1 when the flow is over and worked, 0 when it waits for input, -1 when it broke off. */
static int flow_text(Text *t, const JValue *r, const char *of) {
  const char *type = json_str(r, "type", ""), *flow = json_str(r, "flow_id", "?");
  if (is(type, "create_entry")) {
    const JValue *e = json_get(r, "result");
    add(t, "Done: \"%s\"", json_str(r, "title", json_str(e, "title", "saved")));
    if (json_str(e, "entry_id", NULL)) add(t, " [%s], %s", json_str(e, "entry_id", ""), json_str(e, "state", "?"));
    add(t, ".\n");
    return 1;
  }
  if (is(type, "abort")) {
    const char *why = json_str(r, "reason", "?");
    int good = contains(why, "successful");
    add(t, good ? "Done: %s.\n" : "Home Assistant broke the setup off: %s.\n", why);
    if (json_get(r, "description_placeholders") && json_get(r, "description_placeholders")->child) {
      jout(t, json_get(r, "description_placeholders"), NULL);
      add(t, "\n");
    }
    return good ? 1 : -1;
  }
  add(t, "Open: step %s of %s, flow %s", json_str(r, "step_id", "?"), json_str(r, "handler", of), flow);
  if (!is(of, "setup")) add(t, " (of: %s)", of);
  add(t, ".\n");
  const JValue *hints = json_get(r, "description_placeholders");
  if (hints && hints->child) {
    add(t, "Hints: ");
    jout(t, hints, NULL);
    add(t, "\n");
  }
  const JValue *errors = json_get(r, "errors");
  if (errors && errors->child) {
    add(t, "Home Assistant did not accept it: ");
    jout(t, errors, NULL);
    add(t, "\n");
  }
  if (is(type, "menu")) {
    add(t, "Choose with {\"next_step_id\": …}, one of: ");
    const JValue *o = json_get(r, "menu_options");
    for (const JValue *m = o ? o->child : NULL; m; m = m->next)
      add(t, "%s%s", m == o->child ? "" : ", ", o->type == J_OBJECT ? m->key : m->type == J_STRING ? m->string : "?");
    add(t, "\n");
  } else if (is(type, "external")) {
    add(t, "The person signs in here, then submit goes on without input: %s\n", json_str(r, "url", "?"));
  } else if (is(type, "progress")) {
    add(t, "Home Assistant is still at work (%s); submit without input asks again.\n", json_str(r, "progress_action", "?"));
  } else {
    const JValue *fields = json_get(r, "data_schema");
    add(t, fields && fields->child ? "Fields:\n" : "No fields: submit {} to confirm.\n");
    for (const JValue *f = fields ? fields->child : NULL; f; f = f->next) flow_field(t, f, 0);
  }
  return 0;
}

static JValue *flow_get(const char *of, const char *flow, int32_t *status) {
  char path[300];
  char *raw;
  snprintf(path, sizeof path, "%s/%s", flow_base(of), flow);
  JValue *r = rest("GET", path, NULL, status, &raw);
  if (*status == 200 && r) return r;
  rest_problem(*status, r, raw);
  if (*status == 404) snprintf(problem, sizeof problem, "This setup is not open any more; start it again.");
  return NULL;
}

/* setup.read open_setups: what Home Assistant found and what waits, or one with its fields. */
static int32_t flow_read(const JValue *input) {
  Text t = {.max = LONG_MAX_TEXT};
  const char *id = json_str(input, "id", NULL);
  if (id) {
    if (!safe_id(id)) return say("id is the id of the flow.");
    static const char *const of[] = {"setup", "options", "subentry"};
    int32_t status = 0;
    for (int i = 0; i < 3; i++) {
      JValue *r = flow_get(of[i], id, &status);
      if (!r && status == 404) continue;
      if (!r) break;
      flow_text(&t, r, of[i]);
      return finish(&t);
    }
    return say_problem();
  }
  JValue *r = ws1("{\"type\":\"config_entries/flow/progress\"}");
  if (!r) return say_problem();
  const char *query = json_str(input, "query", NULL);
  int n = 0;
  for (JValue *f = r->child; f; f = f->next) {
    if (!fits_query(f, query)) continue;
    const JValue *c = json_get(f, "context");
    if (!n++) add(&t, "Found by Home Assistant or waiting for an answer (integrations.change submit or ignore):\n");
    add(&t, "- %s, flow %s, step %s, %s", json_str(f, "handler", "?"), json_str(f, "flow_id", "?"),
        json_str(f, "step_id", "?"), json_str(c, "source", "?"));
    if (json_get(c, "title_placeholders")) {
      add(&t, ", ");
      jout(&t, json_get(c, "title_placeholders"), NULL);
    }
    add(&t, "\n");
  }
  if (!n) add(&t, "Nothing found and nothing open.\n");
  return finish(&t);
}

/* Puts back what the form showed as (hidden). */
static int restore_field(JValue *input, const JValue *form) {
  int ok = 1;
  for (JValue *c = input && input->type == J_OBJECT ? input->child : NULL; c; c = c->next) {
    if (!holds_hidden(c)) continue;
    const JValue *old = NULL, *section = NULL;
    for (const JValue *f = json_get(form, "data_schema") ? json_get(form, "data_schema")->child : NULL; f; f = f->next)
      if (is(json_str(f, "name", NULL), c->key)) {
        section = json_get(f, "schema");
        old = json_get(json_get(f, "description"), "suggested_value");
        if (!old) old = json_get(f, "default");
      }
    if (c->type == J_STRING && old && old->type == J_STRING) c->string = old->string;
    else if (section) {
      JValue inner = {.type = J_OBJECT}, list = *section;
      list.key = (char *)"data_schema";
      list.next = NULL;
      inner.child = &list;
      ok &= restore_field(c, &inner);
    } else ok = 0;
  }
  return ok;
}

static JValue *flow_send(const char *path, const char *body) {
  int32_t status;
  char *raw;
  JValue *r = rest("POST", path, body, &status, &raw);
  if (status == 200 && r) return r;
  rest_problem(status, r, raw);
  if (status == 404) snprintf(problem, sizeof problem, "Home Assistant knows no such integration or open setup.");
  return NULL;
}

static int32_t integrations_change(const JValue *input) {
  const char *action = json_str(input, "action", ""), *of = json_str(input, "of", "setup");
  const char *flow = json_str(input, "flow", NULL), *wanted = json_str(input, "integration", NULL);
  JValue *answers = json_get(input, "steps");
  if (answers && answers->type != J_ARRAY) return say("steps is a list of objects, one per step.");
  for (const JValue *s = answers ? answers->child : NULL; s; s = s->next)
    if (s->type != J_OBJECT) return say("steps is a list of objects, one per step.");
  Text t = {.max = LONG_MAX_TEXT};
  JValue *now = NULL;
  int32_t status;
  if (flow && !safe_id(flow)) return say("flow is the id of an open setup.");

  if (is(action, "cancel") || is(action, "ignore") || is(action, "submit")) {
    if (!flow) return say("Name the open setup with flow (setup.read open_setups lists them).");
    now = flow_get(is(action, "ignore") ? "setup" : of, flow, &status);
    if (!now) return say_problem();
    const char *handler = json_str(now, "handler", "?");
    if (is(action, "submit")) {
      if (preview_mode) {
        add(&t, "Would answer this open setup:\n");
        flow_text(&t, now, of);
      }
    } else if (is(action, "cancel")) {
      if (preview_mode) {
        add(&t, "Would cancel the open setup of %s, flow %s.\n", handler, flow);
        return finish(&t);
      }
      char path[300];
      char *raw;
      snprintf(path, sizeof path, "%s/%s", flow_base(of), flow);
      JValue *r = rest("DELETE", path, NULL, &status, &raw);
      if (status != 200) {
        rest_problem(status, r, raw);
        return say_problem();
      }
      add(&t, "Cancelled the setup of %s.\n", handler);
      return finish(&t);
    } else {
      const char *title = json_str(input, "title", handler);
      if (preview_mode) {
        add(&t, "Would ignore what Home Assistant found: %s, flow %s, as \"%s\". It is not offered again.\n", handler, flow, title);
        return finish(&t);
      }
      Text cmd = {.max = 2000};
      add(&cmd, "{\"type\":\"config_entries/ignore_flow\",\"flow_id\":");
      jstr(&cmd, flow);
      add(&cmd, ",\"title\":");
      jstr(&cmd, title);
      add(&cmd, "}");
      if (!ws1(cmd.s)) return say_problem();
      add(&t, "Ignored: %s.\n", handler);
      return finish(&t);
    }
  } else {
    if (!wanted) return say("Name the integration: for start its domain, else its entry id, title or domain.");
    Text body = {.max = 2000};
    const Kind *k = kind_row("integration");
    JValue *list = kind_list(k, NULL);
    if (!list) return say_problem();
    if (is(action, "start")) {
      of = "setup";
      if (!safe_entity(wanted)) return say("integration is the domain, for example mqtt (setup.read available_integrations).");
      add(&body, "{\"handler\":");
      jstr(&body, wanted);
      add(&body, ",\"show_advanced_options\":true}");
      if (preview_mode) {
        int n = 0;
        add(&t, "Would start the setup of %s.\n", wanted);
        for (JValue *e = list->child; e; e = e->next)
          if (is(json_str(e, "domain", ""), wanted)) add(&t, "%s \"%s\"", n++ ? "," : "Already set up of it:", json_str(e, "title", "?"));
        if (n) add(&t, "\n");
      }
    } else {
      JValue *e = kind_find(k, list, wanted);
      if (!e) return say_problem();
      const char *entry = json_str(e, "entry_id", "");
      if (is(action, "reconfigure")) {
        of = "setup";
        add(&body, "{\"handler\":");
        jstr(&body, json_str(e, "domain", ""));
        add(&body, ",\"entry_id\":");
        jstr(&body, entry);
      } else if (is(action, "options")) {
        of = "options";
        add(&body, "{\"handler\":");
        jstr(&body, entry);
      } else if (is(action, "subentry")) {
        const char *type = json_str(input, "subentry_type", NULL);
        if (!type) return say("Name the subentry_type, for example device for mqtt (config.read integrations, supported_subentry_types).");
        of = "subentry";
        add(&body, "{\"handler\":[");
        jstr(&body, entry);
        add(&body, ",");
        jstr(&body, type);
        add(&body, "]");
      } else return say("Unknown action.");
      add(&body, ",\"show_advanced_options\":true}");
      if (preview_mode)
        add(&t, "Would open %s of %s \"%s\" [%s].\n", is(action, "options") ? "the options" : is(action, "subentry") ? "a new subentry" : "the setup",
            json_str(e, "domain", "?"), json_str(e, "title", "?"), entry);
    }
    if (!preview_mode) {
      now = flow_send(flow_base(of), body.s);
      if (!now) return say_problem();
    }
  }

  if (preview_mode) {
    int n = 0;
    for (const JValue *s = answers ? answers->child : NULL; s; s = s->next) {
      add(&t, "Answer %d: ", ++n);
      jout(&t, s, NULL);
      add(&t, "\n");
    }
    if (!n) add(&t, "Without answers: it shows what the next step asks for.\n");
    else add(&t, "It stops at the first step that does not take its answer.\n");
    return finish_many(&t, 1);
  }

  /* The answers one after the other, as long as the flow takes them. */
  JValue *s = answers ? answers->child : NULL;
  int first = is(action, "submit") && !s; /* asks again after a sign-in or while at work */
  while (s || first) {
    const char *type = json_str(now, "type", "");
    if (is(type, "create_entry") || is(type, "abort")) break;
    const char *id = json_str(now, "flow_id", flow);
    if (!safe_id(id)) return say("Home Assistant gave no valid id for the setup.");
    Text body = {.max = 100000};
    if (s) {
      if (!restore_field(s, now)) {
        flow_text(&t, now, of);
        add(&t, "The answer holds (hidden) where the form has no value: send the real value.\n");
        return say(t.s);
      }
      jraw(&body, s);
    }
    char path[300];
    snprintf(path, sizeof path, "%s/%s", flow_base(of), id);
    JValue *next = flow_send(path, s ? body.s : NULL);
    if (!next) {
      add(&t, "%s\nThe setup is still open:\n", problem);
      flow_text(&t, now, of);
      return say(t.s);
    }
    now = next;
    if (s) s = s->next;
    first = 0;
    if (json_get(now, "errors") && json_get(now, "errors")->child) break;
  }
  int left = 0;
  for (; s; s = s->next) left++;
  int end = flow_text(&t, now, of);
  if (left) add(&t, "%d of the answers were not used.\n", left);
  int refused = json_get(now, "errors") && json_get(now, "errors")->child;
  return end < 0 || refused ? say(t.s) : finish(&t);
}

/* ---- dashboards.change ---- */

static int32_t dashboards_change(const JValue *input) {
  const char *action = json_str(input, "action", "");
  const char *path = dashboard_path(json_str(input, "dashboard", NULL));
  if (!path) return say_problem();
  JValue *old = dashboard_config(path);
  if (!old) return say_problem();
  const char *shown = *path ? path : "(default)";
  Text t = {.max = LONG_MAX_TEXT}, next = {.max = 190000};
  JValue *config = json_get(input, "config");

  if (is(action, "reset")) {
    if (preview_mode) {
      add(&t, "Would delete the content of the dashboard %s. It goes back to what Home Assistant makes by itself. Now:\n", shown);
      views_text(&t, old);
      return finish(&t);
    }
    Text cmd = {.max = 1000};
    add(&cmd, "{\"type\":\"lovelace/config/delete\",\"url_path\":");
    if (*path) jstr(&cmd, path);
    else add(&cmd, "null");
    add(&cmd, "}");
    if (!ws1(cmd.s)) return say_problem();
    add(&t, "Deleted the content of the dashboard %s.\n", shown);
    return finish(&t);
  }

  const char *view = json_str(input, "view", NULL);
  int place = -1;
  JValue *there = view ? view_of(old, view, &place) : NULL;
  if (is(action, "save")) {
    if (!config || config->type != J_OBJECT || (!json_get(config, "views") && !json_get(config, "strategy")))
      return say("config holds the whole content of the dashboard: {\"views\": […]}.");
    if (holds_hidden(config) && !restore_hidden(config, old))
      return say("config holds (hidden) where the old content has no value: send the real value there.");
    jraw(&next, config);
    if (preview_mode) {
      add(&t, "Would save the dashboard %s. Views before:\n", shown);
      views_text(&t, old);
      add(&t, "Views after:\n");
      views_text(&t, config);
      add(&t, "After:\n");
      jout(&t, config, NULL);
      add(&t, "\n");
    }
  } else if (is(action, "view_save") || is(action, "view_delete")) {
    int del = is(action, "view_delete");
    if (json_get(old, "strategy")) return say("This dashboard is made by a strategy and has no views to change; save replaces it.");
    if ((del || view) && !there) return say("There is no such view; setup.read dashboard_content lists them. Without view, view_save adds one at the end.");
    if (!del) {
      if (!config || config->type != J_OBJECT) return say("config holds the whole view.");
      if (holds_hidden(config) && !restore_hidden(config, there))
        return say("config holds (hidden) where the old view has no value: send the real value there.");
    }
    if (preview_mode) {
      add(&t, "Would %s the dashboard %s.\n", del ? "delete a view of" : there ? "change a view of" : "add a view to", shown);
      if (there) {
        add(&t, "View %d before:\n", place);
        jout(&t, there, NULL);
        add(&t, "\n");
      }
      if (!del) {
        add(&t, "After:\n");
        jout(&t, config, NULL);
        add(&t, "\n");
      }
    }
    /* Everything else of the dashboard stays exactly as it is. */
    add(&next, "{");
    for (const JValue *f = old->child; f; f = f->next) {
      if (is(f->key, "views")) continue;
      jstr(&next, f->key);
      add(&next, ":");
      jraw(&next, f);
      add(&next, ",");
    }
    add(&next, "\"views\":[");
    int i = 0, n = 0;
    for (const JValue *v = json_get(old, "views") ? json_get(old, "views")->child : NULL; v; v = v->next, i++) {
      if (i == place && del) continue;
      add(&next, "%s", n++ ? "," : "");
      jraw(&next, i == place ? config : v);
    }
    if (!there) {
      add(&next, "%s", n ? "," : "");
      jraw(&next, config);
    }
    add(&next, "]}");
  } else return say("action must be save, view_save, view_delete or reset.");

  if (next.cut) return say("The dashboard is too large to save here.");
  if (preview_mode) return finish_many(&t, 1);
  Text cmd = {.max = 200000};
  add(&cmd, "{\"type\":\"lovelace/config/save\",\"url_path\":");
  if (*path) jstr(&cmd, path);
  else add(&cmd, "null");
  add(&cmd, ",\"config\":%s}", next.s);
  if (!ws1(cmd.s)) return say_problem();
  add(&t, "Saved the dashboard %s. Views now:\n", shown);
  views_text(&t, json_parse(next.s, next.len));
  return finish(&t);
}
