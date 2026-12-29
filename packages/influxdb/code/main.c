/*
 * The influxdb package of CustosHome: reads InfluxDB 1, 2 or 3 in the home network, never through a cloud.
 * Buckets and databases, measurements, fields, tags and time series. This file only reads; the tools that change
 * something (InfluxDB 1 only) are in change.c.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"data.query","input":{...},"preview":false,
 *    "settings":{"address":"http://192.168.1.2:8086","version":"auto","token":"…","max_rows":500,"max_days":31}}
 * and gets plain text through `result`.
 *
 * How reading stays read-only:
 * - InfluxDB 1 and 3 are asked in InfluxQL through GET /query. On GET, InfluxDB itself runs only SELECT and SHOW
 *   and refuses SELECT … INTO and every statement that changes something.
 * - InfluxDB 2 is asked in Flux through POST /api/v2/query, but only with Flux the package writes itself from
 *   checked names (no raw Flux: Flux could write with to() or reach other hosts with http.post()). A raw query on
 *   InfluxDB 2 goes in InfluxQL through GET /query, the 1.x compatibility API.
 * - Without the write tools a sign-in with read rights is enough; the README says how to make one.
 *
 * How it stays small: every query of time series has a time range, at most max_days days of single values or at
 * most max_rows windows, and at most max_rows rows (settings). The runner ends a request after 30 seconds and an
 * answer at 10 MB; the result is cut at 60,000 characters.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "influx.h"

#define IMPORT(name) __attribute__((import_module("basis"), import_name(name)))
#define EXPORT(name) __attribute__((export_name(name)))

IMPORT("net") int32_t basis_net(const char *json, int32_t len, const char *body, int32_t body_len);
IMPORT("answer_length") int32_t basis_answer_length(void);
IMPORT("answer_read") int32_t basis_answer_read(char *to, int32_t max);
IMPORT("result") int32_t basis_result(const char *text, int32_t len);
IMPORT("log") int32_t basis_log(int32_t level, const char *text, int32_t len);

/* ---- Text built piece by piece ---- */

void put(Text *t, const char *s, size_t n) {
  if (t->cut) return;
  if (t->len + n > RESULT_MAX) {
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

void add(Text *t, const char *fmt, ...) {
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
    } else if (*p < 0x20) {
      add(t, "\\u%04x", *p);
    } else {
      put(t, (const char *)p, 1);
    }
  }
  put(t, "\"", 1);
}

/* A value for a URL query: everything but letters, digits and -._~ percent-encoded. */
void query_part(Text *t, const char *s) {
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    unsigned char c = *p;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
        c == '.' || c == '_' || c == '~')
      put(t, (const char *)p, 1);
    else
      add(t, "%%%02X", c);
  }
}

static void base64(Text *t, const char *s) {
  static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t n = strlen(s);
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)(unsigned char)s[i] << 16;
    if (i + 1 < n) v |= (uint32_t)(unsigned char)s[i + 1] << 8;
    if (i + 2 < n) v |= (uint32_t)(unsigned char)s[i + 2];
    char out[4] = {abc[(v >> 18) & 63], abc[(v >> 12) & 63], i + 1 < n ? abc[(v >> 6) & 63] : '=',
                   i + 2 < n ? abc[v & 63] : '='};
    put(t, out, 4);
  }
}

/* A string literal of Flux: "…" with \, " and ${ escaped. */
static void flux_str(Text *t, const char *s) {
  put(t, "\"", 1);
  for (const char *p = s; *p; p++) {
    if (*p == '"' || *p == '\\') {
      char e[2] = {'\\', *p};
      put(t, e, 2);
    } else if (*p == '$' && p[1] == '{') {
      put(t, "\\$", 2);
    } else if (*p == '\n') {
      put(t, "\\n", 2);
    } else if (*p == '\r') {
      put(t, "\\r", 2);
    } else if (*p == '\t') {
      put(t, "\\t", 2);
    } else {
      put(t, p, 1);
    }
  }
  put(t, "\"", 1);
}

/* An identifier of InfluxQL: "…" with \ and " escaped. */
void ql_ident(Text *t, const char *s) {
  put(t, "\"", 1);
  for (const char *p = s; *p; p++) {
    if (*p == '"' || *p == '\\') {
      char e[2] = {'\\', *p};
      put(t, e, 2);
    } else {
      put(t, p, 1);
    }
  }
  put(t, "\"", 1);
}

/* A string literal of InfluxQL: '…' with \ and ' escaped. */
void ql_str(Text *t, const char *s) {
  put(t, "'", 1);
  for (const char *p = s; *p; p++) {
    if (*p == '\'' || *p == '\\') {
      char e[2] = {'\\', *p};
      put(t, e, 2);
    } else {
      put(t, p, 1);
    }
  }
  put(t, "'", 1);
}

int32_t finish(Text *t) {
  if (t->cut) {
    static const char more[] = "\n… (shortened)";
    t->cut = 0;
    t->len = t->len > RESULT_MAX - sizeof more ? RESULT_MAX - sizeof more : t->len;
    put(t, more, sizeof more - 1);
  }
  basis_result(t->s ? t->s : "", (int32_t)t->len);
  return 0;
}

/* Why the tool could not do its job: {"text": text, "failed": true} (ABI of @basis-app/packages). */
int32_t finish_failed(Text *t) {
  Text o = {0};
  add(&o, "{\"text\":");
  jstr(&o, t->s ? t->s : "");
  add(&o, ",\"failed\":true}");
  if (o.cut || !o.s) return finish(t);
  basis_result(o.s, (int32_t)o.len);
  return 0;
}

int32_t say(const char *message) {
  Text t = {0};
  add(&t, "%s", message);
  return finish_failed(&t);
}

/* A good answer with nothing in it. */
static int32_t none(const char *message) {
  Text t = {0};
  add(&t, "%s", message);
  return finish(&t);
}

static int32_t fail(const char *message) {
  basis_log(2, message, (int32_t)strlen(message));
  return 1;
}

/* A name of a bucket, measurement, field or tag: 1 to 200 characters, no control characters. */
int valid_name(const char *s) {
  size_t n = s ? strlen(s) : 0;
  if (n == 0 || n > NAME_MAX_LEN) return 0;
  for (size_t i = 0; i < n; i++)
    if ((unsigned char)s[i] < 0x20 || s[i] == 0x7f) return 0;
  return 1;
}

/* A value: 0 to 200 characters, no control characters. */
int valid_value(const char *s) {
  if (!s) return 0;
  size_t n = strlen(s);
  if (n > NAME_MAX_LEN) return 0;
  for (size_t i = 0; i < n; i++)
    if ((unsigned char)s[i] < 0x20 || s[i] == 0x7f) return 0;
  return 1;
}

/* ---- Settings ---- */

static const char *address;
static const char *token;
static const char *username;
static const char *password;
int version;           /* 1, 2 or 3 */
static char version_text[64]; /* as InfluxDB names it, if known */
static int max_rows = 500;
static int max_days = 31;

/* ---- HTTP ---- */

/* A request to <address><path>, signed in; the HTTP status, or < 0 if InfluxDB was not reached. The answer, also
 * for an error status, lands in out. */
int32_t http(const char *method, const char *path, const char *content_type, const char *accept,
                    const char *body, Body *out) {
  Text url = {0};
  add(&url, "%s%s", address, path);
  Text request = {0};
  add(&request, "{\"url\":");
  jstr(&request, url.s);
  add(&request, ",\"method\":\"%s\",\"headers\":{", method);
  int first = 1;
  if (version == 1 && username && *username) {
    Text pair = {0}, basic = {0};
    add(&pair, "%s:%s", username, password ? password : "");
    add(&basic, "Basic ");
    base64(&basic, pair.s);
    add(&request, "\"Authorization\":");
    jstr(&request, basic.s);
    first = 0;
  } else if (token && *token) {
    Text value = {0};
    add(&value, "Token %s", token);
    add(&request, "\"Authorization\":");
    jstr(&request, value.s);
    first = 0;
  }
  if (content_type) {
    add(&request, first ? "\"Content-Type\":" : ",\"Content-Type\":");
    jstr(&request, content_type);
    first = 0;
  }
  if (accept) {
    add(&request, first ? "\"Accept\":" : ",\"Accept\":");
    jstr(&request, accept);
  }
  add(&request, "}}");
  int32_t status =
      basis_net(request.s, (int32_t)request.len, body, body ? (int32_t)strlen(body) : 0);
  out->s = NULL;
  out->len = 0;
  if (status <= 0) return status;
  int32_t len = basis_answer_length();
  out->s = malloc((size_t)(len > 0 ? len : 0) + 1);
  if (!out->s) return -4;
  out->len = len > 0 ? (size_t)basis_answer_read(out->s, len) : 0;
  out->s[out->len] = 0;
  return status;
}

