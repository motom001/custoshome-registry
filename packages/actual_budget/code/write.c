/*
 * The tools that change something. Preview and real call run the same way: the changes go into the tables in memory
 * and are described; only the real call then sends them, all in one request. If one entry does not fit, nothing is
 * sent. What belongs together in Actual (both sides of a transfer, the parts of a split) is kept together as
 * transactions/transfer.ts, shared/transactions.ts and budget/actions.ts of Actual do.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "budget.h"

static int preview;
kit_text lines; /* what is done, one line each */
const char *problem;

int wrong(const char *text) {
  problem = text;
  return 0;
}

const char *plural(int n) { return n == 1 ? "" : "s"; }

/* Sends the changes, or in the preview only tells them. `after` stands below the list. */
int32_t done(const char *after) {
  if (problem) return refuse("Nothing was changed. %s", problem);
  if (!change_count) return say("Nothing to change: it is all as wished already.");
  if (!preview && (problem = sync_send())) return refuse("%s", problem);
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_add(&t, preview ? "Preview, nothing is changed yet:\n" : "Done:\n");
  kit_add(&t, lines.data);
  if (lines.cut) kit_add(&t, "\n… more than fits here; send fewer at once to see each of them.\n");
  if (after) kit_add(&t, after);
  return finish(&t);
}

/* ---- Input ---- */

/* An amount in the budget's currency, such as -12.34, in its smallest unit. */
int read_amount(const kit_json *in, const char *key, int64_t *to) {
  const kit_json *j = kit_json_get(in, key);
  if (kit_json_kind_of(j) != KIT_JSON_NUMBER) return wrong(text_f("%s is missing or no number.", key));
  double n = kit_json_number(j, 0) * (decimals ? 100 : 1);
  if (fabs(n) > 1e13) return wrong(text_f("%s is too large.", key));
  if (fabs(n - round(n)) > 1e-4) return wrong(text_f("%s has more decimals than the currency.", key));
  *to = (int64_t)llround(n);
  return 1;
}

row *read_row(const kit_json *in, const char *key, table_id t) {
  const char *s = in_text(in, key, ""), *why = NULL;
  if (!*s) {
    wrong(text_f("%s is missing.", key));
    return NULL;
  }
  row *r = by_name(t, s, EXACT, &why);
  if (!r) wrong(why);
  return r;
}

int has(const kit_json *in, const char *key) { return kit_json_get(in, key) != NULL; }

/* A name without spaces around it; NULL and a problem when it is empty. */
const char *read_name(const kit_json *in, const char *key) {
  const char *s = in_text(in, key, "");
  while (*s == ' ') s++;
  size_t n = strlen(s);
  while (n && s[n - 1] == ' ') n--;
  if (n) return keep_text(s, n);
  wrong(text_f("%s is missing.", key));
  return NULL;
}

/* ---- Payees ---- */

const char *transfer_payee(const row *account) {
  each_row(T_PAYEES, r) {
    const char *a = text_of(r, PAY_ACCOUNT);
    if (a && !flag(r, DEAD) && !strcmp(a, account->id)) return r->id;
  }
  wrong(text_f("Account %s has no payee for transfers; open the budget once in Actual.", account_name(account)));
  return NULL;
}

static const char *make_payee(const char *name, const row *account) {
  const char *id = new_id();
  set_text(T_PAYEES, id, PAY_NAME, name);
  if (account) set_text(T_PAYEES, id, PAY_ACCOUNT, account->id);
  set_text(T_PAYEE_MAP, id, MAP_TO, id);
  return id;
}

/* The payee of that id or name; a name nobody has yet makes a new one. "" is no payee: *id is NULL. */
int read_payee(const kit_json *in, const char **id) {
  *id = NULL;
  if (!*in_text(in, "payee", "")) return 1;
  const char *s = read_name(in, "payee");
  if (!s) return 0;
  const row *known = find(T_PAYEES, s);
  if (!known) {
    each_row(T_PAYEES, r) /* the first one, as Actual takes it, when several have the name */
      if (!known && alive(r) && !text_of(r, PAY_ACCOUNT) && text_of(r, PAY_NAME) && same_name(text_of(r, PAY_NAME), s)) known = r;
  }
  if (known && text_of(known, PAY_ACCOUNT)) return wrong("For money between accounts give transfer_account instead of a payee.");
  if (!known && strlen(s) == 36 && s[8] == '-' && s[13] == '-') return wrong(text_f("There is no payee with id %s.", s));
  if (known) {
    *id = known->id;
    return 1;
  }
  *id = make_payee(s, NULL);
  kit_addf(&lines, "- new payee \"%s\"\n", s);
  return 1;
}

/* ---- Transactions ---- */

typedef struct {
  const row *account;
  const char *payee, *category, *notes, *parent;
  int64_t amount;
  int date, cleared, starting, split;
  double order;
} entry;

static const char *insert(const entry *e) {
  const char *id = new_id();
  set_text(T_TRANSACTIONS, id, TX_ACCOUNT, e->account->id);
  set_number(T_TRANSACTIONS, id, TX_DATE, e->date);
  set_number(T_TRANSACTIONS, id, TX_AMOUNT, (double)e->amount);
  if (e->payee) set_text(T_TRANSACTIONS, id, TX_PAYEE, e->payee);
  if (e->category) set_text(T_TRANSACTIONS, id, TX_CATEGORY, e->category);
  if (e->notes && *e->notes) set_text(T_TRANSACTIONS, id, TX_NOTES, e->notes);
  set_number(T_TRANSACTIONS, id, TX_CLEARED, e->cleared);
  set_number(T_TRANSACTIONS, id, TX_RECONCILED, 0);
  set_number(T_TRANSACTIONS, id, TX_SORT, e->order);
  if (e->split) set_number(T_TRANSACTIONS, id, TX_PARENT, 1);
  if (e->starting) set_number(T_TRANSACTIONS, id, TX_STARTING, 1);
  if (e->parent) {
    set_number(T_TRANSACTIONS, id, TX_CHILD, 1);
    set_text(T_TRANSACTIONS, id, TX_PARENT_ID, e->parent);
  }
  return id;
}

