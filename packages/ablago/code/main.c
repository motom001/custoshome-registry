/*
 * The ablago package of CustosHome: reads Ablago, the document filing of the home, through its API /api/v1 with an
 * API key of the level "read only". Ablago has no MCP server of its own, so the package turns its API into tools:
 * overview, search, one folder, open tasks, "To do", the text of a document and the folder types. Every tool is
 * kind "read" and only ever sends GET.
 *
 * Passwords stay in Ablago: the package never asks for them (no ?passwoerter=anzeigen), and leaves password
 * fields out even when Ablago only says whether one is set.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"folders.search","input":{...},"preview":false,
 *    "settings":{"address":"http://192.168.1.50:8080","api_key":"…"}}
 * and gets {"text": "…", "data": {…}} through `result`: the same content for the assistant and as data.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "compact.h"
#include "json.h"

#define IMPORT(name) __attribute__((import_module("basis"), import_name(name)))
#define EXPORT(name) __attribute__((export_name(name)))

IMPORT("net") int32_t basis_net(const char *json, int32_t len, const char *body, int32_t body_len);
IMPORT("answer_length") int32_t basis_answer_length(void);
IMPORT("answer_read") int32_t basis_answer_read(char *to, int32_t max);
IMPORT("result") int32_t basis_result(const char *text, int32_t len);
IMPORT("log") int32_t basis_log(int32_t level, const char *text, int32_t len);

/* The result may hold at most 64,000 characters: text and data share it. */
#define PART_MAX 29000
/* The longest piece of a document's text in one answer. */
#define PIECE 20000

/* ---- Text built piece by piece ---- */

typedef struct {
  char *s;
  size_t len, cap;
  size_t max; /* 0: PART_MAX */
  int cut;
} Text;

static void put(Text *t, const char *s, size_t n) {
  if (t->cut) return;
  if (t->len + n > (t->max ? t->max : PART_MAX)) {
    t->cut = 1;
    return;
  }
  if (t->len + n + 1 > t->cap) {
    size_t cap = t->cap ? t->cap * 2 : 4096;
    while (cap < t->len + n + 1) cap *= 2;
    char *s2 = realloc(t->s, cap);
    if (!s2) return;
    t->s = s2;
    t->cap = cap;
  }
  memcpy(t->s + t->len, s, n);
  t->len += n;
  t->s[t->len] = 0;
}

static void add(Text *t, const char *fmt, ...) {
  char small[512];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(small, sizeof small, fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if ((size_t)n < sizeof small) {
    put(t, small, (size_t)n);
    return;
  }
  char *big = malloc((size_t)n + 1);
  if (!big) return;
  va_start(ap, fmt);
  vsnprintf(big, (size_t)n + 1, fmt, ap);
  va_end(ap);
  put(t, big, (size_t)n);
}

/* A JSON string, escaped. */
static void jstr(Text *t, const char *s) {
  put(t, "\"", 1);
  for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
    if (*p == '"' || *p == '\\') {
      char e[2] = {'\\', (char)*p};
      put(t, e, 2);
    } else if (*p == '\n') {
      put(t, "\\n", 2);
    } else if (*p == '\t') {
      put(t, "\\t", 2);
    } else if (*p == '\r') {
      put(t, "\\r", 2);
    } else if (*p == '\f') {
      put(t, "\\f", 2);
    } else if (*p < 0x20) {
      add(t, "\\u%04x", *p);
    } else {
      put(t, (const char *)p, 1);
    }
  }
  put(t, "\"", 1);
}

/* At most max bytes of s, never inside a UTF-8 character. */
static size_t utf8_cut(const char *s, size_t max) {
  size_t n = strlen(s);
  if (n <= max) return n;
  while (max > 0 && ((unsigned char)s[max] & 0xC0) == 0x80) max--;
  return max;
}

/* Text on one line, at most max bytes: line breaks and runs of spaces become one space, the marks of a hit «». */
static void line(Text *t, const char *s, size_t max) {
  Text o = {.max = max + 16};
  int space = 0;
  for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p && !o.cut; p++) {
    if (*p <= ' ' || *p == 0x7f) {
      if (*p == 0x02) put(&o, "\xc2\xab", 2);
      else if (*p == 0x03) put(&o, "\xc2\xbb", 2);
      else {
        if (!space && o.len) put(&o, " ", 1);
        space = 1;
        continue;
      }
    } else {
      put(&o, (const char *)p, 1);
    }
    space = 0;
  }
  if (!o.s) return;
  int longer = o.cut || o.len > max;
  size_t n = utf8_cut(o.s, max);
  while (n && o.s[n - 1] == ' ') n--;
  put(t, o.s, n);
  if (longer) put(t, "\xe2\x80\xa6", 3);
}

