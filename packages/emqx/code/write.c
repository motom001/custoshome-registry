/* The tools that change something, and what a recording heard. With `preview` they only read and say what they would do. */
#include "emqx.h"

/* The recordings of this package among the traces of EMQX. */
#define PREFIX "custoshome_"

static int32_t done(kit_text *t, const char *text) {
  kit_add(t, text);
  return finish(t);
}

static kit_text answer(void) { return kit_text_new(ANSWER_MAX); }

static void hint_discovery(kit_text *t, const char *topic) {
  if (!strncmp(topic, "homeassistant/", 14)) kit_add(t, "Home Assistant reads this topic to set up devices.\n");
}

/* ---- messages.publish ---- */

static int32_t send_message(const char *topic, const char *payload, int qos, int retain, int32_t *status) {
  kit_text body = kit_text_new(SIZE_MAX);
  kit_add(&body, "{\"topic\":");
  kit_add_quoted(&body, topic);
  kit_add(&body, ",\"payload\":");
  kit_add_quoted(&body, payload);
  kit_addf(&body, ",\"qos\":%d,\"retain\":%s}", qos, retain ? "true" : "false");
  kit_json_free(api("POST", "/publish", body.data, status));
  kit_text_free(&body);
  return *status == 200 || *status == 202;
}

static int32_t messages_publish(const kit_json *in, int preview) {
  const char *topic = str(in, "topic", ""), *payload = str(in, "payload", "");
  int retain = !strcmp(str(in, "action", ""), "retain"), qos = (int)num(in, "qos", 0);
  const char *problem = topic_problem(topic, 0);
  if (problem) return refuse("%s", problem);
  if (topic[0] == '$') return refuse("Topics that start with $ belong to EMQX itself; nothing is sent there.");
  if (retain && !*payload)
    return refuse("An empty retained message deletes the one that is there. Use retained.delete for that.");
  int32_t status;
  if (preview) {
    subscriptions s;
    int32_t failed = load_subscriptions(&s);
    if (failed) return explain(failed);
    kit_text t = answer();
    kit_addf(&t, "Would send to %s (QoS %d%s): %.4000s\n", topic, qos, retain ? ", retained" : "", *payload ? payload : "(empty)");
    add_listeners(&t, &s, topic);
    hint_discovery(&t, topic);
    const kit_json *old = retained(topic, &status);
    if (!old && status != 404) return explain(status);
    if (old) {
      kit_add(&t, retain ? "It replaces the retained message from " : "The retained message stays as it is, from ");
      add_time(&t, str(old, "publish_at", NULL));
      kit_add(&t, ": ");
      add_retained_payload(&t, old, 1000);
      kit_add(&t, "\n");
    } else if (retain) kit_add(&t, "It stays in EMQX: every client that subscribes later gets it too, until it is deleted.\n");
    return done(&t, "A message to a device can switch it at once.");
  }
  if (!send_message(topic, payload, qos, retain, &status)) return explain(status);
  kit_text t = answer();
  kit_addf(&t, "Sent to %s%s.", topic, retain ? " and kept there" : "");
  return done(&t, status == 202 ? " Nobody listens to it right now." : "");
}

/* ---- retained.delete ---- */

