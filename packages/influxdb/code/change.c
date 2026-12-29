/*
 * The tools that change something, for InfluxDB 1: data.write, data.delete and setup.change.
 *
 * Every statement is built here from checked names; there is no raw statement that writes. A preview asks only
 * through GET /query, on which InfluxDB runs nothing but SELECT and SHOW. The real call checks the same things
 * again and then sends one POST, so nothing is changed when an entry does not fit.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "influx.h"

#define MAX_POINTS 500
#define MAX_KEYS 30
#define MAX_POLICIES 50
#define SHOWN 20

/* ---- Asking and changing ---- */

/* Runs InfluxQL that reads; NULL when it failed, then the answer is already said. */
static JValue *ask(const char *db, const char *q) {
  int32_t status;
  const char *message;
  JValue *v = influxql(db, q, &status, &message);
  if (!v) {
    explain(status, message);
    return NULL;
  }
  int n = count(json_get(v, "results"));
  for (int i = 0; i < n; i++) {
    const char *error = json_str(statement(v, i), "error", NULL);
    if (error) {
      explain(400, error);
      return NULL;
    }
  }
  return v;
}

/* Runs one statement that changes something, through POST /query. 1 if it went through, else the answer is said. */
static int change(const char *db, const Text *q) {
  if (q->cut || !q->s) {
    say("The statement is too long.");
    return 0;
  }
  Text body = {0};
  if (db) {
    add(&body, "db=");
    query_part(&body, db);
    add(&body, "&");
  }
  add(&body, "q=");
  query_part(&body, q->s);
  if (body.cut) {
    say("The statement is too long.");
    return 0;
  }
  Body b;
  int32_t status = http("POST", "/query", "application/x-www-form-urlencoded", "application/json", body.s, &b);
  if (status != 200) {
    explain(status, error_message(&b));
    return 0;
  }
  JValue *v = json_parse(b.s, b.len);
  if (!v) {
    explain(-100, NULL);
    return 0;
  }
  const char *error = json_str(v, "error", NULL);
  if (!error) error = json_str(statement(v, 0), "error", NULL);
  if (error) {
    explain(400, error);
    return 0;
  }
  return 1;
}

static JValue *first_series(const JValue *result) {
  JValue *s = json_get(result, "series");
  return s && s->type == J_ARRAY ? s->child : NULL;
}

static JValue *first_of(const JValue *list) { return list && list->type == J_ARRAY ? list->child : NULL; }

static const char *cell_str(const JValue *row, int i, const char *fallback) {
  JValue *c = i < 0 ? NULL : cell(row, i);
  return c && c->type == J_STRING ? c->string : fallback;
}

/* ---- Retention policies ---- */

typedef struct {
  const char *name;
  double keeps; /* seconds, 0 = forever */
  double shard; /* seconds of one shard group */
  int standard; /* the default one */
} Policy;

typedef struct {
  Policy p[MAX_POLICIES];
  int n;
} Policies;

/* The retention policies of a database; 0 when it does not exist or cannot be read, then the answer is said. */
static int policies_of(const char *db, Policies *out) {
  Text q = {0};
  add(&q, "SHOW RETENTION POLICIES ON ");
  ql_ident(&q, db);
  JValue *v = ask(NULL, q.s);
  if (!v) return 0;
  out->n = 0;
  JValue *s = first_series(statement(v, 0));
  int cn = column_of(s, "name"), cd = column_of(s, "duration"), cs = column_of(s, "shardGroupDuration"),
      cdef = column_of(s, "default");
  for (JValue *row = first_of(json_get(s, "values")); row && out->n < MAX_POLICIES; row = row->next) {
    Policy *p = &out->p[out->n++];
    p->name = cell_str(row, cn, "?");
    p->keeps = go_duration(cell_str(row, cd, "0s"));
    p->shard = go_duration(cell_str(row, cs, "0s"));
    JValue *d = cdef < 0 ? NULL : cell(row, cdef);
    p->standard = d && d->type == J_TRUE;
  }
  return 1;
}

static const Policy *policy_named(const Policies *all, const char *name) {
  for (int i = 0; i < all->n; i++)
    if (!strcmp(all->p[i].name, name)) return &all->p[i];
  return NULL;
}

static int32_t no_policy(const Policies *all, const char *db, const char *name) {
  Text t = {0};
  if (name) add(&t, "%s has no retention policy named %s. It has: ", db, name);
  else add(&t, "%s has no default retention policy; name one with retention. It has: ", db);
  for (int i = 0; i < all->n; i++) add(&t, i ? ", %s" : "%s", all->p[i].name);
  if (!all->n) add(&t, "none");
  add(&t, ".");
  return finish_failed(&t);
}