/* Sends {"text": text, "data": data}. failed: the tool could not do its job, the text says why
 * ("failed": true, ABI of @basis-app/packages). */
static int32_t send_answer(Text *text, Text *data, int failed) {
  if (text->cut) {
    static const char more[] = "\n… (shortened: search more narrowly or ask for fewer)";
    text->cut = 0;
    text->max = PART_MAX + sizeof more;
    put(text, more, sizeof more - 1);
  }
  Text escaped = {.max = 2 * PART_MAX};
  jstr(&escaped, text->s ? text->s : "");
  if (escaped.cut || !escaped.s) return 1;
  int whole = data->s && !data->cut;
  size_t need = escaped.len + (whole ? data->len : 4) + 48;
  char *s = malloc(need);
  if (!s) return 1;
  int n = snprintf(s, need, "{\"text\":%s,\"data\":%s%s}", escaped.s, whole ? data->s : "null",
                   failed ? ",\"failed\":true" : "");
  basis_result(s, n);
  return 0;
}

static int32_t answer(Text *text, Text *data) { return send_answer(text, data, 0); }

/* Why the tool could not do its job, marked as failed. */
static int32_t say(const char *message) {
  Text t = {0}, d = {0};
  add(&t, "%s", message);
  put(&d, "null", 4);
  return send_answer(&t, &d, 1);
}

static int32_t fail(const char *message) {
  basis_log(2, message, (int32_t)strlen(message));
  return 1;
}

/* ---- The API of Ablago ---- */

static const char *address;
static const char *api_key;

/* GET <address>/api/v1<path> with the API key; the parsed answer, or NULL with *status set. */
static JValue *get(const char *path, int32_t *status) {
  Text request = {0}, url = {0}, bearer = {0};
  add(&url, "%s/api/v1%s", address, path);
  add(&bearer, "Bearer %s", api_key);
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"method\":\"GET\",\"headers\":{\"Accept\":\"application/json\",\"Authorization\":");
  jstr(&request, bearer.s);
  add(&request, "}}");
  *status = basis_net(request.s, (int32_t)request.len, NULL, 0);
  if (*status != 200) return NULL;
  int32_t len = basis_answer_length();
  char *body = malloc((size_t)len + 1);
  if (!body) return NULL;
  size_t got = (size_t)basis_answer_read(body, len);
  body[got] = 0;
  JValue *v = json_parse(body, got);
  if (!v) *status = 0;
  return v;
}

static int32_t explain(int32_t status) {
  if (status == 401)
    return say("Ablago does not accept the API key (401). Check it under Settings of the package; it may have run out.");
  if (status == 403)
    return say("The API key of Ablago lacks the right for this (403). It needs the level \"read only\"; a key \"counters "
               "only\" reads only overview.get.");
  if (status == 404) return say("Ablago does not know this (404), or the account of the key may not read it.");
  if (status == 422) return say("Ablago does not accept this search (422). Try other words.");
  if (status == 429) return say("Ablago asks to wait a moment (429). Try again shortly.");
  if (status == -2)
    return say("The certificate of Ablago changed. Check and trust it again under Settings of the package.");
  if (status == 0) return say("Ablago answered something that is not JSON. Is the address the one of Ablago?");
  if (status < 0) return say("Ablago cannot be reached at the address in the settings.");
  char m[80];
  snprintf(m, sizeof m, "Ablago answered %d.", (int)status);
  return say(m);
}

/* Percent-encodes a value for a query. */
static void enc(Text *t, const char *s) {
  static const char hex[] = "0123456789ABCDEF";
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' ||
        *p == '.' || *p == '_' || *p == '~') {
      put(t, (const char *)p, 1);
    } else {
      char e[3] = {'%', hex[*p >> 4], hex[*p & 15]};
      put(t, e, 3);
    }
  }
}

/* Ids of Ablago are UUIDs; only those reach a path. */
static int is_uuid(const char *s) {
  if (!s || strlen(s) != 36) return 0;
  for (int i = 0; i < 36; i++) {
    char c = s[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      if (c != '-') return 0;
    } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
      return 0;
    }
  }
  return 1;
}

static int contains(const char *hay, const char *needle) {
  if (!needle || !*needle) return 1;
  size_t n = strlen(needle);
  for (const char *h = hay ? hay : ""; *h; h++) {
    size_t i = 0;
    while (i < n && h[i]) {
      char a = h[i], b = needle[i];
      if (a >= 'A' && a <= 'Z') a += 32;
      if (b >= 'A' && b <= 'Z') b += 32;
      if (a != b) break;
      i++;
    }
    if (i == n) return 1;
  }
  return 0;
}

