/* Shared by the files of the MQTT package of CustosHome. */
#ifndef MQTT_H
#define MQTT_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "kit.h"

/* Text and data share the 64,000 characters of a result; quoting may double the text. */
#define TEXT_MAX 12000
#define DATA_MAX 38000
/* How much of a payload the text shows in a list. */
#define SHORT 300

/* ---- main.c: answers and settings ---- */
/* {"text": …, "data": …}; `failed` marks that the tool could not do its job. Frees both. */
int32_t finish(kit_text *text, kit_text *data, int failed);

typedef struct {
  char host[300];    /* host:port, as the log of CustosHome names it */
  int tls;
  const char *user, *password;
  char client[160];  /* the client id of this call, with its random end */
  const char *read, *write; /* allowed topics, one per line */
} settings;
extern settings set;

/* ---- topics.c ---- */
const char *topic_problem(const char *topic, int filter); /* NULL when it is good */
/* Whether everything `wanted` (a topic or a filter) stands for is covered by a filter of the list. */
int allowed(const char *list, const char *wanted);
/* Calls `each` for every entry of a list, trimmed, without empty lines. */
void entries(const char *list, void (*each)(const char *entry, void *context), void *context);
void add_entries(kit_text *t, const char *list); /* "a/#, b/c", or "none" */

/* ---- payload.c ---- */
typedef struct {
  char *text; /* NULL: binary or hidden as a whole, see `note` */
  const char *note;
  size_t bytes;
} payload;
payload payload_of(const char *topic, const char *bytes, size_t len);
void add_payload(kit_text *t, const payload *p, size_t max); /* one line for a person */

/* ---- wire.c: MQTT 5, or 3.1.1 when the broker knows nothing newer ---- */
enum {
  CONNECT = 1, CONNACK, PUBLISH, PUBACK, PUBREC, PUBREL, PUBCOMP, SUBSCRIBE, SUBACK, PINGREQ = 12, PINGRESP, DISCONNECT
};

typedef struct {
  int type, flags;
  const unsigned char *body;
  size_t len;
} packet;

typedef struct {
  int version; /* 5 or 4 (3.1.1) */
  int receive_max, max_qos, retain;
  double max_packet;
  int over;         /* the connection is gone */
  int refused; /* the broker said no to the sign-in; trying again does not help */
  char reason[300]; /* why, in words */
} connection;
extern connection broker;

int broker_open(void);  /* 1, or 0 with broker.reason */
void broker_close(void); /* a clean goodbye */
/* 1 a packet, 0 none within `ms`, -1 the connection is over. The packet lives until the next call. */
int broker_next(packet *p, int ms);
int broker_ping(void); /* sends one; 1, or 0 when the connection is over */
int broker_subscribe(const char *const *filters, size_t count); /* only asks; the SUBACK may come after messages */
int broker_subscribed(const packet *p, const char *const *filters, size_t count); /* 1, or 0 with broker.reason */
int broker_publish(const char *topic, const char *payload, size_t len, int qos, int retain, unsigned id);
int broker_release(unsigned id); /* the second half of QoS 2 */
size_t publish_size(const char *topic, size_t len, int qos);
/* The topic and payload of a PUBLISH; 0 when it is broken. */
int read_publish(const packet *p, char **topic, const char **bytes, size_t *len);
/* Packet id and reason code of an acknowledgement. */
unsigned ack_of(const packet *p, int *code);
const char *reason_text(int code);
double now_ms(void);

/* ---- The tools ---- */
int32_t status_tool(void);
int32_t read_tool(const kit_json *in);
int32_t topics_tool(const kit_json *in);
int32_t publish_tool(const kit_json *in, int preview);

#endif