/* The message InfluxDB gives with an error: {"error": "…"} (1.x, 3) or {"message": "…"} (2.x). */
const char *error_message(const Body *b) {
  JValue *v = b->s ? json_parse(b->s, b->len) : NULL;
  if (!v) return NULL;
  const char *m = json_str(v, "error", NULL);
  if (!m) m = json_str(v, "message", NULL);
  return m && *m ? m : NULL;
}

/* Says why a request failed. */
int32_t explain(int32_t status, const char *message) {
  Text t = {0};
  if (status == 403 && version == 1) {
    add(&t, "The user of the package may not do this in InfluxDB (403)");
    if (message) add(&t, ": %.300s", message);
    add(&t, ". Reading needs READ on the database, writing and deleting values ALL, setting up databases an admin.");
  } else if (status == 401 || status == 403) {
    add(&t, "InfluxDB does not accept the %s (%d)",
        version == 1 && username && *username ? "user name or password" : "token", (int)status);
    if (message) add(&t, ": %.300s", message);
    add(&t, ". Check the settings of the package and the rights of the token.");
  } else if (status == -2)
    add(&t, "The certificate of InfluxDB changed. Check and trust it again under Settings of the package.");
  else if (status == -3)
    add(&t, "The answer of InfluxDB is too large (over 10 MB). Ask for a shorter range, fewer fields or a window "
            "(every).");
  else if (status == -100)
    add(&t, "InfluxDB sent an answer that cannot be read. Is the address right?");
  else if (status < 0)
    add(&t, "InfluxDB cannot be reached at the address in the settings, or it did not answer within 30 seconds.");
  else if (message)
    add(&t, "InfluxDB answered %d: %.500s", (int)status, message);
  else
    add(&t, "InfluxDB answered %d.", (int)status);
  return finish_failed(&t);
}

/* ---- Which InfluxDB ---- */

static int version_of(const char *v) {
  if (!v) return 0;
  if (*v == 'v' || *v == 'V') v++;
  if (*v >= '1' && *v <= '3' && (v[1] == '.' || v[1] == 0)) return *v - '0';
  return 0;
}

static void remember(const char *v) {
  if (v) snprintf(version_text, sizeof version_text, "%s", v);
}

/* Finds out the version: /health answers JSON with the version on 1.8+ and 2.x, /ping on 3.x. 0 if found. */
static int32_t detect(const char *setting) {
  int set = setting ? version_of(setting) : 0;
  Body b;
  int32_t status = http("GET", "/health", NULL, "application/json", NULL, &b);
  JValue *v = status == 200 && b.s ? json_parse(b.s, b.len) : NULL;
  if (v && version_of(json_str(v, "version", NULL))) {
    remember(json_str(v, "version", NULL));
    version = set ? set : version_of(version_text);
    return 0;
  }
  int32_t ping = http("GET", "/ping", NULL, "application/json", NULL, &b);
  v = ping == 200 && b.s ? json_parse(b.s, b.len) : NULL;
  if (v && version_of(json_str(v, "version", NULL))) {
    remember(json_str(v, "version", NULL));
    version = set ? set : version_of(version_text);
    return 0;
  }
  if (set) {
    version = set;
    return 0;
  }
  if (status < 0) return status;
  if (ping == 401 || ping == 403) return ping;
  return -101;
}

/* ---- InfluxQL through GET /query ---- */

/* Runs InfluxQL through GET /query; the parsed answer, or NULL with the status and message set. The answer of a
 * statement that failed has "error" in its result; see statement_error. */
JValue *influxql(const char *db, const char *q, int32_t *status, const char **message) {
  Text path = {0};
  add(&path, "/query?");
  if (db && *db) {
    add(&path, "db=");
    query_part(&path, db);
    add(&path, "&");
  }
  add(&path, "q=");
  query_part(&path, q);
  Body b;
  *message = NULL;
  *status = http("GET", path.s, NULL, "application/json", NULL, &b);
  if (*status != 200) {
    *message = error_message(&b);
    return NULL;
  }
  JValue *v = json_parse(b.s, b.len);
  if (!v) {
    *status = -100;
    return NULL;
  }
  const char *whole = json_str(v, "error", NULL);
  if (whole) {
    *status = 400;
    *message = whole;
    return NULL;
  }
  return v;
}

/* The result of statement i, or NULL. */
JValue *statement(const JValue *answer, int i) {
  JValue *results = json_get(answer, "results");
  int n = 0;
  for (JValue *r = results && results->type == J_ARRAY ? results->child : NULL; r; r = r->next, n++)
    if (n == i) return r;
  return NULL;
}

int column_of(const JValue *series, const char *name) {
  JValue *columns = json_get(series, "columns");
  int i = 0;
  for (JValue *c = columns && columns->type == J_ARRAY ? columns->child : NULL; c; c = c->next, i++)
    if (c->type == J_STRING && !strcmp(c->string, name)) return i;
  return -1;
}

JValue *cell(const JValue *row, int i) {
  int n = 0;
  for (JValue *c = row && row->type == J_ARRAY ? row->child : NULL; c; c = c->next, n++)
    if (n == i) return c;
  return NULL;
}

int count(const JValue *array) {
  int n = 0;
  for (JValue *v = array && array->type == J_ARRAY ? array->child : NULL; v; v = v->next) n++;
  return n;
}

/* A value of a row, as text. */
void value_text(Text *t, const JValue *v) {
  if (!v || v->type == J_NULL) add(t, "–");
  else if (v->type == J_TRUE) add(t, "true");
  else if (v->type == J_FALSE) add(t, "false");
  else if (v->type == J_NUMBER) add(t, "%.15g", v->number);
  else if (v->type == J_STRING) add(t, "%s", v->string);
  else add(t, "…");
}

/* "2026-12-13T10:15:02.123Z" → "2026-12-13 10:15:02.123" */
void time_text(Text *t, const char *iso) {
  if (!iso || strlen(iso) < 19 || iso[10] != 'T') {
    add(t, "%s", iso ? iso : "?");
    return;
  }
  add(t, "%.10s %.8s", iso, iso + 11);
  const char *p = iso + 19;
  if (*p == '.') {
    size_t n = 1;
    while (p[n] >= '0' && p[n] <= '9') n++;
    while (n > 1 && p[n - 1] == '0') n--;
    if (n > 1) add(t, "%.*s", (int)n, p);
  }
}

/* The single string column of a SHOW answer, all series together: names[] and their number. */
int show_column(const JValue *result, const char *column, const char ***names) {
  int cap = 0;
  JValue *series = json_get(result, "series");
  for (JValue *s = series && series->type == J_ARRAY ? series->child : NULL; s; s = s->next)
    cap += count(json_get(s, "values"));
  *names = calloc((size_t)cap + 1, sizeof **names);
  int n = 0;
  for (JValue *s = series && series->type == J_ARRAY ? series->child : NULL; s; s = s->next) {
    int c = column_of(s, column);
    if (c < 0) c = 0;
    JValue *values = json_get(s, "values");
    for (JValue *row = values && values->type == J_ARRAY ? values->child : NULL; row; row = row->next) {
      JValue *v = cell(row, c);
      if (v && v->type == J_STRING && n < cap) (*names)[n++] = v->string;
    }
  }
  return n;
}

/* ---- Flux through POST /api/v2/query, answered as CSV ---- */

typedef struct {
  char **f;
  int n;
  int header; /* the first row of a table: its column names */
} Row;

typedef struct {
  Row *rows;
  int n, cap;
} Csv;

/* Reads CSV (RFC 4180) as InfluxDB 2 writes it without annotations: tables apart by an empty line, each with a
 * header. */
