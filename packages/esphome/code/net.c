/*
 * ESPHome Device Builder (in the container since ESPHome 2026.9) has one WebSocket for everything, `/ws`, and beside
 * it `POST /api/mcp`. The package asks the WebSocket for short answers and the MCP endpoint for what takes seconds
 * (validating, listening to logs), because that comes as one answer there.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esphome.h"

char problem[1200];
char esphome_version[40], builder_version[40];

static char base[600];
static const char *user = "", *password = "";
static char token[200];

int net_open(const kit_json *settings) {
  const char *address = text_of(settings, "address", "");
  user = text_of(settings, "username", "");
  password = text_of(settings, "password", "");
  snprintf(base, sizeof base, "%s", address);
  size_t n = strlen(base);
  while (n && base[n - 1] == '/') base[--n] = 0;
  if (!strncmp(base, "http://", 7) || !strncmp(base, "https://", 8)) return 1;
  snprintf(problem, sizeof problem, "Enter the address of ESPHome under Settings of the package.");
  return 0;
}

static const kit_json *failed(const char *text) {
  snprintf(problem, sizeof problem, "%s", text);
  return NULL;
}

static const kit_json *unreachable(int32_t status) {
  if (status == -2)
    return failed("The address of ESPHome is not allowed or its certificate changed. Check it under Settings of the package.");
  if (status == -3) return failed("The answer of ESPHome is larger than CustosHome takes (10 MB).");
  return failed("ESPHome cannot be reached at the address in the settings, or it did not answer within 30 seconds.");
}

static const kit_json *sign_in_problem(void) {
  return failed(*password ? "ESPHome does not accept the user name or password. Check them under Settings of the package."
                          : "ESPHome asks for a sign-in. Enter user name and password under Settings of the package.");
}

/* "code: words" of ESPHome; the reasons it gives can quote a configuration. */
static const kit_json *refused(const char *code, const char *details) {
  if (!strcmp(code, "not_authenticated")) return sign_in_problem();
  if (!strcmp(code, "unknown_command")) return failed("This ESPHome is too old for the package: it needs 2026.12 or newer.");
  kit_text t = hide(details);
  snprintf(problem, sizeof problem, "ESPHome says: %s", *t.data ? t.data : code);
  kit_text_free(&t);
  return NULL;
}

/* One connection: sends one command and gives its answer. */
static const kit_json *ws_once(const char *command, const char *args) {
  kit_text message = kit_text_new(4 * 1048576), request = kit_text_new(2000);
  kit_add(&message, "{\"message_id\":\"1\",\"command\":");
  kit_add_quoted(&message, command);
  kit_add(&message, ",\"args\":");
  kit_add(&message, args && *args ? args : "{}");
  kit_add(&message, "}");
  if (message.cut) return failed("The text is too long.");
  kit_text url = kit_text_new(700);
  kit_addf(&url, "ws%s/ws", base + 4); /* http → ws, https → wss */
  kit_add(&request, "{\"url\":");
  kit_add_quoted(&request, url.data);
  /* Two answers: the greeting of the server and the result. */
  kit_add(&request, ",\"replies\":2,\"quiet_ms\":30000,\"max_ms\":30000,\"headers\":{");
  if (*token) {
    kit_text bearer = kit_text_new(300);
    kit_addf(&bearer, "Bearer %s", token);
    kit_add(&request, "\"Authorization\":");
    kit_add_quoted(&request, bearer.data);
  }
  kit_add(&request, "}}");
  int32_t status = basis_net_ws(request.data, request.len, message.data, message.len);
  kit_text_free(&message);
  if (status != 101) return unreachable(status);
  kit_json *answer = kit_answer_json();
  const kit_json *result = NULL;
  int found = 0;
  for (const kit_json *m = kit_json_first(kit_json_get(answer, "messages")); m; m = kit_json_next(m)) {
    const char *text = kit_json_text(m, "");
    const kit_json *j = kit_json_read(text, strlen(text));
    if (*text_of(j, "esphome_version", "")) {
      snprintf(esphome_version, sizeof esphome_version, "%s", text_of(j, "esphome_version", ""));
      snprintf(builder_version, sizeof builder_version, "%s", text_of(j, "server_version", ""));
    }
    if (strcmp(text_of(j, "message_id", ""), "1")) continue;
    if (kit_json_get(j, "error_code")) return refused(text_of(j, "error_code", ""), text_of(j, "details", ""));
    result = kit_json_get(j, "result");
    found = 1;
  }
  if (!found)
    return failed(*esphome_version ? "ESPHome did not answer within 30 seconds."
                                   : "At this address nothing answers like ESPHome Device Builder. The package needs ESPHome 2026.12 or newer.");
  static const kit_json *nothing;
  if (!nothing) nothing = kit_json_read("null", 4);
  return result ? result : nothing;
}

