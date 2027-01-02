/* Reading: retained messages, listening for a while, and the topics there are. */
#include "mqtt.h"

/* Retained messages have all come once nothing came for so long; in any case after RETAINED_MS. */
#define QUIET_MS 700
#define RETAINED_MS 10000
#define ANSWER_MS 10000
#define PING_MS 20000
/* Different topics that are kept at most. */
#define TOPICS_MAX 5000

typedef struct {
  char *topic;
  payload content;
  int retained;
  time_t at;
} message;

typedef struct {
  message *list;
  size_t count, room, limit, skipped; /* skipped: came, but over the limit */
  int topics;                         /* only the topics, each once */
} messages;

static void keep(messages *m, const packet *p) {
  char *topic;
  const char *bytes;
  size_t len;
  if (!read_publish(p, &topic, &bytes, &len)) return;
  int retained = p->flags & 1;
  if (m->topics)
    for (size_t i = 0; i < m->count; i++)
      if (!strcmp(m->list[i].topic, topic)) {
        m->list[i].retained |= retained;
        free(topic);
        return;
      }
  if (m->count >= m->limit) {
    m->skipped++;
    free(topic);
    return;
  }
  if (m->count == m->room) {
    size_t room = m->room * 2 + 32;
    message *list = realloc(m->list, room * sizeof *list);
    if (!list) {
      free(topic);
      return;
    }
    m->list = list;
    m->room = room;
  }
  message *one = &m->list[m->count++];
  *one = (message){.topic = topic, .retained = retained, .at = time(NULL)};
  if (!m->topics) one->content = payload_of(topic, bytes, len);
}

/*
 * Subscribes and collects. Without `seconds` only the retained messages; `single` ends with the first one. With
 * `seconds` everything that comes in that time, until the limit is reached. 1, or 0 with broker.reason.
 */
static int collect(messages *m, const char *const *filters, size_t count, int seconds, int single) {
  if (!broker_open() || !broker_subscribe(filters, count)) return 0;
  double start = now_ms(), last = start, ping = start;
  int ready = 0;
  for (;;) {
    double now = now_ms(), until;
    if (!ready) until = start + ANSWER_MS;
    else if (seconds) until = start + seconds * 1000.0;
    else until = last + QUIET_MS < start + RETAINED_MS ? last + QUIET_MS : start + RETAINED_MS;
    if (now >= until) break;
    if (now >= ping + PING_MS) {
      broker_ping();
      ping = now;
    }
    double wait = until < ping + PING_MS ? until - now : ping + PING_MS - now;
    packet p;
    int got = broker_next(&p, (int)wait + 1);
    if (got < 0) return 0;
    if (!got) continue;
    if (p.type == SUBACK) {
      if (!broker_subscribed(&p, filters, count)) return 0;
      ready = 1;
      start = last = now_ms();
    } else if (p.type == PUBLISH) {
      if (!seconds && !(p.flags & 1)) continue; /* sent just now, not retained */
      last = now_ms();
      keep(m, &p);
      if (ready && ((single && m->count) || (seconds && !m->topics && m->count >= m->limit))) break;
    }
  }
  if (!ready) {
    snprintf(broker.reason, sizeof broker.reason, "the broker did not answer in time");
    return 0;
  }
  broker_close();
  return 1;
}

static int by_topic(const void *a, const void *b) {
  return strcmp(((const message *)a)->topic, ((const message *)b)->topic);
}

/* A filter the connection may not read, as an answer. */
static int32_t not_allowed(const char *filter) {
  kit_text list = kit_text_new(2000);
  add_entries(&list, set.read);
  int32_t r = kit_result_failed(
      "This connection may not read %s. It may read: %s. An admin sets the topics in the settings of the connection.",
      filter, list.data);
  kit_text_free(&list);
  return r;
}

static int32_t no_answer(void) {
  return kit_result_failed("Nothing read from the MQTT broker at %s: %s.", set.host, broker.reason);
}

static int whole(const kit_json *in, const char *key, int otherwise, int min, int max) {
  double v = kit_number_of(in, key, otherwise);
  return v < min ? min : v > max ? max : (int)v;
}

static void add_utc(kit_text *t, time_t at) {
  char s[32];
  struct tm u;
  gmtime_r(&at, &u);
  strftime(s, sizeof s, "%Y-%m-%dT%H:%M:%SZ", &u);
  kit_add(t, s);
}

