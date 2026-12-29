/* The tools that only read. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "budget.h"

static const char *plural(int n) { return n == 1 ? "" : "s"; }

/* ---- Accounts ---- */

static int account_order(const void *a, const void *b) {
  const row *x = *(row *const *)a, *y = *(row *const *)b;
  int off = flag(x, ACC_OFF) - flag(y, ACC_OFF);
  double by = number_of(x, ACC_SORT) - number_of(y, ACC_SORT);
  return off ? off : by < 0 ? -1 : by > 0;
}

static int32_t accounts_list(const kit_json *in) {
  int all = in_bool(in, "closed", 0), count = 0, hidden = 0;
  int64_t sums[2] = {0, 0};
  kit_text t = kit_text_new(KIT_RESULT_MAX), lines = kit_text_new(KIT_RESULT_MAX);
  row **order = keep(((size_t)tables[T_ACCOUNTS].count + 1) * sizeof *order);
  int accounts = 0;
  each_row(T_ACCOUNTS, r) if (alive(r)) order[accounts++] = r;
  qsort(order, (size_t)accounts, sizeof *order, account_order);
  for (int a = 0; a < accounts; a++) {
    row *next = order[a];
    int off = flag(next, ACC_OFF);
    int64_t total = 0, cleared = 0;
    int n = 0, newest = 0;
    for (int i = 0; i < transaction_count; i++) {
      const transaction *x = &transactions[i];
      if (x->account != next || x->part) continue;
      n++;
      total += x->amount;
      if (flag(x->r, TX_CLEARED)) cleared += x->amount;
      if (x->date > newest) newest = x->date;
    }
    sums[off] += total;
    if (flag(next, ACC_CLOSED) && !all) {
      hidden++;
      continue;
    }
    count++;
    kit_addf(&lines, "- %s: %s", account_name(next), money(total));
    if (cleared != total) kit_addf(&lines, " (cleared %s, not cleared %s)", money(cleared), money(total - cleared));
    kit_addf(&lines, "%s%s, %d transaction%s", off ? ", off budget" : "", flag(next, ACC_CLOSED) ? ", CLOSED" : "", n,
             plural(n));
    if (newest) kit_addf(&lines, ", newest %s", date_text(newest));
    if (text_of(next, ACC_BANK_SOURCE)) kit_add(&lines, ", linked to a bank");
    kit_addf(&lines, " (id %s)\n", next->id);
  }
  kit_addf(&t, "%d account%s. On budget: %s; off budget: %s; together: %s.\n", count, plural(count), money(sums[0]),
           money(sums[1]), money(sums[0] + sums[1]));
  if (hidden) kit_addf(&t, "%d closed account%s not shown (closed: true shows them).\n", hidden, plural(hidden));
  kit_add(&t, lines.data);
  return finish(&t);
}

/* ---- Transactions ---- */

void add_transaction_line(kit_text *t, const transaction *x) {
  kit_addf(t, "%s %s %s", date_text(x->date), money(x->amount), payee_label(x->payee));
  const char *imported = text_of(x->r, TX_IMPORTED), *notes = text_of(x->r, TX_NOTES);
  if (!x->payee && imported) kit_addf(t, " [%s]", imported);
  if (x->split) kit_add(t, " → split");
  else if (x->category || !(flag(x->account, ACC_OFF) || text_of(x->r, TX_TRANSFER)))
    kit_addf(t, " → %s", category_label(x->category));
  kit_addf(t, ", %s", account_name(x->account));
  if (notes) kit_addf(t, ", \"%s\"", notes);
  if (flag(x->r, TX_RECONCILED)) kit_add(t, ", reconciled");
  else if (!flag(x->r, TX_CLEARED)) kit_add(t, ", not cleared");
  if (x->split && text_of(x->r, TX_ERROR)) kit_add(t, ", THE PARTS DO NOT ADD UP");
  kit_addf(t, " (id %s)", x->r->id);
}

