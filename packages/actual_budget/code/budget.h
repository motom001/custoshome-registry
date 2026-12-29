/*
 * A budget of Actual in memory. Actual keeps it as an SQLite file plus a list of messages "table, row, column, value,
 * time"; the newest message for a cell wins. store.c holds the tables, sync.c fetches file and messages and sends new
 * ones, sums.c computes what Actual computes from them, read.c and write.c are the tools.
 */
#ifndef BUDGET_H
#define BUDGET_H
#include <stddef.h>
#include <stdint.h>

#include "kit.h"

/* ---- store.c: tables ---- */

typedef enum {
  T_ACCOUNTS,
  T_TRANSACTIONS,
  T_CATEGORIES,
  T_GROUPS,
  T_PAYEES,
  T_CATEGORY_MAP,
  T_PAYEE_MAP,
  T_ENVELOPE, /* zero_budgets */
  T_TRACKING, /* reflect_budgets */
  T_HELD,     /* zero_budget_months */
  T_PREFERENCES,
  T_NOTES,
  T_RULES,
  T_SCHEDULES,
  T_NEXT_DATES,
  TABLES
} table_id;

/* Columns by table; the names Actual uses stand in store.c in the same order. DEAD is `tombstone` everywhere. */
enum { DEAD };
enum { ACC_NAME = 1, ACC_OFF, ACC_CLOSED, ACC_SORT, ACC_RECONCILED, ACC_BANK_ID, ACC_BANK_SOURCE };
enum {
  TX_PARENT = 1,
  TX_CHILD,
  TX_ACCOUNT,
  TX_CATEGORY,
  TX_AMOUNT,
  TX_PAYEE,
  TX_NOTES,
  TX_DATE,
  TX_IMPORTED,
  TX_STARTING,
  TX_TRANSFER,
  TX_SORT,
  TX_CLEARED,
  TX_RECONCILED,
  TX_PARENT_ID,
  TX_SCHEDULE,
  TX_ERROR
};
enum { CAT_NAME = 1, CAT_INCOME, CAT_GROUP, CAT_SORT, CAT_HIDDEN };
enum { GRP_NAME = 1, GRP_INCOME, GRP_SORT, GRP_HIDDEN };
enum { PAY_NAME = 1, PAY_ACCOUNT };
enum { MAP_TO = 1 };
enum { BUD_MONTH = 1, BUD_CATEGORY, BUD_AMOUNT, BUD_ROLLOVER };
enum { HELD_AMOUNT = 1 };
enum { VALUE = 1 }; /* preferences and notes */
enum { RULE_STAGE = 1, RULE_CONDITIONS, RULE_ACTIONS, RULE_OP };
enum { SCH_NAME = 1, SCH_RULE, SCH_COMPLETED, SCH_POSTS };
enum { NXT_SCHEDULE = 1, NXT_LOCAL, NXT_LOCAL_AT, NXT_BASE, NXT_BASE_AT };
#define COLUMNS_MAX 18

typedef struct {
  double number;
  const char *text; /* NULL unless it is a text */
} value;

typedef struct {
  const char *id;
  int place; /* of a living transaction in `transactions`, + 1 */
  value v[];
} row;

typedef struct {
  row **rows;
  int count, room;
  int32_t *index; /* open addressing over the ids: row number + 1 */
  int index_size;
} table;

extern table tables[TABLES];

void *keep(size_t size); /* memory for the whole call; ends the call when there is none */
const char *keep_text(const char *s, size_t len);
const char *text_f(const char *format, ...) __attribute__((format(printf, 1, 2)));

/* Loads the tables from an SQLite file; 0 when it is broken or no budget. */
int store_load(const uint8_t *file, size_t len);
/* What a message says; tables and columns the package does not use are left out. */
void store_apply(const char *dataset, const char *id, const char *column, const char *value);