/* Today and a day some days ahead as YYYY-MM-DD (UTC). */
static void day(char out[11], long days_ahead) {
  time_t now = time(NULL) + (time_t)days_ahead * 86400;
  struct tm *tm = gmtime(&now);
  strftime(out, 11, "%Y-%m-%d", tm);
}

/* ---- Folder types ---- */

static JValue *types;

static JValue *type_of(const char *id) {
  for (JValue *t = types ? types->child : NULL; t; t = t->next)
    if (!strcmp(json_str(t, "id", ""), id ? id : "")) return t;
  return NULL;
}

static const char *type_name(const char *id) {
  JValue *t = type_of(id);
  return t ? json_str(t, "name", "?") : "?";
}

static JValue *load_types(int32_t *status) {
  types = get("/typen", status);
  return types;
}

/* ---- Values of a folder in plain words ---- */

static const char *unit_en(const char *einheit, double n) {
  int one = n == 1;
  if (!strcmp(einheit, "tage")) return one ? "day" : "days";
  if (!strcmp(einheit, "wochen")) return one ? "week" : "weeks";
  if (!strcmp(einheit, "monate")) return one ? "month" : "months";
  if (!strcmp(einheit, "jahre")) return one ? "year" : "years";
  return einheit;
}

static void number(Text *t, double v) {
  if (v == (double)(long long)v) add(t, "%lld", (long long)v);
  else add(t, "%.2f", v);
}

/* A linked folder: its title from bezuege, or "(hidden)". */
static void link_title(Text *t, const JValue *bezuege, const char *id) {
  JValue *b = json_get(bezuege, id);
  const char *title = json_str(b, "titel", NULL);
  add(t, "%s", title && *title ? title : "(hidden)");
}

/* One value of a field as text; returns 0 when there is nothing to show. */
static int value_text(Text *t, const char *typ, const JValue *v, const JValue *bezuege) {
  if (!v || v->type == J_NULL) return 0;
  if (!strcmp(typ, "betrag") && v->type == J_OBJECT) {
    double b = json_num(v, "betrag", 0);
    add(t, "%.2f %s", b, json_str(v, "waehrung", ""));
    return 1;
  }
  if (!strcmp(typ, "zeitraum") && v->type == J_OBJECT) {
    double n = json_num(v, "anzahl", 0);
    number(t, n);
    add(t, " %s", unit_en(json_str(v, "einheit", ""), n));
    return 1;
  }
  if (!strcmp(typ, "referenz")) {
    if (v->type == J_STRING) {
      link_title(t, bezuege, v->string);
      return 1;
    }
    if (v->type == J_ARRAY && v->child) {
      for (JValue *x = v->child; x; x = x->next) {
        if (x != v->child) add(t, "; ");
        link_title(t, bezuege, x->type == J_STRING ? x->string : "");
      }
      return 1;
    }
    return 0;
  }
  if (v->type == J_TRUE || v->type == J_FALSE) {
    add(t, v->type == J_TRUE ? "yes" : "no");
    return 1;
  }
  if (v->type == J_NUMBER) {
    number(t, v->number);
    if (!strcmp(typ, "prozent")) add(t, " %%");
    return 1;
  }
  if (v->type == J_STRING) {
    if (!*v->string) return 0;
    line(t, v->string, !strcmp(typ, "langtext") || !strcmp(typ, "formatiert") ? 1000 : 300);
    return 1;
  }
  if (v->type == J_ARRAY && v->child) {
    for (JValue *x = v->child; x; x = x->next) {
      if (x != v->child) add(t, ", ");
      if (x->type == J_STRING) line(t, x->string, 200);
    }
    return 1;
  }
  return 0;
}

/* Fields never shown: passwords, tables (other folders, listed apart) and composed keys (ids). */
static int hidden_field(const char *typ) {
  return !strcmp(typ, "passwort") || !strcmp(typ, "tabelle") || !strcmp(typ, "zusammengesetzt");
}