typedef struct {
  const row *account, *category, *group;
  const char *payee, *query;
  int no_category, from, to, has_min, has_max, cleared; /* cleared: -1 any */
  double min, max;
} filter;

/* A leaf: a plain transaction or one part of a split. */
static int leaf_fits(const filter *f, const transaction *x) {
  if (f->category && x->category != f->category) return 0;
  if (f->group && (!x->category || find(T_GROUPS, text_of(x->category, CAT_GROUP)) != f->group)) return 0;
  /* As in Actual: transfers between budget accounts and off-budget transactions need no category. */
  if (f->no_category && (alive(x->category) || flag(x->account, ACC_OFF))) return 0;
  if (f->no_category && text_of(x->r, TX_TRANSFER)) {
    const row *other = find(T_TRANSACTIONS, text_of(x->r, TX_TRANSFER));
    if (other && !flag(find(T_ACCOUNTS, text_of(other, TX_ACCOUNT)), ACC_OFF)) return 0;
  }
  if (f->payee && (!x->payee || strcmp(x->payee, f->payee))) return 0;
  if (f->query && !contains(payee_label(x->payee), f->query) && !contains(text_of(x->r, TX_NOTES), f->query) &&
      !contains(text_of(x->r, TX_IMPORTED), f->query))
    return 0;
  int64_t size = x->amount < 0 ? -x->amount : x->amount;
  double unit = decimals ? 100 : 1;
  if (f->has_min && (double)size < f->min * unit - 0.5) return 0;
  if (f->has_max && (double)size > f->max * unit + 0.5) return 0;
  return 1;
}

/* Reads the filters transactions.list and reports.get share; what is wrong, or NULL. */
static const char *read_filter(const kit_json *in, filter *f) {
  const char *why = NULL, *s;
  *f = (filter){.cleared = -1};
  if (*(s = in_text(in, "account", "")) && !(f->account = by_name(T_ACCOUNTS, s, LOOSE, &why))) return why;
  if (*(s = in_text(in, "category", ""))) {
    if (same_name(s, "none")) f->no_category = 1;
    else if (!(f->category = by_name(T_CATEGORIES, s, LOOSE, &why))) return why;
  }
  if (*(s = in_text(in, "group", "")) && !(f->group = by_name(T_GROUPS, s, LOOSE, &why))) return why;
  if (*(s = in_text(in, "payee", ""))) {
    const row *p = by_name(T_PAYEES, s, LOOSE, &why);
    if (!p) return why;
    f->payee = p->id;
  }
  if (*(s = in_text(in, "query", ""))) f->query = s;
  if (*(s = in_text(in, "from", "")) && !(f->from = date_read(s))) return text_f("\"%s\" is no date like 2026-12-31.", s);
  if (*(s = in_text(in, "to", "")) && !(f->to = date_read(s))) return text_f("\"%s\" is no date like 2026-12-31.", s);
  if (f->from && f->to && f->from > f->to) return "from is later than to.";
  f->has_min = kit_json_get(in, "min") != NULL;
  f->has_max = kit_json_get(in, "max") != NULL;
  f->min = in_number(in, "min", 0);
  f->max = in_number(in, "max", 0);
  if (kit_json_get(in, "cleared")) f->cleared = in_bool(in, "cleared", 0);
  return NULL;
}

static int frame_fits(const filter *f, const transaction *x) {
  return (!f->account || x->account == f->account) && (!f->from || x->date >= f->from) && (!f->to || x->date <= f->to) &&
         (f->cleared < 0 || flag(x->r, TX_CLEARED) == f->cleared);
}

