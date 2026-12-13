#include "xml.h"

#include <stdlib.h>
#include <string.h>

#define MAX_DEPTH 64

typedef struct {
  char *s;
  size_t len, cap;
} Buf;

static void put(Buf *b, const char *s, size_t n) {
  if (b->len + n + 1 > b->cap) {
    size_t cap = b->cap ? b->cap * 2 : 32;
    while (cap < b->len + n + 1) cap *= 2;
    char *x = realloc(b->s, cap);
    if (!x) return;
    b->s = x;
    b->cap = cap;
  }
  memcpy(b->s + b->len, s, n);
  b->len += n;
  b->s[b->len] = 0;
}

static void put_utf8(Buf *b, unsigned long c) {
  char o[4];
  if (c < 0x80) {
    o[0] = (char)c;
    put(b, o, 1);
  } else if (c < 0x800) {
    o[0] = (char)(0xC0 | c >> 6);
    o[1] = (char)(0x80 | (c & 63));
    put(b, o, 2);
  } else if (c < 0x10000) {
    o[0] = (char)(0xE0 | c >> 12);
    o[1] = (char)(0x80 | (c >> 6 & 63));
    o[2] = (char)(0x80 | (c & 63));
    put(b, o, 3);
  } else if (c < 0x110000) {
    o[0] = (char)(0xF0 | c >> 18);
    o[1] = (char)(0x80 | (c >> 12 & 63));
    o[2] = (char)(0x80 | (c >> 6 & 63));
    o[3] = (char)(0x80 | (c & 63));
    put(b, o, 4);
  }
}

/* Appends text with entities decoded. */
static void put_text(Buf *b, const char *s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (s[i] != '&') {
      put(b, s + i, 1);
      continue;
    }
    const char *semi = memchr(s + i, ';', n - i < 12 ? n - i : 12);
    if (!semi) {
      put(b, "&", 1);
      continue;
    }
    size_t k = (size_t)(semi - (s + i));
    const char *e = s + i + 1;
    if (k == 3 && !strncmp(e, "lt", 2)) put(b, "<", 1);
    else if (k == 3 && !strncmp(e, "gt", 2)) put(b, ">", 1);
    else if (k == 4 && !strncmp(e, "amp", 3)) put(b, "&", 1);
    else if (k == 5 && !strncmp(e, "quot", 4)) put(b, "\"", 1);
    else if (k == 5 && !strncmp(e, "apos", 4)) put(b, "'", 1);
    else if (k > 2 && e[0] == '#') {
      unsigned long c = e[1] == 'x' || e[1] == 'X' ? strtoul(e + 2, NULL, 16) : strtoul(e + 1, NULL, 10);
      put_utf8(b, c);
    } else {
      put(b, s + i, k + 1);
    }
    i += k;
  }
}

static char *copy(const char *s, size_t n) {
  char *x = malloc(n + 1);
  if (!x) return NULL;
  memcpy(x, s, n);
  x[n] = 0;
  return x;
}

static const char *find(const char *s, const char *end, const char *what) {
  size_t n = strlen(what);
  for (const char *p = s; p + n <= end; p++)
    if (!memcmp(p, what, n)) return p;
  return NULL;
}

