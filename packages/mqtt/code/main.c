/*
 * The MQTT package of CustosHome: reads and sends messages of any MQTT broker, and only on the topics the settings of
 * the connection allow. Every call opens its own connection and closes it again (docs of `net_open` in ABI.md of
 * @basis-app/packages), so there is nothing to restore after the broker was away.
 */
#include <unistd.h>

#include "mqtt.h"

settings set;

int32_t finish(kit_text *text, kit_text *data, int failed) {
  kit_end_cut(text, "\n… (shortened)");
  kit_text answer = kit_text_new(KIT_RESULT_MAX);
  kit_add(&answer, "{\"text\":");
  kit_add_quoted(&answer, text->data);
  if (data && data->len && !data->cut) {
    kit_add(&answer, ",\"data\":");
    kit_add(&answer, data->data);
  }
  kit_add(&answer, failed ? ",\"failed\":true}" : "}");
  if (answer.cut) kit_fail(1, "the answer is too long");
  else kit_result(answer.data);
  int cut = answer.cut;
  kit_text_free(&answer);
  kit_text_free(text);
  if (data) kit_text_free(data);
  return cut;
}

/* Reads http://host:port or https://host:port (TLS) into `set`; NULL, or what is wrong. */
static const char *read_address(const char *address) {
  if (!*address) return "The address of the broker is missing in the settings of this connection.";
  set.tls = !strncmp(address, "https://", 8);
  const char *host = strstr(address, "://");
  host = host ? host + 3 : address;
  size_t n = strcspn(host, "/?#");
  const char *colon = NULL;
  for (size_t i = 0; i < n; i++) {
    if (host[i] == ':') colon = host + i;
    if (host[i] == ']') colon = NULL;
  }
  if (!colon || host + n - colon < 2)
    return "The address in the settings needs its port, such as http://192.168.1.4:1883 or, with TLS, "
           "https://192.168.1.4:8883.";
  if (n >= sizeof set.host || (host[n] && strcmp(host + n, "/")))
    return "The address in the settings is only host and port, such as http://192.168.1.4:1883, without a path.";
  memcpy(set.host, host, n);
  set.host[n] = 0;
  return NULL;
}

int32_t status_tool(void) {
  double start = now_ms();
  int ok = broker_open();
  double took = now_ms() - start;
  kit_text t = kit_text_new(TEXT_MAX), d = kit_text_new(DATA_MAX);
  if (ok)
    kit_addf(&t, "Connected to the MQTT broker at %s with MQTT %s%s, in %.0f ms.\n", set.host,
             broker.version == 5 ? "5" : "3.1.1", set.tls ? " over TLS" : ", not encrypted", took);
  else kit_addf(&t, "No connection to the MQTT broker at %s: %s.\n", set.host, broker.reason);
  if (*set.user) kit_addf(&t, "Signed in as: %s\n", set.user);
  else kit_add(&t, "Signed in as: nobody (no user name in the settings)\n");
  kit_addf(&t, "Client id: %s\nMay read: ", set.client);
  add_entries(&t, set.read);
  kit_add(&t, "\nMay write: ");
  add_entries(&t, set.write);
  if (ok && broker.version != 5)
    kit_add(&t, "\nThis broker speaks MQTT 3.1.1 only: it confirms a message, but does not say when its own rules "
                "drop it.");
  if (ok && broker.max_qos < 2) kit_addf(&t, "\nThe broker takes QoS %d at most.", broker.max_qos);
  if (ok && !broker.retain) kit_add(&t, "\nThe broker keeps no retained messages.");
  kit_addf(&d, "{\"connected\":%s,\"broker\":", ok ? "true" : "false");
  kit_add_quoted(&d, set.host);
  kit_addf(&d, ",\"tls\":%s", set.tls ? "true" : "false");
  if (ok) kit_addf(&d, ",\"protocol\":\"%s\",\"ms\":%.0f", broker.version == 5 ? "5" : "3.1.1", took);
  else {
    kit_add(&d, ",\"reason\":");
    kit_add_quoted(&d, broker.reason);
  }
  kit_add(&d, "}");
  broker_close();
  return finish(&t, &d, !ok);
}

KIT_EVENT(json, len) {
  (void)json;
  (void)len;
  return 0;
}

KIT_ACTION(json, len) {
  kit_json *call = kit_json_read(json, len);
  const char *tool = kit_text_of(call, "tool", "");
  const kit_json *s = kit_json_get(call, "settings"), *in = kit_json_get(call, "input");
  set.user = kit_text_of(s, "username", "");
  set.password = kit_text_of(s, "password", "");
  set.read = kit_text_of(s, "read_topics", "");
  set.write = kit_text_of(s, "write_topics", "");
  const char *client = kit_text_of(s, "client_id", "");
  unsigned mark = 0;
  getentropy(&mark, sizeof mark);
  /* A broker drops the older one of two clients with the same id, so calls at the same time need their own. */
  if (*client) snprintf(set.client, sizeof set.client, "%.140s-%08x", client, mark);
  else
    snprintf(set.client, sizeof set.client, "custoshome-%.60s-%08x",
             kit_text_of(kit_json_get(call, "instance"), "id", "default"), mark);
  const char *problem = read_address(kit_text_of(s, "address", ""));
  int preview = kit_bool_of(call, "preview", 0);
  if (problem) return kit_result_failed("%s", problem);
  if (!strcmp(tool, "connection.status")) return status_tool();
  if (!strcmp(tool, "messages.read")) return read_tool(in);
  if (!strcmp(tool, "topics.list")) return topics_tool(in);
  if (!strcmp(tool, "messages.publish")) return publish_tool(in, preview);
  return kit_fail(2, "unknown tool");
}
