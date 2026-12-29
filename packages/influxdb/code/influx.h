/* What main.c (reading) and change.c (writing, InfluxDB 1) share. */
#ifndef PKG_INFLUX_H
#define PKG_INFLUX_H

#include <stddef.h>
#include <stdint.h>

#include "json.h"

/* The result may hold at most 64,000 characters; keep room for the closing line. */
#define RESULT_MAX 60000
#define NAME_MAX_LEN 200

/* Text built piece by piece, up to RESULT_MAX; `cut` is set when something did not fit. Check it before sending
 * the text to InfluxDB. */
typedef struct {
  char *s;
  size_t len, cap;
  int cut;
} Text;

typedef struct {
  char *s;
  size_t len;
} Body;

extern int version; /* 1, 2 or 3 */

void put(Text *t, const char *s, size_t n);
void add(Text *t, const char *fmt, ...);
void query_part(Text *t, const char *s); /* percent-encoded */
void ql_ident(Text *t, const char *s);   /* "…" of InfluxQL */
void ql_str(Text *t, const char *s);     /* '…' of InfluxQL */
void value_text(Text *t, const JValue *v);
void time_text(Text *t, const char *iso);
void rfc3339(Text *t, int64_t sec);
void retention_text(Text *t, double seconds);

int32_t finish(Text *t);
int32_t finish_failed(Text *t);
int32_t say(const char *message);

int valid_name(const char *s);
int valid_value(const char *s);

int32_t http(const char *method, const char *path, const char *content_type, const char *accept, const char *body,
             Body *out);
const char *error_message(const Body *b);
int32_t explain(int32_t status, const char *message);

JValue *influxql(const char *db, const char *q, int32_t *status, const char **message);
JValue *statement(const JValue *answer, int i);
int column_of(const JValue *series, const char *name);
JValue *cell(const JValue *row, int i);
int count(const JValue *array);
int show_column(const JValue *result, const char *column, const char ***names);

int digits(const char *s, int n, int *out);
int64_t duration(const char *s);
double go_duration(const char *s);
int point(const char *s, int64_t now, int64_t *out);
int64_t now_seconds(void);

/* change.c: the tools that change something. With preview they only read and say what would happen. */
int32_t data_write(const JValue *input, int preview);
int32_t data_delete(const JValue *input, int preview);
int32_t setup_change(const JValue *input, int preview);

#endif