/* "- Title (Type), changed 2026-10-01, id …" and the folder as data. */
static void folder_line(Text *t, Text *d, const JValue *m, int first) {
  const char *id = json_str(m, "id", "?");
  const char *title = json_str(m, "titel", "");
  add(t, "- %s (%s)", *title ? title : "(no title)", type_name(json_str(m, "typId", NULL)));
  const char *changed = json_str(m, "geaendert", NULL);
  if (changed) add(t, ", changed %.10s", changed);
  add(t, ", id %s\n", id);
  add(d, first ? "{\"id\":" : ",{\"id\":");
  jstr(d, id);
  add(d, ",\"title\":");
  jstr(d, title);
  add(d, ",\"type\":");
  jstr(d, type_name(json_str(m, "typId", NULL)));
  add(d, ",\"changed\":");
  if (changed) jstr(d, changed);
  else put(d, "null", 4);
}

/* ---- Tools ---- */

static int32_t overview_get(void) {
  int32_t status;
  JValue *z = get("/ich/zaehler", &status);
  if (!z) return explain(status);
  int post = (int)json_num(z, "neuePost", 0), todo = (int)json_num(z, "zuErledigen", 0),
      overdue = (int)json_num(z, "ueberfaellig", 0);
  Text t = {0}, d = {0};
  add(&t, "New post: %d. To do: %d folder%s. Overdue deadlines, reminders and tasks: %d.\n", post, todo,
      todo == 1 ? "" : "s", overdue);
  if (todo) add(&t, "inbox.list shows the folders to do, tasks.list the open tasks.\n");
  add(&d, "{\"new_post\":%d,\"to_do\":%d,\"overdue\":%d}", post, todo, overdue);
  return answer(&t, &d);
}

/* GET /mappen?sicht=suche: the general search of Ablago (fields, notes, full text), optionally of one type. */
static JValue *search(const char *query, const char *type_id, int limit, int32_t *status) {
  Text path = {0};
  add(&path, "/mappen?sicht=suche&volltext=true&notizen=true&von=0&anzahl=%d&suche=", limit);
  enc(&path, query);
  if (type_id) {
    Text link = {0};
    add(&link, "typ=%s", type_id);
    add(&path, "&link=");
    enc(&path, link.s);
  }
  return get(path.s, status);
}

static int32_t folders_search(const JValue *in) {
  const char *query = json_str(in, "query", "");
  const char *type = json_str(in, "type", NULL);
  int limit = (int)json_num(in, "limit", 20);
  if (limit < 1 || limit > 50) limit = 20;
  int32_t status;
  if (!load_types(&status)) return explain(status);
  const char *type_id = NULL;
  if (type && *type) {
    for (JValue *t = types->child; t; t = t->next) {
      if (contains(json_str(t, "name", ""), type) || contains(json_str(t, "mehrzahl", ""), type)) {
        type_id = json_str(t, "id", NULL);
        break;
      }
    }
    if (!type_id || !is_uuid(type_id)) return say("Ablago has no folder type of that name. types.list shows them.");
  }
  JValue *page = search(query, type_id, limit, &status);
  if (!page) return explain(status);
  JValue *folders = json_get(page, "mappen");
  JValue *found = json_get(page, "ausschnitte");
  int total = (int)json_num(page, "gesamt", 0), n = 0;
  Text t = {0}, d = {0};
  add(&d, "{\"total\":%d,\"folders\":[", total);
  for (JValue *m = folders ? folders->child : NULL; m; m = m->next) n++;
  if (!n) {
    JValue *fuzzy = json_get(page, "unscharf");
    const char *hint = json_str(fuzzy, "vorschlag", NULL);
    add(&t, "No folder fits.");
    if (hint && *hint) add(&t, " Did you mean \"%s\"?", hint);
    add(&d, "]}");
    return answer(&t, &d);
  }
  if (total > n) add(&t, "%d of %d folders:\n", n, total);
  else add(&t, "%d folder%s:\n", n, n == 1 ? "" : "s");
  int first = 1;
  for (JValue *m = folders->child; m; m = m->next) {
    folder_line(&t, &d, m, first);
    first = 0;
    JValue *hit = json_get(found, json_str(m, "id", ""));
    const char *where = json_str(hit, "dokument", NULL);
    const char *snippet = json_str(hit, "text", NULL);
    add(&d, ",\"found\":");
    if (snippet && *snippet) {
      add(&t, "  found%s%s: ", where && *where ? " in " : "", where && *where ? where : "");
      line(&t, snippet, 240);
      add(&t, "\n");
      Text s = {0};
      line(&s, snippet, 240);
      jstr(&d, s.s);
    } else {
      put(&d, "null", 4);
    }
    add(&d, "}");
  }
  add(&d, "]}");
  return answer(&t, &d);
}