static int32_t retained_delete(const kit_json *in, int preview) {
  int clear = !strcmp(str(in, "action", ""), "clear"), n = 0, missing = 0;
  const kit_json *topics = kit_json_get(in, "topics");
  kit_text t = answer(), gone = kit_text_new(1500);
  subscriptions s = {0};
  int32_t status;
  if (preview && clear) {
    int32_t failed = load_subscriptions(&s);
    if (failed) return explain(failed);
  }
  kit_add(&t, clear ? "Would delete these retained messages and tell those who listen with an empty message:\n"
                    : "Would delete these retained messages; those who listen are not told:\n");
  int announced = 0;
  for (const kit_json *e = items(topics); e; e = kit_json_next(e)) {
    const char *topic = kit_json_text(e, "");
    const char *problem = topic_problem(topic, 0);
    if (problem) return refuse("%.200s: %s", topic, problem);
    if (topic[0] == '$') return refuse("Topics that start with $ belong to EMQX itself; they stay.");
    kit_json *m = retained(topic, &status);
    if (!m && status != 404) return explain(status);
    if (!m) {
      missing++;
      kit_addf(&gone, "- %s\n", topic);
      continue;
    }
    n++;
    size_t len = strlen(topic);
    announced += len > 7 && !strcmp(topic + len - 7, "/config");
    kit_addf(&t, "- %s: ", topic);
    add_retained_payload(&t, m, SHORT);
    kit_add(&t, "\n");
    if (clear && preview) {
      kit_add(&t, "  ");
      add_listeners(&t, &s, topic);
    }
    kit_json_free(m);
  }
  if (missing) return refuse("Nothing was deleted. There is no retained message on:\n%s", gone.data);
  if (!n) return refuse("Give the topics whose retained message should go.");
  if (preview) {
    if (announced)
      kit_add(&t, clear ? "Home Assistant removes the devices and entities announced there.\n"
                        : "Some look like announcements to Home Assistant. It keeps the entities until it restarts; with "
                          "the action clear it removes them at once.\n");
    return done(&t, "A device that sends its state again brings the message back. This cannot be undone.");
  }
  int deleted = 0;
  for (const kit_json *e = items(topics); e; e = kit_json_next(e)) {
    const char *topic = kit_json_text(e, "");
    if (clear) send_message(topic, "", 1, 1, &status);
    else {
      kit_text path = kit_text_new(SIZE_MAX);
      kit_add(&path, "/mqtt/retainer/message/");
      add_escaped(&path, topic);
      api("DELETE", path.data, NULL, &status);
      if (status == 404) status = 204; /* named twice, or gone by now */
    }
    if (status < 200 || status >= 300)
      return refuse("Deleted %d of %d, then EMQX refused %.300s (%d).", deleted, n, topic, (int)status);
    deleted++;
  }
  t = answer();
  kit_addf(&t, "Deleted %d retained %s.", deleted, plural(deleted, "message", "messages"));
  return finish(&t);
}

/* ---- clients.disconnect ---- */

static int32_t clients_disconnect(const kit_json *in, int preview) {
  const char *id = str(in, "client", "");
  if (!*id) return refuse("Give the id of the client from clients.list.");
  kit_text path = kit_text_new(SIZE_MAX), t = answer();
  kit_add(&path, "/clients/");
  add_escaped(&path, id);
  int32_t status;
  const kit_json *c = api(preview ? "GET" : "DELETE", path.data, NULL, &status);
  if (status == 404) return refuse("EMQX knows no client with this id right now. clients.list shows them.");
  if (status < 200 || status >= 300) return explain(status);
  if (!preview) {
    kit_addf(&t, "Disconnected %s.", id);
    return finish(&t);
  }
  kit_addf(&t, "Would disconnect %s (%s, connected since ", id, str(c, "ip_address", "?"));
  add_time(&t, str(c, "connected_at", NULL));
  return done(&t, ") and end its session. Most devices connect again by themselves within seconds; to keep one out, ban it.");
}

/* ---- access.change ---- */

typedef struct {
  const char *as, *who;
  int found;
  kit_text names;
} ban_search;

static int find_ban(const kit_json *b, void *context) {
  ban_search *s = context;
  s->found |= !strcmp(str(b, "as", ""), s->as) && !strcmp(str(b, "who", ""), s->who);
  return !s->found;
}

static int find_client(const kit_json *c, void *context) {
  ban_search *s = context;
  const char *key = !strcmp(s->as, "peerhost") ? "ip_address" : s->as;
  if (strcmp(str(c, key, ""), s->who)) return 1;
  if (s->found++ < 20) kit_addf(&s->names, "%s%s", s->found > 1 ? ", " : "", str(c, "clientid", "?"));
  return 1;
}

static void add_moment(kit_text *t, time_t when) {
  struct tm at;
  char text[32];
  gmtime_r(&when, &at);
  strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%SZ", &at);
  kit_add(t, text);
}