static void csv_parse(const char *s, size_t len, Csv *out) {
  size_t i = 0;
  int next_header = 1;
  out->rows = NULL;
  out->n = out->cap = 0;
  while (i < len) {
    if (s[i] == '\r' || s[i] == '\n') {
      if (s[i] == '\r' && i + 1 < len && s[i + 1] == '\n') i++;
      i++;
      next_header = 1;
      continue;
    }
    Row row = {0};
    int fcap = 0;
    for (;;) {
      Text f = {0};
      put(&f, "", 0);
      if (i < len && s[i] == '"') {
        i++;
        while (i < len) {
          if (s[i] == '"') {
            if (i + 1 < len && s[i + 1] == '"') {
              put(&f, "\"", 1);
              i += 2;
              continue;
            }
            i++;
            break;
          }
          put(&f, s + i, 1);
          i++;
        }
      }
      while (i < len && s[i] != ',' && s[i] != '\r' && s[i] != '\n') put(&f, s + i++, 1);
      if (row.n == fcap) {
        fcap = fcap ? fcap * 2 : 8;
        row.f = realloc(row.f, (size_t)fcap * sizeof *row.f);
      }
      row.f[row.n++] = f.s ? f.s : "";
      if (i < len && s[i] == ',') {
        i++;
        continue;
      }
      break;
    }
    if (i < len && s[i] == '\r') i++;
    if (i < len && s[i] == '\n') i++;
    row.header = next_header;
    next_header = 0;
    if (out->n == out->cap) {
      out->cap = out->cap ? out->cap * 2 : 64;
      out->rows = realloc(out->rows, (size_t)out->cap * sizeof *out->rows);
    }
    out->rows[out->n++] = row;
  }
}

static int header_index(const Row *header, const char *name) {
  for (int i = 0; header && i < header->n; i++)
    if (!strcmp(header->f[i], name)) return i;
  return -1;
}

static const char *field_of(const Row *row, int i) { return i >= 0 && i < row->n ? row->f[i] : ""; }

/* Runs Flux for the organisation org_id; the CSV, or 0 rows with the status and message set. */
static int32_t flux(const char *org_id, const char *query, Csv *csv, const char **message) {
  Text path = {0};
  add(&path, "/api/v2/query?orgID=");
  query_part(&path, org_id);
  Text body = {0};
  add(&body, "{\"query\":");
  jstr(&body, query);
  add(&body, ",\"type\":\"flux\",\"dialect\":{\"header\":true,\"annotations\":[],\"delimiter\":\",\"}}");
  Body b;
  *message = NULL;
  csv->n = 0;
  int32_t status = http("POST", path.s, "application/json", "application/csv", body.s, &b);
  if (status != 200) {
    *message = error_message(&b);
    return status;
  }
  csv_parse(b.s, b.len, csv);
  /* An error while the answer was written comes as a table with the columns error and reference. */
  for (int r = 0; r < csv->n; r++) {
    Row *row = &csv->rows[r];
    int e = header_index(row, "error");
    if (row->header && e >= 0 && header_index(row, "reference") >= 0 && r + 1 < csv->n) {
      *message = field_of(&csv->rows[r + 1], e);
      return 400;
    }
  }
  return 200;
}

/* The organisation of a bucket of InfluxDB 2, by its name; NULL with the status and message set. */
static const char *org_of(const char *bucket, int32_t *status, const char **message) {
  Text path = {0};
  add(&path, "/api/v2/buckets?name=");
  query_part(&path, bucket);
  Body b;
  *message = NULL;
  *status = http("GET", path.s, NULL, "application/json", NULL, &b);
  if (*status != 200) {
    *message = error_message(&b);
    return NULL;
  }
  JValue *v = json_parse(b.s, b.len);
  if (!v) {
    *status = -100;
    return NULL;
  }
  JValue *buckets = json_get(v, "buckets");
  for (JValue *x = buckets && buckets->type == J_ARRAY ? buckets->child : NULL; x; x = x->next)
    if (!strcmp(json_str(x, "name", ""), bucket)) return json_str(x, "orgID", NULL);
  *status = 0;
  return NULL;
}

static int32_t no_bucket(const char *bucket) {
  Text t = {0};
  add(&t, "There is no bucket named ");
  jstr(&t, bucket);
  add(&t, ", or the token may not read it. buckets.list shows the buckets.");
  return finish_failed(&t);
}

/* Runs Flux in a bucket's organisation; on an error the answer is already said and the return value is not 200. */
static int32_t flux_in(const char *bucket, const char *query, Csv *csv) {
  int32_t status;
  const char *message;
  const char *org = org_of(bucket, &status, &message);
  if (!org) {
    if (status == 0) no_bucket(bucket);
    else explain(status, message);
    return status ? status : 404;
  }
  status = flux(org, query, csv, &message);
  if (status != 200) explain(status, message);
  return status;
}

/* The values of one column, all tables together. */
static int flux_column(const Csv *csv, const char *column, const char ***names) {
  *names = calloc((size_t)csv->n + 1, sizeof **names);
  int n = 0, c = -1;
  for (int r = 0; r < csv->n; r++) {
    const Row *row = &csv->rows[r];
    if (row->header) {
      c = header_index(row, column);
      continue;
    }
    if (c >= 0 && c < row->n) (*names)[n++] = row->f[c];
  }
  return n;
}

/* ---- Time ---- */

static int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}

static int64_t unit_seconds(char u) {
  switch (u) {
  case 's': return 1;
  case 'm': return 60;
  case 'h': return 3600;
  case 'd': return 86400;
  case 'w': return 604800;
  default: return 0;
  }
}

/* A length such as 5m or 1d, in seconds; 0 if it is none. */
int64_t duration(const char *s) {
  if (!s || !*s) return 0;
  int64_t n = 0;
  const char *p = s;
  while (*p >= '0' && *p <= '9' && n < 100000000) n = n * 10 + (*p++ - '0');
  if (p == s || !p[0] || p[1]) return 0;
  return n * unit_seconds(*p);
}

int digits(const char *s, int n, int *out) {
  int v = 0;
  for (int i = 0; i < n; i++) {
    if (s[i] < '0' || s[i] > '9') return 0;
    v = v * 10 + (s[i] - '0');
  }
  *out = v;
  return 1;
}

/* A point in time: now, -1h (and +), 2026-12-01, 2026-12-01T08:00, …:00Z or …+01:00; seconds since 1970. */
int point(const char *s, int64_t now, int64_t *out) {
  if (!s) return 0;
  if (!strcmp(s, "now") || !strcmp(s, "now()")) {
    *out = now;
    return 1;
  }
  if (*s == '-' || *s == '+') {
    int64_t d = duration(s + 1);
    if (!d) return 0;
    *out = *s == '-' ? now - d : now + d;
    return 1;
  }
  int y, mo, d, h = 0, mi = 0, se = 0;
  size_t n = strlen(s);
  if (n < 10 || !digits(s, 4, &y) || s[4] != '-' || !digits(s + 5, 2, &mo) || s[7] != '-' ||
      !digits(s + 8, 2, &d) || mo < 1 || mo > 12 || d < 1 || d > 31)
    return 0;
  const char *p = s + 10;
  int64_t offset = 0;
  if (*p == 'T' || *p == ' ') {
    if (!digits(p + 1, 2, &h) || p[3] != ':' || !digits(p + 4, 2, &mi) || h > 23 || mi > 59) return 0;
    p += 6;
    if (*p == ':') {
      if (!digits(p + 1, 2, &se) || se > 60) return 0;
      p += 3;
      if (*p == '.')
        for (p++; *p >= '0' && *p <= '9'; p++) {
        }
    }
    if (*p == 'Z') p++;
    else if (*p == '+' || *p == '-') {
      int oh, om;
      if (!digits(p + 1, 2, &oh) || p[3] != ':' || !digits(p + 4, 2, &om)) return 0;
      offset = (oh * 3600 + om * 60) * (*p == '+' ? 1 : -1);
      p += 6;
    }
  }
  if (*p) return 0;
  *out = days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + h * 3600 + mi * 60 + se - offset;
  return 1;
}