/* The policy the input names (retention), or the default one; NULL when there is none, then the answer is said. */
static const Policy *policy_for(const Policies *all, const char *db, const char *name) {
  const Policy *p = NULL;
  if (name) p = policy_named(all, name);
  else
    for (int i = 0; i < all->n; i++)
      if (all->p[i].standard) p = &all->p[i];
  if (!p) no_policy(all, db, name);
  return p;
}

static void source(Text *t, const char *policy, const char *measurement) {
  ql_ident(t, policy);
  add(t, ".");
  ql_ident(t, measurement);
}

/* ---- data.write ---- */

typedef struct {
  const char *measurement;
  const JValue *tags[MAX_KEYS]; /* sorted by key, as InfluxDB likes them */
  int ntags;
  const JValue *fields;
  int64_t sec;
  int nano;
  size_t line, line_end; /* where its series (measurement and tags) stands in the line protocol */
} Point;

/* The fields a measurement has in one retention policy, with their types. */
typedef struct {
  const char *measurement;
  JValue *values;
  int key, type;
} Known;

/* A name or tag value that line protocol can carry unharmed: a backslash before a separator cannot be escaped. */
static int fits_line(const char *s) {
  for (const char *p = s; *p; p++)
    if (*p == '\\' && (p[1] == 0 || p[1] == ',' || p[1] == '=' || p[1] == ' ' || p[1] == '"' || p[1] == '\\'))
      return 0;
  return 1;
}

static void line_name(Text *t, const char *s, int equals) {
  for (const char *p = s; *p; p++) {
    if (*p == ',' || *p == ' ' || (equals && *p == '=')) put(t, "\\", 1);
    put(t, p, 1);
  }
}

static void number_text(Text *t, double n) {
  char s[40];
  snprintf(s, sizeof s, "%.15g", n);
  if (strtod(s, NULL) != n) snprintf(s, sizeof s, "%.17g", n);
  add(t, "%s", s);
}

/* A point in time with its fraction of a second, up to nanoseconds. */
static int exact(const char *s, int64_t now, int64_t *sec, int *nano) {
  if (!point(s, now, sec)) return 0;
  *nano = 0;
  const char *dot = strchr(s, '.');
  if (!dot) return 1;
  int n = 0, d = 0;
  for (const char *p = dot + 1; *p >= '0' && *p <= '9'; p++) {
    if (++d > 9) return 0;
    n = n * 10 + (*p - '0');
  }
  if (!d) return 0;
  for (; d < 9; d++) n *= 10;
  *nano = n;
  return 1;
}

static void when_text(Text *t, int64_t sec, int nano) {
  Text iso = {0};
  rfc3339(&iso, sec);
  if (nano) {
    iso.len--; /* the Z */
    add(&iso, ".%09dZ", nano);
  }
  time_text(t, iso.s);
}

static void tags_text(Text *t, const Point *p) {
  for (int i = 0; i < p->ntags; i++) add(t, "%s%s=%s", i ? ", " : " (", p->tags[i]->key, p->tags[i]->string);
  if (p->ntags) add(t, ")");
}

static int32_t bad_point(int i, const char *why, const char *name) {
  Text t = {0};
  add(&t, "Point %d: %s", i + 1, why);
  if (name) {
    add(&t, " (%s)", name);
  }
  add(&t, ". Nothing was written.");
  return finish_failed(&t);
}

/* Reads one point; 0 when it does not fit, then the answer is said. */
static int read_point(const JValue *in, int i, int64_t now, Point *p) {
  memset(p, 0, sizeof *p);
  p->measurement = json_str(in, "measurement", NULL);
  if (!valid_name(p->measurement) || !fits_line(p->measurement) || p->measurement[0] == '#')
    return bad_point(i, "measurement must be a name of 1 to 200 characters, not starting with #", NULL), 0;
  JValue *tags = json_get(in, "tags");
  for (JValue *g = tags && tags->type == J_OBJECT ? tags->child : NULL; g; g = g->next) {
    if (!valid_name(g->key) || !fits_line(g->key) || !strcmp(g->key, "time"))
      return bad_point(i, "this tag key is not possible", g->key), 0;
    if (g->type != J_STRING || !valid_name(g->string) || !fits_line(g->string))
      return bad_point(i, "a tag needs a text of 1 to 200 characters that does not end with a backslash", g->key), 0;
    if (p->ntags == MAX_KEYS) return bad_point(i, "too many tags", NULL), 0;
    int at = p->ntags++;
    while (at && strcmp(p->tags[at - 1]->key, g->key) > 0) {
      p->tags[at] = p->tags[at - 1];
      at--;
    }
    if (at && !strcmp(p->tags[at - 1]->key, g->key)) return bad_point(i, "a tag comes twice", g->key), 0;
    p->tags[at] = g;
  }
  p->fields = json_get(in, "fields");
  if (!p->fields || p->fields->type != J_OBJECT || !p->fields->child)
    return bad_point(i, "fields needs at least one value", NULL), 0;
  int n = 0;
  for (JValue *f = p->fields->child; f; f = f->next) {
    if (++n > MAX_KEYS) return bad_point(i, "too many fields", NULL), 0;
    if (!valid_name(f->key) || !fits_line(f->key) || !strcmp(f->key, "time"))
      return bad_point(i, "this field name is not possible", f->key), 0;
    if (f->type != J_NUMBER && f->type != J_STRING && f->type != J_TRUE && f->type != J_FALSE)
      return bad_point(i, "a field takes a number, a text, true or false", f->key), 0;
    for (int k = 0; k < p->ntags; k++)
      if (!strcmp(p->tags[k]->key, f->key)) return bad_point(i, "this name is a tag and a field", f->key), 0;
  }
  const char *time = json_str(in, "time", NULL);
  if (!time) p->sec = now;
  else if (!exact(time, now, &p->sec, &p->nano))
    return bad_point(i, "time must be a time such as -1h, 2026-12-01T08:00:00Z or 2026-12-01T08:00:00.123Z", NULL), 0;
  /* What fits into 64 bits of nanoseconds. */
  if (p->sec < -9000000000LL || p->sec > 9000000000LL) return bad_point(i, "time is out of range", NULL), 0;
  return 1;
}