/* The parts of a split: they must add up to the whole. */
static int insert_parts(const kit_json *splits, const entry *whole, const char *parent) {
  int64_t sum = 0;
  int n = 0;
  for (const kit_json *s = kit_json_first(splits); s; s = kit_json_next(s)) {
    entry e = *whole;
    e.parent = parent;
    e.split = 0;
    e.order = -(double)++n;
    e.notes = in_text(s, "notes", NULL);
    e.category = NULL;
    if (!read_amount(s, "amount", &e.amount)) return 0;
    if (has(s, "payee") && !read_payee(s, &e.payee)) return 0;
    if (*in_text(s, "category", "")) {
      const row *c = read_row(s, "category", T_CATEGORIES);
      if (!c) return 0;
      e.category = c->id;
    }
    sum += e.amount;
    insert(&e);
    kit_addf(&lines, "  - part %s%s%s → %s%s\n", money(e.amount), e.payee == whole->payee ? "" : " ",
             e.payee == whole->payee ? "" : payee_label(e.payee), category_label(find(T_CATEGORIES, e.category)),
             e.notes && *e.notes ? text_f(", \"%s\"", e.notes) : "");
  }
  if (sum != whole->amount)
    return wrong(text_f("The parts add up to %s, the transaction is %s.", money(sum), money(whole->amount)));
  return 1;
}

static int is_off(const row *account) { return flag(account, ACC_OFF); }

/* What the last transaction with this payee was put into, as a hint. */
static const char *usual_category(const char *payee) {
  for (int i = 0; payee && i < transaction_count; i++)
    if (transactions[i].payee && !strcmp(transactions[i].payee, payee) && alive(transactions[i].category))
      return category_label(transactions[i].category);
  return NULL;
}

/* Money from one account to another; `category` counts only when one of the two is off budget. */
static int insert_transfer(entry e, const row *to) {
  const char *from_payee = transfer_payee(e.account), *to_payee = transfer_payee(to), *category = e.category;
  if (!from_payee || !to_payee) return 0;
  if (to == e.account) return wrong("A transfer needs two different accounts.");
  if (category && is_off(e.account) == is_off(to))
    return wrong(text_f("A transfer between %s and %s takes no category: the money stays %s.", account_name(e.account),
                        account_name(to), is_off(to) ? "off budget" : "in the budget"));
  entry other = e;
  e.payee = to_payee;
  e.category = is_off(e.account) ? NULL : category;
  other.account = to;
  other.amount = -e.amount;
  other.payee = from_payee;
  other.category = is_off(to) ? NULL : category;
  other.cleared = 0;
  const char *a = insert(&e), *b = insert(&other);
  set_text(T_TRANSACTIONS, a, TX_TRANSFER, b);
  set_text(T_TRANSACTIONS, b, TX_TRANSFER, a);
  return 1;
}

static int add_one(const kit_json *in, int number) {
  entry e = {.order = (double)(now_ms() - number * 1024)};
  const char *date = in_text(in, "date", "");
  const kit_json *splits = kit_json_get(in, "splits");
  const row *category = NULL, *to = NULL;
  if (*in_text(in, "id", "")) return wrong("A new transaction has no id; action update changes one that is there.");
  if (!(e.account = read_row(in, "account", T_ACCOUNTS))) return 0;
  if (flag(e.account, ACC_CLOSED)) return wrong(text_f("Account %s is closed.", account_name(e.account)));
  if (!(e.date = date_read(date))) return wrong(*date ? text_f("\"%s\" is no date like 2026-12-31.", date) : "date is missing.");
  if (!read_amount(in, "amount", &e.amount)) return 0;
  e.notes = in_text(in, "notes", NULL);
  e.cleared = in_bool(in, "cleared", 0);
  if (*in_text(in, "category", "")) {
    if (!(category = read_row(in, "category", T_CATEGORIES))) return 0;
    e.category = category->id;
  }
  for (int i = 0; i < transaction_count; i++) {
    const transaction *x = &transactions[i];
    if (x->account != e.account || x->date != e.date || x->amount != e.amount || x->part) continue;
    kit_add(&lines, "  ! the next one may be there already: ");
    add_transaction_line(&lines, x);
    kit_add(&lines, "\n");
    break;
  }
  if (*in_text(in, "transfer_account", "")) {
    if (*in_text(in, "payee", "") || splits) return wrong("A transfer has neither payee nor splits.");
    if (!(to = read_row(in, "transfer_account", T_ACCOUNTS))) return 0;
    if (flag(to, ACC_CLOSED)) return wrong(text_f("Account %s is closed.", account_name(to)));
    kit_addf(&lines, "- %s transfer of %s from %s to %s%s\n", date_text(e.date), money(e.amount < 0 ? -e.amount : e.amount),
             account_name(e.amount < 0 ? e.account : to), account_name(e.amount < 0 ? to : e.account),
             category ? text_f(" → %s", category_label(category)) : "");
    return insert_transfer(e, to);
  }
  if (is_off(e.account) && (category || splits))
    return wrong(text_f("Account %s is off budget; its transactions take no category.", account_name(e.account)));
  if (!read_payee(in, &e.payee)) return 0;
  e.split = kit_json_kind_of(splits) == KIT_JSON_LIST && kit_json_first(splits);
  if (e.split && category) return wrong("A split has its categories in the parts, not itself.");
  kit_addf(&lines, "- %s %s %s → %s, %s%s%s\n", date_text(e.date), money(e.amount), payee_label(e.payee),
           e.split ? "split" : is_off(e.account) ? "off budget" : category_label(category), account_name(e.account),
           e.notes && *e.notes ? text_f(", \"%s\"", e.notes) : "", e.cleared ? ", cleared" : "");
  if (!e.split && !category && !is_off(e.account) && usual_category(e.payee))
    kit_addf(&lines, "  ! no category; the last one with this payee went to %s\n", usual_category(e.payee));
  const char *id = insert(&e);
  return !e.split || insert_parts(splits, &e, id);
}