static int32_t transactions_list(const kit_json *in) {
  filter f;
  const char *why = read_filter(in, &f);
  if (why) return refuse("%s", why);
  int limit = (int)in_number(in, "limit", 50), skip = (int)in_number(in, "offset", 0), count = 0, shown = 0;
  int64_t sum = 0;
  kit_text lines = kit_text_new(KIT_RESULT_MAX - 400), t = kit_text_new(KIT_RESULT_MAX);
  for (int i = 0; i < transaction_count; i++) {
    const transaction *x = &transactions[i];
    if (x->part || !frame_fits(&f, x)) continue;
    int parts = 0;
    int64_t part_sum = 0;
    for (const transaction *p = x->first_part; p; p = p->next_part)
      if (leaf_fits(&f, p)) {
        parts++;
        part_sum += p->amount;
      }
    /* A split counts as a whole when it fits itself (payee, words, amount), else with the parts that fit. */
    int whole = !(x->split && (f.category || f.group || f.no_category)) && leaf_fits(&f, x);
    if (!whole && !parts) continue;
    sum += whole ? x->amount : part_sum;
    if (count++ < skip || shown >= limit || lines.cut) continue;
    size_t before = lines.len;
    kit_add(&lines, "- ");
    add_transaction_line(&lines, x);
    kit_add(&lines, "\n");
    for (const transaction *p = x->first_part; p; p = p->next_part) {
      kit_addf(&lines, "  - part %s", money(p->amount));
      if (p->payee && (!x->payee || strcmp(p->payee, x->payee))) kit_addf(&lines, " %s", payee_label(p->payee));
      kit_addf(&lines, " → %s", category_label(p->category));
      if (text_of(p->r, TX_NOTES)) kit_addf(&lines, ", \"%s\"", text_of(p->r, TX_NOTES));
      kit_addf(&lines, " (id %s)\n", p->r->id);
    }
    if (lines.cut) { /* never half an entry */
      ((char *)lines.data)[before] = 0;
      continue;
    }
    shown++;
  }
  if (!count) return say("No transaction fits.");
  kit_addf(&t, "%d transaction%s, sum %s", count, plural(count), money(sum));
  if (shown < count) kit_addf(&t, "; shown %d to %d, newest first (offset: %d goes on)", skip + 1, skip + shown, skip + shown);
  kit_addf(&t, ":\n%s", lines.data);
  return finish(&t);
}

/* ---- The budget of a month ---- */

static int32_t budget_get(const kit_json *in) {
  const char *s = in_text(in, "month", "");
  int month = *s ? month_read(s) : today() / 100, all = in_bool(in, "hidden", 0);
  if (!month) return refuse("\"%s\" is no month like 2026-12.", s);
  const budget_month *m = summary_of(month);
  if (!m) return refuse("This budget goes from %s to %s.", month_text(first_month), month_text(last_month));
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_addf(&t, "Budget of %s (%s):\n", month_text(month), tracking ? "tracking" : "envelope");
  if (tracking) {
    kit_addf(&t, "Income %s of %s expected; spent %s of %s budgeted; saved %s, planned %s\n", money(m->income),
             money(m->budgeted_income), money(-m->spent), money(m->budgeted), money(m->income + m->spent),
             money(m->budgeted_income - m->budgeted));
  } else {
    kit_addf(&t, "To budget: %s%s\n", money(m->to_budget), m->to_budget < 0 ? " (MORE BUDGETED THAN THERE IS)" : "");
    kit_addf(&t, "Income %s, from last month %s, overspent last month %s, budgeted %s, held for next month %s\n",
             money(m->income), money(m->from_last_month), money(m->overspent), money(m->budgeted), money(m->held));
    kit_addf(&t, "Spent %s, left in all categories %s\n", money(-m->spent), money(m->balance));
  }
  const row *group = NULL;
  int hidden = 0;
  for (int i = 0; i < budget_category_count; i++) {
    const budget_category *b = &budget_categories[i];
    const budget_cell *c = cell_of(month, b->category);
    int off = flag(b->category, CAT_HIDDEN) || flag(b->group, GRP_HIDDEN), income = flag(b->category, CAT_INCOME);
    if (off && !all && !c->budgeted && !c->spent && !c->balance) {
      hidden++;
      continue;
    }
    if (b->group != group) {
      group = b->group;
      kit_addf(&t, "%s\n", text_of(group, GRP_NAME) ? text_of(group, GRP_NAME) : "?");
    }
    kit_addf(&t, "- %s: ", text_of(b->category, CAT_NAME) ? text_of(b->category, CAT_NAME) : "?");
    if (income) {
      kit_addf(&t, "received %s", money(c->spent));
      if (tracking) kit_addf(&t, " of %s expected", money(c->budgeted));
      else if (c->rollover) kit_add(&t, ", held for next month");
    } else {
      kit_addf(&t, "budgeted %s, spent %s, left %s", money(c->budgeted), money(-c->spent), money(c->balance));
      if (c->balance < 0) kit_add(&t, " OVERSPENT");
      if (c->rollover) kit_add(&t, tracking ? ", rolls over" : ", overspending rolls over");
    }
    kit_add(&t, off ? " (hidden)\n" : "\n");
  }
  if (hidden) kit_addf(&t, "%d hidden categories without amounts left out.\n", hidden);
  const char *note = text_of(find(T_NOTES, text_f("budget-%s", month_text(month))), VALUE);
  if (note) kit_addf(&t, "Note: %s\n", note);
  return finish(&t);
}

