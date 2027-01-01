/* The tools that only read. */
#include "emqx.h"

/* A text input; NULL when it is not given. */
static const char *given(const kit_json *in, const char *key) {
  const char *s = str(in, key, "");
  return *s ? s : NULL;
}

static int limit_of(const kit_json *in, int otherwise, int most) {
  int n = (int)num(in, "limit", otherwise);
  return n < 1 ? 1 : n > most ? most : n;
}

static const char *user(const kit_json *e, const char *key) {
  const char *name = str(e, key, "");
  return strcmp(name, "undefined") ? name : "";
}

/* ---- system.info ---- */

static int alarm_line(const kit_json *a, void *context) {
  kit_text *t = context;
  kit_addf(t, "- %s: %.200s, since ", str(a, "name", "?"), str(a, "message", ""));
  add_time(t, str(a, "activate_at", NULL));
  kit_add(t, "\n");
  return 1;
}

static int32_t system_info(void) {
  int32_t status;
  const kit_json *nodes = get("/nodes", &status);
  if (!nodes) return explain(status);
  const kit_json *now = get("/monitor_current", &status);
  if (!now) return explain(status);
  kit_text t = kit_text_new(ANSWER_MAX), alarms = kit_text_new(8000);
  for (const kit_json *n = items(nodes); n; n = kit_json_next(n)) {
    double minutes = num(n, "uptime", 0) / 60000;
    kit_addf(&t, "EMQX %s %s on %s: %s, up ", str(n, "edition", ""), str(n, "version", "?"), str(n, "node", "?"),
             str(n, "node_status", "?"));
    if (minutes >= 2880) kit_addf(&t, "%.0f days", minutes / 1440);
    else if (minutes >= 120) kit_addf(&t, "%.0f hours", minutes / 60);
    else kit_addf(&t, "%.0f min", minutes);
    kit_addf(&t, ", memory of the machine %s of %s used\n", str(n, "memory_used", "?"), str(n, "memory_total", "?"));
  }
  kit_addf(&t, "Clients: %.0f connected, %.0f with sessions kept while offline\n", num(now, "live_connections", 0),
           num(now, "connections", 0) > num(now, "live_connections", 0)
               ? num(now, "connections", 0) - num(now, "live_connections", 0)
               : 0);
  kit_addf(&t, "Subscriptions: %.0f; retained messages: %.0f\n", num(now, "subscriptions", 0),
           num(now, "retained_msg_count", 0));
  kit_addf(&t, "Messages per second: %.0f in, %.0f out, %.0f dropped (also those nobody listens to)\n",
           num(now, "received_msg_rate", 0), num(now, "sent_msg_rate", 0), num(now, "dropped_msg_rate", 0));
  const kit_json *listen = get("/listeners", &status);
  if (listen) {
    kit_add(&t, "Listens on:");
    int first = 1;
    for (const kit_json *l = items(listen); l; l = kit_json_next(l), first = 0) {
      const char *bind = str(l, "bind", "?");
      int up = on(kit_json_get(l, "status"), "running");
      kit_addf(&t, "%s %s %s%s", first ? "" : ",", str(l, "type", "?"), bind,
               !on(l, "enable") ? " (off)" : up ? "" : " (NOT RUNNING)");
    }
    kit_add(&t, "\n");
  }
  const kit_json *licence = get("/license", &status); /* the open source edition has none */
  if (licence)
    kit_addf(&t, "Licence: %s, %s %s\n", str(licence, "type", "?"), on(licence, "expiry") ? "RAN OUT on" : "until",
             str(licence, "expiry_at", "?"));
  int32_t failed = pages("/alarms?activated=true", alarm_line, &alarms);
  if (failed) kit_add(&t, "Alarms: could not be read\n");
  else kit_addf(&t, "%s%s", alarms.len ? "ALARMS:\n" : "Alarms: none\n", alarms.data);
  return finish(&t);
}

/* ---- clients ---- */

typedef struct {
  kit_text t;
  const char *query, *state;
  int found, shown, limit;
} client_search;