void rfc3339(Text *t, int64_t sec) {
  time_t s = (time_t)sec;
  struct tm tm;
  gmtime_r(&s, &tm);
  add(t, "%04d-%02d-%02dT%02d:%02d:%02dZ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min,
      tm.tm_sec);
}

static void readable(Text *t, int64_t sec) {
  time_t s = (time_t)sec;
  struct tm tm;
  gmtime_r(&s, &tm);
  add(t, "%04d-%02d-%02d %02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
}

int64_t now_seconds(void) {
  struct timespec ts;
  if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return 0;
  return (int64_t)ts.tv_sec;
}

/* ---- Input ---- */

static int days_input(const JValue *input) {
  int days = (int)json_num(input, "days", 30);
  if (days < 1) days = 1;
  if (days > 3650) days = 3650;
  return days;
}

static int limit_input(const JValue *input, int fallback) {
  int limit = (int)json_num(input, "limit", fallback);
  if (limit < 1) limit = 1;
  if (limit > max_rows) limit = max_rows;
  return limit;
}

/* Checks the names bucket and measurement of the input; NULL if fine, else the message. */
static const char *check_names(const JValue *input, int with_measurement) {
  if (!valid_name(json_str(input, "bucket", NULL))) return "Give the name of a bucket or database (bucket).";
  if (with_measurement && !valid_name(json_str(input, "measurement", NULL)))
    return "Give the name of a measurement (measurement).";
  return NULL;
}

static void names_text(Text *t, const char **names, int n, int limit) {
  for (int i = 0; i < n && i < limit; i++) add(t, "- %s\n", names[i]);
  if (n > limit) add(t, "… and more; there are more than %d\n", limit);
}

/* ---- Tools ---- */

static int32_t server_info(void) {
  Text t = {0};
  add(&t, "InfluxDB %s", *version_text ? version_text : "");
  if (!*version_text) add(&t, "%d", version);
  add(&t, version == 2 ? " (asked in Flux; raw queries in InfluxQL)" : " (asked in InfluxQL)");
  Body b;
  int32_t status = http("GET", "/health", NULL, "application/json", NULL, &b);
  JValue *health = status == 200 && b.s ? json_parse(b.s, b.len) : NULL;
  const char *state = health ? json_str(health, "status", NULL) : NULL;
  const char *message = health ? json_str(health, "message", NULL) : NULL;
  if (state) add(&t, ", %s", !strcmp(state, "pass") ? "healthy" : state);
  if (message && *message) add(&t, " (%s)", message);
  add(&t, ".\n");
  if (version == 2) {
    status = http("GET", "/api/v2/buckets?limit=100", NULL, "application/json", NULL, &b);
    JValue *v = status == 200 ? json_parse(b.s, b.len) : NULL;
    if (!v) return explain(status, error_message(&b));
    JValue *buckets = json_get(v, "buckets");
    int own = 0, system = 0;
    for (JValue *x = buckets && buckets->type == J_ARRAY ? buckets->child : NULL; x; x = x->next) {
      if (!strcmp(json_str(x, "type", ""), "system")) system++;
      else own++;
    }
    add(&t, "%d %s the token may read", own, own == 1 ? "bucket" : "buckets");
    if (system) add(&t, ", and %d of InfluxDB itself", system);
    add(&t, ".\n");
  } else {
    const char *msg;
    JValue *v = influxql(NULL, "SHOW DATABASES", &status, &msg);
    if (v) {
      const char **names;
      int n = show_column(statement(v, 0), "name", &names);
      add(&t, "%d %s.\n", n, n == 1 ? "database" : "databases");
    } else if (status == 401 || status == 403) {
      return explain(status, msg);
    }
  }
  add(&t, "Limits of this package: at most %d rows per query, at most %d days of single values; with a window "
          "(every) at most %d windows.\n",
      max_rows, max_days, max_rows);
  return finish(&t);
}

void retention_text(Text *t, double seconds) {
  if (seconds <= 0) add(t, "keeps data forever");
  else if ((int64_t)seconds % 86400 == 0) add(t, "keeps data %.0f %s", seconds / 86400, seconds == 86400 ? "day" : "days");
  else add(t, "keeps data %.0f hours", seconds / 3600);
}

/* "720h0m0s" or "0s" of InfluxDB 1 → seconds. */
double go_duration(const char *s) {
  double total = 0, n = 0;
  for (const char *p = s; p && *p; p++) {
    if (*p >= '0' && *p <= '9') n = n * 10 + (*p - '0');
    else if (*p == 'h') total += n * 3600, n = 0;
    else if (*p == 'm') total += n * 60, n = 0;
    else if (*p == 's') total += n, n = 0;
    else n = 0;
  }
  return total;
}

static int32_t buckets_list(void) {
  Text t = {0};
  Body b;
  int32_t status;
  if (version == 2) {
    status = http("GET", "/api/v2/buckets?limit=100", NULL, "application/json", NULL, &b);
    JValue *v = status == 200 ? json_parse(b.s, b.len) : NULL;
    if (!v) return explain(status == 200 ? -100 : status, error_message(&b));
    JValue *buckets = json_get(v, "buckets");
    int n = count(buckets);
    if (!n) return none("The token may read no bucket.");
    add(&t, "%d %s:\n", n, n == 1 ? "bucket" : "buckets");
    for (JValue *x = buckets->child; x; x = x->next) {
      add(&t, "- %s: ", json_str(x, "name", "?"));
      double every = 0;
      JValue *rules = json_get(x, "retentionRules");
      for (JValue *r = rules && rules->type == J_ARRAY ? rules->child : NULL; r; r = r->next)
        if (!strcmp(json_str(r, "type", "expire"), "expire")) every = json_num(r, "everySeconds", 0);
      retention_text(&t, every);
      if (!strcmp(json_str(x, "type", ""), "system")) add(&t, " (of InfluxDB itself)");
      const char *description = json_str(x, "description", "");
      if (*description) add(&t, "; %s", description);
      add(&t, "\n");
    }
    if (n >= 100) add(&t, "Only the first 100 are shown.\n");
    return finish(&t);
  }
  const char *message;
  const char **names = NULL;
  int n = 0;
  JValue *v = influxql(NULL, "SHOW DATABASES", &status, &message);
  if (v && json_str(statement(v, 0), "error", NULL) == NULL) n = show_column(statement(v, 0), "name", &names);
  else if (version == 3) {
    /* InfluxDB 3 may not know SHOW DATABASES without a database; its own API lists them. */
    int32_t s3 = http("GET", "/api/v3/configure/database?format=json", NULL, "application/json", NULL, &b);
    JValue *list = s3 == 200 ? json_parse(b.s, b.len) : NULL;
    if (!list) return explain(s3, error_message(&b));
    names = calloc((size_t)count(list) + 1, sizeof *names);
    for (JValue *x = list->type == J_ARRAY ? list->child : NULL; x; x = x->next) {
      const char *name = json_str(x, "iox::database", NULL);
      if (name) names[n++] = name;
    }
  } else if (!v)
    return explain(status, message);
  else
    return explain(400, json_str(statement(v, 0), "error", NULL));
  if (!n) return none("There is no database, or the user may read none.");
  add(&t, "%d %s:\n", n, n == 1 ? "database" : "databases");
  /* How long each keeps data: its retention policies (InfluxDB 1), the default one first, all at once. */
  JValue *policies = NULL, *continuous = NULL;
  if (version == 1) {
    continuous = influxql(NULL, "SHOW CONTINUOUS QUERIES", &status, &message);
    Text q = {0};
    for (int i = 0; i < n && i < 50; i++) {
      add(&q, i ? "; SHOW RETENTION POLICIES ON " : "SHOW RETENTION POLICIES ON ");
      ql_ident(&q, names[i]);
    }
    policies = influxql(NULL, q.s, &status, &message);
  }
  for (int i = 0; i < n; i++) {
    add(&t, "- %s", names[i]);
    JValue *result = policies && i < 50 ? statement(policies, i) : NULL;
    JValue *series = result ? json_get(result, "series") : NULL;
    JValue *s = series && series->type == J_ARRAY ? series->child : NULL;
    if (s) {
      int cn = column_of(s, "name"), cd = column_of(s, "duration"), cdef = column_of(s, "default");
      JValue *values = json_get(s, "values");
      for (JValue *row = values && values->type == J_ARRAY ? values->child : NULL; row; row = row->next) {
        JValue *def = cell(row, cdef);
        if (!def || def->type != J_TRUE) continue;
        JValue *rp = cell(row, cn), *d = cell(row, cd);
        add(&t, ": ");
        retention_text(&t, go_duration(d && d->type == J_STRING ? d->string : "0s"));
        add(&t, " (retention policy %s)", rp && rp->type == J_STRING ? rp->string : "?");
      }
      for (JValue *row = values && values->type == J_ARRAY ? values->child : NULL; row; row = row->next) {
        JValue *def = cell(row, cdef);
        if (def && def->type == J_TRUE) continue;
        JValue *rp = cell(row, cn), *d = cell(row, cd);
        add(&t, "\n  - also retention policy %s: ", rp && rp->type == J_STRING ? rp->string : "?");
        retention_text(&t, go_duration(d && d->type == J_STRING ? d->string : "0s"));
      }
    }
    JValue *cqs = json_get(statement(continuous, 0), "series");
    for (JValue *x = cqs && cqs->type == J_ARRAY ? cqs->child : NULL; x; x = x->next) {
      if (strcmp(json_str(x, "name", ""), names[i])) continue;
      int cn = column_of(x, "name"), cq = column_of(x, "query");
      JValue *values = json_get(x, "values");
      for (JValue *row = values && values->type == J_ARRAY ? values->child : NULL; row; row = row->next) {
        add(&t, "\n  - continuous query ");
        value_text(&t, cell(row, cn));
        add(&t, ": ");
        value_text(&t, cell(row, cq));
      }
    }
    add(&t, "\n");
  }
  return finish(&t);
}

static int32_t measurements_list(const JValue *input) {
  const char *problem = check_names(input, 0);
  if (problem) return say(problem);
  const char *bucket = json_str(input, "bucket", "");
  const char **names;
  int n;
  Text t = {0};
  if (version == 2) {
    Text q = {0};
    add(&q, "import \"influxdata/influxdb/schema\"\nschema.measurements(bucket: ");
    flux_str(&q, bucket);
    add(&q, ", start: -%dd)\n  |> limit(n: 1001)", days_input(input));
    Csv csv;
    if (flux_in(bucket, q.s, &csv) != 200) return 0;
    n = flux_column(&csv, "_value", &names);
    if (!n) {
      add(&t, "No measurement in %s has data in the last %d days.", bucket, days_input(input));
      return finish(&t);
    }
    add(&t, "%d %s in %s with data in the last %d days:\n", n > 1000 ? 1000 : n,
        n == 1 ? "measurement" : "measurements", bucket, days_input(input));
  } else {
    int32_t status;
    const char *message;
    JValue *v = influxql(bucket, "SHOW MEASUREMENTS LIMIT 1001", &status, &message);
    if (!v) return explain(status, message);
    const char *error = json_str(statement(v, 0), "error", NULL);
    if (error) return explain(400, error);
    n = show_column(statement(v, 0), "name", &names);
    if (!n) {
      add(&t, "%s has no measurements.", bucket);
      return finish(&t);
    }
    add(&t, "%d %s in %s:\n", n > 1000 ? 1000 : n, n == 1 ? "measurement" : "measurements", bucket);
  }
  names_text(&t, names, n, 1000);
  return finish(&t);
}

static int32_t schema_get(const JValue *input) {
  const char *problem = check_names(input, 1);
  if (problem) return say(problem);
  const char *bucket = json_str(input, "bucket", "");
  const char *measurement = json_str(input, "measurement", "");
  Text t = {0};
  if (version == 2) {
    int days = days_input(input);
    Text q = {0};
    add(&q, "import \"influxdata/influxdb/schema\"\nschema.measurementFieldKeys(bucket: ");
    flux_str(&q, bucket);
    add(&q, ", measurement: ");
    flux_str(&q, measurement);
    add(&q, ", start: -%dd)\n  |> limit(n: 1000)", days);
    Csv fields, tags;
    if (flux_in(bucket, q.s, &fields) != 200) return 0;
    Text q2 = {0};
    add(&q2, "import \"influxdata/influxdb/schema\"\nschema.measurementTagKeys(bucket: ");
    flux_str(&q2, bucket);
    add(&q2, ", measurement: ");
    flux_str(&q2, measurement);
    add(&q2, ", start: -%dd)\n  |> limit(n: 1000)", days);
    if (flux_in(bucket, q2.s, &tags) != 200) return 0;
    const char **f, **k;
    int nf = flux_column(&fields, "_value", &f), nk = flux_column(&tags, "_value", &k);
    if (!nf) {
      add(&t, "%s has no data in %s in the last %d days.", measurement, bucket, days);
      return finish(&t);
    }
    add(&t, "%s in %s, data of the last %d days.\nFields (%d):\n", measurement, bucket, days, nf);
    names_text(&t, f, nf, 1000);
    int own = 0;
    for (int i = 0; i < nk; i++) own += k[i][0] != '_';
    add(&t, "Tags (%d):\n", own);
    for (int i = 0; i < nk; i++)
      if (k[i][0] != '_') add(&t, "- %s\n", k[i]);
    if (!own) add(&t, "- none\n");
    return finish(&t);
  }
  Text q = {0};
  add(&q, "SHOW FIELD KEYS FROM ");
  ql_ident(&q, measurement);
  add(&q, "; SHOW TAG KEYS FROM ");
  ql_ident(&q, measurement);
  int32_t status;
  const char *message;
  JValue *v = influxql(bucket, q.s, &status, &message);
  if (!v) return explain(status, message);
  const char *error = json_str(statement(v, 0), "error", NULL);
  if (error) return explain(400, error);
  JValue *fs = json_get(statement(v, 0), "series");
  JValue *s = fs && fs->type == J_ARRAY ? fs->child : NULL;
  if (!s) {
    add(&t, "There is no measurement named %s in %s.", measurement, bucket);
    return finish(&t);
  }
  int ck = column_of(s, "fieldKey"), ct = column_of(s, "fieldType");
  JValue *values = json_get(s, "values");
  add(&t, "%s in %s.\nFields (%d):\n", measurement, bucket, count(values));
  for (JValue *row = values && values->type == J_ARRAY ? values->child : NULL; row; row = row->next) {
    add(&t, "- ");
    value_text(&t, cell(row, ck < 0 ? 0 : ck));
    if (ct >= 0) {
      add(&t, " (");
      value_text(&t, cell(row, ct));
      add(&t, ")");
    }
    add(&t, "\n");
  }
  const char **k;
  int nk = show_column(statement(v, 1), "tagKey", &k);
  add(&t, "Tags (%d):\n", nk);
  names_text(&t, k, nk, 1000);
  if (!nk) add(&t, "- none\n");
  return finish(&t);
}

static int32_t tags_values(const JValue *input) {
  const char *problem = check_names(input, 1);
  if (problem) return say(problem);
  const char *bucket = json_str(input, "bucket", "");
  const char *measurement = json_str(input, "measurement", "");
  const char *tag = json_str(input, "tag", NULL);
  if (!valid_name(tag)) return say("Give the tag key (tag).");
  int limit = limit_input(input, 200);
  const char **names;
  int n;
  Text t = {0};
  if (version == 2) {
    Text q = {0};
    add(&q, "import \"influxdata/influxdb/schema\"\nschema.measurementTagValues(bucket: ");
    flux_str(&q, bucket);
    add(&q, ", measurement: ");
    flux_str(&q, measurement);
    add(&q, ", tag: ");
    flux_str(&q, tag);
    add(&q, ", start: -%dd)\n  |> limit(n: %d)", days_input(input), limit + 1);
    Csv csv;
    if (flux_in(bucket, q.s, &csv) != 200) return 0;
    n = flux_column(&csv, "_value", &names);
  } else {
    Text q = {0};
    add(&q, "SHOW TAG VALUES FROM ");
    ql_ident(&q, measurement);
    add(&q, " WITH KEY = ");
    ql_ident(&q, tag);
    add(&q, " LIMIT %d", limit + 1);
    int32_t status;
    const char *message;
    JValue *v = influxql(bucket, q.s, &status, &message);
    if (!v) return explain(status, message);
    const char *error = json_str(statement(v, 0), "error", NULL);
    if (error) return explain(400, error);
    n = show_column(statement(v, 0), "value", &names);
  }
  if (!n) {
    add(&t, "The tag %s has no values in %s.", tag, measurement);
    return finish(&t);
  }
  add(&t, "%s%d %s of the tag %s in %s:\n", n > limit ? "The first " : "", n > limit ? limit : n,
      n == 1 ? "value" : "values", tag, measurement);
  names_text(&t, names, n, limit);
  return finish(&t);
}

/* ---- data.query ---- */

typedef struct {
  const char *bucket, *measurement, *retention, *fn, *every_text;
  const char *fields[10];
  int nfields;
  const char *where_key[10], *where_value[10];
  int nwhere;
  const char *by[3];
  int nby;
  int64_t start, stop, every;
  int newest, limit;
} Query;

static const char *read_query(const JValue *input, Query *q) {
  memset(q, 0, sizeof *q);
  const char *problem = check_names(input, 1);
  if (problem) return problem;
  q->bucket = json_str(input, "bucket", "");
  q->measurement = json_str(input, "measurement", "");
  q->retention = json_str(input, "retention", NULL);
  if (q->retention && version != 1) return "Only InfluxDB 1 has retention policies to choose from; leave out retention.";
  if (q->retention && !valid_name(q->retention)) return "retention must be the name of a retention policy.";
  JValue *fields = json_get(input, "fields");
  for (JValue *f = fields && fields->type == J_ARRAY ? fields->child : NULL; f; f = f->next) {
    if (f->type != J_STRING || !valid_name(f->string)) return "Each field must be a name of 1 to 200 characters.";
    if (q->nfields == 10) return "At most 10 fields.";
    q->fields[q->nfields++] = f->string;
  }
  JValue *where = json_get(input, "where");
  for (JValue *w = where && where->type == J_OBJECT ? where->child : NULL; w; w = w->next) {
    if (!valid_name(w->key) || w->type != J_STRING || !valid_value(w->string))
      return "where takes tag keys with text values of at most 200 characters.";
    if (q->nwhere == 10) return "At most 10 tags in where.";
    q->where_key[q->nwhere] = w->key;
    q->where_value[q->nwhere++] = w->string;
  }
  JValue *by = json_get(input, "by");
  for (JValue *b = by && by->type == J_ARRAY ? by->child : NULL; b; b = b->next) {
    if (b->type != J_STRING || !valid_name(b->string)) return "by takes tag keys.";
    if (q->nby == 3) return "At most 3 tag keys in by.";
    q->by[q->nby++] = b->string;
  }
  int64_t now = now_seconds();
  if (!point(json_str(input, "start", NULL), now, &q->start))
    return "start must be a time such as -1h, -7d, 2026-12-01 or 2026-12-01T08:00:00Z.";
  const char *stop = json_str(input, "stop", NULL);
  if (!stop) q->stop = now;
  else if (!point(stop, now, &q->stop))
    return "stop must be a time such as -1h, now, 2026-12-02 or 2026-12-02T08:00:00Z.";
  if (q->stop <= q->start) return "start must lie before stop.";
  q->every_text = json_str(input, "every", NULL);
  if (q->every_text) {
    q->every = duration(q->every_text);
    if (!q->every) return "every must be a length such as 30s, 5m, 1h, 1d or 1w.";
  }
  q->fn = json_str(input, "fn", "mean");
  static const char *fns[] = {"mean", "median", "min", "max", "sum", "count", "first", "last"};
  int known = 0;
  for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++) known |= !strcmp(fns[i], q->fn);
  if (!known) return "fn must be one of mean, median, min, max, sum, count, first, last.";
  q->newest = strcmp(json_str(input, "pick", "newest"), "oldest") != 0;
  q->limit = limit_input(input, 100);
  return NULL;
}