/* ---- Categories and payees ---- */

static int32_t categories_list(const kit_json *in) {
  int all = in_bool(in, "hidden", 0), hidden = 0, n = 0;
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  for (int income = 0; income < 2; income++)
    each_row(T_GROUPS, g) {
      if (!alive(g) || flag(g, GRP_INCOME) != income) continue;
      if (flag(g, GRP_HIDDEN) && !all) {
        hidden++;
        continue;
      }
      n++;
      kit_addf(&t, "%s%s%s (group, id %s)\n", text_of(g, GRP_NAME) ? text_of(g, GRP_NAME) : "?", income ? ", income" : "",
               flag(g, GRP_HIDDEN) ? ", hidden" : "", g->id);
      for (int i = 0; i < budget_category_count; i++) {
        const row *c = budget_categories[i].category;
        if (budget_categories[i].group != g) continue;
        if (flag(c, CAT_HIDDEN) && !all) {
          hidden++;
          continue;
        }
        const char *note = text_of(find(T_NOTES, c->id), VALUE);
        kit_addf(&t, "- %s%s", text_of(c, CAT_NAME) ? text_of(c, CAT_NAME) : "?", flag(c, CAT_HIDDEN) ? ", hidden" : "");
        if (note) kit_addf(&t, ", note \"%s\"", note);
        kit_addf(&t, " (id %s)\n", c->id);
      }
    }
  if (!n) return say("There are no categories.");
  if (hidden) kit_addf(&t, "%d hidden not shown (hidden: true shows them).\n", hidden);
  return finish(&t);
}

typedef struct {
  const char *name, *id;
  int uses, newest;
  int64_t sum;
  const row *category;
} payee_line;

static int most_used(const void *a, const void *b) {
  const payee_line *x = a, *y = b;
  return x->uses != y->uses ? y->uses - x->uses : strcmp(x->name, y->name);
}

static int32_t payees_list(const kit_json *in) {
  const char *query = in_text(in, "query", "");
  int limit = (int)in_number(in, "limit", 100), n = 0;
  payee_line *list = keep(((size_t)tables[T_PAYEES].count + 1) * sizeof *list);
  each_row(T_PAYEES, r) {
    r->place = 0;
    if (!alive(r) || text_of(r, PAY_ACCOUNT) || !contains(payee_label(r->id), query)) continue;
    list[n++] = (payee_line){.name = payee_label(r->id), .id = r->id};
    r->place = n;
  }
  for (int i = 0; i < transaction_count; i++) {
    const transaction *x = &transactions[i];
    const row *p = find(T_PAYEES, x->payee);
    if (!p || !p->place || x->part) continue;
    payee_line *l = &list[p->place - 1];
    l->uses++;
    l->sum += x->amount;
    if (!l->newest) l->newest = x->date;
    if (!l->category) l->category = x->category;
  }
  if (!n) return say("No payee fits.");
  qsort(list, (size_t)n, sizeof *list, most_used);
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_addf(&t, "%d payee%s, most used first%s:\n", n, plural(n), n > limit ? text_f(", the first %d", limit) : "");
  for (int i = 0; i < n && i < limit; i++) {
    const payee_line *l = &list[i];
    kit_addf(&t, "- %s: %d transaction%s", l->name, l->uses, plural(l->uses));
    if (l->uses) kit_addf(&t, ", sum %s, newest %s", money(l->sum), date_text(l->newest));
    if (l->category) kit_addf(&t, ", last in %s", category_label(l->category));
    kit_addf(&t, " (id %s)\n", l->id);
  }
  return finish(&t);
}

