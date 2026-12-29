/* The tables of a budget in memory. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "budget.h"
#include "unpack.h"

typedef struct {
  const char *name;
  const char *columns[COLUMNS_MAX];
} table_names;

static const table_names NAMES[TABLES] = {
    [T_ACCOUNTS] = {"accounts",
                    {"tombstone", "name", "offbudget", "closed", "sort_order", "last_reconciled", "account_id",
                     "account_sync_source"}},
    [T_TRANSACTIONS] = {"transactions",
                        {"tombstone", "isParent", "isChild", "acct", "category", "amount", "description", "notes",
                         "date", "imported_description", "starting_balance_flag", "transferred_id", "sort_order",
                         "cleared", "reconciled", "parent_id", "schedule", "error"}},
    [T_CATEGORIES] = {"categories", {"tombstone", "name", "is_income", "cat_group", "sort_order", "hidden"}},
    [T_GROUPS] = {"category_groups", {"tombstone", "name", "is_income", "sort_order", "hidden"}},
    [T_PAYEES] = {"payees", {"tombstone", "name", "transfer_acct"}},
    [T_CATEGORY_MAP] = {"category_mapping", {"tombstone", "transferId"}},
    [T_PAYEE_MAP] = {"payee_mapping", {"tombstone", "targetId"}},
    [T_ENVELOPE] = {"zero_budgets", {"tombstone", "month", "category", "amount", "carryover"}},
    [T_TRACKING] = {"reflect_budgets", {"tombstone", "month", "category", "amount", "carryover"}},
    [T_HELD] = {"zero_budget_months", {"tombstone", "buffered"}},
    [T_PREFERENCES] = {"preferences", {"tombstone", "value"}},
    [T_NOTES] = {"notes", {"tombstone", "note"}},
    [T_RULES] = {"rules", {"tombstone", "stage", "conditions", "actions", "conditions_op"}},
    [T_SCHEDULES] = {"schedules", {"tombstone", "name", "rule", "completed", "posts_transaction"}},
    [T_NEXT_DATES] = {"schedules_next_date",
                      {"tombstone", "schedule_id", "local_next_date", "local_next_date_ts", "base_next_date",
                       "base_next_date_ts"}},
};

table tables[TABLES];
change *changes;
int change_count;
static int change_room;

/* ---- Memory: everything lives until the call ends ---- */

void *keep(size_t size) {
  static char *block;
  static size_t left;
  size = (size + 7) & ~(size_t)7;
  if (size > left) {
    size_t n = size > 1 << 18 ? size : 1 << 18;
    char *fresh = calloc(1, n);
    if (!fresh) {
      kit_fail(1, "Out of memory: the budget is too large for the limit of this package.");
      abort();
    }
    if (n == size) return fresh; /* a large piece of its own */
    block = fresh;
    left = n;
  }
  void *p = block;
  block += size;
  left -= size;
  return p;
}

const char *keep_text(const char *s, size_t len) {
  char *to = keep(len + 1);
  if (len) memcpy(to, s, len);
  return to;
}

const char *text_f(const char *format, ...) {
  va_list values, again;
  va_start(values, format);
  va_copy(again, values);
  int n = vsnprintf(NULL, 0, format, values);
  char *to = keep((size_t)(n > 0 ? n : 0) + 1);
  if (n > 0) vsnprintf(to, (size_t)n + 1, format, again);
  va_end(again);
  va_end(values);
  return to;
}

/* ---- Rows ---- */

static int columns_of(table_id t) {
  int n = 0;
  while (n < COLUMNS_MAX && NAMES[t].columns[n]) n++;
  return n;
}

static uint32_t hash_of(const char *s) {
  uint32_t h = 2166136261u;
  for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
  return h ^ h >> 15;
}

static int32_t *slot(table *t, const char *id) {
  uint32_t i = hash_of(id) & (uint32_t)(t->index_size - 1);
  while (t->index[i] && strcmp(t->rows[t->index[i] - 1]->id, id)) i = (i + 1) & (uint32_t)(t->index_size - 1);
  return &t->index[i];
}

row *find(table_id t, const char *id) {
  if (!id || !tables[t].index_size) return NULL;
  int32_t at = *slot(&tables[t], id);
  return at ? tables[t].rows[at - 1] : NULL;
}