/* Whether the range fits the limits; NULL if it does, else the message in t. */
static int range_fits(const Query *q, Text *t) {
  int64_t span = q->stop - q->start;
  if (!q->every && span > (int64_t)max_days * 86400) {
    add(t, "The range spans %.1f days; single values may span at most %d days (settings of the package). Narrow "
           "the range, or ask for one value per window with every, e.g. every 1h or 1d.",
        (double)span / 86400, max_days);
    return 0;
  }
  if (q->every && span / q->every > max_rows) {
    add(t, "The range holds %lld windows of %s; at most %d are allowed (settings of the package). Choose a longer "
           "window or a shorter range.",
        (long long)(span / q->every), q->every_text, max_rows);
    return 0;
  }
  return 1;
}

static void query_head(Text *t, const Query *q, int rows) {
  add(t, "%s in %s, ", q->measurement, q->bucket);
  if (q->retention) add(t, "retention policy %s, ", q->retention);
  readable(t, q->start);
  add(t, " to ");
  readable(t, q->stop);
  add(t, " UTC");
  if (q->every) add(t, ", %s per %s", q->fn, q->every_text);
  add(t, ": %d %s", rows, rows == 1 ? "row" : "rows");
  if (rows >= q->limit) add(t, " (the %s %d; more exist or may exist)", q->newest ? "newest" : "oldest", q->limit);
  add(t, ".\n");
}