static int32_t access_change(const kit_json *in, int preview) {
  const char *by = str(in, "by", ""), *who = str(in, "who", ""), *reason = str(in, "reason", "");
  int ban = !strcmp(str(in, "action", ""), "ban"), minutes = (int)num(in, "minutes", 0);
  const char *as = !strcmp(by, "client") ? "clientid" : !strcmp(by, "user") ? "username" : "peerhost";
  if (!*who) return refuse("Say who: a client id, a user name or an IP address.");
  ban_search s = {as, who, 0, kit_text_new(4000)};
  int32_t status = pages("/banned", find_ban, &s);
  if (status) return explain(status);
  if (ban && s.found) return refuse("This %s is banned already. access.list shows until when.", by);
  if (!ban && !s.found) return refuse("This %s is not banned.", by);
  kit_text t = answer();
  if (preview) {
    kit_addf(&t, "Would %s the %s %s", ban ? "ban" : "lift the ban of", by, who);
    if (!ban) return done(&t, "; it may connect again.");
    if (minutes > 0) kit_addf(&t, " for %d minutes.\n", minutes);
    else kit_add(&t, " for good, until the ban is lifted.\n");
    s.found = 0;
    if ((status = pages("/clients", find_client, &s))) return explain(status);
    if (s.found) kit_addf(&t, "That puts out %d connected or kept %s: %s\n", s.found, plural(s.found, "client", "clients"), s.names.data);
    else kit_add(&t, "No client fits this right now.\n");
    return finish(&t);
  }
  kit_text body = kit_text_new(SIZE_MAX), path = kit_text_new(SIZE_MAX);
  if (ban) {
    kit_addf(&body, "{\"as\":\"%s\",\"by\":\"CustosHome\",\"who\":", as);
    kit_add_quoted(&body, who);
    if (*reason) {
      kit_add(&body, ",\"reason\":");
      kit_add_quoted(&body, reason);
    }
    if (minutes > 0) {
      kit_add(&body, ",\"until\":\"");
      add_moment(&body, time(NULL) + minutes * 60);
      kit_add(&body, "\"");
    }
    kit_add(&body, "}");
    api("POST", "/banned", body.data, &status);
  } else {
    kit_addf(&path, "/banned/%s/", as);
    add_escaped(&path, who);
    api("DELETE", path.data, NULL, &status);
  }
  if (status < 200 || status >= 300) return explain(status);
  kit_addf(&t, ban ? "Banned the %s %s." : "Lifted the ban of the %s %s.", by, who);
  return finish(&t);
}

/* ---- rules.change ---- */

static int32_t rules_change(const kit_json *in, int preview) {
  const char *action = str(in, "action", ""), *id = str(in, "id", "");
  int connector = !strcmp(action, "connector_start"), enable = !strcmp(action, "rule_on");
  if (!*id) return refuse("Give the id from rules.list.");
  kit_text path = kit_text_new(SIZE_MAX), t = answer();
  kit_add(&path, connector ? "/connectors/" : "/rules/");
  add_escaped(&path, id);
  int32_t status;
  const kit_json *now = get(path.data, &status);
  if (status == 404 || (connector && status == 400))
    return refuse(connector ? "There is no connector with this id. rules.list shows them as type:name."
                            : "There is no rule with this id. rules.list shows them.");
  if (!now) return explain(status);
  const char *name = str(now, "name", id);
  if (connector) {
    if (preview) {
      kit_addf(&t, "Would connect %s again; it is %s now.", id, str(now, "status", "?"));
      return finish(&t);
    }
    kit_add(&path, "/start");
    api("POST", path.data, NULL, &status);
    if (status == 400) return explain(status);
  } else {
    if (on(now, "enable") == enable) return refuse("The rule %s is %s already.", name, enable ? "on" : "off");
    if (preview) {
      kit_addf(&t, "Would switch the rule %s %s:\n%.2000s", name, enable ? "on" : "off", str(now, "sql", ""));
      return finish(&t);
    }
    api("PUT", path.data, enable ? "{\"enable\":true}" : "{\"enable\":false}", &status);
  }
  if (status < 200 || status >= 300) return explain(status);
  if (connector) kit_addf(&t, "Connected %s again.", id);
  else kit_addf(&t, "Switched the rule %s %s.", name, enable ? "on" : "off");
  return finish(&t);
}

/* ---- topics.listen and topics.heard ---- */