/* The fields of the measurement of a point, asked once for each measurement; NULL when that failed. */
static Known *known_fields(Known *known, int *n, const char *db, const char *policy, const char *measurement) {
  for (int i = 0; i < *n; i++)
    if (!strcmp(known[i].measurement, measurement)) return &known[i];
  Text q = {0};
  add(&q, "SHOW FIELD KEYS FROM ");
  source(&q, policy, measurement);
  JValue *v = ask(db, q.s);
  if (!v) return NULL;
  Known *k = &known[(*n)++];
  JValue *s = first_series(statement(v, 0));
  k->measurement = measurement;
  k->values = json_get(s, "values");
  k->key = column_of(s, "fieldKey");
  k->type = column_of(s, "fieldType");
  return k;
}

static const char *type_of(const Known *k, const char *field) {
  for (JValue *row = first_of(k->values); row; row = row->next)
    if (!strcmp(cell_str(row, k->key, ""), field)) return cell_str(row, k->type, NULL);
  return NULL;
}

/* The fields of a point in line protocol, in the types the measurement has; 0 when one does not fit. */
static int line_fields(Text *t, const Point *p, int i, const Known *k) {
  for (const JValue *f = p->fields->child; f; f = f->next) {
    const char *type = type_of(k, f->key);
    const char *own = f->type == J_NUMBER ? "float" : f->type == J_STRING ? "string" : "boolean";
    int whole = type && f->type == J_NUMBER && (!strcmp(type, "integer") || !strcmp(type, "unsigned"));
    if (type && !whole && strcmp(type, own)) {
      Text why = {0};
      add(&why, "the field %s holds %s values, this one is a %s", f->key, type, own);
      return bad_point(i, why.s, NULL), 0;
    }
    if (whole && (floor(f->number) != f->number || fabs(f->number) > 9007199254740992.0 ||
                  (*type == 'u' && f->number < 0)))
      return bad_point(i, "this field takes only whole numbers", f->key), 0;
    if (f != p->fields->child) add(t, ",");
    line_name(t, f->key, 1);
    add(t, "=");
    if (f->type == J_NUMBER) {
      if (whole) add(t, "%.0f%c", f->number, *type == 'u' ? 'u' : 'i');
      else number_text(t, f->number);
    } else if (f->type == J_STRING) {
      add(t, "\"");
      for (const char *c = f->string; *c; c++) {
        if (*c == '"' || *c == '\\') put(t, "\\", 1);
        put(t, c, 1);
      }
      add(t, "\"");
    } else
      add(t, f->type == J_TRUE ? "true" : "false");
  }
  return 1;
}

/* The row InfluxDB has at the time of a point in the same series, from an answer grouped by every tag. */
static JValue *same_point(const JValue *result, const Point *p, JValue **columns) {
  for (JValue *s = first_series(result); s; s = s->next) {
    JValue *tags = json_get(s, "tags");
    int set = 0;
    for (JValue *g = tags && tags->type == J_OBJECT ? tags->child : NULL; g; g = g->next)
      set += g->type == J_STRING && *g->string;
    if (set != p->ntags) continue; /* a series with more tags */
    *columns = json_get(s, "columns");
    return first_of(json_get(s, "values"));
  }
  return NULL;
}