static const transaction *partner(const transaction *x) { return transaction_by_id(text_of(x->r, TX_TRANSFER)); }

/* Deletes one transaction and the other side of a transfer; a part of a split there only loses its link. */
static void delete_leaf(const transaction *x) {
  const transaction *other = partner(x);
  set_number(T_TRANSACTIONS, x->r->id, DEAD, 1);
  if (!other) return;
  if (other->part) {
    set_text(T_TRANSACTIONS, other->r->id, TX_TRANSFER, NULL);
    set_text(T_TRANSACTIONS, other->r->id, TX_PAYEE, NULL);
  } else {
    set_number(T_TRANSACTIONS, other->r->id, DEAD, 1);
    kit_addf(&lines, "  and the other side of the transfer in %s\n", account_name(other->account));
  }
}

/* What speaks for looking twice before changing this one. */
static void warn(const transaction *x) {
  if (flag(x->r, TX_RECONCILED)) kit_add(&lines, "  ! this one is reconciled with the bank\n");
  if (flag(x->account, ACC_CLOSED)) kit_addf(&lines, "  ! account %s is closed\n", account_name(x->account));
}

static int delete_one(const char *id) {
  const transaction *x = transaction_by_id(id);
  if (!x) return wrong(text_f("There is no transaction with id %s.", id));
  if (x->part) return wrong("A part of a split cannot be deleted alone; update the whole transaction with new splits.");
  if (flag(x->r, DEAD)) return 1; /* went with the other side of its transfer */
  kit_add(&lines, "- delete ");
  add_transaction_line(&lines, x);
  kit_add(&lines, x->first_part ? " with its parts\n" : "\n");
  warn(x);
  for (const transaction *p = x->first_part; p; p = p->next_part) delete_leaf(p);
  delete_leaf(x);
  return 1;
}

static int same_text(const char *a, const char *b) { return a == b || (a && b && !strcmp(a, b)); }

static int update_one(const kit_json *in) {
  const char *id = in_text(in, "id", "");
  const transaction *x = transaction_by_id(id);
  if (!*id) return wrong("id is missing.");
  if (!x || flag(x->r, DEAD)) return wrong(text_f("There is no transaction with id %s.", id));
  id = x->r->id;
  const transaction *other = partner(x);
  const kit_json *splits = kit_json_get(in, "splits");
  int resplit = kit_json_kind_of(splits) == KIT_JSON_LIST, before = change_count;
  if (*in_text(in, "transfer_account", ""))
    return wrong("A transaction cannot become a transfer; delete it and add the transfer.");
  kit_text was = kit_text_new(2000);
  add_transaction_line(&was, x);
  if (x->part && (has(in, "account") || has(in, "date") || has(in, "cleared") || has(in, "amount") || splits))
    return wrong("Of a part of a split only category, payee and notes change alone; amounts change through splits of the "
                 "whole transaction, everything else on the whole transaction.");

  if (has(in, "account")) {
    const row *a = read_row(in, "account", T_ACCOUNTS);
    if (!a) return 0;
    if (a != x->account) {
      if (other) return wrong("The account of a transfer cannot be changed; delete it and add it again.");
      if (flag(a, ACC_CLOSED)) return wrong(text_f("Account %s is closed.", account_name(a)));
      if (is_off(a) && x->split) return wrong("A split cannot move to an account off budget.");
      set_text(T_TRANSACTIONS, id, TX_ACCOUNT, a->id);
      if (is_off(a) && x->category) set_text(T_TRANSACTIONS, id, TX_CATEGORY, NULL);
      for (const transaction *p = x->first_part; p; p = p->next_part) {
        if (partner(p)) return wrong("This split holds a transfer; its account can only be changed in Actual.");
        set_text(T_TRANSACTIONS, p->r->id, TX_ACCOUNT, a->id);
      }
    }
  }
  int off = is_off(find(T_ACCOUNTS, text_of(x->r, TX_ACCOUNT)));
  if (has(in, "date")) {
    int d = date_read(in_text(in, "date", ""));
    if (!d) return wrong(text_f("\"%s\" is no date like 2026-12-31.", in_text(in, "date", "")));
    if (d != x->date) {
      set_number(T_TRANSACTIONS, id, TX_DATE, d);
      for (const transaction *p = x->first_part; p; p = p->next_part) set_number(T_TRANSACTIONS, p->r->id, TX_DATE, d);
    }
  }
  if (has(in, "cleared")) {
    int c = in_bool(in, "cleared", 0);
    if (!c && flag(x->r, TX_RECONCILED)) return wrong("A reconciled transaction stays cleared; unlock it in Actual first.");
    if (c != flag(x->r, TX_CLEARED)) {
      set_number(T_TRANSACTIONS, id, TX_CLEARED, c);
      for (const transaction *p = x->first_part; p; p = p->next_part) set_number(T_TRANSACTIONS, p->r->id, TX_CLEARED, c);
    }
  }
  if (has(in, "notes")) {
    const char *notes = in_text(in, "notes", "");
    if (!same_text(*notes ? notes : NULL, text_of(x->r, TX_NOTES))) {
      set_text(T_TRANSACTIONS, id, TX_NOTES, *notes ? notes : NULL);
      if (other) set_text(T_TRANSACTIONS, other->r->id, TX_NOTES, *notes ? notes : NULL);
    }
  }
  if (has(in, "payee")) {
    const char *payee;
    if (other) return wrong("The payee of a transfer is the other account; delete it and add it again.");
    if (!read_payee(in, &payee)) return 0;
    if (!same_text(payee, x->payee)) {
      set_text(T_TRANSACTIONS, id, TX_PAYEE, payee);
      for (const transaction *p = x->first_part; p; p = p->next_part) /* parts with the same payee go along */
        if (same_text(p->payee, x->payee) && !partner(p)) set_text(T_TRANSACTIONS, p->r->id, TX_PAYEE, payee);
    }
  }
  if (has(in, "category")) {
    const row *c = NULL;
    if (*in_text(in, "category", "") && !(c = read_row(in, "category", T_CATEGORIES))) return 0;
    if (c && (resplit ? kit_json_first(splits) != NULL : x->split))
      return wrong("A split has its categories in the parts, not itself.");
    if (c && off) return wrong("This account is off budget; its transactions take no category.");
    if (c && other && !is_off(other->account)) return wrong("A transfer inside the budget takes no category.");
    if (c != x->category) set_text(T_TRANSACTIONS, id, TX_CATEGORY, c ? c->id : NULL);
  }
  int64_t amount = x->amount;
  if (has(in, "amount")) {
    if (!read_amount(in, "amount", &amount)) return 0;
    if (amount != x->amount) {
      if (x->split && !resplit) return wrong("The amount of a split changes together with its parts: give splits, too.");
      if (other && other->part) return wrong("The other side of this transfer is part of a split; change it in Actual.");
      set_number(T_TRANSACTIONS, id, TX_AMOUNT, (double)amount);
      if (other) set_number(T_TRANSACTIONS, other->r->id, TX_AMOUNT, (double)-amount);
    }
  }
  kit_text parts = lines; /* the parts come after the line of the whole */
  lines = kit_text_new(KIT_RESULT_MAX);
  if (resplit) {
    if (other) return wrong("A transfer cannot be split.");
    if (off) return wrong("This account is off budget; its transactions take no category.");
    for (const transaction *p = x->first_part; p; p = p->next_part) {
      if (partner(p)) return wrong("This split holds a transfer; its parts can only be changed in Actual.");
      set_number(T_TRANSACTIONS, p->r->id, DEAD, 1);
    }
    int split = kit_json_first(splits) != NULL;
    if (split != x->split) set_number(T_TRANSACTIONS, id, TX_PARENT, split);
    if (split && x->category) set_text(T_TRANSACTIONS, id, TX_CATEGORY, NULL);
    if (text_of(x->r, TX_ERROR)) set_text(T_TRANSACTIONS, id, TX_ERROR, NULL);
    entry e = {.account = find(T_ACCOUNTS, text_of(x->r, TX_ACCOUNT)),
               .payee = text_of(x->r, TX_PAYEE),
               .amount = amount,
               .date = (int)number_of(x->r, TX_DATE),
               .cleared = flag(x->r, TX_CLEARED)};
    if (split && !insert_parts(splits, &e, id)) return 0;
  }
  kit_text new_parts = lines;
  lines = parts;
  if (change_count == before) return 1;
  transaction now = *x;
  now.account = find(T_ACCOUNTS, text_of(x->r, TX_ACCOUNT));
  now.amount = amount;
  now.date = (int)number_of(x->r, TX_DATE);
  now.payee = text_of(find(T_PAYEE_MAP, text_of(x->r, TX_PAYEE)), MAP_TO);
  now.split = flag(x->r, TX_PARENT);
  now.category = now.split ? NULL : find(T_CATEGORIES, text_of(find(T_CATEGORY_MAP, text_of(x->r, TX_CATEGORY)), MAP_TO));
  kit_addf(&lines, "- before: %s\n  after:  ", was.data);
  add_transaction_line(&lines, &now);
  kit_addf(&lines, "\n%s", new_parts.data);
  warn(x);
  return 1;
}