/* ---- Sums over a period ---- */

typedef struct {
  const char *name;
  const void *key;
  int month, count;
  int64_t sum;
  int64_t by_month[36];
} report_line;

static int largest_first(const void *a, const void *b) {
  const report_line *x = a, *y = b;
  if (x->month != y->month) return x->month - y->month;
  int64_t m = x->sum < 0 ? -x->sum : x->sum, n = y->sum < 0 ? -y->sum : y->sum;
  return m < n ? 1 : m > n ? -1 : strcmp(x->name, y->name);
}

/* The other account of a transfer. */
static const row *other_account(const transaction *x) {
  return find(T_ACCOUNTS, text_of(find(T_TRANSACTIONS, text_of(x->r, TX_TRANSFER)), TX_ACCOUNT));
}

static int32_t reports_get(const kit_json *in) {
  filter f;
  const char *why = read_filter(in, &f), *by = in_text(in, "by", "category"), *kind = in_text(in, "kind", "spending");
  if (why) return refuse("%s", why);
  if (!f.to) f.to = today();
  if (!f.from) f.from = f.to / 100 * 100 + 1;
  if (f.from > f.to) return refuse("from is later than to.");
  int spending = !strcmp(kind, "spending"), income = !strcmp(kind, "income"), per_month = in_bool(in, "monthly", 0);
  int first = f.from / 100, span = (f.to / 10000 - f.from / 10000) * 12 + f.to / 100 % 100 - first % 100 + 1, n = 0;
  if (per_month && span > 36) return refuse("monthly: true goes over at most 36 months.");
  int limit = (int)in_number(in, "limit", 100), leaves = 0;
  report_line *lines = NULL;
  int room = 0;
  int64_t sum = 0;
  for (int i = 0; i < transaction_count; i++) {
    const transaction *x = &transactions[i];
    if (x->split || !frame_fits(&f, x) || !leaf_fits(&f, x)) continue;
    if (!f.account && flag(x->account, ACC_OFF)) continue;
    const row *other = other_account(x);
    if (other && flag(other, ACC_OFF) == flag(x->account, ACC_OFF)) continue; /* money that only moves */
    int is_income = x->category ? flag(x->category, CAT_INCOME) : x->amount > 0;
    if ((spending && is_income) || (income && !is_income)) continue;
    const void *key;
    int month = 0;
    if (!strcmp(by, "month")) key = NULL, month = x->date / 100;
    else if (!strcmp(by, "payee")) key = find(T_PAYEES, x->payee);
    else if (!strcmp(by, "account")) key = x->account;
    else if (!strcmp(by, "group")) key = x->category ? find(T_GROUPS, text_of(x->category, CAT_GROUP)) : NULL;
    else key = x->category;
    int at = 0;
    while (at < n && (lines[at].key != key || lines[at].month != month)) at++;
    if (at == n) {
      if (n == room) {
        lines = realloc(lines, (size_t)(room = room ? room * 2 : 32) * sizeof *lines);
        if (!lines) abort();
      }
      memset(&lines[n++], 0, sizeof *lines);
      lines[at].key = key;
      lines[at].month = month;
      lines[at].name = month ? month_text(month)
                       : !strcmp(by, "payee") ? payee_label(x->payee)
                       : !strcmp(by, "account") ? account_name(x->account)
                       : !strcmp(by, "group") ? (key ? (text_of(key, GRP_NAME) ? text_of(key, GRP_NAME) : "?") : "no category")
                                              : category_label(x->category);
    }
    lines[at].sum += x->amount;
    lines[at].count++;
    if (per_month) lines[at].by_month[(x->date / 10000 - first / 100) * 12 + x->date / 100 % 100 - first % 100] += x->amount;
    sum += x->amount;
    leaves++;
  }
  if (!n) return say(text_f("Nothing from %s to %s.", date_text(f.from), date_text(f.to)));
  qsort(lines, (size_t)n, sizeof *lines, largest_first);
  int sign = spending ? -1 : 1; /* spending reads as a positive number */
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_addf(&t, "%s from %s to %s by %s: %s in %d transactions%s\n", spending ? "Spending" : income ? "Income" : "Income minus spending",
           date_text(f.from), date_text(f.to), by, money(sign * sum), leaves,
           f.account ? "" : " (budget accounts, without transfers between them)");
  if (per_month) {
    kit_add(&t, "Months:");
    for (int m = 0; m < span; m++) kit_addf(&t, " %s", month_text(month_add(first, m)));
    kit_add(&t, "\n");
  }
  for (int i = 0; i < n && i < limit; i++) {
    kit_addf(&t, "- %s: %s", lines[i].name, money(sign * lines[i].sum));
    if (sum && (spending || income) && !lines[i].month)
      kit_addf(&t, " (%.0f %%)", 100.0 * (double)lines[i].sum / (double)sum);
    kit_addf(&t, ", %d transaction%s", lines[i].count, plural(lines[i].count));
    if (per_month) {
      kit_add(&t, "; by month");
      for (int m = 0; m < span; m++) kit_addf(&t, " %s", money(sign * lines[i].by_month[m]));
    }
    kit_add(&t, "\n");
  }
  if (n > limit) kit_addf(&t, "… and %d more (limit).\n", n - limit);
  free(lines);
  return finish(&t);
}