/* What would be overwritten, for each point shown; NULL when the question failed. */
static JValue *existing(const char *db, const char *policy, const Point *points, int n) {
  Text q = {0};
  for (int i = 0; i < n; i++) {
    const Point *p = &points[i];
    add(&q, i ? "; SELECT * FROM " : "SELECT * FROM ");
    source(&q, policy, p->measurement);
    add(&q, " WHERE time = %lld", (long long)(p->sec * 1000000000LL + p->nano));
    for (int k = 0; k < p->ntags; k++) {
      add(&q, " AND ");
      ql_ident(&q, p->tags[k]->key);
      add(&q, " = ");
      ql_str(&q, p->tags[k]->string);
    }
    add(&q, " GROUP BY *");
  }
  if (q.cut) {
    say("These points are too long to look up at once. Send fewer.");
    return NULL;
  }
  return ask(db, q.s);
}

static void point_text(Text *t, const Point *p) {
  add(t, "- %s", p->measurement);
  tags_text(t, p);
  add(t, " ");
  when_text(t, p->sec, p->nano);
  add(t, ": ");
  for (const JValue *f = p->fields->child; f; f = f->next) {
    add(t, f == p->fields->child ? "%s=" : ", %s=", f->key);
    value_text(t, f);
  }
}

/* What a point does to the row that is there. */
static void overwrite_text(Text *t, const Point *p, const JValue *row, const JValue *columns) {
  int any = 0;
  int i = 0;
  for (JValue *c = first_of(columns); c; c = c->next, i++) {
    if (c->type != J_STRING || !json_get(p->fields, c->string)) continue;
    JValue *old = cell(row, i);
    if (!old || old->type == J_NULL) continue;
    add(t, any ? ", %s=" : " (overwrites %s=", c->string);
    value_text(t, old);
    any = 1;
  }
  add(t, any ? ")" : " (added to a point that is there)");
}

static int only_1(void) {
  if (version == 1) return 1;
  say("Changing something works only with InfluxDB 1 so far; InfluxDB 2 and 3 can only be read.");
  return 0;
}

int32_t data_write(const JValue *input, int preview) {
  if (!only_1()) return 0;
  const char *db = json_str(input, "bucket", NULL), *retention = json_str(input, "retention", NULL);
  if (!valid_name(db)) return say("Give the name of a database (bucket).");
  if (retention && !valid_name(retention)) return say("retention must be the name of a retention policy.");
  JValue *list = json_get(input, "points");
  int n = count(list);
  if (!n) return say("Give at least one point (points).");
  if (n > MAX_POINTS) return say("At most 500 points at once.");
  Point *points = calloc((size_t)n, sizeof *points);
  Known *known = calloc((size_t)n, sizeof *known);
  if (!points || !known) return say("There is not enough memory for so many points.");
  int64_t now = now_seconds();
  int i = 0;
  for (JValue *in = list->child; in; in = in->next, i++)
    if (!read_point(in, i, now, &points[i])) return 0;

  Policies all;
  if (!policies_of(db, &all)) return 0;
  const Policy *policy = policy_for(&all, db, retention);
  if (!policy) return 0;

  Text lines = {0};
  int nknown = 0;
  for (i = 0; i < n; i++) {
    Point *p = &points[i];
    if (policy->keeps > 0 && (double)(now - p->sec) >= policy->keeps) {
      Text why = {0};
      add(&why, "it is older than the retention policy %s keeps data, InfluxDB would drop it", policy->name);
      return bad_point(i, why.s, NULL);
    }
    Known *k = known_fields(known, &nknown, db, policy->name, p->measurement);
    if (!k) return 0;
    p->line = lines.len;
    line_name(&lines, p->measurement, 0);
    for (int g = 0; g < p->ntags; g++) {
      add(&lines, ",");
      line_name(&lines, p->tags[g]->key, 1);
      add(&lines, "=");
      line_name(&lines, p->tags[g]->string, 1);
    }
    p->line_end = lines.len;
    add(&lines, " ");
    if (!line_fields(&lines, p, i, k)) return 0;
    add(&lines, " %lld\n", (long long)(p->sec * 1000000000LL + p->nano));
    if (lines.cut) return say("These points are too long for one call. Send fewer. Nothing was written.");
    for (int j = 0; j < i; j++) {
      const Point *o = &points[j];
      if (o->sec == p->sec && o->nano == p->nano && o->line_end - o->line == p->line_end - p->line &&
          !memcmp(lines.s + o->line, lines.s + p->line, p->line_end - p->line))
        return bad_point(i, "an earlier point has the same measurement, tags and time and would be overwritten; give "
                            "each its own time",
                         NULL);
    }
  }

  Text t = {0};
  if (!preview) {
    Text path = {0};
    add(&path, "/write?db=");
    query_part(&path, db);
    add(&path, "&rp=");
    query_part(&path, policy->name);
    add(&path, "&precision=ns");
    Body b;
    int32_t status = http("POST", path.s, "text/plain; charset=utf-8", "application/json", lines.s, &b);
    if (status != 204 && status != 200) return explain(status, error_message(&b));
    add(&t, "Wrote %d %s to %s (retention policy %s).\n", n, n == 1 ? "point" : "points", db, policy->name);
    for (i = 0; i < n && i < SHOWN; i++) {
      point_text(&t, &points[i]);
      add(&t, "\n");
    }
    if (n > SHOWN) add(&t, "… and %d more\n", n - SHOWN);
    return finish(&t);
  }

  int shown = n < SHOWN ? n : SHOWN;
  JValue *old = existing(db, policy->name, points, shown);
  if (!old) return 0;
  add(&t, "This would write %d %s to %s (retention policy %s), times in UTC:\n", n, n == 1 ? "point" : "points", db,
      policy->name);
  for (i = 0; i < shown; i++) {
    point_text(&t, &points[i]);
    JValue *columns = NULL, *row = same_point(statement(old, i), &points[i], &columns);
    if (row) overwrite_text(&t, &points[i], row, columns);
    add(&t, "\n");
  }
  if (n > shown)
    add(&t, "… and %d more, not checked one by one: a value at the same time in the same series is overwritten.\n",
        n - shown);
  for (int k = 0; k < nknown; k++) {
    if (!known[k].values) {
      add(&t, "New measurement: %s\n", known[k].measurement);
      continue;
    }
    for (i = 0; i < n; i++) {
      if (strcmp(points[i].measurement, known[k].measurement)) continue;
      for (const JValue *f = points[i].fields->child; f; f = f->next) {
        if (type_of(&known[k], f->key)) continue;
        int before = 0;
        for (int j = 0; j < i; j++)
          before |= !strcmp(points[j].measurement, points[i].measurement) && json_get(points[j].fields, f->key);
        if (!before) add(&t, "New field in %s: %s\n", known[k].measurement, f->key);
      }
    }
  }
  return finish(&t);
}

