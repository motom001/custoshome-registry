/* What devices announce to Home Assistant over MQTT ("MQTT discovery"), and what is wrong with it. */
#include "emqx.h"

#define MAX_CONFIGS 1500

typedef struct {
  char *topic, *payload; /* payload NULL: nothing retained there */
} known_state;

typedef struct {
  char *kind, *id, *topic;
} known_id;

typedef struct {
  kit_text problems, offline, silent, list;
  subscriptions subs;
  char *topics[MAX_CONFIGS];
  int topic_count, more;
  known_state *states;
  int state_count;
  known_id *ids;
  int id_count;
  int entities, problem_count, offline_count, silent_count;
  int32_t failed;
} check;

static int keep_topic(const kit_json *m, void *context) {
  check *c = context;
  const char *topic = str(m, "topic", "");
  size_t n = strlen(topic);
  if (n < 7 || strcmp(topic + n - 7, "/config")) return 1;
  if (c->topic_count == MAX_CONFIGS) {
    c->more = 1;
    return 0;
  }
  c->topics[c->topic_count++] = strdup(topic);
  return 1;
}

/* A key of the discovery message, by its long name or its abbreviation. */
static const kit_json *field(const kit_json *j, const char *name, const char *brief) {
  const kit_json *v = kit_json_get(j, name);
  return v ? v : kit_json_get(j, brief);
}

/* A topic with "~" at its start or end replaced by the base topic. */
static char *whole(const char *topic, const char *base) {
  kit_text t = kit_text_new(SIZE_MAX);
  size_t n = strlen(topic);
  if (n && topic[0] == '~') kit_addf(&t, "%s%s", base, topic + 1);
  else if (n && topic[n - 1] == '~') kit_addf(&t, "%.*s%s", (int)(n - 1), topic, base);
  else kit_add(&t, topic);
  return (char *)t.data;
}

/* What is retained on a topic, asked once. */
static const char *state_of(check *c, const char *topic) {
  for (int i = 0; i < c->state_count; i++)
    if (!strcmp(c->states[i].topic, topic)) return c->states[i].payload;
  int32_t status;
  kit_json *m = retained(topic, &status);
  if (!m && status != 404) c->failed = status;
  size_t len;
  char *payload = m ? decode(str(m, "payload", ""), &len) : NULL;
  kit_json_free(m);
  known_state *more = realloc(c->states, (size_t)(c->state_count + 1) * sizeof *more);
  if (!more) return payload;
  c->states = more;
  c->states[c->state_count++] = (known_state){strdup(topic), payload};
  return payload;
}

/* 1 when the payload is the word for "not available", plain or as {"state":"offline"}. */
static int says(const char *payload, const char *word) {
  if (!payload) return 0;
  if (!strcmp(payload, word)) return 1;
  kit_json *j = kit_json_read(payload, strlen(payload));
  int yes = !strcmp(str(j, "state", ""), word) && *word;
  kit_json_free(j);
  return yes;
}

/* The first availability topic of an entity that says "offline"; NULL when none does. */
static char *offline_at(check *c, const kit_json *e, const char *base) {
  const char *no = kit_json_text(field(e, "payload_not_available", "pl_not_avail"), "offline");
  const char *single = kit_json_text(field(e, "availability_topic", "avty_t"), NULL);
  if (single) {
    char *topic = whole(single, base);
    return says(state_of(c, topic), no) ? topic : NULL;
  }
  const kit_json *list = field(e, "availability", "avty");
  const kit_json *a = kit_json_kind_of(list) == KIT_JSON_OBJECT ? list : items(list);
  const char *mode = kit_json_text(field(e, "availability_mode", "avty_mode"), "latest");
  char *found = NULL;
  int all_off = 1;
  for (; a; a = a == list ? NULL : kit_json_next(a)) {
    const char *t = kit_json_text(field(a, "topic", "t"), NULL);
    if (!t) continue;
    char *topic = whole(t, base);
    if (says(state_of(c, topic), kit_json_text(field(a, "payload_not_available", "pl_not_avail"), no))) {
      if (!found) found = topic;
    } else all_off = 0;
  }
  return !strcmp(mode, "any") && !all_off ? NULL : found;
}

static void problem(check *c, const char *topic, const char *what) {
  c->problem_count++;
  kit_addf(&c->problems, "- %s: %s\n", topic, what);
}