static int32_t transactions_change(const kit_json *in) {
  const char *action = in_text(in, "action", "");
  int n = 0;
  if (!strcmp(action, "delete")) {
    for (const kit_json *id = kit_json_first(kit_json_get(in, "ids")); id && !problem; id = kit_json_next(id), n++)
      delete_one(kit_json_text(id, ""));
    if (!n) wrong("ids is missing.");
    return done(NULL);
  }
  int add = !strcmp(action, "add");
  if (!add && strcmp(action, "update")) wrong("action is add, update or delete.");
  for (const kit_json *t = kit_json_first(kit_json_get(in, "transactions")); t && !problem; t = kit_json_next(t), n++)
    if (!(add ? add_one(t, n) : update_one(t)) && problem) problem = text_f("Transaction %d: %s", n + 1, problem);
  if (!n) wrong("transactions is missing.");
  return done(NULL);
}

/* ---- The budget of a month ---- */

static table_id budgets(void) { return tracking ? T_TRACKING : T_ENVELOPE; }

/* The row of a month and category; a new id when there is none, with month and category set. */
static const char *budget_row(int month, const row *category) {
  each_row(budgets(), r) {
    const char *c = text_of(r, BUD_CATEGORY);
    if ((int)number_of(r, BUD_MONTH) == month && c && !strcmp(c, category->id)) return r->id;
  }
  const char *id = text_f("%d-%s", month, category->id);
  set_number(budgets(), id, BUD_MONTH, month);
  set_text(budgets(), id, BUD_CATEGORY, category->id);
  return id;
}

static void set_budget(int month, const row *category, int64_t amount) {
  const budget_cell *c = cell_of(month, category);
  if (c && c->budgeted == amount) return;
  set_number(budgets(), budget_row(month, category), BUD_AMOUNT, (double)amount);
}

static int spendable(const row *category) {
  if (!category) return 0;
  if (flag(category, CAT_INCOME) && !tracking)
    return wrong(text_f("%s is an income category; it has no budget.", category_label(category)));
  return 1;
}