static int32_t query_flux(const Query *q) {
  Text f = {0};
  add(&f, "from(bucket: ");
  flux_str(&f, q->bucket);
  add(&f, ")\n  |> range(start: ");
  rfc3339(&f, q->start);
  add(&f, ", stop: ");
  rfc3339(&f, q->stop);
  add(&f, ")\n  |> filter(fn: (r) => r._measurement == ");
  flux_str(&f, q->measurement);
  add(&f, ")\n");
  if (q->nfields) {
    add(&f, "  |> filter(fn: (r) => ");
    for (int i = 0; i < q->nfields; i++) {
      add(&f, i ? " or r._field == " : "r._field == ");
      flux_str(&f, q->fields[i]);
    }
    add(&f, ")\n");
  }
  for (int i = 0; i < q->nwhere; i++) {
    add(&f, "  |> filter(fn: (r) => r[");
    flux_str(&f, q->where_key[i]);
    add(&f, "] == ");
    flux_str(&f, q->where_value[i]);
    add(&f, ")\n");
  }
  if (q->every || q->nby) {
    add(&f, "  |> group(columns: [\"_measurement\", \"_field\"");
    for (int i = 0; i < q->nby; i++) {
      add(&f, ", ");
      flux_str(&f, q->by[i]);
    }
    add(&f, "])\n");
  }
  if (q->every) add(&f, "  |> aggregateWindow(every: %s, fn: %s, createEmpty: false)\n", q->every_text, q->fn);
  else if (q->nby) add(&f, "  |> sort(columns: [\"_time\"])\n");
  add(&f, "  |> %s(n: %d)\n", q->newest ? "tail" : "limit", q->limit);
  add(&f, "  |> drop(columns: [\"_start\", \"_stop\"])");
  Csv csv;
  if (flux_in(q->bucket, f.s, &csv) != 200) return 0;

  /* Each table is a series: its group key (measurement, field, tags) is the same on every row. */
  int rows = 0;
  for (int r = 0; r < csv.n; r++) rows += !csv.rows[r].header;
  if (rows > q->limit) rows = q->limit;
  Text t = {0};
  query_head(&t, q, rows);
  if (!rows) {
    add(&t, "No values in this range.");
    return finish(&t);
  }
  const Row *header = NULL;
  int ct = -1, cv = -1, cf = -1, ctable = -1, shown = 0;
  const char *table = NULL;
  for (int r = 0; r < csv.n && shown < q->limit; r++) {
    const Row *row = &csv.rows[r];
    if (row->header) {
      header = row;
      ct = header_index(row, "_time");
      cv = header_index(row, "_value");
      cf = header_index(row, "_field");
      ctable = header_index(row, "table");
      table = NULL;
      continue;
    }
    if (!header) continue;
    if (!table || strcmp(table, field_of(row, ctable))) {
      table = field_of(row, ctable);
      add(&t, "%s", field_of(row, cf));
      int first = 1;
      for (int i = 0; i < header->n; i++) {
        const char *name = header->f[i];
        if (!*name || name[0] == '_' || !strcmp(name, "result") || !strcmp(name, "table")) continue;
        add(&t, first ? " (%s=%s" : ", %s=%s", name, field_of(row, i));
        first = 0;
      }
      add(&t, first ? ":\n" : "):\n");
    }
    add(&t, "- ");
    time_text(&t, field_of(row, ct));
    add(&t, " %s\n", field_of(row, cv));
    shown++;
  }
  return finish(&t);
}