static int32_t folders_get(const JValue *in) {
  const char *folder = json_str(in, "folder", "");
  int32_t status;
  if (!load_types(&status)) return explain(status);
  char id[37];
  int others = 0;
  if (is_uuid(folder)) {
    snprintf(id, sizeof id, "%s", folder);
  } else {
    JValue *page = search(folder, NULL, 1, &status);
    if (!page) return explain(status);
    JValue *m = json_get(page, "mappen");
    const char *found = m && m->child ? json_str(m->child, "id", NULL) : NULL;
    if (!found || !is_uuid(found)) return say("No folder fits. folders.search finds folders by other words.");
    snprintf(id, sizeof id, "%s", found);
    others = (int)json_num(page, "gesamt", 1) - 1;
  }
  Text path = {0};
  add(&path, "/mappen/%s", id);
  JValue *details = get(path.s, &status);
  if (!details) {
    if (status == 404) return say("No folder with this id, or the account of the key may not read it.");
    return explain(status);
  }
  JValue *m = json_get(details, "mappe");
  JValue *bezuege = json_get(details, "bezuege");
  JValue *werte = json_get(m, "werte");
  JValue *type = type_of(json_str(m, "typId", NULL));
  Text t = {0}, d = {0};
  const char *title = json_str(m, "titel", "");
  add(&t, "%s (%s), id %s\n", *title ? title : "(no title)", type ? json_str(type, "name", "?") : "?", id);
  if (others > 0) add(&t, "(best of %d folders that fit; folders.search lists them all)\n", others + 1);
  add(&d, "{\"id\":");
  jstr(&d, id);
  add(&d, ",\"title\":");
  jstr(&d, title);
  add(&d, ",\"type\":");
  jstr(&d, type ? json_str(type, "name", "?") : "?");
  add(&d, ",\"fields\":[");

  /* Fields in the order of the type, as the folder shows them. */
  int nf = 0;
  JValue *fields = json_get(type, "felder");
  for (JValue *f = fields ? fields->child : NULL; f; f = f->next) {
    const char *typ = json_str(f, "typ", "text");
    if (hidden_field(typ)) continue;
    const char *key = json_str(f, "key", "");
    Text v = {.max = 1200};
    if (!value_text(&v, typ, json_get(werte, key), bezuege) || !v.s) continue;
    if (!nf) add(&t, "Fields:\n");
    add(&t, "- %s: %s\n", json_str(f, "label", key), v.s);
    add(&d, nf ? ",{\"key\":" : "{\"key\":");
    jstr(&d, key);
    add(&d, ",\"label\":");
    jstr(&d, json_str(f, "label", key));
    add(&d, ",\"value\":");
    jstr(&d, v.s);
    add(&d, "}");
    nf++;
  }
  add(&d, "],\"documents\":[");

  int n = 0;
  JValue *docs = json_get(details, "dokumente");
  for (JValue *x = docs ? docs->child : NULL; x; x = x->next) {
    if (!n) add(&t, "Documents (documents.text reads one):\n");
    add(&t, "- %s, id %s", json_str(x, "name", "?"), json_str(x, "id", "?"));
    const char *created = json_str(x, "erstellt", NULL);
    if (created) add(&t, ", filed %.10s", created);
    add(&t, "\n");
    add(&d, n ? ",{\"id\":" : "{\"id\":");
    jstr(&d, json_str(x, "id", ""));
    add(&d, ",\"name\":");
    jstr(&d, json_str(x, "name", ""));
    add(&d, "}");
    n++;
  }
  add(&d, "],\"tasks\":[");

  n = 0;
  JValue *tasks = json_get(details, "aufgaben");
  for (JValue *x = tasks ? tasks->child : NULL; x; x = x->next) {
    JValue *done = json_get(x, "erledigt");
    if (done && done->type != J_NULL) continue;
    if (!n) add(&t, "Open tasks:\n");
    const char *date = json_str(x, "datum", NULL);
    add(&t, "- ");
    if (date) add(&t, "%s: ", date);
    line(&t, json_str(x, "text", ""), 300);
    add(&t, "\n");
    add(&d, n ? ",{\"date\":" : "{\"date\":");
    if (date) jstr(&d, date);
    else put(&d, "null", 4);
    add(&d, ",\"text\":");
    jstr(&d, json_str(x, "text", ""));
    add(&d, "}");
    n++;
  }
  add(&d, "],\"planned\":[");

  n = 0;
  JValue *planned = json_get(details, "erinnerungen");
  for (JValue *x = planned ? planned->child : NULL; x; x = x->next) {
    if (!n) add(&t, "Planned:\n");
    const char *text = json_str(x, "text", "");
    add(&t, "- %s: %s", json_str(x, "datum", "?"), json_str(x, "vorlageName", "reminder"));
    if (*text) {
      add(&t, ", ");
      line(&t, text, 200);
    }
    JValue *paused = json_get(x, "angehalten");
    if (paused && paused->type == J_OBJECT) add(&t, " (paused)");
    add(&t, "\n");
    add(&d, n ? ",{\"date\":" : "{\"date\":");
    jstr(&d, json_str(x, "datum", ""));
    add(&d, ",\"what\":");
    jstr(&d, json_str(x, "vorlageName", ""));
    add(&d, ",\"text\":");
    jstr(&d, text);
    add(&d, "}");
    n++;
  }
  add(&d, "],\"notes\":[");

  n = 0;
  JValue *notes = json_get(details, "notizen");
  for (JValue *x = notes ? notes->child : NULL; x && n < 5; x = x->next) {
    if (!n) add(&t, "Notes:\n");
    add(&t, "- %.10s: ", json_str(x, "erstellt", "?"));
    line(&t, json_str(x, "text", ""), 400);
    add(&t, "\n");
    Text s = {0};
    line(&s, json_str(x, "text", ""), 400);
    if (n) add(&d, ",");
    jstr(&d, s.s ? s.s : "");
    n++;
  }
  add(&d, "],\"linked_from\":[");

  n = 0;
  JValue *back = json_get(details, "rueckverweise");
  for (JValue *x = back ? back->child : NULL; x && n < 30; x = x->next) {
    if (!n) add(&t, "Folders that point here:\n");
    const char *bt = json_str(x, "titel", "");
    add(&t, "- %s (%s), id %s\n", *bt ? bt : "(hidden)", type_name(json_str(x, "quelleTypId", NULL)),
        json_str(x, "quelleId", "?"));
    add(&d, n ? ",{\"id\":" : "{\"id\":");
    jstr(&d, json_str(x, "quelleId", ""));
    add(&d, ",\"title\":");
    jstr(&d, bt);
    add(&d, "}");
    n++;
  }
  add(&d, "]");
  const char *keep = json_str(details, "aufbewahrenBis", NULL);
  if (keep) {
    add(&t, "Kept in the archive until %s.\n", keep);
    add(&d, ",\"keep_until\":");
    jstr(&d, keep);
  }
  add(&d, "}");
  return answer(&t, &d);
}