/* ---- Rules and schedules ---- */

static const char *field_name(const char *f) {
  static const char *const names[][2] = {{"description", "payee"}, {"imported_description", "imported payee"},
                                         {"acct", "account"}, {"payee_name", "payee"}};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++)
    if (!strcmp(f, names[i][0])) return names[i][1];
  return f;
}

static void add_value(kit_text *t, const char *field, const kit_json *v) {
  switch (kit_json_kind_of(v)) {
    case KIT_JSON_LIST: {
      int n = 0;
      for (const kit_json *e = kit_json_first(v); e; e = kit_json_next(e)) {
        if (n++) kit_add(t, ", ");
        if (n > 20) {
          kit_add(t, "…");
          break;
        }
        add_value(t, field, e);
      }
      break;
    }
    case KIT_JSON_NUMBER:
      if (strstr(field, "amount")) kit_add(t, money((int64_t)kit_json_number(v, 0)));
      else kit_add_json(t, v);
      break;
    case KIT_JSON_TEXT: {
      const char *s = kit_json_text(v, "");
      const char *payee = text_of(find(T_PAYEE_MAP, s), MAP_TO), *category = text_of(find(T_CATEGORY_MAP, s), MAP_TO);
      if (!strcmp(field, "payee") || !strcmp(field, "description")) kit_add(t, payee_label(payee ? payee : s));
      else if (!strcmp(field, "category")) kit_add(t, category_label(find(T_CATEGORIES, category ? category : s)));
      else if (!strcmp(field, "category_group") && find(T_GROUPS, s)) kit_addf(t, "%s", text_of(find(T_GROUPS, s), GRP_NAME));
      else if (!strcmp(field, "account") || !strcmp(field, "acct")) kit_add(t, account_name(find(T_ACCOUNTS, s)));
      else kit_addf(t, "\"%s\"", s);
      break;
    }
    case KIT_JSON_OBJECT:
      if (kit_json_get(v, "num1")) {
        kit_addf(t, "%s and %s", money((int64_t)in_number(v, "num1", 0)), money((int64_t)in_number(v, "num2", 0)));
      } else if (kit_json_get(v, "frequency")) {
        int every = (int)in_number(v, "interval", 1);
        kit_addf(t, "%s%s from %s", in_text(v, "frequency", ""), every > 1 ? text_f(", every %d", every) : "",
                 in_text(v, "start", "?"));
        if (!strcmp(in_text(v, "endMode", ""), "on_date")) kit_addf(t, " until %s", in_text(v, "endDate", "?"));
      } else {
        kit_add_json(t, v);
      }
      break;
    default: kit_add(t, kit_json_kind_of(v) == KIT_JSON_BOOL ? (kit_json_bool(v, 0) ? "yes" : "no") : "nothing");
  }
}

