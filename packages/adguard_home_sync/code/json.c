#include "json.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
  const char *s;
  size_t len, pos;
  int depth;
} Parser;

#define MAX_DEPTH 64

static void skip_ws(Parser *p) {
  while (p->pos < p->len) {
    char c = p->s[p->pos];
    if (c != ' ' && c != '\t' && c != '\n' && c != '\r') break;
    p->pos++;
  }
}

static JValue *new_value(JType type) {
  JValue *v = calloc(1, sizeof *v);
  if (v) v->type = type;
  return v;
}

static int hex4(Parser *p, unsigned *out) {
  if (p->pos + 4 > p->len) return 0;
  unsigned v = 0;
  for (int i = 0; i < 4; i++) {
    char c = p->s[p->pos++];
    v <<= 4;
    if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
    else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
    else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
    else return 0;
  }
  *out = v;
  return 1;
}

static size_t put_utf8(char *to, unsigned cp) {
  if (cp < 0x80) { to[0] = (char)cp; return 1; }
  if (cp < 0x800) { to[0] = (char)(0xC0 | (cp >> 6)); to[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
  if (cp < 0x10000) {
    to[0] = (char)(0xE0 | (cp >> 12));
    to[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    to[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
  }
  to[0] = (char)(0xF0 | (cp >> 18));
  to[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
  to[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
  to[3] = (char)(0x80 | (cp & 0x3F));
  return 4;
}

/* After the opening quote; returns the decoded string or NULL. */
static char *parse_string(Parser *p) {
  size_t start = p->pos;
  while (p->pos < p->len && p->s[p->pos] != '"') {
    if (p->s[p->pos] == '\\') p->pos++;
    p->pos++;
  }
  if (p->pos >= p->len) return NULL;
  /* Escapes never grow: \uXXXX (6 bytes) becomes at most 4, a pair (12) at most 4. */
  char *out = malloc(p->pos - start + 1);
  if (!out) return NULL;
  size_t o = 0;
  p->pos = start;
  while (p->s[p->pos] != '"') {
    char c = p->s[p->pos++];
    if (c != '\\') { out[o++] = c; continue; }
    char e = p->s[p->pos++];
    switch (e) {
      case '"': out[o++] = '"'; break;
      case '\\': out[o++] = '\\'; break;
      case '/': out[o++] = '/'; break;
      case 'b': out[o++] = '\b'; break;
      case 'f': out[o++] = '\f'; break;
      case 'n': out[o++] = '\n'; break;
      case 'r': out[o++] = '\r'; break;
      case 't': out[o++] = '\t'; break;
      case 'u': {
        unsigned cp;
        if (!hex4(p, &cp)) return NULL;
        if (cp >= 0xD800 && cp <= 0xDBFF && p->pos + 6 <= p->len && p->s[p->pos] == '\\' &&
            p->s[p->pos + 1] == 'u') {
          unsigned lo;
          p->pos += 2;
          if (!hex4(p, &lo)) return NULL;
          if (lo >= 0xDC00 && lo <= 0xDFFF) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          else cp = 0xFFFD;
        } else if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
        o += put_utf8(out + o, cp);
        break;
      }
      default: return NULL;
    }
  }
  p->pos++; /* closing quote */
  out[o] = 0;
  return out;
}

static JValue *parse_value(Parser *p);

static JValue *parse_container(Parser *p, char close, int object) {
  JValue *v = new_value(object ? J_OBJECT : J_ARRAY);
  if (!v || ++p->depth > MAX_DEPTH) return NULL;
  JValue **tail = &v->child;
  skip_ws(p);
  if (p->pos < p->len && p->s[p->pos] == close) { p->pos++; p->depth--; return v; }
  for (;;) {
    char *key = NULL;
    skip_ws(p);
    if (object) {
      if (p->pos >= p->len || p->s[p->pos] != '"') return NULL;
      p->pos++;
      key = parse_string(p);
      if (!key) return NULL;
      skip_ws(p);
      if (p->pos >= p->len || p->s[p->pos] != ':') return NULL;
      p->pos++;
    }
    JValue *item = parse_value(p);
    if (!item) return NULL;
    item->key = key;
    *tail = item;
    tail = &item->next;
    skip_ws(p);
    if (p->pos >= p->len) return NULL;
    char c = p->s[p->pos++];
    if (c == close) break;
    if (c != ',') return NULL;
  }
  p->depth--;
  return v;
}

static JValue *parse_value(Parser *p) {
  skip_ws(p);
  if (p->pos >= p->len) return NULL;
  char c = p->s[p->pos];
  if (c == '{') { p->pos++; return parse_container(p, '}', 1); }
  if (c == '[') { p->pos++; return parse_container(p, ']', 0); }
  if (c == '"') {
    p->pos++;
    JValue *v = new_value(J_STRING);
    if (!v || !(v->string = parse_string(p))) return NULL;
    return v;
  }
  if (p->len - p->pos >= 4 && !strncmp(p->s + p->pos, "null", 4)) { p->pos += 4; return new_value(J_NULL); }
  if (p->len - p->pos >= 4 && !strncmp(p->s + p->pos, "true", 4)) { p->pos += 4; return new_value(J_TRUE); }
  if (p->len - p->pos >= 5 && !strncmp(p->s + p->pos, "false", 5)) { p->pos += 5; return new_value(J_FALSE); }
  if (c == '-' || (c >= '0' && c <= '9')) {
    char buf[64];
    size_t n = 0;
    while (p->pos < p->len && n < sizeof buf - 1 && strchr("+-0123456789.eE", p->s[p->pos]))
      buf[n++] = p->s[p->pos++];
    buf[n] = 0;
    JValue *v = new_value(J_NUMBER);
    if (!v) return NULL;
    v->number = strtod(buf, NULL);
    return v;
  }
  return NULL;
}

JValue *json_parse(const char *text, size_t len) {
  Parser p = {text, len, 0, 0};
  JValue *v = parse_value(&p);
  if (!v) return NULL;
  skip_ws(&p);
  return p.pos == p.len ? v : NULL;
}

JValue *json_get(const JValue *object, const char *key) {
  if (!object || object->type != J_OBJECT) return NULL;
  for (JValue *m = object->child; m; m = m->next)
    if (m->key && !strcmp(m->key, key)) return m;
  return NULL;
}

const char *json_str(const JValue *object, const char *key, const char *fallback) {
  JValue *v = json_get(object, key);
  return v && v->type == J_STRING ? v->string : fallback;
}

double json_num(const JValue *object, const char *key, double fallback) {
  JValue *v = json_get(object, key);
  return v && v->type == J_NUMBER ? v->number : fallback;
}

int json_true(const JValue *object, const char *key) {
  JValue *v = json_get(object, key);
  return v && v->type == J_TRUE;
}