static int client_line(const kit_json *c, void *context) {
  client_search *s = context;
  const char *id = str(c, "clientid", "?"), *name = user(c, "username"), *ip = str(c, "ip_address", "?");
  int up = on(c, "connected");
  if (s->query && !contains(id, s->query) && !contains(name, s->query) && !contains(ip, s->query)) return 1;
  if (!strcmp(s->state, "connected") ? !up : !strcmp(s->state, "offline") ? up : 0) return 1;
  s->found++;
  if (s->shown == s->limit) return 1;
  s->shown++;
  kit_addf(&s->t, "- %s: ", id);
  if (*name) kit_addf(&s->t, "user %s, ", name);
  kit_addf(&s->t, "%s, %s since ", ip, up ? "connected" : "OFFLINE");
  add_time(&s->t, str(c, up ? "connected_at" : "disconnected_at", NULL));
  kit_addf(&s->t, ", %.0f %s, sent %.0f, got %.0f", num(c, "subscriptions_cnt", 0),
           plural(num(c, "subscriptions_cnt", 0), "subscription", "subscriptions"), num(c, "recv_msg", 0),
           num(c, "send_msg", 0));
  if (num(c, "send_msg.dropped", 0) > 0) kit_addf(&s->t, ", %.0f DROPPED", num(c, "send_msg.dropped", 0));
  kit_add(&s->t, "\n");
  return 1;
}

static int32_t clients_list(const kit_json *in) {
  client_search s = {kit_text_new(ANSWER_MAX), given(in, "query"), str(in, "state", "all"), 0, 0, limit_of(in, 200, 1000)};
  int32_t failed = pages("/clients", client_line, &s);
  if (failed) return explain(failed);
  if (!s.found) return say(s.query || strcmp(s.state, "all") ? "No client fits." : "No clients.");
  kit_text t = kit_text_new(ANSWER_MAX);
  kit_addf(&t, "%d %s%s:\n", s.found, plural(s.found, "client", "clients"), s.found > s.shown ? " (the first ones)" : "");
  kit_add(&t, s.t.data);
  t.cut |= s.t.cut;
  return finish(&t);
}

static int32_t clients_get(const kit_json *in) {
  const char *id = str(in, "client", "");
  kit_text path = kit_text_new(SIZE_MAX);
  kit_add(&path, "/clients/");
  add_escaped(&path, id);
  int32_t status;
  const kit_json *c = get(path.data, &status);
  if (status == 404) return refuse("EMQX knows no client with this id right now. clients.list shows them.");
  if (!c) return explain(status);
  kit_text t = kit_text_new(ANSWER_MAX);
  int up = on(c, "connected"), v = (int)num(c, "proto_ver", 0);
  kit_addf(&t, "%s: %s since ", id, up ? "connected" : "OFFLINE");
  add_time(&t, str(c, up ? "connected_at" : "disconnected_at", NULL));
  kit_addf(&t, "\nUser: %s\n", *user(c, "username") ? user(c, "username") : "none");
  kit_addf(&t, "From: %s, over %s, %s %s\n", str(c, "ip_address", "?"), str(c, "listener", "?"), str(c, "proto_name", "MQTT"),
           v == 5 ? "5" : v == 4 ? "3.1.1" : v == 3 ? "3.1" : "?");
  kit_addf(&t, "Keep-alive: %.0f s; clean start: %s; session kept after leaving: %.0f s\n", num(c, "keepalive", 0),
           on(c, "clean_start") ? "yes" : "no", num(c, "expiry_interval", 0));
  kit_addf(&t, "Sent %.0f messages, got %.0f; dropped on the way to it: %.0f (queue full %.0f, expired %.0f)\n",
           num(c, "recv_msg", 0), num(c, "send_msg", 0), num(c, "send_msg.dropped", 0),
           num(c, "send_msg.dropped.queue_full", 0), num(c, "send_msg.dropped.expired", 0));
  kit_addf(&t, "Waiting for it: %.0f of at most %.0f\n", num(c, "mqueue_len", 0), num(c, "mqueue_max", 0));
  kit_add(&path, "/subscriptions");
  const kit_json *subs = get(path.data, &status);
  if (!items(subs)) kit_add(&t, "Listens to nothing.\n");
  else {
    kit_add(&t, "Listens to:\n");
    for (const kit_json *s = items(subs); s; s = kit_json_next(s))
      kit_addf(&t, "- %s (QoS %.0f)\n", str(s, "topic", "?"), num(s, "qos", 0));
  }
  return finish(&t);
}