static int32_t budget_change(const kit_json *in) {
  const char *action = in_text(in, "action", ""), *s = in_text(in, "month", "");
  int month = month_read(s);
  const budget_month *m = summary_of(month);
  if (!m) return refuse("Nothing was changed. %s", !month ? "month is missing or not like 2026-12."
                        : text_f("This budget goes from %s to %s.", month_text(first_month), month_text(last_month)));
  int64_t amount = 0, free_before = m->to_budget, held_before = m->held;
  int n = budget_category_count, rollover = -1;
  budget_cell *before = keep(((size_t)n + 1) * sizeof *before);
  for (int i = 0; i < n; i++) before[i] = *cell_of(month, budget_categories[i].category);

  if (!strcmp(action, "set")) {
    const kit_json *list = kit_json_get(in, "amounts");
    if (!kit_json_first(list)) wrong("amounts is missing.");
    for (const kit_json *a = kit_json_first(list); a && !problem; a = kit_json_next(a)) {
      const row *c = read_row(a, "category", T_CATEGORIES);
      if (spendable(c) && read_amount(a, "amount", &amount)) set_budget(month, c, amount);
    }
  } else if (!strcmp(action, "move")) {
    const char *from = in_text(in, "from", ""), *to = in_text(in, "to", "");
    const row *a = NULL, *b = NULL;
    if (tracking) wrong("Only an envelope budget moves money; set the amounts instead.");
    else if (strcmp(from, "to_budget") && !spendable(a = read_row(in, "from", T_CATEGORIES))) {}
    else if (strcmp(to, "to_budget") && !spendable(b = read_row(in, "to", T_CATEGORIES))) {}
    else if (a == b) wrong("from and to are the same.");
    else if (read_amount(in, "amount", &amount) && amount <= 0) wrong("amount must be more than 0.");
    if (!problem && a) set_budget(month, a, cell_of(month, a)->budgeted - amount);
    if (!problem && b) set_budget(month, b, cell_of(month, b)->budgeted + amount);
  } else if (!strcmp(action, "copy_last_month")) {
    int last = month_add(month, -1);
    if (!summary_of(last)) wrong("There is no month before this one.");
    for (int i = 0; i < n && !problem; i++) {
      const budget_category *b = &budget_categories[i];
      if (flag(b->category, CAT_HIDDEN) || flag(b->group, GRP_HIDDEN) || (flag(b->category, CAT_INCOME) && !tracking)) continue;
      set_budget(month, b->category, cell_of(last, b->category)->budgeted);
    }
  } else if (!strcmp(action, "rollover")) {
    const row *c = read_row(in, "category", T_CATEGORIES);
    if (c && !has(in, "on")) wrong("on is missing.");
    rollover = in_bool(in, "on", 0);
    for (int i = month; i <= last_month && !problem; i = month_add(i, 1)) /* from this month on, as Actual does */
      if (cell_of(i, c)->rollover != rollover) set_number(budgets(), budget_row(i, c), BUD_ROLLOVER, rollover);
    if (change_count)
      kit_addf(&lines, "- %s: %s from %s on\n", category_label(c),
               flag(c, CAT_INCOME) && !tracking ? (rollover ? "income is held for the next month" : "income counts at once")
               : rollover ? "what is left or overspent rolls over in the category"
               : tracking ? "nothing rolls over"
                          : "overspending comes off the next month's money to budget",
               month_text(month));
  } else if (!strcmp(action, "hold")) {
    if (tracking) wrong("Only an envelope budget holds money for the next month.");
    else if (read_amount(in, "amount", &amount) && amount < 0) wrong("amount must not be less than 0.");
    int64_t most = free_before + held_before;
    if (!problem && amount > most && amount) wrong(text_f("Only %s can be held.", money(most > 0 ? most : 0)));
    if (!problem && amount != held_before) set_number(T_HELD, text_f("%s", month_text(month)), HELD_AMOUNT, (double)amount);
  } else {
    wrong("action is set, move, copy_last_month, rollover or hold.");
  }
  if (problem) return done(NULL);

  sums_budget();
  m = summary_of(month);
  for (int i = 0; i < budget_category_count && i < n; i++) {
    const budget_cell *c = cell_of(month, budget_categories[i].category);
    if (c->budgeted == before[i].budgeted) continue;
    kit_addf(&lines, "- %s: budgeted %s → %s", category_label(budget_categories[i].category), money(before[i].budgeted),
             money(c->budgeted));
    if (!flag(budget_categories[i].category, CAT_INCOME))
      kit_addf(&lines, ", left %s → %s%s", money(before[i].balance), money(c->balance), c->balance < 0 ? " OVERSPENT" : "");
    kit_add(&lines, "\n");
  }
  if (m->held != held_before) kit_addf(&lines, "- held for next month: %s → %s\n", money(held_before), money(m->held));
  return done(tracking ? NULL
                       : text_f("To budget in %s: %s → %s%s\n", month_text(month), money(free_before), money(m->to_budget),
                                m->to_budget < 0 ? " (MORE BUDGETED THAN THERE IS)" : ""));
}

/* ---- Accounts, categories, payees, notes ---- */

#define STEP 16384 /* between two places in an order */

static double last_place(table_id t, int column, int where, const char *group, int number) {
  double last = 0;
  each_row(t, r) {
    if (t != T_ACCOUNTS && !alive(r)) continue;
    if (group && !same_text(text_of(r, where), group)) continue;
    if (!group && where && flag(r, where) != number) continue;
    if (number_of(r, column) > last) last = number_of(r, column);
  }
  return last;
}

static int name_is_free(table_id t, const char *name, const char *group, const row *own) {
  each_row(t, r) {
    const char *s = text_of(r, 1);
    if (!alive(r) || r == own || !s || !same_name(s, name)) continue;
    if (group && !same_text(text_of(r, CAT_GROUP), group)) continue;
    return wrong(text_f("There is already \"%s\" (id %s).", s, r->id));
  }
  return 1;
}

