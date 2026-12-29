/*
 * Actual Budget for CustosHome. Actual has no HTTP API: its own library loads the whole budget and syncs changes. The
 * package does the same for each call, in memory only: sign in, fetch the budget file and what was synced since,
 * answer, and for a confirmed change send the messages Actual itself would send.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "budget.h"

const char *in_text(const kit_json *in, const char *key, const char *otherwise) {
  return kit_json_text(kit_json_get(in, key), otherwise);
}

int in_bool(const kit_json *in, const char *key, int otherwise) { return kit_json_bool(kit_json_get(in, key), otherwise); }

double in_number(const kit_json *in, const char *key, double otherwise) {
  return kit_json_number(kit_json_get(in, key), otherwise);
}

void end_cut(kit_text *t, const char *note) {
  size_t n = strlen(note), at = t->max > n ? t->max - n : 0;
  if (!t->cut) return;
  if (at < t->len) {
    while (at && ((unsigned char)t->data[at] & 0xC0) == 0x80) at--; /* no half character */
    t->len = at;
  }
  t->cut = 0;
  kit_add(t, note);
}

int32_t say(const char *text) {
  kit_result(text);
  return 0;
}

/* Tells why the tool could not do its job; marked as failed. */
int32_t refuse(const char *format, ...) {
  char message[4000];
  va_list values;
  va_start(values, format);
  vsnprintf(message, sizeof message, format, values);
  va_end(values);
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_add(&t, "{\"text\":");
  kit_add_quoted(&t, message);
  kit_add(&t, ",\"failed\":true}");
  kit_result(t.data);
  return 0;
}

int32_t finish(kit_text *t) {
  end_cut(t, "\n… (shortened; ask for less)");
  return say(t->data);
}

static int32_t budgets_list(void) {
  int used = 0;
  for (int i = 0; i < file_count; i++) used += files[i].wanted;
  const char *problem = used == 1 ? sync_load() : NULL;
  if (problem) return refuse("%s", problem);
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_addf(&t, "%d budget%s on this server:\n", file_count, file_count == 1 ? "" : "s");
  for (int i = 0; i < file_count; i++)
    kit_addf(&t, "- %s (Sync ID %s)%s%s\n", files[i].name, files[i].group,
             files[i].encrypted ? ", end-to-end encrypted" : "", files[i].wanted ? ", used by this connection" : "");
  if (opened) {
    sums_budget();
    int whole = 0;
    for (int i = 0; i < transaction_count; i++) whole += !transactions[i].part;
    const char *currency = text_of(find(T_PREFERENCES, "defaultCurrencyCode"), VALUE);
    kit_addf(&t, "The one in use: %s budget, currency %s, %d transactions, months %s to %s.\n",
             tracking ? "tracking" : "envelope", currency ? currency : "not set", whole,
             month_text(first_month), month_text(last_month));
  } else {
    kit_add(&t, used ? "Several have the name in the settings; put the Sync ID there.\n"
                     : "None is in use: name one under Settings of the package.\n");
  }
  return finish(&t);
}

static int32_t run(const kit_json *call) {
  const char *tool = in_text(call, "tool", "");
  const kit_json *in = kit_json_get(call, "input");
  const char *problem = sync_open(kit_json_get(call, "settings"));
  if (problem) return refuse("%s", problem);
  if (!strcmp(tool, "budgets.list")) return budgets_list();
  if ((problem = sync_load())) return refuse("%s", problem);
  sums_budget();
  int known = 1;
  int32_t code = read_tool(tool, in, &known);
  if (!known) {
    known = 1;
    code = write_tool(tool, in, in_bool(call, "preview", 0), &known);
  }
  return known ? code : kit_fail(1, "Unknown tool.");
}

/* The package reacts to no event of the app. */
KIT_EVENT(json, len) {
  (void)json;
  (void)len;
  return 0;
}

KIT_ACTION(json, len) {
  const kit_json *call = kit_json_read(json, len);
  if (!call) return kit_fail(1, "The call is not JSON.");
  if (strcmp(in_text(call, "action", ""), "tool")) return kit_fail(1, "Unknown action.");
  int32_t code = run(call);
  sync_close();
  return code;
}
