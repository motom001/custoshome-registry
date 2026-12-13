/*
 * A small JSON reader for the npm package: parses a whole document into a tree and finds values by key.
 * Enough for the answers of the API of Nginx Proxy Manager and the call JSON of the app; no writing, no streaming.
 * Memory is never freed: every call runs in a fresh module instance.
 */
#ifndef PKG_JSON_H
#define PKG_JSON_H

#include <stddef.h>
#include <stdint.h>

typedef enum { J_NULL, J_FALSE, J_TRUE, J_NUMBER, J_STRING, J_ARRAY, J_OBJECT } JType;

typedef struct JValue JValue;
struct JValue {
  JType type;
  double number;
  char *string; /* J_STRING: decoded, zero-terminated */
  char *key;    /* inside an object: this member's key */
  JValue *child; /* J_ARRAY, J_OBJECT: first element */
  JValue *next;  /* next element of the parent */
};

/* Parses text of length len; NULL if it is not JSON. */
JValue *json_parse(const char *text, size_t len);
/* The member of an object, or NULL. */
JValue *json_get(const JValue *object, const char *key);
/* The string of a member, or fallback. */
const char *json_str(const JValue *object, const char *key, const char *fallback);
/* The number of a member, or fallback. */
double json_num(const JValue *object, const char *key, double fallback);
/* Whether a member is true. */
int json_true(const JValue *object, const char *key);

#endif
