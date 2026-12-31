/* Payloads: what devices sent, shown as one line, with secrets masked. */
#include "emqx.h"

char *decode(const char *s, size_t *len) {
  size_t n = strlen(s), k = 0;
  char *out = malloc(n / 4 * 3 + 4);
  if (!out) return NULL;
  unsigned v = 0;
  int bits = 0;
  for (; *s && *s != '='; s++) {
    int d = *s >= 'A' && *s <= 'Z'   ? *s - 'A'
            : *s >= 'a' && *s <= 'z' ? *s - 'a' + 26
            : *s >= '0' && *s <= '9' ? *s - '0' + 52
            : *s == '+'              ? 62
            : *s == '/'              ? 63
                                     : -1;
    if (d < 0) {
      free(out);
      return NULL;
    }
    v = v << 6 | (unsigned)d;
    if ((bits += 6) >= 8) out[k++] = (char)(v >> (bits -= 8) & 255);
  }
  out[k] = 0;
  *len = k;
  return out;
}

static const char *const SECRETS[] = {"password",   "passwd",     "passphrase",    "secret",     "token",
                                      "api_key",    "apikey",     "psk",           "networkkey", "network_key",
                                      "privatekey", "private_key", "authorization", "credential", "pin_code",
                                      "pincode",    NULL};

static int same(const char *a, const char *b) { return strlen(a) == strlen(b) && contains(a, b); }

/* Whether a name ends with "key" or "keys" (networkKeys, s0_legacy_key); a public key is no secret. */
static int key_name(const char *name) {
  size_t n = strlen(name);
  if (n && (name[n - 1] == 's' || name[n - 1] == 'S')) n--;
  if (n < 3 || (name[n - 3] | 32) != 'k' || (name[n - 2] | 32) != 'e' || (name[n - 1] | 32) != 'y') return 0;
  return !contains(name, "publickey") && !contains(name, "public_key");
}

/* Words that name a secret anywhere in a text. */
static int names_secret(const char *text) {
  for (const char *const *s = SECRETS; *s; s++)
    if (contains(text, *s)) return 1;
  return 0;
}

static int secret_name(const char *name) {
  return names_secret(name) || key_name(name) || same(name, "pin") || same(name, "pwd") || same(name, "auth") ||
         same(name, "dsk");
}

static void add_masked(kit_text *t, const kit_json *j) {
  kit_json_kind kind = kit_json_kind_of(j);
  if (kind != KIT_JSON_OBJECT && kind != KIT_JSON_LIST) {
    kit_add_json(t, j);
    return;
  }
  int object = kind == KIT_JSON_OBJECT, first = 1;
  kit_add(t, object ? "{" : "[");
  for (const kit_json *e = kit_json_first(j); e; e = kit_json_next(e), first = 0) {
    if (!first) kit_add(t, ",");
    if (object) {
      const char *key = kit_json_key(e);
      kit_json_kind k = kit_json_kind_of(e);
      kit_add_quoted(t, key);
      kit_add(t, ":");
      /* "code" as a text is the code of an alarm panel or a lock; as a number it is an error code. */
      int hide = k == KIT_JSON_TEXT      ? secret_name(key) || !strcmp(key, "code")
                 : k == KIT_JSON_NUMBER || k == KIT_JSON_LIST ? secret_name(key)
                 /* The network keys of Z-Wave stand in an object of their own; hide all of it. */
                 : k == KIT_JSON_OBJECT && key_name(key);
      if (hide) {
        kit_add(t, "\"(hidden)\"");
        continue;
      }
    }
    add_masked(t, e);
  }
  kit_add(t, object ? "}" : "]");
}

/* Text a person can read: UTF-8 without control characters other than white space. */
static int readable(const char *s, size_t len) {
  const unsigned char *p = (const unsigned char *)s, *end = p + len;
  while (p < end) {
    int more = *p < 0x80 ? 0 : *p >= 0xC2 && *p < 0xE0 ? 1 : *p >= 0xE0 && *p < 0xF0 ? 2 : *p >= 0xF0 && *p < 0xF5 ? 3 : -1;
    if (more < 0 || (*p < 32 && *p != '\n' && *p != '\r' && *p != '\t') || *p == 127) return 0;
    for (p++; more; more--, p++)
      if (p >= end || (*p & 0xC0) != 0x80) return 0;
  }
  return 1;
}

void add_payload(kit_text *t, const char *topic, const char *bytes, size_t len, size_t max) {
  if (!len) {
    kit_add(t, "(empty)");
    return;
  }
  if (!readable(bytes, len)) {
    kit_addf(t, "(%zu bytes of binary data)", len);
    return;
  }
  kit_text one = kit_text_new(max);
  kit_json *j = kit_json_read(bytes, len);
  /* A topic may name one value (zwave/driver/networkKeys): its last level then says whether it is a secret. */
  const char *level = strrchr(topic, '/');
  if (secret_name(level ? level + 1 : topic) && (kit_json_kind_of(j) != KIT_JSON_OBJECT || key_name(level ? level + 1 : topic))) {
    kit_json_free(j);
    kit_add(t, "(hidden)");
    return;
  }
  if (j) add_masked(&one, j);
  else if ((names_secret(bytes) || contains(bytes, "key\"") || contains(bytes, "keys\"")) && strpbrk(bytes, ":={")) {
    /* Not JSON, or cut by EMQX: nothing to tell the secret from the rest. */
    kit_addf(t, "(%zu bytes, not shown: it names a password or key)", len);
    return;
  } else
    for (size_t i = 0; i < len; i++) {
      size_t n = 1;
      while (i + n < len && ((unsigned char)bytes[i + n] & 0xC0) == 0x80) n++;
      if ((unsigned char)bytes[i] < 32) kit_add(&one, " ");
      else kit_add_bytes(&one, bytes + i, n);
      i += n - 1;
    }
  kit_json_free(j);
  kit_add(t, one.data);
  if (one.cut) kit_addf(t, "… (%zu bytes in all)", len);
  kit_text_free(&one);
}

kit_json *retained(const char *topic, int32_t *status) {
  kit_text path = kit_text_new(SIZE_MAX);
  kit_add(&path, "/mqtt/retainer/message/");
  add_escaped(&path, topic);
  kit_json *message = get(path.data, status);
  kit_text_free(&path);
  return message;
}

void add_retained_payload(kit_text *t, const kit_json *message, size_t max) {
  size_t len = 0;
  char *bytes = decode(str(message, "payload", ""), &len);
  if (bytes) add_payload(t, str(message, "topic", ""), bytes, len, max);
  else kit_add(t, "(not readable)");
  free(bytes);
}