/* ---- Counting what goes ---- */

/* Adds one line with the number of values of each field; the largest number, or -1 when the question failed. */
static double count_line(Text *t, const char *db, const char *policy, const char *measurement, const char *where) {
  Text q = {0};
  add(&q, "SELECT COUNT(*) FROM ");
  source(&q, policy, measurement);
  if (where) add(&q, " WHERE %s", where);
  JValue *v = ask(db, q.s);
  if (!v) return -1;
  JValue *s = first_series(statement(v, 0));
  JValue *row = first_of(json_get(s, "values"));
  if (!row) return 0;
  double most = 0;
  int i = 0, any = 0;
  add(t, "- retention policy %s, values per field:", policy);
  for (JValue *c = first_of(json_get(s, "columns")); c; c = c->next, i++) {
    JValue *x = cell(row, i);
    if (c->type != J_STRING || strncmp(c->string, "count_", 6) || !x || x->type != J_NUMBER || x->number <= 0)
      continue;
    add(t, any ? ", %s (%.0f)" : " %s (%.0f)", c->string + 6, x->number);
    any = 1;
    if (x->number > most) most = x->number;
  }
  add(t, any ? "\n" : " nothing\n");
  return most;
}

/* ---- data.delete ---- */

int32_t data_delete(const JValue *input, int preview) {
  if (!only_1()) return 0;
  const char *db = json_str(input, "bucket", NULL), *measurement = json_str(input, "measurement", NULL),
             *retention = json_str(input, "retention", NULL);
  if (!valid_name(db)) return say("Give the name of a database (bucket).");
  if (!valid_name(measurement)) return say("Give the name of a measurement (measurement).");
  if (retention && !valid_name(retention)) return say("retention must be the name of a retention policy.");
  int64_t now = now_seconds(), start, stop = now;
  if (!point(json_str(input, "start", NULL), now, &start))
    return say("start must be a time such as -1h, -7d, 2026-12-01 or 2026-12-01T08:00:00Z.");
  const char *end = json_str(input, "stop", NULL);
  if (end && !point(end, now, &stop))
    return say("stop must be a time such as -1h, now, 2026-12-02 or 2026-12-02T08:00:00Z.");
  if (stop <= start) return say("start must lie before stop.");

  Policies all;
  if (!policies_of(db, &all)) return 0;
  if (retention && !policy_named(&all, retention)) return no_policy(&all, db, retention);

  Text where = {0};
  add(&where, "time >= '");
  rfc3339(&where, start);
  add(&where, "' AND time < '");
  rfc3339(&where, stop);
  add(&where, "'");
  JValue *tags = json_get(input, "where");
  if (tags && tags->type == J_OBJECT && tags->child) {
    Text q = {0};
    add(&q, "SHOW TAG KEYS FROM ");
    ql_ident(&q, measurement);
    JValue *v = ask(db, q.s);
    if (!v) return 0;
    const char **keys;
    int nkeys = show_column(statement(v, 0), "tagKey", &keys);
    for (JValue *g = tags->child; g; g = g->next) {
      /* An empty value would match every series without the tag. */
      if (g->type != J_STRING || !valid_name(g->string))
        return say("where takes tag keys with texts of 1 to 200 characters.");
      int found = 0;
      for (int i = 0; i < nkeys; i++) found |= !strcmp(keys[i], g->key);
      if (!found) {
        Text t = {0};
        add(&t, "%s has no tag named %s; only tags can choose what is deleted, not fields. schema.get shows the tags.",
            measurement, g->key);
        return finish_failed(&t);
      }
      add(&where, " AND ");
      ql_ident(&where, g->key);
      add(&where, " = ");
      ql_str(&where, g->string);
    }
  }
  if (where.cut) return say("The conditions are too long.");

  Text counts = {0};
  double most = 0;
  for (int i = 0; i < all.n; i++) {
    if (retention && strcmp(all.p[i].name, retention)) continue;
    double c = count_line(&counts, db, all.p[i].name, measurement, where.s);
    if (c < 0) return 0;
    if (c > most) most = c;
  }
  Text t = {0};
  if (!preview && most > 0) {
    Text q = {0};
    add(&q, "DELETE FROM ");
    if (retention) source(&q, retention, measurement);
    else ql_ident(&q, measurement);
    add(&q, " WHERE %s", where.s);
    if (!change(db, &q)) return 0;
  }
  if (most <= 0) add(&t, "There is nothing to delete: %s in %s holds no values", measurement, db);
  else add(&t, preview ? "This would delete from %s in %s" : "Deleted from %s in %s", measurement, db);
  add(&t, ", ");
  when_text(&t, start, 0);
  add(&t, " to ");
  when_text(&t, stop, 0);
  add(&t, " UTC");
  for (JValue *g = tags && tags->type == J_OBJECT ? tags->child : NULL; g; g = g->next)
    add(&t, ", %s=%s", g->key, g->string);
  if (most <= 0) {
    add(&t, ".");
    return finish(&t);
  }
  add(&t, ":\n%s", counts.s ? counts.s : "");
  if (preview) add(&t, "Whole points go, with every field. This cannot be undone.\n");
  return finish(&t);
}