static int32_t topics_listen(const kit_json *in, int preview) {
  int32_t status;
  kit_text t = answer();
  if (!strcmp(str(in, "action", ""), "delete")) {
    const char *id = str(in, "recording", "");
    if (strncmp(id, PREFIX, strlen(PREFIX))) return refuse("Give the recording from topics.heard.");
    kit_text path = kit_text_new(SIZE_MAX);
    kit_add(&path, "/trace/");
    add_escaped(&path, id);
    const kit_json *traces = get("/trace", &status), *found = NULL;
    if (!traces) return explain(status);
    for (const kit_json *x = items(traces); x; x = kit_json_next(x))
      if (!strcmp(str(x, "name", ""), id)) found = x;
    if (!found) return refuse("There is no such recording. topics.heard shows them.");
    if (!preview) api("DELETE", path.data, NULL, &status);
    if (status < 200 || status >= 300) return explain(status);
    kit_addf(&t, "%s the recording of %s and what it heard.", preview ? "Would delete" : "Deleted", str(found, "topic", "?"));
    return finish(&t);
  }
  const char *topic = str(in, "topic", "");
  int minutes = (int)num(in, "minutes", 5);
  const char *problem = topic_problem(topic, 1);
  if (problem) return refuse("%s", problem);
  if (minutes < 1 || minutes > 1440) return refuse("Between 1 and 1440 minutes.");
  if (preview) {
    kit_addf(&t, "Would record in EMQX for %d %s what is sent to %s. Nobody notices, and EMQX stops by itself. The messages "
                 "are kept in a trace file of EMQX until the recording is deleted.", minutes, plural(minutes, "minute", "minutes"), topic);
    if (!strcmp(topic, "#")) kit_add(&t, "\n# is every message of the broker; a narrower filter keeps the file small.");
    return finish(&t);
  }
  time_t start = time(NULL);
  kit_text body = kit_text_new(SIZE_MAX);
  kit_addf(&body, "{\"name\":\"" PREFIX "%lld\",\"type\":\"topic\",\"topic\":", (long long)start);
  kit_add_quoted(&body, topic);
  kit_add(&body, ",\"payload_encode\":\"text\",\"formatter\":\"json\",\"end_at\":\"");
  add_moment(&body, start + minutes * 60);
  kit_add(&body, "\"}");
  const kit_json *made = api("POST", "/trace", body.data, &status);
  if (!made) return explain(status);
  kit_addf(&t, "Listening to %s for %d %s. topics.heard with the recording %s shows what came, also before it ends.", topic,
           minutes, plural(minutes, "minute", "minutes"), str(made, "name", "?"));
  return finish(&t);
}

typedef struct {
  char *topic;
  int count;
} heard_topic;

typedef struct {
  char **lines; /* a ring of the newest messages */
  int limit, count;
  heard_topic *topics;
  int topic_count;
  kit_text rest; /* the start of a line whose end is in the next piece */
} heard;

static void hear(heard *h, const char *line, size_t len) {
  /* Most lines are about rights and delivery; only read those that are a message. */
  static const char mark[] = "\"msg\":\"publish_to\"";
  int found = 0;
  for (size_t i = 0; !found && i + sizeof mark - 1 <= len && i < 200; i++) found = !memcmp(line + i, mark, sizeof mark - 1);
  if (!found) return;
  kit_json *j = kit_json_read(line, len);
  const kit_json *meta = kit_json_get(j, "meta");
  const char *topic = str(meta, "topic", NULL);
  if (!topic) {
    kit_json_free(j);
    return;
  }
  int i = 0;
  while (i < h->topic_count && strcmp(h->topics[i].topic, topic)) i++;
  if (i == h->topic_count && i < 2000) {
    heard_topic *more = realloc(h->topics, (size_t)(i + 1) * sizeof *more);
    if (more) {
      h->topics = more;
      h->topics[h->topic_count++] = (heard_topic){strdup(topic), 0};
    }
  }
  if (i < h->topic_count) h->topics[i].count++;
  const char *when = str(j, "time", ""), *payload = str(meta, "payload", "");
  kit_text t = kit_text_new(SIZE_MAX);
  kit_addf(&t, "- %.8s %s (%s): ", strlen(when) >= 19 ? when + 11 : "?", topic, str(meta, "clientid", "the HTTP API"));
  add_payload(&t, topic, payload, strlen(payload), 1200);
  kit_add(&t, "\n");
  char **slot = &h->lines[h->count++ % h->limit];
  free(*slot);
  *slot = (char *)t.data;
  kit_json_free(j);
}

