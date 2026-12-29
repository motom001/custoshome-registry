/*
 * The EMQX package of CustosHome: reads and steers the MQTT broker EMQX in the home network through its own HTTP API
 * (/api/v5), never through a cloud. A package cannot speak MQTT; retained messages, subscriptions, publishing and
 * listening (a trace of EMQX) all go through that API.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"). With "preview": true a write tool only
 * reads and says what it would do.
 */
#include <stdarg.h>

#include "emqx.h"

/* ---- Answers ---- */

int32_t say(const char *text) {
  kit_result(text);
  return 0;
}

int32_t finish(kit_text *t) {
  if (t->cut) {
    t->cut = 0;
    t->max = KIT_RESULT_MAX;
    kit_add(t, "\n… (shortened; ask for less)");
  }
  return say(t->data);
}

int32_t refuse(const char *format, ...) {
  char message[2000];
  va_list values;
  va_start(values, format);
  vsnprintf(message, sizeof message, format, values);
  va_end(values);
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_add(&t, "{\"text\":");
  kit_add_quoted(&t, message);
  kit_add(&t, ",\"failed\":true}");
  return say(t.data);
}

static char last_error[400]; /* what EMQX said about the last refused request */

int32_t explain(int32_t status) {
  if (status == 401)
    return refuse("EMQX does not accept the API key or its secret (401). Check them under Settings of the package.");
  if (status == 403)
    return refuse("The API key may not do this (403). Reading needs the role Viewer, changes and listening need "
                  "Administrator, as the README of the package says.");
  if (status == 404) return refuse("EMQX does not know this (404). %s", last_error);
  if (status == -2)
    return refuse("The certificate of EMQX changed. Check and trust it again under Settings of the package.");
  if (status == -100) return refuse("The answer is not from the API of EMQX. Is the address the one of the dashboard "
                                    "(port 18083)?");
  if (status < 0) return refuse("EMQX cannot be reached at the address in the settings.");
  return refuse("EMQX answered %d. %s", (int)status, last_error);
}

/* ---- JSON ---- */

const char *str(const kit_json *object, const char *key, const char *otherwise) {
  return kit_json_text(kit_json_get(object, key), otherwise);
}

double num(const kit_json *object, const char *key, double otherwise) {
  return kit_json_number(kit_json_get(object, key), otherwise);
}

int on(const kit_json *object, const char *key) { return kit_json_bool(kit_json_get(object, key), 0); }

const kit_json *items(const kit_json *list) {
  return kit_json_kind_of(list) == KIT_JSON_LIST ? kit_json_first(list) : NULL;
}

int one_of(const char *s, const char *const *words) {
  for (; *words; words++)
    if (!strcmp(s, *words)) return 1;
  return 0;
}

static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

int contains(const char *text, const char *part) {
  for (;; text++) {
    size_t i = 0;
    while (part[i] && low(text[i]) == low(part[i])) i++;
    if (!part[i]) return 1;
    if (!*text) return 0;
  }
}

const char *plural(double n, const char *one, const char *many) { return n == 1 ? one : many; }

void add_time(kit_text *t, const char *iso) {
  if (iso && strlen(iso) >= 16) kit_addf(t, "%.10s %.5s UTC", iso, iso + 11);
  else kit_add(t, "?");
}

/* ---- The API ---- */

static const char *address, *credentials;
static int address_length; /* without slashes at the end */

static void add_base64(kit_text *t, const char *s) {
  static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t n = strlen(s);
  for (size_t i = 0; i < n; i += 3) {
    unsigned v = (unsigned)(unsigned char)s[i] << 16;
    if (i + 1 < n) v |= (unsigned)(unsigned char)s[i + 1] << 8;
    if (i + 2 < n) v |= (unsigned char)s[i + 2];
    char four[4] = {digits[v >> 18], digits[v >> 12 & 63], i + 1 < n ? digits[v >> 6 & 63] : '=',
                    i + 2 < n ? digits[v & 63] : '='};
    kit_add_bytes(t, four, 4);
  }
}

void add_escaped(kit_text *t, const char *part) {
  for (; *part; part++) {
    char c = *part;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("-_.~", c))
      kit_add_bytes(t, &c, 1);
    else kit_addf(t, "%%%02X", (unsigned)(unsigned char)c);
  }
}

