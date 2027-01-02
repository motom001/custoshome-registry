/* Payloads: what devices sent, with secrets masked. */
#include "mqtt.h"

static int lower(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* Ignores the case of ASCII letters. */
static int contains(const char *text, const char *part) {
  for (; *text; text++) {
    size_t i = 0;
    while (part[i] && lower(text[i]) == lower(part[i])) i++;
    if (!part[i]) return 1;
  }
  return 0;
}

static int same(const char *a, const char *b) { return strlen(a) == strlen(b) && contains(a, b); }

static const char *const SECRETS[] = {"password",   "passwd",      "passphrase",    "secret",     "token",
                                      "api_key",    "apikey",      "psk",           "networkkey", "network_key",
                                      "privatekey", "private_key", "authorization", "credential", "pin_code",
                                      "pincode",    NULL};

/* Words that name a secret anywhere in a text. */
static int names_secret(const char *text) {
  for (const char *const *s = SECRETS; *s; s++)
    if (contains(text, *s)) return 1;
  return 0;
}

/* Whether a name ends with "key" or "keys" (networkKeys, s0_legacy_key); a public key is no secret. */
static int key_name(const char *name) {
  size_t n = strlen(name);
  if (n && lower(name[n - 1]) == 's') n--;
  if (n < 3 || lower(name[n - 3]) != 'k' || lower(name[n - 2]) != 'e' || lower(name[n - 1]) != 'y') return 0;
  return !contains(name, "publickey") && !contains(name, "public_key");
}

static int secret_name(const char *name) {
  return names_secret(name) || key_name(name) || same(name, "pin") || same(name, "pwd") || same(name, "auth") ||
         same(name, "dsk");
}

/* Writes the JSON again with secrets masked; counts them. */
static int add_masked(kit_text *t, const kit_json *j) {
  kit_json_kind kind = kit_json_kind_of(j);
  if (kind != KIT_JSON_OBJECT && kind != KIT_JSON_LIST) {
    kit_add_json(t, j);
    return 0;
  }
  int object = kind == KIT_JSON_OBJECT, first = 1, hidden = 0;
  kit_add(t, object ? "{" : "[");
  for (const kit_json *e = kit_json_first(j); e; e = kit_json_next(e), first = 0) {
    if (!first) kit_add(t, ",");
    if (object) {
      const char *key = kit_json_key(e);
      kit_json_kind k = kit_json_kind_of(e);
      kit_add_quoted(t, key);
      kit_add(t, ":");
      /* "code" as a text is the code of an alarm panel or a lock; as a number it is an error code. */
      int hide = k == KIT_JSON_TEXT                           ? secret_name(key) || !strcmp(key, "code")
                 : k == KIT_JSON_NUMBER || k == KIT_JSON_LIST ? secret_name(key)
                                                              : k == KIT_JSON_OBJECT && key_name(key);
      if (hide) {
        kit_add(t, "\"(hidden)\"");
        hidden++;
        continue;
      }
    }
    hidden += add_masked(t, e);
  }
  kit_add(t, object ? "}" : "]");
  return hidden;
}

/* Text a person can read: UTF-8 without control characters other than white space. */
static int readable(const char *s, size_t len) {
  const unsigned char *p = (const unsigned char *)s, *end = p + len;
  while (p < end) {
    int more = *p < 0x80                 ? 0
               : *p >= 0xC2 && *p < 0xE0 ? 1
               : *p >= 0xE0 && *p < 0xF0 ? 2
               : *p >= 0xF0 && *p < 0xF5 ? 3
                                         : -1;
    if (more < 0 || (*p < 32 && *p != '\n' && *p != '\r' && *p != '\t') || *p == 127) return 0;
    for (p++; more; more--, p++)
      if (p >= end || (*p & 0xC0) != 0x80) return 0;
  }
  return 1;
}

payload payload_of(const char *topic, const char *bytes, size_t len) {
  payload p = {.bytes = len};
  if (!readable(bytes, len)) {
    p.note = "binary";
    return p;
  }
  char *text = strndup(bytes, len);
  kit_json *j = kit_json_read(bytes, len);
  /* A topic may name one value (zwave/driver/networkKeys): its last level then says whether it is a secret. */
  const char *slash = strrchr(topic, '/'), *level = slash ? slash + 1 : topic;
  if (!text || (len && secret_name(level) && (kit_json_kind_of(j) != KIT_JSON_OBJECT || key_name(level)))) {
    p.note = "hidden";
  } else if (j) {
    kit_text masked = kit_text_new(SIZE_MAX);
    /* Nothing hidden: the payload stays exactly as it was sent. */
    p.text = strdup(add_masked(&masked, j) ? masked.data : text);
    kit_text_free(&masked);
  } else if ((names_secret(text) || contains(text, "key\"") || contains(text, "keys\"")) && strpbrk(text, ":={")) {
    p.note = "hidden"; /* not JSON: nothing tells the secret from the rest */
  } else {
    p.text = text;
    text = NULL;
  }
  if (!p.text && !p.note) p.note = "hidden";
  free(text);
  kit_json_free(j);
  return p;
}

void add_payload(kit_text *t, const payload *p, size_t max) {
  if (!p->text) {
    kit_addf(t, "(%zu bytes, %s)", p->bytes,
             !strcmp(p->note, "binary") ? "binary data" : "hidden: a password or key");
    return;
  }
  if (!*p->text) {
    kit_add(t, "(empty)");
    return;
  }
  kit_text one = kit_text_new(max);
  for (const char *s = p->text; *s;) {
    size_t n = strcspn(s, "\r\n\t");
    /* In pieces, so that as much as fits stays. */
    while (n && !one.cut) {
      size_t k = n > 64 ? 64 : n;
      while (k < n && ((unsigned char)s[k] & 0xC0) == 0x80) k++;
      kit_add_bytes(&one, s, k);
      s += k;
      n -= k;
    }
    if (one.cut) break;
    if (*s) {
      kit_add(&one, " ");
      s++;
    }
  }
  kit_add(t, one.data);
  if (one.cut) kit_addf(t, "… (%zu bytes in all)", p->bytes);
  kit_text_free(&one);
}
