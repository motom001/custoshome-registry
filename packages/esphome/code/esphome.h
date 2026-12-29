/* ESPHome for CustosHome: what the parts of the package share. */
#ifndef ESPHOME_PACKAGE_H
#define ESPHOME_PACKAGE_H

#include "kit.h"

/* Stands in answers for every password and key; never written back. */
#define HIDDEN "<hidden>"

/* ---------- net.c: the two doors of ESPHome Device Builder ---------- */

/* Why the last call failed, in words for the assistant. */
extern char problem[1200];
/* What the server says of itself; filled by the first `ws_call`. */
extern char esphome_version[40], builder_version[40];

/* Takes over address, user and password; 0 when the address is missing. */
int net_open(const kit_json *settings);
/* Signs out again if the package signed in. */
void net_close(void);
/* One command of the WebSocket API with its arguments as JSON; the result, or NULL and `problem`. */
const kit_json *ws_call(const char *command, const char *args);
/* One tool of the MCP endpoint, for what runs longer or needs the last lines only. */
const kit_json *mcp_call(const char *tool, const char *args);

/* ---------- hide.c ---------- */

/* The text with every password, key and token replaced by HIDDEN; the lines stay the same ones. */
kit_text hide(const char *text);

/* ---------- main.c: small helpers ---------- */

/* The value of a key, or `otherwise`. */
const char *text_of(const kit_json *j, const char *key, const char *otherwise);
double number_of(const kit_json *j, const char *key, double otherwise);
int bool_of(const kit_json *j, const char *key, int otherwise);
/* Ends a text that was cut with a note. */
void end_cut(kit_text *t, const char *ending);
int32_t say(const char *text);
/* Tells why the tool could not do its job; marked as failed. */
int32_t refuse(const char *format, ...) KIT_PRINTF(1, 2);
int32_t finish(kit_text *t);
/* A letter without its case, also ä, ö, ü …; `*s` moves on. */
int fold(const char **s);
int contains(const char *text, const char *part);
int same(const char *a, const char *b);
/* `text` as {"<key>":"<text>"…: opens a JSON object with one text. */
kit_text arg(const char *key, const char *text);
/* 2026-12-29T19:38:10.085+00:00 as "2026-12-29 19:38 UTC". */
const char *when(const char *iso);

/* The devices ESPHome knows; NULL and `problem` when they cannot be read. */
const kit_json *devices_load(void);
const kit_json *devices_new(void);
/* The one device meant by a file, name or part of a name; NULL and `problem` when none or several fit. */
const kit_json *device_find(const char *wanted);
const char *device_name(const kit_json *d);
const char *device_file(const kit_json *d);
const char *device_state(const kit_json *d);

int32_t read_tool(const char *tool, const kit_json *in, int *known);
int32_t write_tool(const char *tool, const kit_json *in, int preview, int *known);
/* What `esphome` says to a configuration that is not saved yet: 1 valid, 0 errors in `out`, -1 not checked. */
int check_text(const char *file, const char *yaml, kit_text *out);

#endif
