/*
 * Configurations of ESPHome often hold passwords and keys in plain text. They must not reach the assistant, so every
 * text of ESPHome passes through here. Rather one value too many than one too few: a hidden value only cannot be read,
 * everything around it can still be changed.
 */
#include <ctype.h>
#include <string.h>

#include "esphome.h"

/* Substitutions that stand where a password goes (`password: ${wifi_code}`): their own lines are secrets too. */
static char names[64][64];
static int name_count;

static void remember(const char *s, size_t n) {
  if (n >= sizeof names[0]) return;
  for (int i = 0; i < name_count; i++)
    if (strlen(names[i]) == n && !strncmp(names[i], s, n)) return;
  if (name_count == (int)(sizeof names / sizeof names[0])) return;
  memcpy(names[name_count], s, n);
  names[name_count++][n] = 0;
}

static int word(char c) { return isalnum((unsigned char)c) || c == '_' || c == '-'; }

/* 2: always a secret, 1: only when the value is long enough to be a key, 0: none. */
static int secret_key(const char *s, size_t n) {
  static const char *const parts[] = {"password", "passwd",      "passphrase", "psk",    "secret",     "token",
                                      "bindkey",  "private_key", "api_key",    "apikey", "credential", "authorization"};
  static const char *const ends[] = {"_key", "-key", "_pass", "_pwd", "_pw", "-pw"};
  char low[80];
  if (!n || n >= sizeof low) return 0;
  for (int i = 0; i < name_count; i++)
    if (strlen(names[i]) == n && !strncmp(names[i], s, n)) return 2;
  for (size_t i = 0; i < n; i++) low[i] = (char)tolower((unsigned char)s[i]);
  low[n] = 0;
  for (size_t i = 0; i < sizeof parts / sizeof *parts; i++)
    if (strstr(low, parts[i])) return 2;
  if (!strcmp(low, "pass") || !strcmp(low, "pwd") || !strcmp(low, "pw") || !strcmp(low, "tlv")) return 2;
  if (!strcmp(low, "key")) return 1;
  for (size_t i = 0; i < sizeof ends / sizeof *ends; i++) {
    size_t e = strlen(ends[i]);
    if (n > e && !strcmp(low + n - e, ends[i])) return 1;
  }
  return 0;
}

/* A value that only points to the secret: a substitution, nothing, or what is hidden already. */
static int harmless(const char *s, size_t n) {
  if (!n || (n == strlen(HIDDEN) && !strncmp(s, HIDDEN, n)) || (n == 9 && !strncmp(s, "<removed>", 9))) return 1;
  if (*s != '$') return 0;
  size_t i = 1, braces = n > 2 && s[1] == '{';
  if (braces) i = 2, n--;
  if (braces && s[n] != '}') return 0;
  if (i >= n) return 0;
  for (size_t k = i; k < n; k++)
    if (!isalnum((unsigned char)s[k]) && s[k] != '_') return 0;
  remember(s + i, n - i);
  return 1;
}

/* The end of a quoted text that starts after its quote; NULL when it goes on in the next line. */
static const char *quote_end(const char *p, const char *end, char quote) {
  for (; p < end; p++) {
    if (quote == '"' && *p == '\\' && p + 1 < end) p++;
    else if (*p == quote && quote == '\'' && p + 1 < end && p[1] == '\'') p++;
    else if (*p == quote) return p;
  }
  return NULL;
}

/* How long the run of base64 at `p` is when it looks like a key (32 bytes and more), else 0. */
static size_t long_key(const char *p, const char *end) {
  size_t n = 0;
  int upper = 0, lower = 0, digit = 0;
  for (; p + n < end && (isalnum((unsigned char)p[n]) || strchr("+/=", p[n])); n++) {
    upper |= isupper((unsigned char)p[n]) != 0;
    lower |= islower((unsigned char)p[n]) != 0;
    digit |= isdigit((unsigned char)p[n]) != 0;
  }
  return n >= 40 && upper && lower && digit ? n : 0;
}

typedef struct {
  long block; /* lines indented deeper than this belong to a secret; -1: none */
  int soft;   /* …unless they start an entry of their own */
  char quote; /* a quoted secret goes on */
} state;