static const char *kind_en(const char *art) {
  static const char *const map[][2] = {
      {"frist", "deadline"},   {"erinnerung", "reminder"}, {"post", "post"},
      {"manuell", "task"},     {"erwaehnung", "mention"},  {"vertretung", "stand-in"},
      {"passung", "check"},    {"auskunft", "data request"}, {"aenderung", "change"},
  };
  for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
    if (!strcmp(map[i][0], art)) return map[i][1];
  return art;
}

/* Dated first, earliest first; then the others in the order of Ablago. */
static int by_date(const void *a, const void *b) {
  const char *x = json_str(*(JValue *const *)a, "datum", NULL);
  const char *y = json_str(*(JValue *const *)b, "datum", NULL);
  if (x && y) return strcmp(x, y);
  return x ? -1 : y ? 1 : 0;
}

static int32_t tasks_list(const JValue *in) {
  int32_t status;
  /* Only for the names of the folder types; without them the tasks still come, with "?". */
  load_types(&status);
  JValue *list = get("/aufgaben", &status);
  if (!list) return explain(status);
  JValue *days_v = json_get(in, "days");
  char today[11], until[11];
  day(today, 0);
  if (days_v && days_v->type == J_NUMBER) day(until, (long)days_v->number);
  size_t count = 0;
  for (JValue *x = list->child; x; x = x->next) count++;
  JValue **open = calloc(count + 1, sizeof *open);
  if (!open) return 1;
  size_t n = 0;
  for (JValue *x = list->child; x; x = x->next) {
    JValue *done = json_get(x, "erledigt");
    if (done && done->type != J_NULL) continue;
    const char *date = json_str(x, "datum", NULL);
    if (days_v && (!date || strcmp(date, until) > 0)) continue;
    open[n++] = x;
  }
  qsort(open, n, sizeof *open, by_date);
  Text t = {0}, d = {0};
  add(&d, "{\"today\":\"%s\",\"tasks\":[", today);
  if (!n) {
    add(&t, days_v ? "No open task with a date in this span." : "No open task.");
    add(&d, "]}");
    return answer(&t, &d);
  }
  int overdue = 0;
  for (size_t i = 0; i < n; i++) {
    const char *date = json_str(open[i], "datum", NULL);
    if (date && strcmp(date, today) < 0) overdue++;
  }
  add(&t, "%d open task%s", (int)n, n == 1 ? "" : "s");
  if (overdue) add(&t, ", %d of them overdue", overdue);
  add(&t, " (today is %s):\n", today);
  for (size_t i = 0; i < n; i++) {
    JValue *x = open[i];
    const char *date = json_str(x, "datum", NULL);
    const char *kind = kind_en(json_str(x, "art", "manuell"));
    int late = date && strcmp(date, today) < 0;
    add(&t, "- ");
    if (date) add(&t, "%s%s ", date, late ? " (overdue)" : "");
    add(&t, "%s: ", kind);
    line(&t, json_str(x, "text", ""), 300);
    add(&t, " (folder %s, %s, id %s)\n", json_str(x, "mappeTitel", "?"), type_name(json_str(x, "typId", NULL)),
        json_str(x, "mappeId", "?"));
    add(&d, i ? ",{\"kind\":" : "{\"kind\":");
    jstr(&d, kind);
    add(&d, ",\"date\":");
    if (date) jstr(&d, date);
    else put(&d, "null", 4);
    add(&d, ",\"overdue\":%s,\"text\":", late ? "true" : "false");
    jstr(&d, json_str(x, "text", ""));
    add(&d, ",\"folder\":{\"id\":");
    jstr(&d, json_str(x, "mappeId", ""));
    add(&d, ",\"title\":");
    jstr(&d, json_str(x, "mappeTitel", ""));
    add(&d, "}}");
  }
  add(&d, "]}");
  return answer(&t, &d);
}

