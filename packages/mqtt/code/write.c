/* Writing: one message or several, and what became of each. */
#include "mqtt.h"

#define MESSAGES_MAX 100
/* All payloads of a call together. */
#define BYTES_MAX 1000000
/* Messages on their way without an answer. */
#define WINDOW 20
#define ANSWER_MS 10000

typedef enum { WAITING, ON_ITS_WAY, HALFWAY, CONFIRMED, SENT, REFUSED, UNKNOWN } state;

typedef struct {
  const char *topic, *content;
  size_t len;
  int qos, retain, nobody; /* nobody: the broker says that no one listens */
  state state;
  char why[200];
} outgoing;

static outgoing *out;
static size_t count;

static void refuse(outgoing *m, const char *why) {
  m->state = REFUSED;
  snprintf(m->why, sizeof m->why, "%s", why);
}

/* What this connection may not do, before anything is sent. The number of messages with a problem. */
static size_t check(void) {
  size_t bad = 0, bytes = 0;
  for (size_t i = 0; i < count; i++) {
    outgoing *m = &out[i];
    const char *problem = topic_problem(m->topic, 0);
    char why[200];
    if (problem) {
      snprintf(why, sizeof why, "the topic %s", problem);
      refuse(m, why);
    } else if (!allowed(set.write, m->topic)) refuse(m, "this connection may not write to this topic");
    bytes += m->len;
    bad += m->state == REFUSED;
  }
  if (!bad && bytes > BYTES_MAX) {
    refuse(&out[count - 1], "all messages together are larger than 1 MB");
    bad = 1;
  }
  return bad;
}

/* One connection: sends what waits and takes the answers. 1 when nothing is open any more, 0 when it broke. */
static int deliver(void) {
  if (!broker_open()) return 0;
  size_t window = broker.receive_max < WINDOW ? (size_t)broker.receive_max : WINDOW, open = 0, next = 0;
  int pinged = 0;
  double last = now_ms();
  for (;;) {
    for (; next < count && open < window; next++) {
      outgoing *m = &out[next];
      if (m->state != WAITING) continue;
      if (m->retain && !broker.retain) refuse(m, reason_text(0x9A));
      else if (m->qos > broker.max_qos) refuse(m, reason_text(0x9B));
      else if (broker.max_packet > 0 && (double)publish_size(m->topic, m->len, m->qos) > broker.max_packet)
        refuse(m, reason_text(0x95));
      else {
        m->state = ON_ITS_WAY;
        if (!broker_publish(m->topic, m->content, m->len, m->qos, m->retain, (unsigned)next + 1)) return 0;
        if (m->qos) open++;
      }
    }
    if (next >= count && !open && !pinged) {
      /* MQTT confirms nothing at QoS 0; an answer to this shows at least that the broker has read everything. */
      if (!broker_ping()) return 0;
      pinged = 1;
      last = now_ms();
    }
    packet p;
    double left = last + ANSWER_MS - now_ms();
    int got = broker_next(&p, left > 0 ? (int)left : 0);
    if (got < 0) return 0;
    if (!got) {
      snprintf(broker.reason, sizeof broker.reason, "the broker did not answer in time");
      return 0;
    }
    if (p.type == PINGRESP && pinged) {
      for (size_t i = 0; i < count; i++)
        if (out[i].state == ON_ITS_WAY) out[i].state = SENT;
      broker_close();
      return 1;
    }
    if (p.type != PUBACK && p.type != PUBREC && p.type != PUBCOMP) continue;
    int code;
    unsigned id = ack_of(&p, &code);
    if (!id || id > count || !out[id - 1].qos) continue;
    outgoing *m = &out[id - 1];
    if (m->state != ON_ITS_WAY && m->state != HALFWAY) continue;
    last = now_ms();
    if (code >= 0x80) refuse(m, reason_text(code));
    else if (p.type == PUBREC) {
      if (code == 0x10) m->nobody = 1;
      m->state = HALFWAY;
      if (!broker_release(id)) return 0;
      continue;
    } else {
      if (code == 0x10) m->nobody = 1;
      m->state = CONFIRMED;
    }
    open--;
  }
}

static void send_all(void) {
  for (int round = 0; round < 2; round++) {
    if (deliver()) return;
    int left = 0;
    for (size_t i = 0; i < count; i++) {
      outgoing *m = &out[i];
      /* QoS 1 may arrive twice, so it is sent again; the others may not, and nobody knows whether they arrived. */
      if (m->state == ON_ITS_WAY && m->qos == 1) m->state = WAITING;
      else if (m->state == ON_ITS_WAY || m->state == HALFWAY) {
        m->state = UNKNOWN;
        snprintf(m->why, sizeof m->why, "%s", broker.reason);
      }
      left += m->state == WAITING;
    }
    if (!left || broker.refused) return;
  }
}