/* ---- subscriptions.list ---- */

static int32_t subscriptions_list(const kit_json *in) {
  const char *topic = given(in, "topic"), *client = given(in, "client");
  const char *problem = topic ? topic_problem(topic, 0) : NULL;
  if (problem) return refuse("%s", problem);
  subscriptions s;
  int32_t failed = load_subscriptions(&s);
  if (failed) return explain(failed);
  kit_text lines = kit_text_new(ANSWER_MAX), t = kit_text_new(ANSWER_MAX);
  int n = 0;
  for (int i = 0; i < s.count; i++) {
    if (topic && !topic_fits(s.list[i].filter, topic)) continue;
    if (client && !contains(s.list[i].client, client)) continue;
    n++;
    kit_addf(&lines, "- %s: %s (QoS %d)\n", s.list[i].client, s.list[i].filter, s.list[i].qos);
  }
  if (!n) return say(topic ? "Nobody listens to this topic right now." : "No subscriptions.");
  kit_addf(&t, "%d %s%s, client and what it listens to:\n%s", n, plural(n, "subscription", "subscriptions"),
           topic ? " that this topic reaches" : "", lines.data);
  t.cut |= lines.cut;
  return finish(&t);
}

/* ---- retained messages ---- */

typedef struct {
  kit_text t;
  int payloads, limit, found, shown, system;
  int32_t failed;
} retained_search;

static int retained_line(const kit_json *m, void *context) {
  retained_search *s = context;
  const char *topic = str(m, "topic", "?");
  if (!s->system && !strncmp(topic, "$SYS/", 5)) return 1;
  s->found++;
  if (s->shown == s->limit) return 1;
  s->shown++;
  kit_addf(&s->t, "- %s (", topic);
  add_time(&s->t, str(m, "publish_at", NULL));
  if (!s->payloads) kit_addf(&s->t, ", from %s", str(m, "from_clientid", "?"));
  kit_add(&s->t, ")");
  if (s->payloads) {
    int32_t status;
    kit_json *whole = retained(topic, &status);
    if (!whole && status != 404) {
      s->failed = status;
      return 0;
    }
    kit_add(&s->t, ": ");
    if (whole) add_retained_payload(&s->t, whole, SHORT);
    else kit_add(&s->t, "(gone by now)");
    kit_json_free(whole);
  }
  kit_add(&s->t, "\n");
  return 1;
}

static int32_t retained_list(const kit_json *in) {
  const char *filter = given(in, "filter");
  const char *problem = filter ? topic_problem(filter, 1) : NULL;
  if (problem) return refuse("%s", problem);
  int payloads = on(in, "payloads");
  retained_search s = {kit_text_new(ANSWER_MAX), payloads, limit_of(in, payloads ? 50 : 300, payloads ? 200 : 1000), 0, 0,
                       filter && filter[0] == '$', 0};
  kit_text path = kit_text_new(SIZE_MAX);
  kit_add(&path, "/mqtt/retainer/messages");
  if (filter) {
    kit_add(&path, "?topic=");
    add_escaped(&path, filter);
  }
  int32_t failed = pages(path.data, retained_line, &s);
  if (failed || s.failed) return explain(failed ? failed : s.failed);
  if (!s.found) return say("No retained messages here.");
  kit_text t = kit_text_new(ANSWER_MAX);
  kit_addf(&t, "%d retained %s%s:\n", s.found, plural(s.found, "message", "messages"),
           s.found > s.shown ? " (the first ones; narrow it with filter)" : "");
  kit_add(&t, s.t.data);
  t.cut |= s.t.cut;
  return finish(&t);
}