static int32_t inbox_list(const JValue *in) {
  int limit = (int)json_num(in, "limit", 20);
  if (limit < 1 || limit > 50) limit = 20;
  int32_t status;
  if (!load_types(&status)) return explain(status);
  Text path = {0};
  add(&path, "/mappen?sicht=eingang&von=0&anzahl=%d", limit);
  JValue *page = get(path.s, &status);
  if (!page) return explain(status);
  JValue *folders = json_get(page, "mappen");
  JValue *open = json_get(page, "aufgaben");
  int total = (int)json_num(page, "gesamt", 0), n = 0;
  for (JValue *m = folders ? folders->child : NULL; m; m = m->next) n++;
  Text t = {0}, d = {0};
  add(&d, "{\"total\":%d,\"folders\":[", total);
  if (!n) {
    add(&t, "Nothing to do.");
    add(&d, "]}");
    return answer(&t, &d);
  }
  if (total > n) add(&t, "%d of %d folders to do:\n", n, total);
  else add(&t, "%d folder%s to do:\n", n, n == 1 ? "" : "s");
  int first = 1;
  for (JValue *m = folders->child; m; m = m->next) {
    folder_line(&t, &d, m, first);
    first = 0;
    const char *task = json_str(open, json_str(m, "id", ""), NULL);
    add(&d, ",\"open\":");
    if (task && *task) {
      add(&t, "  open: ");
      line(&t, task, 240);
      add(&t, "\n");
      jstr(&d, task);
    } else {
      put(&d, "null", 4);
    }
    add(&d, "}");
  }
  add(&d, "]}");
  return answer(&t, &d);
}