/* The log of one node, in pieces. 0, or the status that failed; *cut when it is longer than what is read. */
static int32_t hear_node(heard *h, const char *name, const char *node, int *cut) {
  kit_text position = kit_text_new(SIZE_MAX);
  h->rest.len = 0;
  for (int piece = 0; piece < 40; piece++) {
    kit_text path = kit_text_new(SIZE_MAX);
    kit_addf(&path, "/trace/%s/log?bytes=1000000&node=", name);
    add_escaped(&path, node);
    if (position.len) kit_addf(&path, "&position=%s", position.data);
    int32_t status;
    kit_json *log = get(path.data, &status);
    kit_text_free(&path);
    if (!log) return status;
    const char *text = str(log, "items", "");
    size_t size = strlen(text);
    if (!size) {
      kit_json_free(log);
      return 0;
    }
    for (const char *end; (end = strchr(text, '\n')); text = end + 1) {
      if (h->rest.len) {
        kit_add_bytes(&h->rest, text, (size_t)(end - text));
        hear(h, h->rest.data, h->rest.len);
        kit_text_free(&h->rest);
        h->rest = kit_text_new(SIZE_MAX);
      } else hear(h, text, (size_t)(end - text));
    }
    kit_add(&h->rest, text);
    const kit_json *next = kit_json_get(kit_json_get(log, "meta"), "position");
    kit_text_free(&position);
    position = kit_text_new(SIZE_MAX);
    if (kit_json_text(next, NULL)) add_escaped(&position, kit_json_text(next, ""));
    else kit_add_json(&position, next);
    kit_json_free(log);
  }
  *cut = 1;
  return 0;
}

int32_t topics_heard(const kit_json *in) {
  const char *id = str(in, "recording", "");
  int32_t status;
  const kit_json *traces = get("/trace", &status), *found = NULL;
  if (!traces) return explain(status);
  kit_text t = answer();
  int n = 0;
  for (const kit_json *x = items(traces); x; x = kit_json_next(x)) {
    const char *name = str(x, "name", "");
    if (strncmp(name, PREFIX, strlen(PREFIX)) || (*id && strcmp(name, id))) continue;
    found = x;
    n++;
    kit_addf(&t, "- %s: %s, %s, ends ", name, str(x, "topic", "?"), str(x, "status", "?"));
    add_time(&t, str(x, "end_at", NULL));
    kit_add(&t, "\n");
  }
  if (!n) return *id ? refuse("There is no such recording.") : say("There is no recording. topics.listen starts one.");
  if (n > 1) return done(&t, "Say which recording to read.");

  const char *name = str(found, "name", "");
  int limit = (int)num(in, "limit", 100), cut = 0;
  limit = limit < 1 ? 1 : limit > 500 ? 500 : limit;
  heard h = {calloc((size_t)limit, sizeof(char *)), limit, 0, NULL, 0, kit_text_new(SIZE_MAX)};
  if (!h.lines) return kit_fail(1, "Out of memory.");
  for (const kit_json *node = kit_json_first(kit_json_get(found, "log_size")); node; node = kit_json_next(node)) {
    int32_t failed = hear_node(&h, name, kit_json_key(node), &cut);
    if (failed && failed != 404) return explain(failed);
  }
  t = answer();
  int running = !strcmp(str(found, "status", ""), "running");
  kit_addf(&t, "%s heard %d %s on %s, %s ", name, h.count, plural(h.count, "message", "messages"), str(found, "topic", "?"),
           running ? "still listening until" : "ended");
  add_time(&t, str(found, "end_at", NULL));
  kit_add(&t, ".\n");
  if (cut) kit_add(&t, "The recording is very long; only its first 40 MB were read.\n");
  if (!h.count) return finish(&t);
  kit_addf(&t, "%d %s:\n", h.topic_count, plural(h.topic_count, "topic", "topics"));
  for (int i = 0; i < h.topic_count && i < 100; i++) kit_addf(&t, "- %s: %d\n", h.topics[i].topic, h.topics[i].count);
  if (h.topic_count > 100) kit_addf(&t, "… and %d more\n", h.topic_count - 100);
  int shown = h.count < limit ? h.count : limit;
  kit_addf(&t, "%s, newest first, times in UTC:\n", h.count > shown ? "The last messages" : "Messages");
  for (int i = 0; i < shown; i++) kit_add(&t, h.lines[(h.count - 1 - i) % limit]);
  return finish(&t);
}

int32_t write_tool(const char *tool, const kit_json *in, int preview, int *known) {
  if (!strcmp(tool, "messages.publish")) return messages_publish(in, preview);
  if (!strcmp(tool, "retained.delete")) return retained_delete(in, preview);
  if (!strcmp(tool, "clients.disconnect")) return clients_disconnect(in, preview);
  if (!strcmp(tool, "access.change")) return access_change(in, preview);
  if (!strcmp(tool, "rules.change")) return rules_change(in, preview);
  if (!strcmp(tool, "topics.listen")) return topics_listen(in, preview);
  *known = 0;
  return 0;
}
