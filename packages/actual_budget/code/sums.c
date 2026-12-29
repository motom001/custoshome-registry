/* What Actual computes from the tables: living transactions, balances of the budget, names. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "budget.h"

transaction *transactions;
int transaction_count;
int decimals = 2, tracking;
budget_category *budget_categories;
int budget_category_count, first_month, last_month;

static budget_cell *cells; /* [month][category] */
static budget_month *months;

/* ---- Money and dates ---- */

const char *money(int64_t a) {
  unsigned long long n = (unsigned long long)(a < 0 ? -a : a);
  return decimals ? text_f("%s%llu.%02llu", a < 0 ? "-" : "", n / 100, n % 100) : text_f("%s%llu", a < 0 ? "-" : "", n);
}

const char *date_text(int d) { return d ? text_f("%04d-%02d-%02d", d / 10000, d / 100 % 100, d % 100) : "no date"; }
const char *month_text(int m) { return text_f("%04d-%02d", m / 100, m % 100); }

int month_read(const char *s) {
  int y, m, end = 0;
  if (!s || sscanf(s, "%4d-%2d%n", &y, &m, &end) != 2 || end != 7 || s[7]) return 0;
  return y >= 1995 && m >= 1 && m <= 12 ? y * 100 + m : 0;
}

int date_read(const char *s) {
  int y, m, d, end = 0;
  if (!s || sscanf(s, "%4d-%2d-%2d%n", &y, &m, &d, &end) != 3 || end != 10 || s[10]) return 0;
  static const int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (y < 1995 || m < 1 || m > 12 || d < 1) return 0;
  int leap = m == 2 && y % 4 == 0 && (y % 100 || y % 400 == 0);
  return d <= days[m - 1] + leap ? y * 10000 + m * 100 + d : 0;
}

static int month_index(int m) { return m / 100 * 12 + m % 100 - 1; }
int month_add(int m, int n) {
  int i = month_index(m) + n;
  return i / 12 * 100 + i % 12 + 1;
}

int today(void) {
  time_t s = (time_t)(now_ms() / 1000);
  struct tm d;
  gmtime_r(&s, &d);
  return (d.tm_year + 1900) * 10000 + (d.tm_mon + 1) * 100 + d.tm_mday;
}

/* ---- Names ---- */

/* One character in lower case, for ASCII, Latin-1, Greek and Cyrillic; *s moves on. */
static unsigned lower(const char **s) {
  const unsigned char *p = (const unsigned char *)*s;
  if (p[0] >= 0xc3 && p[0] < 0xe0 && (p[1] & 0xc0) == 0x80) {
    unsigned c = (p[0] & 31u) << 6 | (p[1] & 63u);
    *s += 2;
    if ((c >= 0xc0 && c <= 0xde && c != 0xd7) || (c >= 0x391 && c <= 0x3a9) || (c >= 0x410 && c <= 0x42f)) c += 32;
    else if (c >= 0x400 && c <= 0x40f) c += 80;
    else if (c >= 0x100 && c <= 0x137) c |= 1;
    return c;
  }
  *s += 1;
  return p[0] >= 'A' && p[0] <= 'Z' ? p[0] + 32u : p[0];
}

static int starts(const char *a, const char *b) {
  while (*b)
    if (!*a || lower(&a) != lower(&b)) return 0;
  return 1;
}

int same_name(const char *a, const char *b) {
  while (*a && *b)
    if (lower(&a) != lower(&b)) return 0;
  return !*a && !*b;
}

int contains(const char *text, const char *part) {
  if (!*part) return 1;
  for (; text && *text; text++)
    if (((unsigned char)*text & 0xc0) != 0x80 && starts(text, part)) return 1;
  return 0;
}

const char *account_name(const row *a) { return text_of(a, ACC_NAME) ? text_of(a, ACC_NAME) : "unknown account"; }