static int32_t retained_get(const kit_json *in) {
  const char *topic = str(in, "topic", "");
  const char *problem = topic_problem(topic, 0);
  if (problem) return refuse("%s", problem);
  int32_t status;
  const kit_json *m = retained(topic, &status);
  if (status == 404) return say("There is no retained message on this topic.");
  if (!m) return explain(status);
  kit_text t = kit_text_new(ANSWER_MAX);
  kit_addf(&t, "%s\nSent ", topic);
  add_time(&t, str(m, "publish_at", NULL));
  kit_addf(&t, " by %s%s%s, QoS %.0f\n", str(m, "from_clientid", "?"), *user(m, "from_username") ? ", user " : "",
           user(m, "from_username"), num(m, "qos", 0));
  add_retained_payload(&t, m, 50000);
  return finish(&t);
}

/* ---- access.list ---- */

typedef struct {
  kit_text *t;
  int n;
} listing;

static int user_line(const kit_json *u, void *context) {
  listing *l = context;
  if (l->n++ < 300)
    kit_addf(l->t, "  - %s%s\n", str(u, "user_id", "?"), on(u, "is_superuser") ? " (superuser: no rules apply)" : "");
  return 1;
}

static int rule_lines(const kit_json *e, void *context) {
  listing *l = context;
  const char *name = str(e, "username", str(e, "clientid", ""));
  const char *who = kit_json_get(e, "username") ? "user " : kit_json_get(e, "clientid") ? "client " : "everyone";
  for (const kit_json *r = items(kit_json_get(e, "rules")); r; r = kit_json_next(r))
    if (l->n++ < 300)
      kit_addf(l->t, "  - %s%s: %s %s %s\n", who, name, str(r, "permission", "?"), str(r, "action", "?"),
               str(r, "topic", "?"));
  return 1;
}

static int ban_line(const kit_json *b, void *context) {
  listing *l = context;
  l->n++;
  const char *until = str(b, "until", "infinity");
  kit_addf(l->t, "- %s %s, ", str(b, "as", "?"), str(b, "who", "?"));
  if (!strcmp(until, "infinity")) kit_add(l->t, "for good");
  else {
    kit_add(l->t, "until ");
    add_time(l->t, until);
  }
  if (*str(b, "reason", "")) kit_addf(l->t, " (%s)", str(b, "reason", ""));
  kit_add(l->t, "\n");
  return 1;
}

/* The rules of the ACL file without comments and empty lines. */
static void acl_text(kit_text *t, const char *rules) {
  while (*rules) {
    size_t n = strcspn(rules, "\n"), skip = strspn(rules, " \t\r");
    if (skip < n && rules[skip] != '%') kit_addf(t, "  %.*s\n", (int)n, rules);
    rules += n + (rules[n] == '\n');
  }
}

static int32_t access_list(void) {
  int32_t status;
  const kit_json *ways = get("/authentication", &status);
  if (!ways) return explain(status);
  kit_text t = kit_text_new(ANSWER_MAX);
  if (!items(ways))
    kit_add(&t, "Sign-in: none is set up, so EMQX lets in every client that reaches it (unless its security profile "
                "forbids that).\n");
  else kit_add(&t, "Sign-in, tried in this order:\n");
  for (const kit_json *w = items(ways); w; w = kit_json_next(w)) {
    const char *id = str(w, "id", "?"), *backend = str(w, "backend", "");
    kit_addf(&t, "- %s%s\n", id, on(w, "enable") ? "" : " (off)");
    if (strcmp(backend, "built_in_database")) continue;
    kit_text path = kit_text_new(SIZE_MAX);
    kit_add(&path, "/authentication/");
    add_escaped(&path, id);
    kit_add(&path, "/users");
    listing l = {&t, 0};
    if (pages(path.data, user_line, &l)) kit_add(&t, "  (its users could not be read)\n");
    else if (!l.n) kit_add(&t, "  no users\n");
    else if (l.n > 300) kit_addf(&t, "  … and %d more\n", l.n - 300);
  }
  const kit_json *settings = get("/authorization/settings", &status);
  if (!settings) return explain(status);
  const kit_json *answer = get("/authorization/sources", &status);
  if (!answer) return explain(status);
  kit_add(&t, "Who may send and read which topic, tried in this order:\n");
  for (const kit_json *s = items(kit_json_get(answer, "sources")); s; s = kit_json_next(s)) {
    const char *type = str(s, "type", "?");
    kit_addf(&t, "- %s%s\n", type, on(s, "enable") ? "" : " (off)");
    if (!strcmp(type, "file")) acl_text(&t, str(s, "rules", ""));
    if (strcmp(type, "built_in_database")) continue;
    static const char *const kinds[] = {"users", "clients", "all"};
    for (int i = 0; i < 3; i++) {
      char path[80];
      snprintf(path, sizeof path, "/authorization/sources/built_in_database/rules/%s", kinds[i]);
      listing l = {&t, 0};
      if (i < 2) {
        if (pages(path, rule_lines, &l)) kit_addf(&t, "  (the rules of %s could not be read)\n", kinds[i]);
      } else {
        const kit_json *all = get(path, &status);
        if (all) rule_lines(all, &l);
      }
    }
  }
  kit_addf(&t, "When no rule fits: %s\n", str(settings, "no_match", "?"));
  kit_text bans = kit_text_new(20000);
  listing l = {&bans, 0};
  int32_t failed = pages("/banned", ban_line, &l);
  if (failed) return explain(failed);
  kit_addf(&t, "%s%s", l.n ? "Banned:\n" : "Banned: nobody\n", bans.data);
  return finish(&t);
}