static int32_t documents_text(const JValue *in) {
  const char *id = json_str(in, "document", "");
  if (!is_uuid(id)) return say("That is not the id of a document. folders.get lists the documents of a folder.");
  double from_v = json_num(in, "from", 0);
  size_t from = from_v > 0 ? (size_t)from_v : 0;
  const JValue *compact_v = json_get(in, "compact");
  int compact = compact_v && compact_v->type == J_TRUE;
  Text path = {0};
  add(&path, "/dokumente/%s/volltext", id);
  int32_t status;
  JValue *doc = get(path.s, &status);
  if (!doc) {
    if (status == 404) return say("No document with this id, or the account of the key may not read it.");
    return explain(status);
  }
  const char *name = json_str(doc, "name", "?");
  const char *text = json_str(doc, "text", NULL);
  const char *lang = json_str(doc, "sprache", NULL);
  /* text carries the content of the document alone: name, language, where to go on and why there is no content are in data. */
  Text t = {.max = PIECE + 1000}, d = {0};
  add(&d, "{\"id\":");
  jstr(&d, id);
  add(&d, ",\"name\":");
  jstr(&d, name);
  add(&d, ",\"language\":");
  if (lang && *lang) jstr(&d, lang);
  else put(&d, "null", 4);
  if (!text || !*text) {
    /* No content: text stays empty, the reason goes into data.note. */
    const char *state = json_str(json_get(doc, "ocr"), "stand", NULL);
    Text note = {0};
    add(&note, "Ablago has no text of %s yet", name);
    if (state) add(&note, " (text recognition: %s)", state);
    add(&note, ".");
    add(&d, ",\"text\":null,\"note\":");
    jstr(&d, note.s);
    add(&d, "}");
    return answer(&t, &d);
  }
  if (compact) {
    text = compact_text(text);
    if (!text) return say("The document is too large for the compact form. Ask again without compact.");
    add(&d, ",\"compact\":true");
  }
  size_t len = strlen(text);
  if (from >= len) {
    Text note = {0};
    add(&note, "The text of %s has only %zu characters.", name, len);
    add(&d, ",\"length\":%zu,\"from\":%zu,\"next\":null,\"note\":", len, from);
    jstr(&d, note.s);
    add(&d, "}");
    return answer(&t, &d);
  }
  while (from > 0 && ((unsigned char)text[from] & 0xC0) == 0x80) from--;
  size_t take = utf8_cut(text + from, PIECE);
  if (compact && from + take < len) {
    /* Whole lines, so no amount is torn from its line. */
    size_t whole = take;
    while (whole && text[from + whole - 1] != '\n') whole--;
    if (whole) take = whole;
  }
  size_t next = from + take;
  put(&t, text + from, take);
  add(&d, ",\"length\":%zu,\"from\":%zu,\"next\":", len, from);
  if (next < len) add(&d, "%zu}", next);
  else add(&d, "null}");
  return answer(&t, &d);
}

static int32_t types_list(void) {
  int32_t status;
  if (!load_types(&status)) return explain(status);
  Text t = {0}, d = {0};
  int n = 0;
  for (JValue *x = types->child; x; x = x->next) n++;
  add(&t, "%d folder types:\n", n);
  add(&d, "{\"types\":[");
  int first = 1;
  for (JValue *x = types->child; x; x = x->next) {
    const char *name = json_str(x, "name", "?");
    add(&t, "- %s", name);
    const char *system = json_str(x, "system", NULL);
    if (system) add(&t, " (built in)");
    add(&t, ": ");
    add(&d, first ? "{\"id\":" : ",{\"id\":");
    first = 0;
    jstr(&d, json_str(x, "id", ""));
    add(&d, ",\"name\":");
    jstr(&d, name);
    add(&d, ",\"fields\":[");
    int nf = 0;
    JValue *fields = json_get(x, "felder");
    for (JValue *f = fields ? fields->child : NULL; f; f = f->next) {
      const char *typ = json_str(f, "typ", "text");
      if (!strcmp(typ, "passwort")) continue;
      add(&t, "%s%s", nf ? ", " : "", json_str(f, "label", "?"));
      add(&d, nf ? ",{\"key\":" : "{\"key\":");
      jstr(&d, json_str(f, "key", ""));
      add(&d, ",\"label\":");
      jstr(&d, json_str(f, "label", ""));
      add(&d, ",\"kind\":");
      jstr(&d, typ);
      add(&d, "}");
      nf++;
    }
    if (!nf) add(&t, "no fields");
    add(&t, "\n");
    add(&d, "]}");
  }
  add(&d, "]}");
  return answer(&t, &d);
}

/* ---- ABI ---- */

EXPORT("buffer") void *buffer(int32_t len) { return malloc((size_t)len + 1); }

/* The package reacts to no event of the app. */
EXPORT("event") int32_t event(char *input, int32_t len) {
  (void)input;
  (void)len;
  return 0;
}

EXPORT("action") int32_t action(char *input, int32_t len) {
  JValue *call = json_parse(input, (size_t)len);
  if (!call) return fail("The call is not JSON.");
  if (strcmp(json_str(call, "action", ""), "tool") != 0) return fail("Unknown action.");
  JValue *settings = json_get(call, "settings");
  address = json_str(settings, "address", NULL);
  api_key = json_str(settings, "api_key", NULL);
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of Ablago is missing in the settings of the package.");
  if (!api_key || !*api_key) return say("The API key of Ablago is missing in the settings of the package.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;

  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "overview.get")) return overview_get();
  if (!strcmp(tool, "folders.search")) return folders_search(in);
  if (!strcmp(tool, "folders.get")) return folders_get(in);
  if (!strcmp(tool, "tasks.list")) return tasks_list(in);
  if (!strcmp(tool, "inbox.list")) return inbox_list(in);
  if (!strcmp(tool, "documents.text")) return documents_text(in);
  if (!strcmp(tool, "types.list")) return types_list();
  return fail("Unknown tool.");
}