static void account_create(const kit_json *in) {
  const char *name = read_name(in, "name");
  int off = in_bool(in, "off_budget", 0);
  int64_t balance = 0;
  if (!name || !name_is_free(T_ACCOUNTS, name, NULL, NULL)) return;
  if (has(in, "balance") && !read_amount(in, "balance", &balance)) return;
  const char *id = new_id();
  set_text(T_ACCOUNTS, id, ACC_NAME, name);
  set_number(T_ACCOUNTS, id, ACC_OFF, off);
  set_number(T_ACCOUNTS, id, ACC_CLOSED, 0);
  set_number(T_ACCOUNTS, id, ACC_SORT, last_place(T_ACCOUNTS, ACC_SORT, ACC_OFF, NULL, off) + STEP);
  const row *account = find(T_ACCOUNTS, id);
  make_payee("", account);
  kit_addf(&lines, "- new account %s%s, balance %s\n", name, off ? ", off budget" : "", money(balance));
  if (!balance) return;
  const row *income = NULL, *payee = NULL;
  each_row(T_CATEGORIES, r) {
    if (!alive(r) || !flag(r, CAT_INCOME)) continue;
    int fits = text_of(r, CAT_NAME) && same_name(text_of(r, CAT_NAME), "Starting Balances");
    if (!income || fits) income = r;
    if (fits) break;
  }
  each_row(T_PAYEES, r) if (!payee && alive(r) && text_of(r, PAY_NAME) && same_name(text_of(r, PAY_NAME), "Starting Balance")) payee = r;
  entry e = {.account = account, .amount = balance, .date = today(), .cleared = 1, .starting = 1, .order = (double)now_ms()};
  e.payee = payee ? payee->id : make_payee("Starting Balance", NULL);
  e.category = off || !income ? NULL : income->id;
  insert(&e);
}

static void account_change(const char *action, const kit_json *in) {
  const row *a = read_row(in, "account", T_ACCOUNTS);
  if (!a) return;
  const char *old = account_name(a);
  if (!strcmp(action, "account_rename")) {
    const char *name = read_name(in, "name");
    if (!name || same_text(name, old) || !name_is_free(T_ACCOUNTS, name, NULL, a)) return;
    set_text(T_ACCOUNTS, a->id, ACC_NAME, name);
    kit_addf(&lines, "- account %s is now called %s\n", old, name);
    return;
  }
  if (!strcmp(action, "account_reopen")) {
    if (!flag(a, ACC_CLOSED)) return;
    set_number(T_ACCOUNTS, a->id, ACC_CLOSED, 0);
    kit_addf(&lines, "- open account %s again\n", old);
    return;
  }
  if (flag(a, ACC_CLOSED)) return;
  if (text_of(a, ACC_BANK_SOURCE) || text_of(a, ACC_BANK_ID)) {
    wrong(text_f("%s is linked to a bank; close it in Actual, which also ends the link.", old));
    return;
  }
  int64_t balance = 0;
  for (int i = 0; i < transaction_count; i++)
    if (transactions[i].account == a && !transactions[i].part) balance += transactions[i].amount;
  kit_addf(&lines, "- close account %s\n", old);
  if (balance) {
    if (!*in_text(in, "transfer_account", "")) {
      wrong(text_f("%s still holds %s; name the transfer_account it goes to.", old, money(balance)));
      return;
    }
    const row *to = read_row(in, "transfer_account", T_ACCOUNTS), *c = NULL;
    if (!to) return;
    if (flag(to, ACC_CLOSED)) {
      wrong(text_f("Account %s is closed.", account_name(to)));
      return;
    }
    if (*in_text(in, "category", "") && !(c = read_row(in, "category", T_CATEGORIES))) return;
    entry e = {.account = a, .amount = -balance, .date = today(), .cleared = 1, .notes = "Closing account",
               .category = c ? c->id : NULL, .order = (double)now_ms()};
    if (!insert_transfer(e, to)) return;
    kit_addf(&lines, "- its balance of %s goes to %s%s\n", money(balance), account_name(to),
             c ? text_f(" → %s", category_label(c)) : "");
  }
  set_number(T_ACCOUNTS, a->id, ACC_CLOSED, 1);
}

static void group_change(const char *action, const kit_json *in) {
  const char *name = has(in, "name") ? read_name(in, "name") : NULL;
  if (problem) return;
  if (!strcmp(action, "group_create")) {
    if (!name) {
      wrong("name is missing.");
      return;
    }
    if (!name_is_free(T_GROUPS, name, NULL, NULL)) return;
    const char *id = new_id();
    set_text(T_GROUPS, id, GRP_NAME, name);
    set_number(T_GROUPS, id, GRP_INCOME, 0);
    set_number(T_GROUPS, id, GRP_SORT, last_place(T_GROUPS, GRP_SORT, 0, NULL, 0) + STEP);
    kit_addf(&lines, "- new category group %s\n", name);
    return;
  }
  const row *g = read_row(in, "group", T_GROUPS);
  if (!g) return;
  const char *old = text_of(g, GRP_NAME);
  if (name && !same_text(name, old) && name_is_free(T_GROUPS, name, NULL, g)) {
    set_text(T_GROUPS, g->id, GRP_NAME, name);
    kit_addf(&lines, "- category group %s is now called %s\n", old ? old : "?", name);
  }
  int hidden = in_bool(in, "hidden", flag(g, GRP_HIDDEN));
  if (problem || hidden == flag(g, GRP_HIDDEN)) return;
  if (flag(g, GRP_INCOME)) {
    wrong("The income group cannot be hidden.");
    return;
  }
  set_number(T_GROUPS, g->id, GRP_HIDDEN, hidden);
  kit_addf(&lines, "- %s category group %s\n", hidden ? "hide" : "show", text_of(g, GRP_NAME));
}

/* Deletes a category; what it holds goes to `to`. */
static void delete_category(const row *c, const row *to) {
  int used = 0;
  int64_t budgeted = 0;
  for (int i = 0; i < transaction_count; i++) used += transactions[i].category == c;
  for (int m = first_month; m <= last_month; m = month_add(m, 1)) budgeted |= cell_of(m, c) ? cell_of(m, c)->budgeted : 0;
  if ((used || budgeted) && !to) {
    wrong(text_f("%s holds %d transaction%s%s; name the transfer_category they go to.", category_label(c), used, plural(used),
                 budgeted ? " and budgeted amounts" : ""));
    return;
  }
  if (to && flag(to, CAT_INCOME) != flag(c, CAT_INCOME)) {
    wrong("Income and expense categories do not take over from each other.");
    return;
  }
  kit_addf(&lines, "- delete category %s", category_label(c));
  if (to) {
    kit_addf(&lines, "; %d transaction%s%s to %s", used, plural(used), budgeted ? " and the budgeted amounts go" : used == 1 ? " goes" : " go",
             category_label(to));
    if (!flag(c, CAT_INCOME))
      for (int m = first_month; m <= last_month; m = month_add(m, 1)) {
        budget_cell *from = cell_of(m, c), *add = cell_of(m, to);
        if (!from || !add || !from->budgeted) continue;
        set_number(budgets(), budget_row(m, to), BUD_AMOUNT, (double)(add->budgeted + from->budgeted));
        add->budgeted += from->budgeted; /* the next category of a group adds to this */
      }
    each_row(T_CATEGORY_MAP, r) if (same_text(text_of(r, MAP_TO), c->id)) set_text(T_CATEGORY_MAP, r->id, MAP_TO, to->id);
  }
  kit_add(&lines, "\n");
  set_number(T_CATEGORIES, c->id, DEAD, 1);
}