/* ---- setup.change ---- */

/* A length data is kept: 30d, 52w, or forever. In InfluxQL and in seconds; 0 when it is none. */
static int keep_input(const JValue *input, const char **text, double *seconds) {
  const char *s = json_str(input, "duration", NULL);
  if (!s) return 0;
  if (!strcmp(s, "forever")) {
    *text = "INF";
    *seconds = 0;
    return 1;
  }
  int64_t d = duration(s);
  if (d < 3600) return 0;
  *text = s;
  *seconds = (double)d;
  return 1;
}

static const char KEEP[] = "duration must be a length of at least an hour, such as 24h, 30d or 520w, or forever.";

/* When the newest value of a measurement is from, for each policy. 0 when the question failed. */
static int newest_lines(Text *t, const char *db, const Policies *all, const char *measurement, int *found) {
  *found = 0;
  for (int i = 0; i < all->n; i++) {
    Text q = {0};
    add(&q, "SELECT * FROM ");
    source(&q, all->p[i].name, measurement);
    add(&q, " ORDER BY time DESC LIMIT 1");
    JValue *v = ask(db, q.s);
    if (!v) return 0;
    JValue *s = first_series(statement(v, 0));
    JValue *row = first_of(json_get(s, "values"));
    if (!row) continue;
    *found = 1;
    add(t, "- retention policy %s: newest value ", all->p[i].name);
    time_text(t, cell_str(row, 0, "?"));
    add(t, " UTC\n");
  }
  return 1;
}

/* The names of all measurements of a database; -1 when the question failed. */
static int measurements_of(const char *db, const char ***names) {
  JValue *v = ask(db, "SHOW MEASUREMENTS");
  return v ? show_column(statement(v, 0), "name", names) : -1;
}

/* The text of a continuous query; "" when there is none, NULL when the question failed. */
static const char *continuous_query(const char *db, const char *name) {
  JValue *v = ask(NULL, "SHOW CONTINUOUS QUERIES");
  if (!v) return NULL;
  for (JValue *s = first_series(statement(v, 0)); s; s = s->next) {
    if (strcmp(json_str(s, "name", ""), db)) continue;
    int cn = column_of(s, "name"), cq = column_of(s, "query");
    for (JValue *row = first_of(json_get(s, "values")); row; row = row->next)
      if (!strcmp(cell_str(row, cn, ""), name)) return cell_str(row, cq, "?");
  }
  return "";
}