static const char *ql_fn(const char *fn) {
  static const struct {
    const char *in, *out;
  } F[] = {{"mean", "MEAN"}, {"median", "MEDIAN"}, {"min", "MIN"},     {"max", "MAX"},
           {"sum", "SUM"},   {"count", "COUNT"},   {"first", "FIRST"}, {"last", "LAST"}};
  for (size_t i = 0; i < sizeof F / sizeof F[0]; i++)
    if (!strcmp(F[i].in, fn)) return F[i].out;
  return "MEAN";
}

static int32_t query_ql(const Query *q) {
  Text s = {0};
  add(&s, "SELECT ");
  if (!q->nfields) add(&s, q->every ? "%s(*)" : "*", ql_fn(q->fn));
  for (int i = 0; i < q->nfields; i++) {
    if (i) add(&s, ", ");
    if (q->every) {
      add(&s, "%s(", ql_fn(q->fn));
      ql_ident(&s, q->fields[i]);
      add(&s, ") AS ");
    }
    ql_ident(&s, q->fields[i]);
  }
  add(&s, " FROM ");
  if (q->retention) {
    ql_ident(&s, q->retention);
    add(&s, ".");
  }
  ql_ident(&s, q->measurement);
  add(&s, " WHERE time >= '");
  rfc3339(&s, q->start);
  add(&s, "' AND time < '");
  rfc3339(&s, q->stop);
  add(&s, "'");
  for (int i = 0; i < q->nwhere; i++) {
    add(&s, " AND ");
    ql_ident(&s, q->where_key[i]);
    add(&s, " = ");
    ql_str(&s, q->where_value[i]);
  }
  if (q->every || q->nby) {
    add(&s, " GROUP BY ");
    if (q->every) add(&s, "time(%s)", q->every_text);
    for (int i = 0; i < q->nby; i++) {
      if (i || q->every) add(&s, ", ");
      ql_ident(&s, q->by[i]);
    }
    if (q->every) add(&s, " fill(none)");
  }
  add(&s, " ORDER BY time %s LIMIT %d", q->newest ? "DESC" : "ASC", q->limit);
  int32_t status;
  const char *message;
  JValue *v = influxql(q->bucket, s.s, &status, &message);
  if (!v) return explain(status, message);
  JValue *result = statement(v, 0);
  const char *error = json_str(result, "error", NULL);
  if (error) return explain(400, error);
  JValue *series = json_get(result, "series");

  int rows = 0;
  for (JValue *x = series && series->type == J_ARRAY ? series->child : NULL; x; x = x->next)
    rows += count(json_get(x, "values"));
  if (rows > q->limit) rows = q->limit;
  Text t = {0};
  query_head(&t, q, rows);
  if (!rows) {
    add(&t, "No values in this range.");
    return finish(&t);
  }
  int shown = 0;
  for (JValue *x = series->child; x && shown < q->limit; x = x->next) {
    JValue *columns = json_get(x, "columns");
    JValue *values = json_get(x, "values");
    int n = count(values);
    if (!n) continue;
    add(&t, "%s", json_str(x, "name", q->measurement));
    JValue *tags = json_get(x, "tags");
    int first = 1;
    for (JValue *g = tags && tags->type == J_OBJECT ? tags->child : NULL; g; g = g->next) {
      add(&t, first ? " (%s=" : ", %s=", g->key);
      value_text(&t, g);
      first = 0;
    }
    add(&t, first ? ": " : "): ");
    first = 1;
    for (JValue *c = columns && columns->type == J_ARRAY ? columns->child : NULL; c; c = c->next) {
      add(&t, first ? "%s" : " | %s", c->type == J_STRING ? c->string : "?");
      first = 0;
    }
    add(&t, "\n");
    /* Newest first comes from InfluxDB in DESC order; show the rows in time order all the same. */
    JValue **list = calloc((size_t)n, sizeof *list);
    int i = 0;
    for (JValue *row = values->child; row; row = row->next) list[i++] = row;
    int take = n < q->limit - shown ? n : q->limit - shown;
    for (int k = 0; k < take; k++) {
      JValue *row = q->newest ? list[take - 1 - k] : list[k];
      add(&t, "- ");
      int c = 0;
      for (JValue *val = row->type == J_ARRAY ? row->child : NULL; val; val = val->next, c++) {
        if (c) add(&t, " | ");
        if (c == 0 && val->type == J_STRING) time_text(&t, val->string);
        else value_text(&t, val);
      }
      add(&t, "\n");
    }
    shown += take;
  }
  return finish(&t);
}

static int32_t data_query(const JValue *input) {
  Query q;
  const char *problem = read_query(input, &q);
  if (problem) return say(problem);
  Text t = {0};
  if (!range_fits(&q, &t)) return finish_failed(&t);
  return version == 2 ? query_flux(&q) : query_ql(&q);
}

/* ---- query.influxql: one statement that only reads ---- */

typedef struct {
  char word[24]; /* upper case, cut */
  int depth;     /* depth of parentheses */
  size_t at, end;
} Word;

/* Splits a statement into words outside quotes; -1 if a quote is open or ';' is followed by more. */
static int words_of(const char *q, Word *words, int max, int *semicolon) {
  int n = 0, depth = 0;
  *semicolon = 0;
  for (size_t i = 0; q[i];) {
    char c = q[i];
    if (c == '\'' || c == '"') {
      size_t j = i + 1;
      while (q[j] && q[j] != c) j += q[j] == '\\' && q[j + 1] ? 2 : 1;
      if (!q[j]) return -1;
      i = j + 1;
      continue;
    }
    if (c == '(') depth++;
    if (c == ')') depth--;
    if (c == ';') {
      for (size_t j = i + 1; q[j]; j++)
        if (q[j] != ' ' && q[j] != '\t' && q[j] != '\n' && q[j] != '\r') return -1;
      *semicolon = (int)i + 1;
      break;
    }
    if (c == '-' && q[i + 1] == '-') return -1; /* no comments: they could hide the end */
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || (c >= '0' && c <= '9')) {
      size_t j = i;
      Word w = {0};
      w.at = i;
      w.depth = depth;
      while ((q[j] >= 'A' && q[j] <= 'Z') || (q[j] >= 'a' && q[j] <= 'z') || q[j] == '_' ||
             (q[j] >= '0' && q[j] <= '9')) {
        if (j - i < sizeof w.word - 1) w.word[j - i] = (char)(q[j] >= 'a' && q[j] <= 'z' ? q[j] - 32 : q[j]);
        j++;
      }
      w.end = j;
      if (n < max) words[n++] = w;
      i = j;
      continue;
    }
    i++;
  }
  return n;
}