kit_json *api(const char *method, const char *path, const char *body, int32_t *status) {
  kit_text url = kit_text_new(SIZE_MAX), request = kit_text_new(SIZE_MAX);
  kit_addf(&url, "%.*s/api/v5%s", address_length, address, path);
  kit_add(&request, "{\"url\":");
  kit_add_quoted(&request, url.data);
  kit_addf(&request, ",\"method\":\"%s\",\"headers\":{\"Accept\":\"application/json\",\"Authorization\":", method);
  kit_add_quoted(&request, credentials);
  if (body) kit_add(&request, ",\"Content-Type\":\"application/json\"");
  kit_add(&request, "}}");
  *status = basis_net(request.data, request.len, body, body ? strlen(body) : 0);
  kit_text_free(&url);
  kit_text_free(&request);
  last_error[0] = 0;
  if (*status < 0) return NULL;
  kit_json *answer = *status == 204 ? NULL : kit_answer_json();
  if (*status >= 200 && *status < 300) {
    if (!answer && *status != 204) *status = -100;
    return answer;
  }
  const char *message = str(answer, "message", "");
  /* Some answers wrap the reason in JSON of their own. */
  kit_json *inner = *message == '{' ? kit_json_read(message, strlen(message)) : NULL;
  snprintf(last_error, sizeof last_error, "%s", str(inner, "reason", message));
  kit_json_free(inner);
  kit_json_free(answer);
  return NULL;
}

kit_json *get(const char *path, int32_t *status) { return api("GET", path, NULL, status); }

int32_t pages(const char *path, each_fn each, void *context) {
  for (int page = 1; page <= 50; page++) {
    kit_text p = kit_text_new(SIZE_MAX);
    kit_addf(&p, "%s%climit=1000&page=%d", path, strchr(path, '?') ? '&' : '?', page);
    int32_t status;
    kit_json *answer = get(p.data, &status);
    kit_text_free(&p);
    if (!answer) return status;
    const kit_json *data = kit_json_get(answer, "data"), *meta = kit_json_get(answer, "meta");
    for (const kit_json *e = items(data); e; e = kit_json_next(e))
      if (!each(e, context)) {
        kit_json_free(answer);
        return 0;
      }
    /* `hasnext` is missing in some lists; then a full page means there may be more. */
    int more = kit_json_bool(kit_json_get(meta, "hasnext"), kit_json_count(data) >= 1000);
    kit_json_free(answer);
    if (!more) break;
  }
  return 0;
}

/* ---- ABI ---- */

/* The package reacts to no event of the app. */
KIT_EVENT(json, len) {
  (void)json;
  (void)len;
  return 0;
}

KIT_ACTION(json, len) {
  const kit_json *call = kit_json_read(json, len);
  if (!call) return kit_fail(1, "The call is not JSON.");
  if (strcmp(str(call, "action", ""), "tool")) return kit_fail(1, "Unknown action.");
  const kit_json *settings = kit_json_get(call, "settings");
  const char *key = str(settings, "api_key", ""), *secret = str(settings, "secret_key", "");
  address = str(settings, "address", "");
  if (strncmp(address, "http://", 7) && strncmp(address, "https://", 8))
    return refuse("The address of EMQX is missing in the settings of the package.");
  if (!*key || !*secret) return refuse("API key and secret key of EMQX are missing in the settings of the package.");
  address_length = (int)strlen(address);
  while (address_length && address[address_length - 1] == '/') address_length--;
  kit_text pair = kit_text_new(SIZE_MAX), header = kit_text_new(SIZE_MAX);
  kit_addf(&pair, "%s:%s", key, secret);
  kit_add(&header, "Basic ");
  add_base64(&header, pair.data);
  credentials = header.data;

  const char *tool = str(call, "tool", "");
  const kit_json *in = kit_json_get(call, "input");
  int known = 1;
  int32_t code = read_tool(tool, in, &known);
  if (!known) {
    known = 1;
    code = write_tool(tool, in, on(call, "preview"), &known);
  }
  return known ? code : kit_fail(1, "Unknown tool.");
}