/* The statement of continuous_query_create; NULL when fine, else what is wrong. */
static const char *build_continuous(const JValue *input, const char *db, const char *name, const Policies *all,
                                    const char *from, Text *q) {
  const char *to = json_str(input, "to_retention", NULL), *measurement = json_str(input, "measurement", NULL),
             *every = json_str(input, "every", NULL), *fn = json_str(input, "fn", "mean");
  if (!to || !policy_named(all, to)) return "to_retention must name a retention policy of the database.";
  if (!strcmp(from, to)) return "to_retention must be another retention policy than the one it reads from.";
  if (measurement && !valid_name(measurement)) return "measurement must be a name of 1 to 200 characters.";
  if (!every || !duration(every)) return "every must be a length such as 5m, 1h or 1d.";
  static const char *fns[] = {"mean", "median", "min", "max", "sum", "count", "first", "last"};
  int known = 0;
  for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++) known |= !strcmp(fns[i], fn);
  if (!known) return "fn must be one of mean, median, min, max, sum, count, first, last.";
  JValue *fields = json_get(input, "fields");
  if (!count(fields)) return "Give the fields to condense (fields), e.g. [\"value\"].";
  add(q, "CREATE CONTINUOUS QUERY ");
  ql_ident(q, name);
  add(q, " ON ");
  ql_ident(q, db);
  add(q, " BEGIN SELECT ");
  for (JValue *f = fields->child; f; f = f->next) {
    if (f->type != J_STRING || !valid_name(f->string)) return "Each field must be a name of 1 to 200 characters.";
    add(q, f == fields->child ? "%s(" : ", %s(", fn);
    ql_ident(q, f->string);
    add(q, ") AS ");
    ql_ident(q, f->string);
  }
  add(q, " INTO ");
  ql_ident(q, db);
  add(q, ".");
  ql_ident(q, to);
  add(q, ".");
  if (measurement) ql_ident(q, measurement);
  else add(q, ":MEASUREMENT");
  add(q, " FROM ");
  ql_ident(q, db);
  add(q, ".");
  ql_ident(q, from);
  add(q, ".");
  if (measurement) ql_ident(q, measurement);
  else add(q, "/.*/");
  add(q, " GROUP BY time(%s), * END", every);
  return NULL;
}