static void category_change(const char *action, const kit_json *in) {
  const char *name = has(in, "name") ? read_name(in, "name") : NULL;
  const row *g = NULL, *c = NULL, *to = NULL;
  if (problem || (*in_text(in, "group", "") && !(g = read_row(in, "group", T_GROUPS)))) return;
  if (!strcmp(action, "category_create")) {
    if (!name || !g) {
      wrong("A new category needs name and group.");
      return;
    }
    if (!name_is_free(T_CATEGORIES, name, g->id, NULL)) return;
    const char *id = new_id();
    set_text(T_CATEGORIES, id, CAT_NAME, name);
    set_text(T_CATEGORIES, id, CAT_GROUP, g->id);
    set_number(T_CATEGORIES, id, CAT_INCOME, flag(g, GRP_INCOME));
    set_number(T_CATEGORIES, id, CAT_SORT, last_place(T_CATEGORIES, CAT_SORT, 0, NULL, 0) + STEP);
    set_text(T_CATEGORY_MAP, id, MAP_TO, id);
    kit_addf(&lines, "- new category %s\n", category_label(find(T_CATEGORIES, id)));
    return;
  }
  if (!strcmp(action, "group_delete")) {
    if (!g) {
      wrong("group is missing.");
      return;
    }
    if (flag(g, GRP_INCOME)) {
      wrong("The income group cannot be deleted.");
      return;
    }
    if (*in_text(in, "transfer_category", "") && !(to = read_row(in, "transfer_category", T_CATEGORIES))) return;
    if (to && same_text(text_of(to, CAT_GROUP), g->id)) {
      wrong("transfer_category must be in another group.");
      return;
    }
    each_row(T_CATEGORIES, r) if (!problem && alive(r) && same_text(text_of(r, CAT_GROUP), g->id)) delete_category(r, to);
    if (problem) return;
    set_number(T_GROUPS, g->id, DEAD, 1);
    kit_addf(&lines, "- delete category group %s\n", text_of(g, GRP_NAME));
    return;
  }
  if (!(c = read_row(in, "category", T_CATEGORIES))) return;
  if (!strcmp(action, "category_delete")) {
    if (*in_text(in, "transfer_category", "") && !(to = read_row(in, "transfer_category", T_CATEGORIES))) return;
    if (to == c) wrong("transfer_category must be another category.");
    else delete_category(c, to);
    return;
  }
  const char *old = category_label(c);
  int moves = g && !same_text(g->id, text_of(c, CAT_GROUP)), renames = name && !same_text(name, text_of(c, CAT_NAME));
  if (moves && flag(g, GRP_INCOME) != flag(c, CAT_INCOME)) {
    wrong("A category cannot move between income and expenses.");
    return;
  }
  if ((moves || renames) && !name_is_free(T_CATEGORIES, name ? name : text_of(c, CAT_NAME), g ? g->id : text_of(c, CAT_GROUP), c))
    return;
  if (renames) set_text(T_CATEGORIES, c->id, CAT_NAME, name);
  if (moves) {
    double place = last_place(T_CATEGORIES, CAT_SORT, CAT_GROUP, g->id, 0) + STEP;
    set_text(T_CATEGORIES, c->id, CAT_GROUP, g->id);
    set_number(T_CATEGORIES, c->id, CAT_SORT, place);
  }
  if (moves || renames) kit_addf(&lines, "- category %s is now %s\n", old, category_label(c));
  int hidden = in_bool(in, "hidden", flag(c, CAT_HIDDEN));
  if (hidden != flag(c, CAT_HIDDEN)) {
    set_number(T_CATEGORIES, c->id, CAT_HIDDEN, hidden);
    kit_addf(&lines, "- %s category %s\n", hidden ? "hide" : "show", category_label(c));
  }
}

static int payee_uses(const row *p) {
  int n = 0;
  for (int i = 0; i < transaction_count; i++) n += same_text(transactions[i].payee, p->id);
  return n;
}

static const row *read_own_payee(const kit_json *in, const char *key) {
  const row *p = read_row(in, key, T_PAYEES);
  if (!p || !text_of(p, PAY_ACCOUNT)) return p;
  wrong(text_f("%s belongs to an account and stays as it is.", payee_label(p->id)));
  return NULL;
}