/* The comparisons of a rule in words. */
static const char *op_name(const char *op) {
  static const char *const words[][2] = {
      {"isapprox", "is about"},    {"isbetween", "is between"},       {"isNot", "is not"},      {"oneOf", "is one of"},
      {"notOneOf", "is none of"},  {"doesNotContain", "contains not"}, {"gt", "is more than"},   {"gte", "is at least"},
      {"lt", "is less than"},      {"lte", "is at most"},             {"hasTags", "has tags"},  {"onBudget", "is on budget"},
      {"offBudget", "is off budget"}, {"matches", "fits the pattern"}};
  for (size_t i = 0; i < sizeof words / sizeof *words; i++)
    if (!strcmp(op, words[i][0])) return words[i][1];
  return op;
}

static int32_t rules_list(const kit_json *in) {
  const char *query = in_text(in, "query", "");
  int limit = (int)in_number(in, "limit", 100), n = 0;
  kit_text t = kit_text_new(KIT_RESULT_MAX), lines = kit_text_new(KIT_RESULT_MAX - 200);
  each_row(T_RULES, r) {
    const char *conditions = text_of(r, RULE_CONDITIONS), *actions = text_of(r, RULE_ACTIONS), *stage = text_of(r, RULE_STAGE);
    if (!alive(r) || !conditions || !actions) continue;
    kit_text l = kit_text_new(4000);
    const char *op = text_of(r, RULE_OP) && !strcmp(text_of(r, RULE_OP), "or") ? " or " : " and ";
    kit_json *j = kit_json_read(conditions, strlen(conditions));
    kit_add(&l, "- if ");
    for (const kit_json *c = kit_json_first(j); c; c = kit_json_next(c)) {
      if (c != kit_json_first(j)) kit_add(&l, op);
      kit_addf(&l, "%s %s ", field_name(in_text(c, "field", "?")), op_name(in_text(c, "op", "?")));
      add_value(&l, in_text(c, "field", ""), kit_json_get(c, "value"));
    }
    if (!kit_json_first(j)) kit_add(&l, "anything");
    kit_json_free(j);
    j = kit_json_read(actions, strlen(actions));
    kit_add(&l, " → ");
    for (const kit_json *a = kit_json_first(j); a; a = kit_json_next(a)) {
      const char *what = in_text(a, "op", "?"), *field = in_text(a, "field", "");
      const kit_json *options = kit_json_get(a, "options");
      if (a != kit_json_first(j)) kit_add(&l, ", ");
      if (!strcmp(what, "link-schedule")) {
        const char *name = text_of(find(T_SCHEDULES, in_text(a, "value", "")), SCH_NAME);
        kit_addf(&l, "link to schedule %s", name ? name : "without name");
        continue;
      }
      if (in_number(options, "splitIndex", 0) > 0) kit_addf(&l, "part %d: ", (int)in_number(options, "splitIndex", 0));
      kit_addf(&l, "%s %s ", what, field_name(field));
      const char *template = in_text(options, "template", in_text(options, "formula", ""));
      if (*template) kit_addf(&l, "by template %s", template);
      else add_value(&l, *field ? field : what, kit_json_get(a, "value"));
    }
    kit_json_free(j);
    if (stage) kit_addf(&l, " [%s]", stage);
    if (contains(l.data, query) && n++ < limit) kit_addf(&lines, "%s (id %s)\n", l.data, r->id);
    kit_text_free(&l);
  }
  if (!n) return say(*query ? "No rule fits." : "There are no rules.");
  kit_addf(&t, "%d rule%s%s:\n%s", n, plural(n), n > limit ? text_f(", the first %d", limit) : "", lines.data);
  return finish(&t);
}