int32_t setup_change(const JValue *input, int preview) {
  if (!only_1()) return 0;
  const char *action = json_str(input, "action", ""), *db = json_str(input, "bucket", NULL),
             *name = json_str(input, "name", NULL), *retention = json_str(input, "retention", NULL),
             *measurement = json_str(input, "measurement", NULL), *keep = NULL;
  double seconds = 0;
  if (!valid_name(db)) return say("Give the name of the database (bucket).");
  if (!strcmp(db, "_internal")) return say("_internal belongs to InfluxDB itself; the package does not change it.");
  if (retention && !valid_name(retention)) return say("retention must be the name of a retention policy.");
  if (json_get(input, "duration") && !keep_input(input, &keep, &seconds)) return say(KEEP);

  Text q = {0}, t = {0}; /* the statement, and what it does */
  Policies all = {0};

  if (!strcmp(action, "database_create")) {
    JValue *v = ask(NULL, "SHOW DATABASES");
    if (!v) return 0;
    const char **names;
    int n = show_column(statement(v, 0), "name", &names);
    for (int i = 0; i < n; i++)
      if (!strcmp(names[i], db)) {
        add(&t, "There is already a database named %s.", db);
        return finish_failed(&t);
      }
    add(&q, "CREATE DATABASE ");
    ql_ident(&q, db);
    if (keep) add(&q, " WITH DURATION %s", keep);
    add(&t, "Create the database %s; it ", db);
    retention_text(&t, seconds);
    add(&t, ".\n");
  } else {
    if (!policies_of(db, &all)) return 0;
    if (!strcmp(action, "database_delete")) {
      const char **names;
      int n = measurements_of(db, &names);
      if (n < 0) return 0;
      add(&q, "DROP DATABASE ");
      ql_ident(&q, db);
      add(&t, "Delete the database %s with everything in it: %d %s", db, n, n == 1 ? "measurement" : "measurements");
      for (int i = 0; i < n && i < SHOWN; i++) add(&t, i ? ", %s" : " (%s", names[i]);
      if (n) add(&t, n > SHOWN ? ", …)" : ")");
      add(&t, ", %d %s. This cannot be undone.\n", all.n, all.n == 1 ? "retention policy" : "retention policies");
    } else if (!strcmp(action, "measurement_delete")) {
      if (!valid_name(measurement)) return say("Give the name of a measurement (measurement).");
      Text lines = {0};
      int found;
      if (!newest_lines(&lines, db, &all, measurement, &found)) return 0;
      if (!found) {
        add(&t, "There is no measurement named %s in %s.", measurement, db);
        return finish_failed(&t);
      }
      add(&q, "DROP MEASUREMENT ");
      ql_ident(&q, measurement);
      add(&t, "Delete the measurement %s of %s, all its values in every retention policy. This cannot be undone.\n%s",
          measurement, db, lines.s ? lines.s : "");
    } else if (!strcmp(action, "retention_create")) {
      if (!retention) return say("Give the name of the new retention policy (retention).");
      if (!keep) return say(KEEP);
      if (policy_named(&all, retention)) {
        add(&t, "%s already has a retention policy named %s.", db, retention);
        return finish_failed(&t);
      }
      add(&q, "CREATE RETENTION POLICY ");
      ql_ident(&q, retention);
      add(&q, " ON ");
      ql_ident(&q, db);
      add(&q, " DURATION %s REPLICATION 1", keep);
      add(&t, "Create the retention policy %s in %s; it ", retention, db);
      retention_text(&t, seconds);
      add(&t, ".\n");
    } else if (!strcmp(action, "retention_update") || !strcmp(action, "retention_delete")) {
      if (!retention) return say("Give the name of the retention policy (retention).");
      const Policy *p = policy_named(&all, retention);
      if (!p) return no_policy(&all, db, retention);
      if (!strcmp(action, "retention_delete")) {
        if (p->standard) return say("This is the default retention policy. Make another one the default first.");
        add(&q, "DROP RETENTION POLICY ");
        ql_ident(&q, retention);
        add(&q, " ON ");
        ql_ident(&q, db);
        add(&t, "Delete the retention policy %s of %s with all data in it. This cannot be undone.\n", retention, db);
      } else {
        if (!keep && !json_true(input, "default")) return say("Give what should change: duration, or default true.");
        add(&q, "ALTER RETENTION POLICY ");
        ql_ident(&q, retention);
        add(&q, " ON ");
        ql_ident(&q, db);
        add(&t, "Change the retention policy %s of %s.\n", retention, db);
        if (keep) {
          add(&q, " DURATION %s", keep);
          /* A shard may not be longer than the data is kept; the lengths InfluxDB itself would choose. */
          if (seconds > 0 && p->shard > seconds)
            add(&q, " SHARD DURATION %s", seconds < 2 * 86400 ? "1h" : seconds < 180 * 86400 ? "1d" : "7d");
          add(&t, "Now it ");
          retention_text(&t, p->keeps);
          add(&t, "; then it ");
          retention_text(&t, seconds);
          add(&t, ".\n");
          if (seconds > 0 && (p->keeps <= 0 || seconds < p->keeps))
            add(&t, "InfluxDB deletes everything older by itself. This cannot be undone.\n");
        }
      }
    } else if (!strcmp(action, "continuous_query_create") || !strcmp(action, "continuous_query_delete")) {
      if (!valid_name(name)) return say("Give the name of the continuous query (name).");
      const char *old = continuous_query(db, name);
      if (!old) return 0;
      if (!strcmp(action, "continuous_query_create")) {
        if (*old) {
          add(&t, "%s already has a continuous query named %s.", db, name);
          return finish_failed(&t);
        }
        const Policy *from = policy_for(&all, db, retention);
        if (!from) return 0;
        const char *problem = build_continuous(input, db, name, &all, from->name, &q);
        if (problem) return say(problem);
        add(&t, "Create the continuous query %s in %s. It condenses new data from now on, not what is already there.\n",
            name, db);
      } else {
        if (!*old) {
          add(&t, "%s has no continuous query named %s.", db, name);
          return finish_failed(&t);
        }
        add(&q, "DROP CONTINUOUS QUERY ");
        ql_ident(&q, name);
        add(&q, " ON ");
        ql_ident(&q, db);
        add(&t, "Delete the continuous query %s of %s; what it wrote stays. It was:\n%s\n", name, db, old);
      }
    } else
      return say("Unknown action.");
  }
  if (json_true(input, "default") && !strncmp(action, "retention_", 10) && strcmp(action, "retention_delete")) {
    add(&q, " DEFAULT");
    add(&t, "It becomes the default: whoever names no retention policy writes and reads here from then on; older data "
            "stays in the old one and has to be asked for by name.\n");
  }
  if (q.cut) return say("The statement is too long.");
  if (!preview && !change(db, &q)) return 0;
  Text out = {0};
  add(&out, preview ? "This would happen:\n%s" : "Done.\n%s", t.s);
  add(&out, "Statement: %s\n", q.s);
  return finish(&out);
}