/* The value after `key:` at `p`: writes what may be seen and gives where to go on. */
static const char *value(kit_text *t, state *s, const char *p, const char *end, long column, int flow, int kind) {
  while (p < end && (*p == ' ' || *p == '\t')) kit_add_bytes(t, p++, 1);
  if (p < end && *p == '&') /* an anchor */
    while (p < end && *p != ' ') kit_add_bytes(t, p++, 1);
  while (p < end && *p == ' ') kit_add_bytes(t, p++, 1);
  if (p >= end || *p == '#') {
    s->block = column;
    s->soft = 1;
    return p;
  }
  if (*p == '*' || *p == '{' || *p == '[') return p;
  if (*p == '!' && strncmp(p, "!lambda", 7)) { /* !secret, !env_var, !include: a name, not the value */
    while (p < end && *p != ' ') kit_add_bytes(t, p++, 1);
    while (p < end && *p == ' ') kit_add_bytes(t, p++, 1);
    while (p < end && *p != ' ' && *p != ',' && *p != '}') kit_add_bytes(t, p++, 1);
    return p;
  }
  if (*p == '|' || *p == '>' || *p == '!') {
    kit_add(t, *p == '!' ? HIDDEN : "|");
    s->block = column;
    s->soft = 0;
    return end;
  }
  if (*p == '"' || *p == '\'') {
    const char *stop = quote_end(p + 1, end, *p);
    size_t n = stop ? (size_t)(stop - p - 1) : 0;
    if (stop && (harmless(p + 1, n) || (kind == 1 && n < 8))) {
      kit_add_bytes(t, p, n + 2);
      return stop + 1;
    }
    kit_add(t, HIDDEN);
    if (stop) return stop + 1;
    s->quote = *p;
    return end;
  }
  const char *stop = p;
  while (stop < end && !(*stop == '#' && stop[-1] == ' ') && !(flow && (*stop == ',' || *stop == '}'))) stop++;
  while (stop > p && isspace((unsigned char)stop[-1])) stop--;
  size_t n = (size_t)(stop - p);
  if (harmless(p, n) || (kind == 1 && n < 8)) kit_add_bytes(t, p, n);
  else {
    kit_add(t, HIDDEN);
    s->block = column;
    s->soft = 1;
  }
  return stop;
}

static void hide_line(kit_text *t, state *s, const char *line, const char *end) {
  const char *p = line, *mark;
  if (s->quote) {
    mark = quote_end(p, end, s->quote);
    kit_add(t, HIDDEN);
    if (!mark) return;
    s->quote = 0;
    p = mark + 1;
  }
  const char *first = p;
  while (first < end && (*first == ' ' || *first == '\t')) first++;
  if (s->block >= 0 && first < end) {
    int entry = 0;
    if (s->soft) {
      if (*first == '#' || (*first == '-' && first + 1 < end && first[1] == ' ')) entry = 1;
      for (const char *q = first; q < end && !entry; q++) entry = *q == ':' && (q + 1 == end || q[1] == ' ');
    }
    if (first - line > s->block && !entry) {
      kit_add_bytes(t, line, (size_t)(first - line));
      kit_add(t, HIDDEN);
      return;
    }
    s->block = -1;
  }
  int flow = 0;
  while (p < end) {
    size_t run;
    if (*p == '{') flow++;
    if (*p == '}' && flow) flow--;
    if (!strncmp(p, "://", 3)) { /* user:password@host */
      const char *q = p + 3, *at = NULL;
      for (; q < end && !strchr("/ \"'?#", *q); q++)
        if (*q == '@') at = q;
      kit_add(t, "://");
      p += 3;
      if (at) {
        kit_add(t, HIDDEN);
        p = at;
      }
      continue;
    }
    if (p == line || !word(p[-1])) {
      if ((run = long_key(p, end))) {
        kit_add(t, HIDDEN);
        p += run;
        continue;
      }
      const char *q = p;
      while (q < end && word(*q)) q++;
      if (q > p) {
        size_t n = (size_t)(q - p);
        long column = (long)(p - line);
        if (((n == 6 && !strncmp(p, "Bearer", 6)) || (n == 5 && !strncmp(p, "Basic", 5))) && q < end && *q == ' ') {
          const char *stop = q + 1;
          while (stop < end && !strchr(" \"',", *stop)) stop++;
          if (stop - q > 8) {
            kit_add_bytes(t, p, n + 1);
            kit_add(t, HIDDEN);
            p = stop;
            continue;
          }
        }
        int kind = secret_key(p, n);
        kit_add_bytes(t, p, n);
        p = q;
        if (!kind) continue;
        const char *after = q;
        if (after < end && (*after == '"' || *after == '\'')) after++;
        while (after < end && *after == ' ') after++;
        if (after < end && *after == ':' && (after + 1 == end || after[1] == ' ' || after[1] == '\t' || after > q)) {
          kit_add_bytes(t, q, (size_t)(after + 1 - q));
          p = value(t, s, after + 1, end, column, flow, kind);
        } else if (q < end && *q == '=') { /* ?token=… in an address */
          const char *stop = ++q;
          if (stop < end && (*stop == '"' || *stop == '\'')) stop++;
          while (stop < end && !strchr("& \"',;", *stop)) stop++;
          kit_add(t, "=");
          if (stop > q) kit_add(t, HIDDEN);
          p = stop;
        }
        continue;
      }
    }
    kit_add_bytes(t, p++, 1);
  }
}

static kit_text pass(const char *text) {
  kit_text t = kit_text_new(8 * 1048576);
  state s = {-1, 0, 0};
  while (*text) {
    const char *end = strchr(text, '\n');
    const char *stop = end ? end : text + strlen(text);
    hide_line(&t, &s, text, stop);
    if (!end) break;
    kit_add(&t, "\n");
    text = end + 1;
  }
  return t;
}

kit_text hide(const char *text) {
  int before;
  kit_text t = pass(text);
  do { /* again while new names turn up: the line of a name may stand before its use */
    before = name_count;
    kit_text_free(&t);
    t = pass(text);
  } while (name_count > before);
  return t;
}