/* ---- rules.list ---- */

static int rule_line(const kit_json *r, void *context) {
  listing *l = context;
  l->n++;
  kit_addf(l->t, "- %s (id %s): %s\n  %.600s\n", *str(r, "name", "") ? str(r, "name", "") : "(no name)", str(r, "id", "?"),
           on(r, "enable") ? "on" : "off", str(r, "sql", ""));
  const kit_json *actions = kit_json_get(r, "actions");
  if (items(actions)) kit_add(l->t, "  then:");
  int first = 1;
  for (const kit_json *a = items(actions); a; a = kit_json_next(a), first = 0)
    kit_addf(l->t, "%s %s", first ? "" : ",", kit_json_text(a, str(a, "function", "?")));
  if (!first) kit_add(l->t, "\n");
  return 1;
}

static int resources(kit_text *t, const char *title, const char *path) {
  int32_t status;
  const kit_json *list = get(path, &status);
  if (!list || !items(list)) return 0;
  kit_addf(t, "%s:\n", title);
  for (const kit_json *r = items(list); r; r = kit_json_next(r)) {
    const char *state = str(r, "status", "?"), *why = str(r, "status_reason", "");
    kit_addf(t, "- %s:%s: %s%s%.200s\n", str(r, "type", "?"), str(r, "name", "?"),
             !on(r, "enable") ? "off" : strcmp(state, "connected") ? "NOT CONNECTED" : "connected", *why ? ", " : "", why);
  }
  return 1;
}

static int32_t rules_list(void) {
  kit_text t = kit_text_new(ANSWER_MAX);
  listing l = {&t, 0};
  kit_add(&t, "Rules:\n");
  int32_t failed = pages("/rules", rule_line, &l);
  if (failed) return explain(failed);
  if (!l.n) kit_add(&t, "- none\n");
  int any = resources(&t, "Connectors", "/connectors");
  any += resources(&t, "Actions", "/actions");
  any += resources(&t, "Sources", "/sources");
  return !any && !l.n ? say("EMQX has no rules, connectors, actions or sources.") : finish(&t);
}

int32_t read_tool(const char *tool, const kit_json *in, int *known) {
  if (!strcmp(tool, "system.info")) return system_info();
  if (!strcmp(tool, "clients.list")) return clients_list(in);
  if (!strcmp(tool, "clients.get")) return clients_get(in);
  if (!strcmp(tool, "subscriptions.list")) return subscriptions_list(in);
  if (!strcmp(tool, "retained.list")) return retained_list(in);
  if (!strcmp(tool, "retained.get")) return retained_get(in);
  if (!strcmp(tool, "home_assistant.check")) return home_assistant_check(in);
  if (!strcmp(tool, "topics.heard")) return topics_heard(in);
  if (!strcmp(tool, "access.list")) return access_list();
  if (!strcmp(tool, "rules.list")) return rules_list();
  *known = 0;
  return 0;
}