static int32_t query_influxql(const JValue *input) {
  const char *query = json_str(input, "query", NULL);
  const char *bucket = json_str(input, "bucket", NULL);
  if (!query || strlen(query) < 4 || strlen(query) > 2000) return say("Give one InfluxQL statement (query).");
  if (bucket && *bucket && !valid_name(bucket)) return say("The bucket name is not valid.");
  for (const char *p = query; *p; p++)
    if ((unsigned char)*p < 0x20 && *p != '\n' && *p != '\r' && *p != '\t')
      return say("The statement holds a control character.");
  Word w[400];
  int semicolon;
  int n = words_of(query, w, 400, &semicolon);
  if (n < 0)
    return say("Give exactly one InfluxQL statement: without comments, without a second statement after ';', and "
               "with every quote closed.");
  if (n < 2 || (strcmp(w[0].word, "SELECT") && strcmp(w[0].word, "SHOW")))
    return say("Only statements that read are allowed here: SELECT or SHOW.");
  int select = !strcmp(w[0].word, "SELECT");
  int where = 0, time_after_where = 0, limit_at = -1;
  for (int i = 0; i < n; i++) {
    if (!strcmp(w[i].word, "INTO")) return say("SELECT … INTO writes data; it is not allowed here.");
    if (!strcmp(w[i].word, "WHERE")) where = 1;
    if (where && !strcmp(w[i].word, "TIME")) time_after_where = 1;
    if (w[i].depth == 0 && !strcmp(w[i].word, "LIMIT")) limit_at = i;
  }
  if (select && !time_after_where)
    return say("A SELECT needs a time range in WHERE, e.g. WHERE time > now() - 1d, so that it stays small.");
  /* The row limit: an own LIMIT may not be larger; without one the package adds it where InfluxQL knows it. */
  int limits = select;
  if (!select) {
    const char *kinds[] = {"MEASUREMENTS", "SERIES", "TAG", "FIELD"};
    for (size_t k = 0; k < sizeof kinds / sizeof kinds[0]; k++) limits |= !strcmp(w[1].word, kinds[k]);
    for (int i = 0; i < n; i++)
      if (!strcmp(w[i].word, "CARDINALITY")) limits = 0;
  }
  Text q = {0};
  size_t len = semicolon ? (size_t)semicolon - 1 : strlen(query);
  while (len && (query[len - 1] == ' ' || query[len - 1] == '\n' || query[len - 1] == '\r' ||
                 query[len - 1] == '\t'))
    len--;
  put(&q, query, len);
  if (limit_at >= 0) {
    if (limit_at + 1 >= n) return say("LIMIT needs a number.");
    long given = strtol(w[limit_at + 1].word, NULL, 10);
    if (given < 1 || given > max_rows) {
      Text t = {0};
      add(&t, "LIMIT may be at most %d (settings of the package).", max_rows);
      return finish_failed(&t);
    }
  } else if (limits) {
    /* LIMIT goes before OFFSET, SLIMIT and SOFFSET; tz() comes last. */
    size_t at = len;
    for (int i = 0; i < n; i++)
      if (w[i].depth == 0 && w[i].at < at && (strcmp(w[i].word, "TZ") || query[w[i].end] == '(') &&
          (!strcmp(w[i].word, "OFFSET") || !strcmp(w[i].word, "SLIMIT") || !strcmp(w[i].word, "SOFFSET") ||
           !strcmp(w[i].word, "TZ")))
        at = w[i].at;
    q.len = 0;
    while (at && at < len && query[at - 1] == ' ') at--;
    put(&q, query, at);
    add(&q, " LIMIT %d", max_rows);
    if (at < len) {
      put(&q, " ", 1);
      size_t from = at;
      while (from < len && query[from] == ' ') from++;
      put(&q, query + from, len - from);
    }
  }
  int32_t status;
  const char *message;
  JValue *v = influxql(bucket, q.s, &status, &message);
  if (!v) {
    if (version == 2 && status == 404)
      return say("InfluxDB 2 does not know this database for InfluxQL. The bucket needs a DBRP mapping; InfluxDB "
                 "2.10 and newer have one for every bucket by itself.");
    return explain(status, message);
  }
  JValue *result = statement(v, 0);
  const char *error = json_str(result, "error", NULL);
  if (error) return explain(400, error);
  JValue *series = json_get(result, "series");
  Text t = {0};
  int rows = 0;
  for (JValue *x = series && series->type == J_ARRAY ? series->child : NULL; x; x = x->next)
    rows += count(json_get(x, "values"));
  if (!rows) return none("The statement found nothing.");
  add(&t, "%d %s (times in UTC):\n", rows > max_rows ? max_rows : rows, rows == 1 ? "row" : "rows");
  int shown = 0;
  for (JValue *x = series->child; x && shown < max_rows; x = x->next) {
    const char *name = json_str(x, "name", NULL);
    if (name) add(&t, "%s", name);
    JValue *tags = json_get(x, "tags");
    int first = 1;
    for (JValue *g = tags && tags->type == J_OBJECT ? tags->child : NULL; g; g = g->next) {
      add(&t, first ? " (%s=" : ", %s=", g->key);
      value_text(&t, g);
      first = 0;
    }
    if (!first) add(&t, ")");
    add(&t, name || !first ? ": " : "");
    JValue *columns = json_get(x, "columns");
    int time_column = column_of(x, "time");
    first = 1;
    for (JValue *c = columns && columns->type == J_ARRAY ? columns->child : NULL; c; c = c->next) {
      add(&t, first ? "%s" : " | %s", c->type == J_STRING ? c->string : "?");
      first = 0;
    }
    add(&t, "\n");
    JValue *values = json_get(x, "values");
    for (JValue *row = values && values->type == J_ARRAY ? values->child : NULL; row && shown < max_rows;
         row = row->next, shown++) {
      add(&t, "- ");
      int c = 0;
      for (JValue *val = row->type == J_ARRAY ? row->child : NULL; val; val = val->next, c++) {
        if (c) add(&t, " | ");
        if (c == time_column && val->type == J_STRING) time_text(&t, val->string);
        else value_text(&t, val);
      }
      add(&t, "\n");
    }
  }
  if (rows > max_rows) add(&t, "… cut at %d rows (settings of the package).\n", max_rows);
  return finish(&t);
}

/* ---- ABI ---- */

EXPORT("buffer") void *buffer(int32_t len) { return malloc((size_t)len + 1); }

/* The package reacts to no event of the app. */
EXPORT("event") int32_t event(char *input, int32_t len) {
  (void)input;
  (void)len;
  return 0;
}

static int setting_number(const JValue *settings, const char *key, int fallback, int lo, int hi) {
  JValue *v = json_get(settings, key);
  double d = fallback;
  if (v && v->type == J_NUMBER) d = v->number;
  else if (v && v->type == J_STRING && *v->string) d = atof(v->string);
  int n = (int)d;
  return n < lo ? lo : n > hi ? hi : n;
}

EXPORT("action") int32_t action(char *input, int32_t len) {
  JValue *call = json_parse(input, (size_t)len);
  if (!call) return fail("The call is not JSON.");
  if (strcmp(json_str(call, "action", ""), "tool") != 0) return fail("Unknown action.");
  JValue *settings = json_get(call, "settings");
  address = json_str(settings, "address", NULL);
  token = json_str(settings, "token", NULL);
  username = json_str(settings, "username", NULL);
  password = json_str(settings, "password", NULL);
  max_rows = setting_number(settings, "max_rows", 500, 1, 5000);
  max_days = setting_number(settings, "max_days", 31, 1, 3650);
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8)))
    return say("The address of InfluxDB is missing in the settings of the package.");
  size_t n = strlen(address);
  while (n && address[n - 1] == '/') ((char *)address)[--n] = 0;

  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  static const char *tools[] = {"server.info", "buckets.list",   "measurements.list", "schema.get",
                                "tags.values", "data.query",     "query.influxql",    "data.write",
                                "data.delete", "setup.change"};
  int known = 0;
  for (size_t i = 0; i < sizeof tools / sizeof tools[0]; i++) known |= !strcmp(tools[i], tool);
  if (!known) return fail("Unknown tool.");

  const char *setting = json_str(settings, "version", "auto");
  int32_t found = detect(strcmp(setting, "auto") ? setting : NULL);
  if (found == -101)
    return say("This does not look like InfluxDB 1, 2 or 3: neither /health nor /ping named a version. Check the "
               "address, or choose the version in the settings of the package.");
  if (found) return explain(found, NULL);
  if (version == 2 && !(token && *token))
    return say("InfluxDB 2 needs a token. Set a read-only token in the settings of the package.");

  int preview = json_true(call, "preview");
  if (!strcmp(tool, "data.write")) return data_write(in, preview);
  if (!strcmp(tool, "data.delete")) return data_delete(in, preview);
  if (!strcmp(tool, "setup.change")) return setup_change(in, preview);
  if (!strcmp(tool, "server.info")) return server_info();
  if (!strcmp(tool, "buckets.list")) return buckets_list();
  if (!strcmp(tool, "measurements.list")) return measurements_list(in);
  if (!strcmp(tool, "schema.get")) return schema_get(in);
  if (!strcmp(tool, "tags.values")) return tags_values(in);
  if (!strcmp(tool, "data.query")) return data_query(in);
  return query_influxql(in);
}