XNode *xml_parse(const char *text, size_t len) {
  if (!text) return NULL;
  const char *p = text, *end = text + len;
  XNode *root = calloc(1, sizeof *root);
  if (!root) return NULL;
  root->name = "";
  root->attrs = "";
  XNode *stack[MAX_DEPTH + 1];
  XNode *last[MAX_DEPTH + 1];
  Buf texts[MAX_DEPTH + 1];
  memset(texts, 0, sizeof texts);
  int depth = 0;
  stack[0] = root;
  last[0] = NULL;
  int seen = 0;
  while (p < end) {
    if (*p != '<') {
      const char *lt = memchr(p, '<', (size_t)(end - p));
      if (!lt) lt = end;
      if (depth > 0) put_text(&texts[depth], p, (size_t)(lt - p));
      p = lt;
      continue;
    }
    if (end - p >= 4 && !memcmp(p, "<!--", 4)) {
      const char *q = find(p + 4, end, "-->");
      if (!q) return NULL;
      p = q + 3;
      continue;
    }
    if (end - p >= 9 && !memcmp(p, "<![CDATA[", 9)) {
      const char *q = find(p + 9, end, "]]>");
      if (!q) return NULL;
      if (depth > 0) put(&texts[depth], p + 9, (size_t)(q - p - 9));
      p = q + 3;
      continue;
    }
    if (end - p >= 2 && (p[1] == '?' || p[1] == '!')) {
      const char *q = memchr(p, '>', (size_t)(end - p));
      if (!q) return NULL;
      p = q + 1;
      continue;
    }
    const char *gt = memchr(p, '>', (size_t)(end - p));
    if (!gt) return NULL;
    if (p[1] == '/') {
      if (depth == 0) return NULL;
      XNode *n = stack[depth];
      n->text = texts[depth].s ? texts[depth].s : "";
      texts[depth] = (Buf){0};
      depth--;
      p = gt + 1;
      continue;
    }
    int closed = gt[-1] == '/';
    const char *name = p + 1;
    const char *q = name;
    while (q < gt && *q != ' ' && *q != '\t' && *q != '\n' && *q != '\r' && *q != '/') q++;
    if (q == name) return NULL;
    const char *colon = memchr(name, ':', (size_t)(q - name));
    const char *local = colon ? colon + 1 : name;
    XNode *n = calloc(1, sizeof *n);
    if (!n) return NULL;
    n->name = copy(local, (size_t)(q - local));
    n->attrs = copy(q, (size_t)((closed ? gt - 1 : gt) - q));
    n->text = "";
    XNode *parent = stack[depth];
    if (last[depth]) last[depth]->next = n;
    else parent->child = n;
    last[depth] = n;
    seen = 1;
    p = gt + 1;
    if (!closed) {
      if (depth >= MAX_DEPTH) return NULL;
      depth++;
      stack[depth] = n;
      last[depth] = NULL;
      texts[depth] = (Buf){0};
    }
  }
  if (depth != 0 || !seen) return NULL;
  return root;
}

XNode *xml_child(const XNode *node, const char *name) {
  for (XNode *c = node ? node->child : NULL; c; c = c->next)
    if (!strcmp(c->name, name)) return c;
  return NULL;
}

XNode *xml_find(const XNode *node, const char *name) {
  for (XNode *c = node ? node->child : NULL; c; c = c->next) {
    if (!strcmp(c->name, name)) return c;
    XNode *d = xml_find(c, name);
    if (d) return d;
  }
  return NULL;
}

const char *xml_text(const XNode *node, const char *name, const char *fallback) {
  XNode *c = xml_child(node, name);
  return c ? c->text : fallback;
}

int xml_attr_is(const XNode *node, const char *name, const char *value) {
  if (!node || !node->attrs) return 0;
  size_t n = strlen(name);
  for (const char *p = node->attrs; (p = strstr(p, name)); p += n) {
    if (p != node->attrs && p[-1] != ' ' && p[-1] != '\t' && p[-1] != '\n') continue;
    const char *q = p + n;
    while (*q == ' ') q++;
    if (*q != '=') continue;
    q++;
    while (*q == ' ') q++;
    char quote = *q;
    if (quote != '"' && quote != '\'') continue;
    q++;
    size_t v = strlen(value);
    return !strncmp(q, value, v) && q[v] == quote;
  }
  return 0;
}

int xml_escape(const char *s, char *out, size_t size) {
  size_t o = 0;
  for (const char *p = s ? s : ""; *p; p++) {
    const char *r = NULL;
    switch (*p) {
      case '<': r = "&lt;"; break;
      case '>': r = "&gt;"; break;
      case '&': r = "&amp;"; break;
      case '"': r = "&quot;"; break;
      case '\'': r = "&apos;"; break;
    }
    size_t n = r ? strlen(r) : 1;
    if (o + n + 1 > size) {
      if (size) out[o] = 0;
      return 0;
    }
    if (r) memcpy(out + o, r, n);
    else out[o] = *p;
    o += n;
  }
  if (size) out[o] = 0;
  return 1;
}