static int next_date(const row *schedule) {
  each_row(T_NEXT_DATES, r) {
    const char *s = text_of(r, NXT_SCHEDULE);
    if (!s || strcmp(s, schedule->id) || flag(r, DEAD)) continue;
    int local = number_of(r, NXT_LOCAL_AT) == number_of(r, NXT_BASE_AT);
    return (int)number_of(r, local ? NXT_LOCAL : NXT_BASE);
  }
  return 0;
}

typedef struct {
  const row *r;
  int next;
} schedule_line;

static int soonest(const void *a, const void *b) { return ((const schedule_line *)a)->next - ((const schedule_line *)b)->next; }

static int32_t schedules_list(const kit_json *in) {
  int all = in_bool(in, "completed", 0), n = 0, now = today();
  schedule_line *list = keep(((size_t)tables[T_SCHEDULES].count + 1) * sizeof *list);
  each_row(T_SCHEDULES, r) if (alive(r) && (all || !flag(r, SCH_COMPLETED))) list[n++] = (schedule_line){r, next_date(r)};
  if (!n) return say("There are no schedules.");
  qsort(list, (size_t)n, sizeof *list, soonest);
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_addf(&t, "%d schedule%s, soonest first:\n", n, plural(n));
  for (int i = 0; i < n; i++) {
    const row *r = list[i].r;
    const char *conditions = text_of(find(T_RULES, text_of(r, SCH_RULE)), RULE_CONDITIONS);
    kit_addf(&t, "- %s: ", text_of(r, SCH_NAME) ? text_of(r, SCH_NAME) : "(without name)");
    if (flag(r, SCH_COMPLETED)) kit_add(&t, "completed");
    else kit_addf(&t, "next %s%s", date_text(list[i].next), list[i].next && list[i].next < now ? " (IN THE PAST)" : "");
    kit_json *j = conditions ? kit_json_read(conditions, strlen(conditions)) : NULL;
    for (const kit_json *c = kit_json_first(j); c; c = kit_json_next(c)) {
      const char *field = in_text(c, "field", ""), *op = in_text(c, "op", "is");
      if (kit_json_kind_of(kit_json_get(c, "value")) == KIT_JSON_NONE || kit_json_kind_of(kit_json_get(c, "value")) == KIT_JSON_NULL)
        continue;
      int plain = !strcmp(field, "date") || !strcmp(op, "is");
      kit_addf(&t, ", %s%s ", field_name(field), plain ? "" : !strcmp(op, "isapprox") ? " about" : !strcmp(op, "isbetween") ? " between" : text_f(" %s", op));
      add_value(&t, field, kit_json_get(c, "value"));
    }
    kit_json_free(j);
    if (flag(r, SCH_POSTS)) kit_add(&t, ", enters itself");
    kit_addf(&t, " (id %s)\n", r->id);
  }
  return finish(&t);
}

int32_t read_tool(const char *tool, const kit_json *in, int *known) {
  if (!strcmp(tool, "accounts.list")) return accounts_list(in);
  if (!strcmp(tool, "transactions.list")) return transactions_list(in);
  if (!strcmp(tool, "budget.get")) return budget_get(in);
  if (!strcmp(tool, "categories.list")) return categories_list(in);
  if (!strcmp(tool, "payees.list")) return payees_list(in);
  if (!strcmp(tool, "reports.get")) return reports_get(in);
  if (!strcmp(tool, "rules.list")) return rules_list(in);
  if (!strcmp(tool, "schedules.list")) return schedules_list(in);
  *known = 0;
  return 0;
}