int32_t read_tool(const kit_json *in) {
  const char *topic = kit_text_of(in, "topic", "");
  int seconds = whole(in, "seconds", 0, 0, 60), many = strpbrk(topic, "+#") != NULL;
  const char *problem = topic_problem(topic, 1);
  if (problem) return kit_result_failed("The topic %s.", problem);
  if (!allowed(set.read, topic)) return not_allowed(topic);
  messages m = {.limit = (size_t)whole(in, "limit", 50, 1, 200)};
  if (!collect(&m, &topic, 1, seconds, !many)) return no_answer();
  if (!seconds && many) qsort(m.list, m.count, sizeof *m.list, by_topic);

  kit_text t = kit_text_new(TEXT_MAX), d = kit_text_new(DATA_MAX + 1000);
  if (!m.count && seconds) kit_addf(&t, "Nothing came on %s within %d seconds, and no message is retained there.", topic, seconds);
  else if (!m.count)
    kit_addf(&t, "No message is retained on %s. What is only sent now and then can be heard with `seconds`.", topic);
  else if (seconds) kit_addf(&t, "%zu message%s on %s:\n", m.count, m.count == 1 ? "" : "s", topic);
  else if (many) kit_addf(&t, "%zu retained message%s on %s:\n", m.count, m.count == 1 ? "" : "s", topic);
  kit_add(&d, "{\"messages\":[");
  for (size_t i = 0; i < m.count; i++) {
    const message *one = &m.list[i];
    if (seconds || many) kit_add(&t, "- ");
    if (seconds) {
      add_utc(&t, one->at);
      kit_add(&t, " ");
    }
    kit_addf(&t, "%s%s: ", one->topic, one->retained ? " (retained)" : "");
    add_payload(&t, &one->content, m.count == 1 ? TEXT_MAX - 2000 : SHORT);
    kit_add(&t, "\n");

    kit_addf(&d, "%s{\"topic\":", i ? "," : "");
    kit_add_quoted(&d, one->topic);
    kit_addf(&d, ",\"retained\":%s,\"bytes\":%zu,\"received\":\"", one->retained ? "true" : "false", one->content.bytes);
    add_utc(&d, one->at);
    kit_add(&d, "\",\"payload\":");
    /* Whole or not at all: half a payload would look like a complete one. */
    kit_text quoted = kit_text_new(DATA_MAX);
    if (one->content.text) kit_add_quoted(&quoted, one->content.text);
    size_t rest = (m.count - i) * 400;
    int fits = one->content.text && !quoted.cut && d.len + quoted.len + rest < DATA_MAX;
    kit_add(&d, fits ? quoted.data : "null");
    if (!fits) kit_addf(&d, ",\"left_out\":\"%s\"", one->content.text ? "too long" : one->content.note);
    kit_text_free(&quoted);
    kit_add(&d, "}");
  }
  if (seconds && m.count >= m.limit) kit_addf(&t, "Stopped listening after %zu message%s, the limit.\n", m.count, m.count == 1 ? "" : "s");
  else if (m.skipped) kit_addf(&t, "%zu more are left out. Take a narrower topic or a higher limit.\n", m.skipped);
  kit_addf(&d, "],\"more\":%s}", m.skipped || (seconds && m.count >= m.limit) ? "true" : "false");
  return finish(&t, &d, 0);
}

typedef struct {
  const char **list;
  size_t count;
} filters;

static void add_filter(const char *entry, void *context) {
  filters *f = context;
  if (topic_problem(entry, 1)) return;
  const char **list = realloc(f->list, (f->count + 1) * sizeof *list);
  if (!list) return;
  f->list = list;
  f->list[f->count++] = strdup(entry);
}

int32_t topics_tool(const kit_json *in) {
  const char *prefix = kit_text_of(in, "prefix", "");
  int seconds = whole(in, "seconds", 0, 0, 60);
  size_t limit = (size_t)whole(in, "limit", 200, 1, 1000);
  filters f = {0};
  if (*prefix) {
    size_t n = strlen(prefix);
    kit_text filter = kit_text_new(70000);
    kit_add(&filter, prefix);
    if (prefix[n - 1] != '#') kit_add(&filter, prefix[n - 1] == '/' ? "#" : "/#");
    const char *problem = topic_problem(filter.data, 1);
    if (problem) return kit_result_failed("The prefix %s.", problem);
    if (!allowed(set.read, filter.data)) return not_allowed(filter.data);
    add_filter(filter.data, &f);
    kit_text_free(&filter);
  } else entries(set.read, add_filter, &f);
  if (!f.count)
    return kit_result_failed("This connection may not read any topic. An admin sets the topics in the settings of the "
                             "connection.");
  messages m = {.limit = TOPICS_MAX, .topics = 1};
  if (!collect(&m, f.list, f.count, seconds, 0)) return no_answer();
  qsort(m.list, m.count, sizeof *m.list, by_topic);

  kit_text t = kit_text_new(TEXT_MAX), d = kit_text_new(DATA_MAX);
  const char *where = *prefix ? prefix : "the topics this connection may read";
  if (!m.count)
    kit_addf(&t, "No topic found below %s. %s", where,
             seconds ? "Nothing is retained there and nothing was sent."
                     : "Nothing is retained there; with `seconds` you also find topics that are only sent now and then.");
  else kit_addf(&t, "%zu%s topic%s below %s:\n", m.count, m.skipped ? "+" : "", m.count == 1 ? "" : "s", where);
  kit_add(&d, "{\"topics\":[");
  size_t shown = 0;
  for (; shown < m.count && shown < limit; shown++) {
    const message *one = &m.list[shown];
    if (d.len + 2 * strlen(one->topic) + 100 > DATA_MAX || t.len + strlen(one->topic) + 200 > TEXT_MAX) break;
    kit_addf(&t, "- %s%s\n", one->topic, one->retained ? "" : " (not retained)");
    kit_addf(&d, "%s{\"topic\":", shown ? "," : "");
    kit_add_quoted(&d, one->topic);
    kit_addf(&d, ",\"retained\":%s}", one->retained ? "true" : "false");
  }
  int more = shown < m.count || m.skipped;
  if (more) kit_addf(&t, "Only the first %zu are shown. Take a longer prefix.\n", shown);
  kit_addf(&d, "],\"found\":%zu,\"more\":%s}", m.count, more ? "true" : "false");
  return finish(&t, &d, 0);
}