const char *category_label(const row *c) {
  if (!c) return "no category";
  const char *group = text_of(find(T_GROUPS, text_of(c, CAT_GROUP)), GRP_NAME), *name = text_of(c, CAT_NAME);
  return text_f("%s / %s%s", group ? group : "?", name ? name : "?", alive(c) ? "" : " (deleted)");
}

const char *payee_label(const char *id) {
  const row *p = find(T_PAYEES, id);
  if (!p) return "no payee";
  const row *account = find(T_ACCOUNTS, text_of(p, PAY_ACCOUNT));
  if (account) return text_f("Transfer: %s", account_name(account));
  return text_of(p, PAY_NAME) ? text_of(p, PAY_NAME) : "?";
}

static const char *plain_name(table_id t, const row *r) {
  if (t == T_PAYEES) return payee_label(r->id);
  const char *s = text_of(r, 1); /* the name is column 1 of every table asked here */
  return s ? s : "";
}

static const char *long_name(table_id t, const row *r) { return t == T_CATEGORIES ? category_label(r) : plain_name(t, r); }

static int fits_name(table_id t, const row *r, const char *which) {
  if (same_name(plain_name(t, r), which)) return 1;
  if (t != T_CATEGORIES) return 0;
  const char *group = text_of(find(T_GROUPS, text_of(r, CAT_GROUP)), GRP_NAME);
  if (!group || !starts(which, group)) return 0;
  /* What follows the group: "/" with or without spaces, then the name. */
  const char *a = which, *b = group;
  while (*b) lower(&a), lower(&b);
  while (*a == ' ') a++;
  if (*a++ != '/') return 0;
  while (*a == ' ') a++;
  return same_name(plain_name(t, r), a);
}

row *by_name(table_id t, const char *which, match m, const char **why) {
  static const char *const what[TABLES] = {[T_ACCOUNTS] = "account", [T_CATEGORIES] = "category",
                                           [T_GROUPS] = "category group", [T_PAYEES] = "payee", [T_SCHEDULES] = "schedule"};
  row *found = find(t, which);
  if (alive(found)) return found;
  for (int round = 0; round < (m == LOOSE ? 2 : 1); round++) {
    kit_text list = kit_text_new(600);
    int n = 0;
    each_row(t, r) {
      if (!alive(r) || !(round ? contains(long_name(t, r), which) : fits_name(t, r, which))) continue;
      found = r;
      if (n++ < 8) kit_addf(&list, "%s%s (id %s)", n > 1 ? "; " : "", long_name(t, r), r->id);
    }
    if (n == 1) return found;
    if (n > 1) {
      *why = text_f("%d %s entries fit \"%s\", name one by its id: %s", n, what[t], which, list.data);
      return NULL;
    }
  }
  *why = text_f("There is no %s \"%s\".", what[t], which);
  return NULL;
}

/* ---- Transactions ---- */

static int newer_first(const void *a, const void *b) {
  const transaction *x = a, *y = b;
  if (x->date != y->date) return y->date - x->date;
  int start = flag(x->r, TX_STARTING) - flag(y->r, TX_STARTING);
  if (start) return start;
  double by_order = number_of(y->r, TX_SORT) - number_of(x->r, TX_SORT);
  return by_order > 0 ? 1 : by_order < 0 ? -1 : strcmp(x->r->id, y->r->id);
}

transaction *transaction_by_id(const char *id) {
  row *r = find(T_TRANSACTIONS, id);
  return r && r->place && transactions[r->place - 1].r == r ? &transactions[r->place - 1] : NULL;
}