const kit_json *ws_call(const char *command, const char *args) {
  if (*password && !*token) {
    kit_text t = arg("username", user);
    kit_add(&t, ",\"password\":");
    kit_add_quoted(&t, password);
    kit_add(&t, "}");
    const kit_json *session = ws_once("auth/login", t.data);
    if (!session) return NULL;
    snprintf(token, sizeof token, "%s", text_of(session, "token", ""));
  }
  return ws_once(command, args);
}

void net_close(void) {
  if (*token) ws_once("auth/logout", NULL);
  token[0] = 0;
}

static void add_base64(kit_text *t, const char *s) {
  static const char set[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  const unsigned char *b = (const unsigned char *)s;
  for (size_t n = strlen(s), i = 0; i < n; i += 3) {
    unsigned v = (unsigned)b[i] << 16 | (i + 1 < n ? b[i + 1] << 8 : 0) | (i + 2 < n ? b[i + 2] : 0);
    kit_addf(t, "%c%c%c%c", set[v >> 18], set[v >> 12 & 63], i + 1 < n ? set[v >> 6 & 63] : '=', i + 2 < n ? set[v & 63] : '=');
  }
}

const kit_json *mcp_call(const char *tool, const char *args) {
  kit_text body = kit_text_new(4 * 1048576), request = kit_text_new(4000), url = kit_text_new(700);
  kit_add(&body, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":");
  kit_add_quoted(&body, tool);
  kit_addf(&body, ",\"arguments\":");
  kit_add(&body, args);
  kit_add(&body, "}}");
  if (body.cut) return failed("The text is too long.");
  kit_addf(&url, "%s/api/mcp", base);
  kit_add(&request, "{\"method\":\"POST\",\"url\":");
  kit_add_quoted(&request, url.data);
  kit_add(&request, ",\"headers\":{\"Content-Type\":\"application/json\",\"Accept\":\"application/json\"");
  if (*password) {
    kit_text both = kit_text_new(1200);
    kit_addf(&both, "%s:%s", user, password);
    kit_add(&request, ",\"Authorization\":\"Basic ");
    add_base64(&request, both.data);
    kit_add(&request, "\"");
  }
  kit_add(&request, "}}");
  int32_t status = basis_net(request.data, request.len, body.data, body.len);
  kit_text_free(&body);
  if (status < 0) return unreachable(status);
  if (status == 401) return sign_in_problem();
  if (status == 429) return failed("ESPHome had too many failed sign-ins and waits 5 minutes before it accepts another one.");
  if (status == 404 || status == 405) return failed("This ESPHome is too old for the package: it needs 2026.12 or newer.");
  kit_json *answer = kit_answer_json();
  if (status != 200 || !answer) {
    snprintf(problem, sizeof problem, "ESPHome answered with HTTP %d.", (int)status);
    return NULL;
  }
  const kit_json *error = kit_json_get(answer, "error"), *result = kit_json_get(answer, "result");
  if (error) return refused("", text_of(error, "message", "an error without a reason"));
  const char *text = text_of(kit_json_first(kit_json_get(result, "content")), "text", "");
  if (bool_of(result, "isError", 0)) {
    const char *words = strstr(text, ": ");
    return refused("", words ? words + 2 : text);
  }
  const kit_json *j = kit_json_read(text, strlen(text));
  return j ? j : failed("ESPHome gave an answer the package does not understand.");
}