row *find(table_id t, const char *id); /* NULL when there is none or id is NULL */
double number_of(const row *r, int column);
int flag(const row *r, int column);
const char *text_of(const row *r, int column); /* NULL when empty or no text */
#define alive(r) ((r) && !flag(r, DEAD))
#define each_row(t, r) \
  for (int r##_i = 0; r##_i < tables[t].count; r##_i++) \
    for (row *r = tables[t].rows[r##_i]; r; r = NULL)

/* Changes: applied to the tables at once and kept as messages for sync_send. */
void set_number(table_id t, const char *id, int column, double n);
void set_text(table_id t, const char *id, int column, const char *s); /* NULL clears the cell */
typedef struct {
  const char *dataset, *id, *column, *value;
} change;
extern change *changes;
extern int change_count;
const char *new_id(void);

/* ---- sync.c: the server ---- */

/* 0 when all is well, else what to tell the person. */
const char *sync_open(const kit_json *settings);
/* Fetches the budget the settings name (or the only one) with everything that was synced since. */
const char *sync_load(void);
const char *sync_send(void);
void sync_close(void); /* signs out again when the package signed in with the password */

typedef struct {
  const char *id, *group, *name;
  int encrypted, wanted;
} budget_file;
extern budget_file *files;
extern int file_count;
extern const budget_file *opened;

int64_t now_ms(void);

/* ---- sums.c: what Actual computes ---- */

typedef struct transaction {
  row *r;
  row *account;
  row *category;   /* after merged categories; NULL for a split */
  const char *payee; /* id after merged payees */
  int64_t amount;
  int date; /* 20261231 */
  int split, part;
  struct transaction *parent, *first_part, *next_part; /* parts of a split */
} transaction;
extern transaction *transactions; /* only living ones, newest first; parts of splits stand among them */
extern int transaction_count;
void sums_transactions(void); /* again after changes */
transaction *transaction_by_id(const char *id);

extern int decimals; /* of the budget's currency */
extern int tracking; /* the budget type: tracking instead of envelope */
const char *money(int64_t amount);
const char *date_text(int date);
int date_read(const char *s);  /* 0 when it is no date */
int month_read(const char *s); /* 202612, 0 when it is no month */
const char *month_text(int month);
int month_add(int month, int n);
int today(void);

typedef struct {
  row *category, *group;
} budget_category;
typedef struct {
  int64_t budgeted, spent, balance;
  int rollover;
} budget_cell;
typedef struct {
  int64_t income, from_last_month, overspent, budgeted, held, to_budget, spent, balance; /* envelope */
  int64_t budgeted_income;                                                              /* tracking */
} budget_month;
extern budget_category *budget_categories; /* in the order of Actual */
extern int budget_category_count;
extern int first_month, last_month;
void sums_budget(void); /* again after changes; includes sums_transactions */
budget_cell *cell_of(int month, const row *category); /* NULL outside the range */
budget_month *summary_of(int month);

/* Names. `which` is an id or a name, a category also as "Group/Name". */
typedef enum { EXACT, LOOSE } match;
/* The one row that fits, else NULL with *why. LOOSE also takes a part of the name when only one has it. */
row *by_name(table_id t, const char *which, match m, const char **why);
const char *category_label(const row *category); /* "Group / Name" or "no category" */
const char *payee_label(const char *payee);
const char *account_name(const row *account);
int contains(const char *text, const char *part); /* case does not matter, nor for umlauts */
int same_name(const char *a, const char *b);

/* ---- dates.c: what repeats ---- */

/* The value of a date condition: a day, or a rhythm (RecurConfig of Actual). */
int next_date_of(const kit_json *value, int from); /* as getNextDateFrom of Actual; 0 when there is none */
int last_date_of(const kit_json *value);           /* 0 when it goes on without end */
int is_date_of(const kit_json *value, int date);   /* before weekends are moved */
void add_rhythm(kit_text *t, const kit_json *value); /* in words */
int day_add(int date, int days);

/* ---- write.c: for all tools that change something ---- */

extern kit_text lines;      /* what is done, one line each */
extern const char *problem; /* why nothing can be changed; NULL while all is well */
int wrong(const char *text); /* sets the problem; always 0 */
int32_t done(const char *after);
const char *plural(int n);
int has(const kit_json *in, const char *key);
int read_amount(const kit_json *in, const char *key, int64_t *to);
row *read_row(const kit_json *in, const char *key, table_id t);
const char *read_name(const kit_json *in, const char *key);
int read_payee(const kit_json *in, const char **id);
const char *transfer_payee(const row *account);

/* ---- main.c, read.c, write.c, rules.c ---- */

/* A value of an object; `otherwise` when it is missing. */
const char *in_text(const kit_json *in, const char *key, const char *otherwise);
int in_bool(const kit_json *in, const char *key, int otherwise);
double in_number(const kit_json *in, const char *key, double otherwise);
void end_cut(kit_text *t, const char *note); /* ends a text that did not fit with the note */

int32_t say(const char *text);
int32_t refuse(const char *format, ...) __attribute__((format(printf, 1, 2))); /* the tool could not do its job */
int32_t finish(kit_text *t);
int32_t read_tool(const char *tool, const kit_json *in, int *known);
int32_t write_tool(const char *tool, const kit_json *in, int preview, int *known);
int32_t rules_list(const kit_json *in);
int32_t schedules_list(const kit_json *in);
int32_t rules_change(const kit_json *in);
int32_t schedules_change(const kit_json *in);
void add_transaction_line(kit_text *t, const transaction *x);
#endif