/* One entity; `outer` is the message around it (device discovery), or the entity itself. */
static void entity(check *c, const char *topic, const char *kind, const kit_json *e, const kit_json *outer, int wants) {
  const char *base = str(e, "~", str(outer, "~", ""));
  const kit_json *device = field(outer, "device", "dev");
  const char *device_name = str(device, "name", ""), *name = str(e, "name", "");
  const char *id = kit_json_text(field(e, "unique_id", "uniq_id"), "");
  c->entities++;
  kit_text label = kit_text_new(300);
  kit_addf(&label, "%s %s%s%s", kind, device_name, *device_name && *name ? " / " : "", name);
  if (!*device_name && !*name) kit_add(&label, *id ? id : topic);
  if (wants) kit_addf(&c->list, "- %s (%s)\n", label.data, topic);

  if (*id) {
    for (int i = 0; i < c->id_count; i++)
      if (!strcmp(c->ids[i].id, id) && !strcmp(c->ids[i].kind, kind)) {
        kit_text what = kit_text_new(1000);
        kit_addf(&what, "the unique_id %s is also announced on %s; Home Assistant takes only one", id, c->ids[i].topic);
        problem(c, topic, what.data);
        break;
      }
    known_id *more = realloc(c->ids, (size_t)(c->id_count + 1) * sizeof *more);
    if (more) {
      c->ids = more;
      c->ids[c->id_count++] = (known_id){strdup(kind), strdup(id), strdup(topic)};
    }
  } else if (strcmp(kind, "device_automation") && strcmp(kind, "tag"))
    problem(c, topic, "no unique_id, so it cannot be changed or put into a room in Home Assistant");

  int own = field(e, "availability_topic", "avty_t") || field(e, "availability", "avty");
  const char *off = offline_at(c, own ? e : outer, base);
  if (off) {
    c->offline_count++;
    kit_addf(&c->offline, "- %s: %s says so\n", label.data, off);
  }
  const char *command = kit_json_text(field(e, "command_topic", "cmd_t"), kit_json_text(field(outer, "command_topic", "cmd_t"), NULL));
  if (command) {
    char *t = whole(command, base);
    if (*t && !listeners(&c->subs, t)) {
      c->silent_count++;
      kit_addf(&c->silent, "- %s: %s\n", label.data, t);
    }
  }
}

static void group(kit_text *t, const char *title, int n, const kit_text *lines) {
  if (n) kit_addf(t, "\n%s (%d):\n%s", title, n, lines->data);
  t->cut |= lines->cut;
}

int32_t home_assistant_check(const kit_json *in) {
  const char *prefix = str(in, "prefix", "homeassistant");
  const char *wrong = topic_problem(prefix, 0);
  if (wrong) return refuse("%s", wrong);
  static check c;
  c.problems = c.offline = c.silent = c.list = kit_text_new(20000);
  int wants = on(in, "all");
  size_t skip = strlen(prefix) + 1;
  kit_text path = kit_text_new(SIZE_MAX);
  kit_add(&path, "/mqtt/retainer/messages?topic=");
  add_escaped(&path, prefix);
  kit_add(&path, "%2F%23");
  int32_t failed = pages(path.data, keep_topic, &c);
  if (!failed) failed = load_subscriptions(&c.subs);
  if (failed) return explain(failed);
  if (!c.topic_count)
    return say("No device announces itself to Home Assistant with a retained message under this prefix.");

  for (int i = 0; i < c.topic_count && !c.failed; i++) {
    const char *topic = c.topics[i];
    int32_t status;
    kit_json *m = retained(topic, &status);
    if (!m) {
      if (status == 404) continue; /* gone by now */
      return explain(status);
    }
    size_t len = 0;
    char *payload = decode(str(m, "payload", ""), &len);
    kit_json_free(m);
    kit_json *e = payload ? kit_json_read(payload, len) : NULL;
    free(payload);
    if (kit_json_kind_of(e) != KIT_JSON_OBJECT) {
      problem(&c, topic, "the message is not a JSON object, so Home Assistant ignores it");
      continue;
    }
    char kind[40];
    snprintf(kind, sizeof kind, "%.*s", (int)strcspn(topic + skip, "/"), topic + skip);
    if (strcmp(kind, "device")) {
      entity(&c, topic, kind, e, e, wants);
      continue;
    }
    const kit_json *parts = field(e, "components", "cmps");
    if (!kit_json_count(parts)) problem(&c, topic, "it announces a device without any entity");
    for (const kit_json *p = kit_json_first(parts); p; p = kit_json_next(p))
      entity(&c, topic, kit_json_text(field(p, "platform", "p"), "?"), p, e, wants);
  }
  if (c.failed) return explain(c.failed);

  kit_text t = kit_text_new(ANSWER_MAX);
  kit_addf(&t, "%d %s announced to Home Assistant on %d %s%s.\n", c.entities, plural(c.entities, "entity is", "entities are"),
           c.topic_count, plural(c.topic_count, "topic", "topics"), c.more ? " (there are more; only these were checked)" : "");
  int heard = 0;
  for (int i = 0; i < c.topic_count && !heard; i++) heard = listeners(&c.subs, c.topics[i]) > 0;
  if (!heard) kit_add(&t, "NOBODY listens to these announcements right now: is Home Assistant connected to EMQX?\n");
  group(&t, "Broken or doubtful", c.problem_count, &c.problems);
  group(&t, "Offline by their own word", c.offline_count, &c.offline);
  group(&t, "Commands nobody listens to, so switching does nothing", c.silent_count, &c.silent);
  if (!c.problem_count && !c.offline_count && !c.silent_count) kit_add(&t, "Nothing is wrong with them.\n");
  if (wants) group(&t, "All", c.entities, &c.list);
  return finish(&t);
}