static void payee_change(const char *action, const kit_json *in) {
  if (!strcmp(action, "payee_merge")) {
    const row *into = read_own_payee(in, "into");
    const kit_json *list = kit_json_get(in, "payees");
    if (into && !kit_json_first(list)) wrong("payees is missing.");
    int merged = 0;
    for (const kit_json *e = kit_json_first(list); e && !problem; e = kit_json_next(e)) {
      const char *why = NULL;
      const row *p = by_name(T_PAYEES, kit_json_text(e, ""), EXACT, &why);
      if (!p) wrong(why);
      else if (text_of(p, PAY_ACCOUNT)) wrong(text_f("%s belongs to an account and stays as it is.", payee_label(p->id)));
      if (problem || p == into) continue;
      if (!merged++) kit_addf(&lines, "- payee %s takes over: ", payee_label(into->id));
      kit_addf(&lines, "%s%s (%d transaction%s)", merged > 1 ? ", " : "", payee_label(p->id), payee_uses(p), plural(payee_uses(p)));
      each_row(T_PAYEE_MAP, r) if (same_text(text_of(r, MAP_TO), p->id)) set_text(T_PAYEE_MAP, r->id, MAP_TO, into->id);
      set_number(T_PAYEES, p->id, DEAD, 1);
      for (int i = 0; i < transaction_count; i++) /* what comes later in the same call counts them there */
        if (same_text(transactions[i].payee, p->id)) transactions[i].payee = into->id;
    }
    if (merged) kit_add(&lines, "\n");
    return;
  }
  const row *p = read_own_payee(in, "payee");
  if (!p) return;
  if (!strcmp(action, "payee_delete")) {
    int uses = payee_uses(p);
    if (uses) {
      wrong(text_f("%s is used by %d transaction%s; merge it into another payee instead.", payee_label(p->id), uses, plural(uses)));
      return;
    }
    kit_addf(&lines, "- delete payee %s\n", payee_label(p->id));
    set_number(T_PAYEES, p->id, DEAD, 1);
    return;
  }
  const char *name = read_name(in, "name"), *old = payee_label(p->id);
  if (!name || same_text(name, old) || !name_is_free(T_PAYEES, name, NULL, p)) return;
  set_text(T_PAYEES, p->id, PAY_NAME, name);
  kit_addf(&lines, "- payee %s is now called %s\n", old, name);
}

static void note_set(const kit_json *in) {
  const char *id = NULL, *what = NULL;
  if (*in_text(in, "category", "")) {
    const row *c = read_row(in, "category", T_CATEGORIES);
    if (c) id = c->id, what = category_label(c);
  } else if (*in_text(in, "account", "")) {
    const row *a = read_row(in, "account", T_ACCOUNTS);
    if (a) id = text_f("account-%s", a->id), what = account_name(a);
  } else if (*in_text(in, "group", "")) {
    const row *g = read_row(in, "group", T_GROUPS);
    if (g) id = g->id, what = text_of(g, GRP_NAME);
  } else if (month_read(in_text(in, "month", ""))) {
    id = text_f("budget-%s", in_text(in, "month", "")), what = in_text(in, "month", "");
  } else {
    wrong("A note belongs to a category, group, account or month (like 2026-12).");
  }
  if (problem) return;
  if (!has(in, "note")) {
    wrong("note is missing.");
    return;
  }
  const char *note = in_text(in, "note", ""), *old = text_of(find(T_NOTES, id), VALUE);
  if (!strcmp(note, old ? old : "")) return;
  set_text(T_NOTES, id, VALUE, note);
  kit_addf(&lines, "- note of %s: \"%s\" → \"%s\"\n", what ? what : "?", old ? old : "", note);
}

static void setup_one(const kit_json *in) {
  const char *action = in_text(in, "action", "");
  if (!strcmp(action, "account_create")) account_create(in);
  else if (!strncmp(action, "account_", 8)) account_change(action, in);
  else if (!strcmp(action, "group_create") || !strcmp(action, "group_update")) group_change(action, in);
  else if (!strcmp(action, "group_delete") || !strncmp(action, "category_", 9)) category_change(action, in);
  else if (!strncmp(action, "payee_", 6)) payee_change(action, in);
  else if (!strcmp(action, "note_set")) note_set(in);
  else wrong(*action ? "Unknown action." : "action is missing.");
}

/* "3 changes: 2 payee_merge, 1 note_set": stands first, for a long list may not be shown whole to the person. */
static void add_overview(const kit_json *list, int n) {
  kit_text all = lines;
  lines = kit_text_new(KIT_RESULT_MAX - 400);
  kit_addf(&lines, "%d change%s: ", n, plural(n));
  int kinds = 0;
  for (const kit_json *c = kit_json_first(list); c; c = kit_json_next(c)) {
    const char *action = in_text(c, "action", "");
    int before = 0, count = 0;
    for (const kit_json *o = kit_json_first(list), *seen = o; o; o = kit_json_next(o)) {
      if (o == c) seen = NULL; /* from here on it is this one or later */
      if (strcmp(in_text(o, "action", ""), action)) continue;
      count++;
      if (seen) before++;
    }
    if (!before) kit_addf(&lines, "%s%d %s", kinds++ ? ", " : "", count, action);
  }
  kit_add(&lines, "\n");
  kit_add(&lines, all.data);
}

/* Many changes in one go. Each sees what the ones before it did; all that does not fit is told at once. */
static void setup_many(const kit_json *list) {
  kit_text all = kit_text_new(4000);
  int n = 0, wrongs = 0, stale = 0;
  if (!kit_json_first(list)) wrong("changes is missing.");
  for (const kit_json *c = kit_json_first(list); c && wrongs < 20; c = kit_json_next(c)) {
    const char *action = in_text(c, "action", "");
    int before = change_count;
    if (stale) sums_budget();
    setup_one(c);
    /* Payees, names and notes move no money. */
    stale = change_count != before && strncmp(action, "payee_", 6) && strcmp(action, "account_rename") && strcmp(action, "note_set");
    n++;
    if (!problem) continue;
    kit_addf(&all, "%sChange %d: %s", wrongs++ ? "\n" : "", n, problem);
    problem = NULL;
  }
  if (wrongs) wrong(all.data);
  else if (change_count) add_overview(list, n);
}

static int32_t setup_change(const kit_json *in) {
  if (!strcmp(in_text(in, "action", ""), "many")) setup_many(kit_json_get(in, "changes"));
  else setup_one(in);
  return done(NULL);
}

int32_t write_tool(const char *tool, const kit_json *in, int only_preview, int *known) {
  preview = only_preview;
  lines = kit_text_new(KIT_RESULT_MAX - 400);
  if (!strcmp(tool, "transactions.change")) return transactions_change(in);
  if (!strcmp(tool, "budget.change")) return budget_change(in);
  if (!strcmp(tool, "setup.change")) return setup_change(in);
  if (!strcmp(tool, "schedules.change")) return schedules_change(in);
  if (!strcmp(tool, "rules.change")) return rules_change(in);
  *known = 0;
  return 0;
}