/* `id` must stay for the whole call. */
static row *find_or_add(table_id which, const char *id) {
  row *r = find(which, id);
  if (r) return r;
  table *t = &tables[which];
  if (t->count == t->room) {
    int room = t->room ? t->room * 2 : 64;
    row **rows = realloc(t->rows, (size_t)room * sizeof *rows);
    int32_t *index = calloc((size_t)room * 2, sizeof *index);
    if (!rows || !index) {
      kit_fail(1, "Out of memory: the budget is too large for the limit of this package.");
      abort();
    }
    free(t->index);
    t->rows = rows;
    t->index = index;
    t->room = room;
    t->index_size = room * 2;
    for (int i = 0; i < t->count; i++) *slot(t, rows[i]->id) = i + 1;
  }
  r = keep(sizeof *r + (size_t)columns_of(which) * sizeof(value));
  r->id = id;
  if (which == T_TRANSACTIONS) r->v[TX_CLEARED].number = 1; /* the only default that is not 0 or empty */
  int32_t *at = slot(t, id);
  t->rows[t->count++] = r;
  *at = t->count;
  return r;
}

double number_of(const row *r, int column) {
  if (!r) return 0;
  const value *v = &r->v[column];
  if (v->text) return strtod(v->text, NULL); /* a month as text, as SQLite compares it */
  return isfinite(v->number) ? v->number : 0;
}

int flag(const row *r, int column) { return number_of(r, column) != 0; }

const char *text_of(const row *r, int column) {
  if (!r) return NULL;
  const char *s = r->v[column].text;
  return s && *s ? s : NULL;
}

/* ---- Loading ---- */

static void load_row(void *context, const db_cell *cells, const int *at) {
  table_id t = *(const table_id *)context;
  int n = columns_of(t);
  if (at[n] < 0 || cells[at[n]].kind != CELL_TEXT) return;
  const db_cell *id = &cells[at[n]];
  row *r = find_or_add(t, keep_text(id->text, id->len));
  for (int i = 0; i < n; i++) {
    if (at[i] < 0) continue;
    const db_cell *c = &cells[at[i]];
    r->v[i].number = c->kind == CELL_NUMBER ? c->number : 0;
    r->v[i].text = c->kind == CELL_TEXT ? keep_text(c->text, c->len) : NULL;
  }
}

int store_load(const uint8_t *file, size_t len) {
  if (!db_open(file, len)) return 0;
  for (table_id t = 0; t < TABLES; t++) {
    const char *columns[COLUMNS_MAX + 1];
    int n = columns_of(t);
    memcpy(columns, NAMES[t].columns, (size_t)n * sizeof *columns);
    columns[n] = "id";
    int found = db_rows(NAMES[t].name, columns, n + 1, load_row, &t);
    if (found < 0 || (!found && t <= T_CATEGORIES)) return 0; /* a table that came later may be missing */
  }
  return 1;
}

void store_apply(const char *dataset, const char *id, const char *column, const char *text) {
  if (!text[0] || text[1] != ':') return; /* a format of a newer version */
  for (table_id t = 0; t < TABLES; t++) {
    if (strcmp(NAMES[t].name, dataset)) continue;
    for (int i = 0; i < columns_of(t); i++) {
      if (strcmp(NAMES[t].columns[i], column)) continue;
      if (!strchr("0NS", text[0])) return;
      value *v = &find_or_add(t, id)->v[i];
      v->text = text[0] == 'S' ? text + 2 : NULL;
      v->number = text[0] == 'N' ? strtod(text + 2, NULL) : 0;
      return;
    }
    find_or_add(t, id); /* a column the package does not use still makes the row */
    return;
  }
}

/* ---- Changes ---- */

static void add_change(table_id t, const char *id, int column, const char *text) {
  if (change_count == change_room) {
    change_room = change_room ? change_room * 2 : 256;
    change *more = keep((size_t)change_room * sizeof *more);
    if (change_count) memcpy(more, changes, (size_t)change_count * sizeof *more);
    changes = more;
  }
  id = keep_text(id, strlen(id));
  changes[change_count++] = (change){NAMES[t].name, id, NAMES[t].columns[column], text};
  store_apply(NAMES[t].name, id, NAMES[t].columns[column], text);
}

void set_number(table_id t, const char *id, int column, double n) {
  add_change(t, id, column, fabs(n) < 9e15 && n == floor(n) ? text_f("N:%lld", (long long)n) : text_f("N:%.17g", n));
}

void set_text(table_id t, const char *id, int column, const char *s) {
  add_change(t, id, column, s ? text_f("S:%s", s) : "0:");
}

const char *new_id(void) {
  uint8_t b[16];
  if (getentropy(b, sizeof b)) abort();
  b[6] = (uint8_t)((b[6] & 15) | 64);
  b[8] = (uint8_t)((b[8] & 63) | 128);
  return text_f("%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[0], b[1], b[2], b[3], b[4],
                b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}
