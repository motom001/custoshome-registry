/* Shared by the files of the EMQX package of CustosHome. */
#ifndef EMQX_H
#define EMQX_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "kit.h"

/* The app keeps 64,000 characters of a result; keep room for the closing line. */
#define ANSWER_MAX 60000
/* How much of a payload a list shows. */
#define SHORT 300

/* ---- main.c: answers ---- */
int32_t finish(kit_text *t);
int32_t say(const char *text);
int32_t refuse(const char *format, ...) KIT_PRINTF(1, 2); /* could not do its job; marked as failed */
int32_t explain(int32_t status);                          /* refuse, for a status of `api` */

/* ---- main.c: JSON ---- */
const char *str(const kit_json *object, const char *key, const char *otherwise);
double num(const kit_json *object, const char *key, double otherwise);
int on(const kit_json *object, const char *key);
const kit_json *items(const kit_json *list); /* the first entry; NULL when it is empty or no list */
int one_of(const char *s, const char *const *words);
int contains(const char *text, const char *part); /* ignores the case of ASCII letters */
const char *plural(double n, const char *one, const char *many);
void add_time(kit_text *t, const char *iso); /* "2026-12-29 19:36 UTC" */

/* ---- main.c: the API of EMQX ---- */
/* The parsed answer (NULL without one, or when it failed); *status is the HTTP status, < 0 as in ABI.md, -100 not JSON. */
kit_json *api(const char *method, const char *path, const char *body, int32_t *status);
kit_json *get(const char *path, int32_t *status);
/* Every page of a list: calls `each` for its entries until it returns 0. 0, or the status that failed. */
typedef int (*each_fn)(const kit_json *entry, void *context);
int32_t pages(const char *path, each_fn each, void *context);
void add_escaped(kit_text *t, const char *part); /* one part of a path or query */

/* ---- topics.c ---- */
int topic_fits(const char *filter, const char *topic); /* by the rules of MQTT, shared subscriptions included */
const char *topic_problem(const char *topic, int filter); /* NULL when it is good */
typedef struct {
  char *client, *filter;
  int qos;
} subscription;
typedef struct {
  subscription *list;
  int count, room;
} subscriptions;
int32_t load_subscriptions(subscriptions *s);
/* "2 clients would get it: a (home/#), b (home/+)" */
void add_listeners(kit_text *t, const subscriptions *s, const char *topic);
int listeners(const subscriptions *s, const char *topic);

/* ---- payload.c ---- */
/* The bytes of a payload in base64; ends with a zero byte. NULL when it is none. */
char *decode(const char *base64, size_t *len);
/* One line for a person: secrets masked, binary data only named, at most `max` bytes. */
void add_payload(kit_text *t, const char *topic, const char *bytes, size_t len, size_t max);
/* A retained message; NULL with *status set (404: there is none). */
kit_json *retained(const char *topic, int32_t *status);
void add_retained_payload(kit_text *t, const kit_json *message, size_t max);

/* ---- The tools ---- */
int32_t read_tool(const char *tool, const kit_json *in, int *known);
int32_t home_assistant_check(const kit_json *in);
int32_t topics_heard(const kit_json *in);
int32_t write_tool(const char *tool, const kit_json *in, int preview, int *known);

#endif