static const char *word(const outgoing *m) {
  switch (m->state) {
    case CONFIRMED: return "confirmed";
    case SENT: return "sent";
    case REFUSED: return "refused";
    case UNKNOWN: return "unknown";
    default: return "not_sent";
  }
}

static void add_what(kit_text *t, const outgoing *m, size_t max) {
  if (m->retain && !m->len) {
    kit_addf(t, "- %s: deletes the retained message\n", m->topic);
    return;
  }
  kit_addf(t, "- %s (QoS %d%s): ", m->topic, m->qos, m->retain ? ", retained" : "");
  payload p = payload_of(m->topic, m->content, m->len);
  add_payload(t, &p, max);
  free(p.text);
  kit_add(t, "\n");
}

static int32_t report(const char *head, int failed) {
  kit_text t = kit_text_new(TEXT_MAX), d = kit_text_new(DATA_MAX);
  kit_add(&t, head);
  kit_add(&d, "{\"results\":[");
  for (size_t i = 0; i < count; i++) {
    const outgoing *m = &out[i];
    const char *w = word(m), *why = *m->why ? m->why : m->state == WAITING ? "nothing was sent" : "";
    int ok = m->state == CONFIRMED || m->state == SENT;
    kit_addf(&t, "- %.300s: %s%s%s%s\n", m->topic,
             m->state == SENT        ? "sent, without confirmation (QoS 0)"
             : !strcmp(w, "not_sent") ? "not sent"
                                      : w, *m->why ? ", " : "", m->why,
             m->nobody && !m->retain ? ", but nobody listens there right now" : "");
    kit_addf(&d, "%s{\"topic\":", i ? "," : "");
    /* With many very long topics the data would not fit; the results are in the order of the input. */
    kit_text topic = kit_text_new(160);
    kit_add_quoted(&topic, m->topic);
    kit_add(&d, topic.cut ? "null" : topic.data);
    kit_text_free(&topic);
    kit_addf(&d, ",\"ok\":%s,\"status\":\"%s\"", ok ? "true" : "false", w);
    if (!ok) {
      kit_add(&d, ",\"error\":");
      kit_text error = kit_text_new(140); /* shorter than its room, so that quotes fit, too */
      kit_addf(&error, "%.130s", why);
      kit_add_quoted(&d, error.data);
      kit_text_free(&error);
    }
    kit_add(&d, "}");
  }
  kit_add(&d, "]}");
  return finish(&t, &d, failed);
}

static int take(const kit_json *in, outgoing *m) {
  m->topic = kit_text_of(in, "topic", "");
  m->content = kit_text_of(in, "payload", "");
  m->len = strlen(m->content);
  m->qos = (int)kit_number_of(in, "qos", 1);
  m->retain = kit_bool_of(in, "retain", 0);
  return m->qos >= 0 && m->qos <= 2;
}

int32_t publish_tool(const kit_json *in, int preview) {
  const kit_json *list = kit_json_get(in, "messages");
  count = kit_json_kind_of(list) == KIT_JSON_LIST ? kit_json_count(list) : 0;
  if (!count || count > MESSAGES_MAX) return kit_result_failed("One call takes 1 to %d messages.", MESSAGES_MAX);
  out = calloc(count, sizeof *out);
  if (!out) return kit_fail(1, "out of memory");
  size_t i = 0;
  int good = 1;
  for (const kit_json *e = kit_json_first(list); e; e = kit_json_next(e)) good &= take(e, &out[i++]);
  if (!good) return kit_result_failed("QoS is 0, 1 or 2.");

  size_t bad = check();
  if (bad) {
    kit_text head = kit_text_new(4000);
    kit_add(&head, "Nothing was sent. This connection may write: ");
    add_entries(&head, set.write);
    kit_add(&head, ". An admin sets the topics in the settings of the connection.\n");
    return report(head.data, 1);
  }
  if (preview) {
    kit_text t = kit_text_new(TEXT_MAX);
    kit_addf(&t, "Sends %zu message%s to the MQTT broker at %s:\n", count, count == 1 ? "" : "s", set.host);
    for (i = 0; i < count; i++) add_what(&t, &out[i], count == 1 ? 4000 : SHORT);
    return finish(&t, NULL, 0);
  }

  send_all();
  size_t done = 0, waiting = 0;
  for (i = 0; i < count; i++) {
    done += out[i].state == CONFIRMED || out[i].state == SENT;
    waiting += out[i].state == WAITING;
    if (out[i].state == WAITING) snprintf(out[i].why, sizeof out[i].why, "%s", broker.reason);
  }
  kit_text head = kit_text_new(1000);
  if (waiting == count) kit_addf(&head, "Nothing was sent to the MQTT broker at %s: %s.\n", set.host, broker.reason);
  else if (done == count)
    kit_addf(&head, "%s by the MQTT broker at %s:\n", count == 1 ? "Taken" : "All taken", set.host);
  else kit_addf(&head, "Only %zu of %zu messages were taken by the MQTT broker at %s:\n", done, count, set.host);
  return report(head.data, done < count);
}