void sums_transactions(void) {
  table *t = &tables[T_TRANSACTIONS];
  free(transactions);
  transactions = calloc((size_t)t->count + 1, sizeof *transactions);
  if (!transactions) abort();
  transaction_count = 0;
  each_row(T_TRANSACTIONS, r) {
    int part = flag(r, TX_CHILD);
    if (!alive(r) || !text_of(r, TX_ACCOUNT) || !number_of(r, TX_DATE)) continue;
    if (part && !alive(find(T_TRANSACTIONS, text_of(r, TX_PARENT_ID)))) continue;
    transaction *x = &transactions[transaction_count++];
    *x = (transaction){.r = r, .part = part, .split = flag(r, TX_PARENT)};
    x->account = find(T_ACCOUNTS, text_of(r, TX_ACCOUNT));
    x->amount = (int64_t)number_of(r, TX_AMOUNT);
    x->date = (int)number_of(r, TX_DATE);
    x->payee = text_of(find(T_PAYEE_MAP, text_of(r, TX_PAYEE)), MAP_TO);
    if (!x->split) x->category = find(T_CATEGORIES, text_of(find(T_CATEGORY_MAP, text_of(r, TX_CATEGORY)), MAP_TO));
  }
  qsort(transactions, (size_t)transaction_count, sizeof *transactions, newer_first);
  each_row(T_TRANSACTIONS, r) r->place = 0;
  for (int i = 0; i < transaction_count; i++) transactions[i].r->place = i + 1;
  for (int i = transaction_count - 1; i >= 0; i--) {
    transaction *x = &transactions[i];
    if (!x->part) continue;
    transaction *split = transaction_by_id(text_of(x->r, TX_PARENT_ID));
    if (!split) continue;
    x->parent = split;
    x->next_part = split->first_part;
    split->first_part = x;
  }
}

/* ---- The budget (envelope.ts and tracking.ts of Actual) ---- */

typedef struct {
  row *r;
  double order;
  int income;
} sorted;

static int by_order(const void *a, const void *b) {
  const sorted *x = a, *y = b;
  if (x->income != y->income) return x->income - y->income;
  return x->order < y->order ? -1 : x->order > y->order ? 1 : strcmp(x->r->id, y->r->id);
}

static sorted *sort_rows(table_id t, int income, int order, int *n) {
  sorted *s = keep(((size_t)tables[t].count + 1) * sizeof *s);
  *n = 0;
  each_row(t, r) if (alive(r)) s[(*n)++] = (sorted){r, number_of(r, order), income ? flag(r, income) : 0};
  qsort(s, (size_t)*n, sizeof *s, by_order);
  return s;
}

static int column_of(const row *category) {
  for (int i = 0; i < budget_category_count; i++)
    if (budget_categories[i].category == category) return i;
  return -1;
}

static int step_of(int month) { return month_index(month) - month_index(first_month); }

budget_cell *cell_of(int month, const row *category) {
  int c = column_of(category);
  return c < 0 || month < first_month || month > last_month ? NULL : &cells[step_of(month) * budget_category_count + c];
}

budget_month *summary_of(int month) { return month < first_month || month > last_month ? NULL : &months[step_of(month)]; }

/* From three months before the first transaction to a year ahead, or three months after the last budgeted month. */
static void find_range(table_id budgets) {
  int now = today() / 100, start = now, planned = 0;
  each_row(T_TRANSACTIONS, r) { /* deleted ones too, as Actual does */
    int m = (int)number_of(r, TX_DATE) / 100;
    if (m && !flag(r, TX_CHILD) && m < start) start = m;
  }
  each_row(budgets, r) {
    int m = (int)number_of(r, BUD_MONTH);
    if (m > planned && number_of(r, BUD_AMOUNT) != 0 && alive(find(T_CATEGORIES, text_of(r, BUD_CATEGORY)))) planned = m;
  }
  first_month = month_add(start, -3);
  last_month = month_add(now, 12);
  if (planned) {
    int end = month_add(planned, 3), most = month_add(now, 60);
    if (end > last_month) last_month = end < most ? end : most;
  }
}

void sums_budget(void) {
  sums_transactions();
  const char *type = text_of(find(T_PREFERENCES, "budgetType"), VALUE);
  tracking = type && !strcmp(type, "tracking");
  const char *currency = text_of(find(T_PREFERENCES, "defaultCurrencyCode"), VALUE);
  decimals = currency && (!strcmp(currency, "JPY") || !strcmp(currency, "KRW") || !strcmp(currency, "IRR")) ? 0 : 2;
  table_id budgets = tracking ? T_TRACKING : T_ENVELOPE;
  find_range(budgets);

  int groups_n, categories_n, n = 0;
  sorted *groups = sort_rows(T_GROUPS, GRP_INCOME, GRP_SORT, &groups_n);
  sorted *all = sort_rows(T_CATEGORIES, 0, CAT_SORT, &categories_n);
  budget_categories = keep(((size_t)categories_n + 1) * sizeof *budget_categories);
  const row *income_group = NULL;
  for (int g = 0; g < groups_n; g++) {
    if (groups[g].income && !income_group) income_group = groups[g].r;
    for (int c = 0; c < categories_n; c++) {
      const char *own = text_of(all[c].r, CAT_GROUP);
      if (own && !strcmp(own, groups[g].r->id)) budget_categories[n++] = (budget_category){all[c].r, groups[g].r};
    }
  }
  budget_category_count = n;

  int steps = step_of(last_month) + 1;
  free(cells);
  free(months);
  cells = calloc((size_t)steps * (size_t)n + 1, sizeof *cells);
  months = calloc((size_t)steps, sizeof *months);
  if (!cells || !months) abort();
  each_row(budgets, r) {
    budget_cell *c = cell_of((int)number_of(r, BUD_MONTH), find(T_CATEGORIES, text_of(r, BUD_CATEGORY)));
    if (!c) continue;
    c->budgeted = (int64_t)number_of(r, BUD_AMOUNT);
    c->rollover = flag(r, BUD_ROLLOVER);
  }
  each_row(T_HELD, r) {
    budget_month *m = summary_of(month_read(r->id));
    if (m) m->held = (int64_t)number_of(r, HELD_AMOUNT);
  }
  for (int i = 0; i < transaction_count; i++) {
    const transaction *x = &transactions[i];
    if (!x->category || !x->account || flag(x->account, ACC_OFF)) continue;
    budget_cell *c = cell_of(x->date / 100, x->category);
    if (c) c->spent += x->amount;
  }
  for (int s = 0; s < steps; s++) {
    budget_month *m = &months[s];
    int64_t held_income = 0;
    for (int i = 0; i < n; i++) {
      const budget_category *b = &budget_categories[i];
      budget_cell *c = &cells[s * n + i], *before = s ? c - n : NULL;
      int income = flag(b->category, CAT_INCOME), group_income = flag(b->group, GRP_INCOME);
      if (tracking) {
        c->balance = c->budgeted + (income ? -c->spent : c->spent) + (before && before->rollover ? before->balance : 0);
        if (flag(b->category, CAT_HIDDEN)) continue;
        if (b->group == income_group) {
          m->income += c->spent;
          m->budgeted_income += c->budgeted;
        }
        if (group_income || flag(b->group, GRP_HIDDEN)) continue;
      } else {
        if (b->group == income_group) m->income += c->spent;
        if (income) {
          if (c->rollover) held_income += c->spent;
        } else {
          int64_t left = before ? before->balance : 0;
          c->balance = c->budgeted + c->spent + (left > 0 || (before && before->rollover) ? left : 0);
          if (left < 0 && !before->rollover) m->overspent += left;
        }
        if (group_income) continue;
      }
      m->budgeted += c->budgeted;
      m->spent += c->spent;
      m->balance += c->balance;
    }
    if (tracking) continue;
    if (!m->held) m->held = held_income;
    if (s) m->from_last_month = m[-1].to_budget + m[-1].held;
    m->to_budget = m->income + m->from_last_month + m->overspent - m->budgeted - m->held;
  }
}
