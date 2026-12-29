/*
 * Rules and schedules. A schedule of Actual is a rule with the action "link-schedule" plus a row with name and
 * settings plus a row with the next date; what is changed here is kept together as schedules/app.ts of Actual does.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "budget.h"

/* ---- In words ---- */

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
        for (int i = 1; i < 3; i++) { /* two amounts, or two days */
          const kit_json *e = kit_json_get(v, i == 1 ? "num1" : "num2");
          if (kit_json_kind_of(e) == KIT_JSON_TEXT) kit_add(t, kit_json_text(e, ""));
          else kit_add(t, money((int64_t)kit_json_number(e, 0)));
          if (i == 1) kit_add(t, " and ");
        }
      } else if (kit_json_get(v, "frequency")) {
        add_rhythm(t, v);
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
      {"offBudget", "is off budget"}, {"hasAnyTag", "has one of the tags"}, {"matches", "fits the pattern"}};
  for (size_t i = 0; i < sizeof words / sizeof *words; i++)
    if (!strcmp(op, words[i][0])) return words[i][1];
  return op;
}

static kit_json *read_list(const row *r, int column) {
  const char *s = text_of(r, column);
  kit_json *j = s ? kit_json_read(s, strlen(s)) : NULL;
  return kit_json_kind_of(j) == KIT_JSON_LIST ? j : NULL;
}

/* The living schedule a rule belongs to. */
static const row *schedule_of(const row *rule) {
  each_row(T_SCHEDULES, s)
    if (alive(s) && text_of(s, SCH_RULE) && !strcmp(text_of(s, SCH_RULE), rule->id)) return s;
  const row *found = NULL;
  kit_json *j = read_list(rule, RULE_ACTIONS);
  for (const kit_json *a = kit_json_first(j); a && !found; a = kit_json_next(a))
    if (!strcmp(in_text(a, "op", ""), "link-schedule")) found = find(T_SCHEDULES, in_text(a, "value", ""));
  kit_json_free(j);
  return alive(found) ? found : NULL;
}

static const char *schedule_name(const row *s) {
  const char *name = text_of(s, SCH_NAME);
  return name && *name ? name : "(without name)";
}

/* A rule in words, without its id. */
static void add_rule(kit_text *l, const row *r) {
  const char *op = text_of(r, RULE_OP) && !strcmp(text_of(r, RULE_OP), "or") ? " or " : " and ", *stage = text_of(r, RULE_STAGE);
  kit_json *j = read_list(r, RULE_CONDITIONS);
  kit_add(l, "if ");
  for (const kit_json *c = kit_json_first(j); c; c = kit_json_next(c)) {
    const char *what = in_text(c, "op", "?");
    const kit_json *options = kit_json_get(c, "options");
    if (c != kit_json_first(j)) kit_add(l, op);
    kit_addf(l, "%s%s %s", field_name(in_text(c, "field", "?")),
             in_bool(options, "inflow", 0) ? " coming in" : in_bool(options, "outflow", 0) ? " going out" : "", op_name(what));
    if (!strcmp(what, "onBudget") || !strcmp(what, "offBudget")) continue;
    kit_add(l, " ");
    add_value(l, in_text(c, "field", ""), kit_json_get(c, "value"));
  }
  if (!kit_json_first(j)) kit_add(l, "anything");
  kit_json_free(j);
  j = read_list(r, RULE_ACTIONS);
  kit_add(l, " → ");
  for (const kit_json *a = kit_json_first(j); a; a = kit_json_next(a)) {
    const char *what = in_text(a, "op", "?"), *field = in_text(a, "field", "");
    const kit_json *options = kit_json_get(a, "options");
    if (a != kit_json_first(j)) kit_add(l, ", ");
    if (!strcmp(what, "link-schedule")) {
      kit_addf(l, "link to schedule %s", schedule_name(find(T_SCHEDULES, in_text(a, "value", ""))));
      continue;
    }
    if (!strcmp(what, "delete-transaction")) {
      kit_add(l, "delete the transaction");
      continue;
    }
    if (in_number(options, "splitIndex", 0) > 0) kit_addf(l, "part %d: ", (int)in_number(options, "splitIndex", 0));
    if (!strcmp(what, "append-notes") || !strcmp(what, "prepend-notes")) {
      kit_addf(l, "add \"%s\" %s the notes", in_text(a, "value", ""), *what == 'a' ? "after" : "before");
      continue;
    }
    kit_addf(l, "%s %s ", what, field_name(field));
    const char *template = in_text(options, "template", in_text(options, "formula", ""));
    if (*template) kit_addf(l, "by template %s", template);
    else add_value(l, *field ? field : what, kit_json_get(a, "value"));
  }
  kit_json_free(j);
  if (stage) kit_addf(l, " [%s]", stage);
}

int32_t rules_list(const kit_json *in) {
  const char *query = in_text(in, "query", "");
  int limit = (int)in_number(in, "limit", 100), n = 0;
  kit_text t = kit_text_new(KIT_RESULT_MAX), all = kit_text_new(KIT_RESULT_MAX - 200);
  each_row(T_RULES, r) {
    if (!alive(r) || !text_of(r, RULE_CONDITIONS) || !text_of(r, RULE_ACTIONS)) continue;
    kit_text l = kit_text_new(4000);
    add_rule(&l, r);
    const row *s = schedule_of(r);
    if (contains(l.data, query) && n++ < limit)
      kit_addf(&all, "- %s (id %s%s)\n", l.data, r->id, s ? ", belongs to the schedule" : "");
    kit_text_free(&l);
  }
  if (!n) return say(*query ? "No rule fits." : "There are no rules.");
  kit_addf(&t, "%d rule%s%s:\n%s", n, plural(n), n > limit ? text_f(", the first %d", limit) : "", all.data);
  if (all.cut) kit_add(&t, "\n… (shortened; ask for less)");
  return finish(&t);
}

/* The row that holds the next date of a schedule. */
static row *next_row(const row *schedule) {
  each_row(T_NEXT_DATES, r) {
    const char *s = text_of(r, NXT_SCHEDULE);
    if (!s || strcmp(s, schedule->id) || flag(r, DEAD)) continue;
    return r;
  }
  return NULL;
}

static int next_date(const row *schedule) {
  const row *r = next_row(schedule);
  if (!r) return 0;
  return (int)number_of(r, number_of(r, NXT_LOCAL_AT) == number_of(r, NXT_BASE_AT) ? NXT_LOCAL : NXT_BASE);
}


/* A schedule in words, with its id. */
static void add_schedule(kit_text *t, const row *r) {
  int next = next_date(r), now = today();
  kit_addf(t, "%s: ", schedule_name(r));
  if (flag(r, SCH_COMPLETED)) kit_add(t, "completed");
  else kit_addf(t, "next %s%s", next ? date_text(next) : "unknown", next && next < now ? " (IN THE PAST)" : "");
  kit_json *j = read_list(find(T_RULES, text_of(r, SCH_RULE)), RULE_CONDITIONS);
  for (const kit_json *c = kit_json_first(j); c; c = kit_json_next(c)) {
    const char *field = in_text(c, "field", ""), *op = in_text(c, "op", "is");
    const kit_json *v = kit_json_get(c, "value");
    if (kit_json_kind_of(v) == KIT_JSON_NONE || kit_json_kind_of(v) == KIT_JSON_NULL) continue;
    int date = !strcmp(field, "date");
    if (date && kit_json_kind_of(v) == KIT_JSON_TEXT) kit_add(t, ", once on ");
    else if (date) kit_add(t, ", ");
    else
      kit_addf(t, ", %s%s ", field_name(field),
               !strcmp(op, "is") ? "" : !strcmp(op, "isapprox") ? " about" : !strcmp(op, "isbetween") ? " between" : text_f(" %s", op));
    if (date && kit_json_kind_of(v) == KIT_JSON_TEXT) kit_add(t, kit_json_text(v, ""));
    else add_value(t, field, v);
  }
  kit_json_free(j);
  if (flag(r, SCH_POSTS)) kit_add(t, ", enters itself");
  kit_addf(t, " (id %s)", r->id);
}

typedef struct {
  const row *r;
  int next;
} schedule_line;

static int soonest(const void *a, const void *b) { return ((const schedule_line *)a)->next - ((const schedule_line *)b)->next; }

int32_t schedules_list(const kit_json *in) {
  int all = in_bool(in, "completed", 0), n = 0;
  schedule_line *list = keep(((size_t)tables[T_SCHEDULES].count + 1) * sizeof *list);
  each_row(T_SCHEDULES, r) if (alive(r) && (all || !flag(r, SCH_COMPLETED))) list[n++] = (schedule_line){r, next_date(r)};
  if (!n) return say("There are no schedules.");
  qsort(list, (size_t)n, sizeof *list, soonest);
  kit_text t = kit_text_new(KIT_RESULT_MAX);
  kit_addf(&t, "%d schedule%s, soonest first:\n", n, plural(n));
  for (int i = 0; i < n; i++) {
    kit_add(&t, "- ");
    add_schedule(&t, list[i].r);
    kit_add(&t, "\n");
  }
  return finish(&t);
}

/* ---- Writing JSON ---- */

typedef struct {
  const char *key, *json; /* NULL: leave it out */
} member;

/* An object as it was, with some members replaced, left out or added. */
static const char *object_with(const kit_json *old, const member *new, int n) {
  kit_text t = kit_text_new(SIZE_MAX);
  int count = 0;
  kit_add(&t, "{");
  for (const kit_json *e = kit_json_first(old); e; e = kit_json_next(e)) {
    int i = 0;
    while (i < n && strcmp(new[i].key, kit_json_key(e))) i++;
    if (i < n) continue;
    if (count++) kit_add(&t, ",");
    kit_add_quoted(&t, kit_json_key(e));
    kit_add(&t, ":");
    kit_add_json(&t, e);
  }
  for (int i = 0; i < n; i++) {
    if (!new[i].json) continue;
    if (count++) kit_add(&t, ",");
    kit_add_quoted(&t, new[i].key);
    kit_addf(&t, ":%s", new[i].json);
  }
  kit_add(&t, "}");
  return t.data;
}

static const char *quoted(const char *s) {
  kit_text t = kit_text_new(SIZE_MAX);
  kit_add_quoted(&t, s);
  return t.data;
}

/* The same value, whatever the order of its members? */
static int same_json(const kit_json *a, const kit_json *b) {
  if (kit_json_kind_of(a) != kit_json_kind_of(b)) return 0;
  switch (kit_json_kind_of(a)) {
    case KIT_JSON_BOOL: return kit_json_bool(a, 0) == kit_json_bool(b, 0);
    case KIT_JSON_NUMBER: return kit_json_number(a, 0) == kit_json_number(b, 0);
    case KIT_JSON_TEXT: return !strcmp(kit_json_text(a, ""), kit_json_text(b, ""));
    case KIT_JSON_LIST:
      a = kit_json_first(a), b = kit_json_first(b);
      for (; a && b; a = kit_json_next(a), b = kit_json_next(b))
        if (!same_json(a, b)) return 0;
      return !a && !b;
    case KIT_JSON_OBJECT:
      if (kit_json_count(a) != kit_json_count(b)) return 0;
      for (const kit_json *e = kit_json_first(a); e; e = kit_json_next(e))
        if (!same_json(e, kit_json_get(b, kit_json_key(e)))) return 0;
      return 1;
    default: return 1;
  }
}

/* Sets a column with JSON, unless it says the same already. */
static void set_json(const row *r, int column, const char *json) {
  kit_json *old = read_list(r, column), *new = kit_json_read(json, strlen(json));
  if (!old || !same_json(old, new)) set_text(T_RULES, r->id, column, json);
  kit_json_free(old);
  kit_json_free(new);
}

/* ---- Schedules ---- */

static const char *const RHYTHM_KEYS[] = {"interval", "patterns", "end", "occurrences", "weekend"};
#define RHYTHM_KEY_COUNT (sizeof RHYTHM_KEYS / sizeof *RHYTHM_KEYS)

/* The patterns of a month as Actual writes them; NULL and a problem when one is wrong. */
static const char *read_patterns(const kit_json *list) {
  kit_text t = kit_text_new(SIZE_MAX);
  int n = 0;
  kit_add(&t, "[");
  for (const kit_json *p = kit_json_first(list); p; p = kit_json_next(p)) {
    const char *type = in_text(p, "type", "");
    double value = in_number(p, "value", 0);
    int day = !strcmp(type, "day");
    if (!day && !(strlen(type) == 2 && strstr("SU MO TU WE TH FR SA", type))) wrong("type of a pattern is day, MO, TU, WE, TH, FR, SA or SU.");
    if (value != floor(value) || !value || value < -1 || value > (day ? 31 : 5))
      wrong(day ? "value of a day is 1 to 31, or -1 for the last day of the month."
                : "value of a weekday is 1 to 5 for the first to fifth of the month, or -1 for the last.");
    kit_addf(&t, "%s{\"value\":%d,\"type\":\"%s\"}", n++ ? "," : "", (int)value, type);
  }
  kit_add(&t, "]");
  return problem ? NULL : t.data;
}

/*
 * The new value of the date, as JSON; NULL when the input says nothing about it or with a problem. `old` is NULL for a
 * new schedule. What the input does not name stays.
 */
static const char *read_date_value(const kit_json *in, const kit_json *old) {
  const char *frequency = in_text(in, "frequency", ""), *date = in_text(in, "date", ""), *end = in_text(in, "end", ""),
             *weekend = in_text(in, "weekend", "");
  const char *extra = NULL;
  for (size_t i = 0; i < RHYTHM_KEY_COUNT; i++)
    if (has(in, RHYTHM_KEYS[i])) extra = RHYTHM_KEYS[i];
  if (!*frequency && !extra && !has(in, "date")) return NULL;
  if (has(in, "date") && !date_read(date)) return wrong(text_f("\"%s\" is no date like 2026-12-31.", date)), NULL;

  int repeated = kit_json_kind_of(old) == KIT_JSON_OBJECT;
  if (*frequency ? !strcmp(frequency, "once") : !repeated) {
    if (extra) return wrong(text_f("%s belongs to something that repeats; give frequency, too.", extra)), NULL;
    if (*date) return quoted(date);
    int next = next_date_of(old, today());
    if (!next) return wrong("date is missing."), NULL;
    return quoted(date_text(next));
  }

  member m[10];
  int n = 0;
  const char *start = *date ? date : repeated ? in_text(old, "start", "") : kit_json_text(old, "");
  if (!date_read(start)) return wrong("date is missing: the first day."), NULL;
  m[n++] = (member){"start", quoted(start)};
  int monthly = !strcmp(*frequency ? frequency : in_text(old, "frequency", ""), "monthly");
  if (*frequency) m[n++] = (member){"frequency", quoted(frequency)};
  if (has(in, "interval") || !repeated) {
    double every = in_number(in, "interval", 1);
    if (every < 1 || every > 1000 || every != floor(every)) return wrong("interval is a whole number from 1 on."), NULL;
    m[n++] = (member){"interval", text_f("%d", (int)every)};
  }
  const kit_json *patterns = kit_json_get(in, "patterns");
  if (kit_json_first(patterns) && !monthly) return wrong("patterns only go with frequency monthly."), NULL;
  if (patterns || !repeated || !monthly) {
    const char *list = read_patterns(patterns);
    if (!list) return NULL;
    m[n++] = (member){"patterns", list};
  }
  if (*weekend || !repeated) {
    int skip = *weekend && strcmp(weekend, "stay");
    if (skip && strcmp(weekend, "before") && strcmp(weekend, "after")) return wrong("weekend is stay, before or after."), NULL;
    m[n++] = (member){"skipWeekend", skip ? "true" : "false"};
    if (skip || !repeated) m[n++] = (member){"weekendSolveMode", quoted(skip ? weekend : "after")};
  }
  if (*end && has(in, "occurrences")) return wrong("Give either end or occurrences."), NULL;
  if (has(in, "occurrences")) {
    double times = in_number(in, "occurrences", 0);
    if (times < 1 || times > 10000 || times != floor(times)) return wrong("occurrences is a whole number from 1 on."), NULL;
    m[n++] = (member){"endMode", "\"after_n_occurrences\""};
    m[n++] = (member){"endOccurrences", text_f("%d", (int)times)};
  } else if (*end && strcmp(end, "never")) {
    if (!date_read(end)) return wrong(text_f("end is never or a date like 2026-12-31, not \"%s\".", end)), NULL;
    m[n++] = (member){"endMode", "\"on_date\""};
    m[n++] = (member){"endDate", quoted(end)};
  } else if (*end || !repeated) {
    m[n++] = (member){"endMode", "\"never\""};
  }
  const char *json = object_with(repeated ? old : NULL, m, n);
  kit_json *new = kit_json_read(json, strlen(json));
  if (!next_date_of(new, today())) wrong("With these dates it would never happen: the end is before the first time.");
  else if (*date && repeated && !patterns && !is_date_of(new, date_read(date)))
    wrong(text_f("%s is not on the days this schedule repeats on; give patterns, too (an empty list: the day of the date).", date));
  kit_json_free(new);
  return problem ? NULL : json;
}

/* The new amount as JSON and how it compares; NULL when the input says nothing about it or with a problem. */
static const char *read_amount_value(const kit_json *in, const kit_json *old, const char **op) {
  const char *type = in_text(in, "amount_type", "");
  const kit_json *value = kit_json_get(old, "value");
  int64_t a, b;
  *op = !*type ? in_text(old, "op", "is") : !strcmp(type, "about") ? "isapprox" : !strcmp(type, "range") ? "isbetween" : "is";
  if (*type && strcmp(type, "exact") && strcmp(type, "about") && strcmp(type, "range"))
    return wrong("amount_type is exact, about or range."), NULL;
  if (has(in, "amount_to") && !*type) *op = "isbetween";
  int range = !strcmp(*op, "isbetween");
  if (!has(in, "amount") && !has(in, "amount_to")) {
    if (!*type || !strcmp(*op, in_text(old, "op", ""))) return NULL;
    if (range || kit_json_kind_of(value) != KIT_JSON_NUMBER) return wrong(text_f("amount_type %s needs the amount, too.", type)), NULL;
    return text_f("%lld", (long long)kit_json_number(value, 0));
  }
  if (!read_amount(in, "amount", &a)) return NULL;
  if (!range) {
    if (has(in, "amount_to")) return wrong("amount_to only goes with amount_type range."), NULL;
    return text_f("%lld", (long long)a);
  }
  if (!has(in, "amount_to")) return wrong("A range needs amount and amount_to; for one amount give amount_type exact or about."), NULL;
  if (!read_amount(in, "amount_to", &b)) return NULL;
  return text_f("{\"num1\":%lld,\"num2\":%lld}", (long long)(a < b ? a : b), (long long)(a < b ? b : a));
}

typedef enum { PAYEE, ACCOUNT, DATE, AMOUNT, PLACES } place;

/* Which of the four a condition of a schedule is (extractScheduleConds). */
static place place_of(const kit_json *c) {
  const char *field = in_text(c, "field", ""), *op = in_text(c, "op", "");
  int is = !strcmp(op, "is"), about = !strcmp(op, "isapprox");
  if (is && (!strcmp(field, "description") || !strcmp(field, "payee"))) return PAYEE;
  if (is && (!strcmp(field, "acct") || !strcmp(field, "account"))) return ACCOUNT;
  if ((is || about) && !strcmp(field, "date")) return DATE;
  if ((is || about || !strcmp(op, "isbetween")) && !strcmp(field, "amount")) return AMOUNT;
  return PLACES;
}

/* A plain "set amount" of the rule follows the amount of the schedule, else it would undo it. */
static void sync_amount_action(const row *rule, const char *amount) {
  kit_json *actions = read_list(rule, RULE_ACTIONS), *v = kit_json_read(amount, strlen(amount));
  double middle = kit_json_kind_of(v) == KIT_JSON_OBJECT ? floor((in_number(v, "num1", 0) + in_number(v, "num2", 0)) / 2 + 0.5)
                                                         : kit_json_number(v, 0);
  kit_text t = kit_text_new(SIZE_MAX);
  kit_add(&t, "[");
  for (const kit_json *a = kit_json_first(actions); a; a = kit_json_next(a)) {
    const kit_json *options = kit_json_get(a, "options");
    int plain = !strcmp(in_text(a, "op", ""), "set") && !strcmp(in_text(a, "field", ""), "amount") &&
                !*in_text(options, "template", "") && !*in_text(options, "formula", "");
    if (a != kit_json_first(actions)) kit_add(&t, ",");
    if (plain) kit_add(&t, object_with(a, &(member){"value", text_f("%.0f", middle)}, 1));
    else kit_add_json(&t, a);
  }
  kit_add(&t, "]");
  if (kit_json_first(actions)) set_json(rule, RULE_ACTIONS, t.data);
  kit_json_free(actions);
  kit_json_free(v);
}

/* Has the coming date been paid? Actual takes a linked transaction up to two days early. */
static int is_paid(const row *schedule, int next) {
  int from = day_add(next, -2);
  for (int i = 0; i < transaction_count; i++) {
    const char *s = text_of(transactions[i].r, TX_SCHEDULE);
    if (s && transactions[i].date >= from && !strcmp(s, schedule->id)) return 1;
  }
  return 0;
}

static void set_next(const row *schedule, int next) {
  if (!next || next == next_date(schedule)) return;
  const row *r = next_row(schedule);
  if (r) {
    double at = (double)now_ms();
    if (at <= number_of(r, NXT_LOCAL_AT)) at = number_of(r, NXT_LOCAL_AT) + 1; /* must differ, else the local date counts */
    set_number(T_NEXT_DATES, r->id, NXT_BASE, next);
    set_number(T_NEXT_DATES, r->id, NXT_BASE_AT, at);
    return;
  }
  const char *id = new_id();
  double at = (double)now_ms();
  set_text(T_NEXT_DATES, id, NXT_SCHEDULE, schedule->id);
  set_number(T_NEXT_DATES, id, NXT_LOCAL, next);
  set_number(T_NEXT_DATES, id, NXT_LOCAL_AT, at);
  set_number(T_NEXT_DATES, id, NXT_BASE, next);
  set_number(T_NEXT_DATES, id, NXT_BASE_AT, at);
}

/* Is only the end another one? Then the coming date stays as it is, if it is still part of the rhythm. */
static int same_days(const kit_json *a, const kit_json *b) {
  static const char *const keys[] = {"start", "frequency", "interval", "patterns", "skipWeekend", "weekendSolveMode"};
  if (kit_json_kind_of(a) != KIT_JSON_OBJECT || kit_json_kind_of(b) != KIT_JSON_OBJECT) return same_json(a, b);
  for (size_t i = 0; i < sizeof keys / sizeof *keys; i++)
    if (!same_json(kit_json_get(a, keys[i]), kit_json_get(b, keys[i]))) return 0;
  return 1;
}

/* Reads what the input says about name, payee, account, date and amount into the schedule and its rule. */
static int fill_schedule(const kit_json *in, const row *schedule, const row *rule, int is_new) {
  const char *value[PLACES] = {0}, *amount_op = "is";
  int remove[PLACES] = {0};
  kit_json *conditions = read_list(rule, RULE_CONDITIONS);
  const kit_json *old[PLACES] = {0};
  if (!conditions && !is_new) return wrong("The rule of this schedule is broken; open and save the schedule once in Actual.");
  for (const kit_json *c = kit_json_first(conditions); c; c = kit_json_next(c))
    if (place_of(c) < PLACES && !old[place_of(c)]) old[place_of(c)] = c;

  if (has(in, "name")) {
    const char *name = in_text(in, "name", "");
    if (*name && !(name = read_name(in, "name"))) return 0;
    each_row(T_SCHEDULES, s)
      if (*name && s != schedule && alive(s) && text_of(s, SCH_NAME) && !strcmp(text_of(s, SCH_NAME), name))
        return wrong(text_f("There is already a schedule \"%s\" (id %s).", name, s->id));
    const char *was = text_of(schedule, SCH_NAME);
    if (strcmp(name, was ? was : "")) set_text(T_SCHEDULES, schedule->id, SCH_NAME, *name ? name : NULL);
  }
  if (has(in, "account")) {
    const row *a = *in_text(in, "account", "") ? read_row(in, "account", T_ACCOUNTS) : NULL;
    if (problem) return 0;
    if (a && flag(a, ACC_CLOSED)) return wrong(text_f("Account %s is closed.", account_name(a)));
    if (a) value[ACCOUNT] = quoted(a->id);
    remove[ACCOUNT] = !a;
  }
  if (*in_text(in, "transfer_account", "")) {
    if (*in_text(in, "payee", "")) return wrong("Give either payee or transfer_account.");
    const row *a = read_row(in, "transfer_account", T_ACCOUNTS);
    const char *payee = a ? transfer_payee(a) : NULL;
    if (!payee) return 0;
    if (flag(a, ACC_CLOSED)) return wrong(text_f("Account %s is closed.", account_name(a)));
    value[PAYEE] = quoted(payee);
    const char *own = value[ACCOUNT] ? value[ACCOUNT] : quoted(in_text(old[ACCOUNT], "value", ""));
    if (!strcmp(own, quoted(a->id))) return wrong("A transfer needs two different accounts.");
  } else if (has(in, "payee")) {
    const char *payee;
    if (!read_payee(in, &payee)) return 0;
    if (payee) value[PAYEE] = quoted(payee);
    remove[PAYEE] = !payee;
  }
  value[DATE] = read_date_value(in, kit_json_get(old[DATE], "value"));
  if (problem) return 0;
  value[AMOUNT] = read_amount_value(in, old[AMOUNT], &amount_op);
  if (problem) return 0;
  if (is_new && !value[DATE]) return wrong("date is missing.");
  if (is_new && !value[AMOUNT]) return wrong("amount is missing.");

  static const char *const fields[PLACES] = {"description", "acct", "date", "amount"};
  kit_text t = kit_text_new(SIZE_MAX);
  int n = 0;
  kit_add(&t, "[");
  for (const kit_json *c = kit_json_first(conditions); c; c = kit_json_next(c)) {
    place p = place_of(c);
    int mine = p < PLACES && old[p] == c;
    if (mine && remove[p]) continue;
    if (n++) kit_add(&t, ",");
    if (mine && value[p]) {
      member m[2] = {{"value", value[p]}, {"op", quoted(p == AMOUNT ? amount_op : in_text(c, "op", "is"))}};
      kit_add(&t, object_with(c, m, 2));
    } else {
      kit_add_json(&t, c);
    }
  }
  for (int p = 0; p < PLACES; p++)
    if (value[p] && !old[p])
      kit_addf(&t, "%s{\"op\":\"%s\",\"field\":\"%s\",\"value\":%s}", n++ ? "," : "",
               p == DATE ? "isapprox" : p == AMOUNT ? amount_op : "is", fields[p], value[p]);
  kit_add(&t, "]");
  set_json(rule, RULE_CONDITIONS, t.data);
  if (value[AMOUNT]) sync_amount_action(rule, value[AMOUNT]);

  int has_account = value[ACCOUNT] || (old[ACCOUNT] && *in_text(old[ACCOUNT], "value", "") && !remove[ACCOUNT]);
  int posts = in_bool(in, "enters_itself", flag(schedule, SCH_POSTS));
  if (posts && !has_account) return wrong("A schedule that enters itself needs an account.");
  if (is_new || posts != flag(schedule, SCH_POSTS)) set_number(T_SCHEDULES, schedule->id, SCH_POSTS, posts);
  int completed = in_bool(in, "completed", flag(schedule, SCH_COMPLETED)), again = !completed && flag(schedule, SCH_COMPLETED);
  if (completed != flag(schedule, SCH_COMPLETED)) set_number(T_SCHEDULES, schedule->id, SCH_COMPLETED, completed);

  /* The next date, as Actual sets it. */
  const kit_json *was = kit_json_get(old[DATE], "value");
  kit_json *is = value[DATE] ? kit_json_read(value[DATE], strlen(value[DATE])) : NULL;
  const kit_json *now = is ? is : was;
  int next = next_date(schedule), last = last_date_of(now);
  int other_account = value[ACCOUNT] && strcmp(value[ACCOUNT], quoted(in_text(old[ACCOUNT], "value", "")));
  int keep_next = !is_new && !again && !other_account && next && same_days(was, now) && (!last || next <= last) &&
                  (next >= today() || !is_paid(schedule, next));
  if (is_new || again || other_account || (is && !same_json(was, is)))
    if (!keep_next) set_next(schedule, next_date_of(now, today()));
  kit_json_free(is);
  kit_json_free(conditions);
  return 1;
}

static int add_schedule_entry(const kit_json *in) {
  if (*in_text(in, "id", "")) return wrong("A new schedule has no id; action update changes one that is there.");
  const char *id = new_id(), *rule = new_id();
  set_text(T_RULES, rule, RULE_STAGE, NULL);
  set_text(T_RULES, rule, RULE_OP, "and");
  set_text(T_RULES, rule, RULE_ACTIONS, text_f("[{\"op\":\"link-schedule\",\"value\":\"%s\"}]", id));
  set_text(T_SCHEDULES, id, SCH_RULE, rule);
  if (!fill_schedule(in, find(T_SCHEDULES, id), find(T_RULES, rule), 1)) return 0;
  kit_add(&lines, "- new: ");
  add_schedule(&lines, find(T_SCHEDULES, id));
  kit_add(&lines, "\n");
  return 1;
}

static const row *read_schedule(const kit_json *in, const char *key) {
  const row *s = read_row(in, key, T_SCHEDULES);
  if (s && !alive(find(T_RULES, text_of(s, SCH_RULE))))
    return wrong(text_f("The rule of schedule %s is missing; open and save the schedule once in Actual.", schedule_name(s))), NULL;
  return s;
}

static int update_schedule(const kit_json *in) {
  const row *s = read_schedule(in, "id");
  if (!s) return 0;
  int before = change_count;
  kit_text was = kit_text_new(4000);
  add_schedule(&was, s);
  if (!fill_schedule(in, s, find(T_RULES, text_of(s, SCH_RULE)), 0)) return 0;
  if (change_count == before) return 1;
  kit_addf(&lines, "- before: %s\n  after:  ", was.data);
  add_schedule(&lines, s);
  kit_add(&lines, "\n");
  return 1;
}

static int delete_schedule(const char *id) {
  const char *why = NULL;
  const row *s = by_name(T_SCHEDULES, id, EXACT, &why);
  if (!s) return wrong(why);
  kit_add(&lines, "- delete ");
  add_schedule(&lines, s);
  kit_add(&lines, "\n");
  if (find(T_RULES, text_of(s, SCH_RULE))) set_number(T_RULES, text_of(s, SCH_RULE), DEAD, 1);
  set_number(T_SCHEDULES, s->id, DEAD, 1);
  return 1;
}

/* ---- Rules ---- */

typedef enum { IDS, WORDS, AMOUNTS, DATES, YES_NO } kind;
typedef struct {
  const char *name, *inside; /* as Actual shows it and as it keeps it */
  kind kind;
  table_id table;
} field;

static const field FIELDS[] = {
    {"payee", "description", IDS, T_PAYEES},   {"account", "acct", IDS, T_ACCOUNTS},
    {"category", "category", IDS, T_CATEGORIES}, {"category_group", "category_group", IDS, T_GROUPS},
    {"imported_payee", "imported_description", WORDS, TABLES}, {"notes", "notes", WORDS, TABLES},
    {"amount", "amount", AMOUNTS, TABLES},     {"date", "date", DATES, TABLES},
    {"cleared", "cleared", YES_NO, TABLES},
};

static const field *read_field(const kit_json *in) {
  const char *s = in_text(in, "field", "");
  for (size_t i = 0; i < sizeof FIELDS / sizeof *FIELDS; i++)
    if (!strcmp(FIELDS[i].name, s)) return &FIELDS[i];
  wrong(*s ? text_f("There is no field \"%s\" for this.", s) : "field is missing.");
  return NULL;
}

static int is_one_of(const char *s, const char *const *list) {
  while (*list && strcmp(*list, s)) list++;
  return *list != NULL;
}

/* One value of a condition as JSON; for ids a name does, too. NULL and a problem when it does not fit. */
static const char *read_value(const field *f, const char *s) {
  if (f->kind == IDS) {
    const char *why = NULL;
    const row *r = *s ? by_name(f->table, s, EXACT, &why) : NULL;
    if (*s && !r) return wrong(why), NULL;
    return r ? quoted(r->id) : "null"; /* without one */
  }
  if (f->kind == DATES && !date_read(s)) return wrong(text_f("\"%s\" is no date like 2026-12-31.", s)), NULL;
  if (f->kind == YES_NO) {
    if (strcmp(s, "true") && strcmp(s, "false")) return wrong(text_f("%s is true or false.", f->name)), NULL;
    return keep_text(s, strlen(s));
  }
  return quoted(s);
}

static const char *read_condition(const kit_json *in) {
  static const char *const contained[] = {"contains", "doesNotContain", "matches", NULL}, *const many[] = {"oneOf", "notOneOf", NULL},
                           *const equal[] = {"is", "isNot", NULL}, *const tags[] = {"hasTags", "hasAnyTag", NULL},
                           *const sizes[] = {"is", "isapprox", "isbetween", "gt", "gte", "lt", "lte", NULL},
                           *const budget[] = {"onBudget", "offBudget", NULL};
  const field *f = read_field(in);
  const char *op = in_text(in, "op", "is"), *value = NULL, *direction = in_text(in, "direction", ""), *options = "";
  if (!f) return NULL;
  int list = is_one_of(op, many), text = f->kind == IDS || f->kind == WORDS;
  int fits = text ? is_one_of(op, equal) || is_one_of(op, contained) || (list && strcmp(f->name, "notes")) ||
                        (is_one_of(op, tags) && !strcmp(f->name, "notes")) || (is_one_of(op, budget) && !strcmp(f->name, "account"))
                  : f->kind == YES_NO ? !strcmp(op, "is") : is_one_of(op, sizes);
  if (!fits) return wrong(text_f("%s cannot be compared with \"%s\".", f->name, op)), NULL;
  if (*direction) {
    if (f->kind != AMOUNTS || (strcmp(direction, "in") && strcmp(direction, "out"))) return wrong("direction is in or out and goes with amount."), NULL;
    options = *direction == 'i' ? ",\"options\":{\"inflow\":true}" : ",\"options\":{\"outflow\":true}";
  }
  if (is_one_of(op, budget)) {
    value = "\"\"";
  } else if (f->kind == AMOUNTS) {
    int64_t a, b;
    if (!read_amount(in, "amount", &a)) return NULL;
    if (*direction && a < 0) return wrong("With direction the amount has no sign."), NULL;
    value = text_f("%lld", (long long)a);
    if (!strcmp(op, "isbetween")) {
      if (!read_amount(in, "amount_to", &b)) return NULL;
      value = text_f("{\"num1\":%lld,\"num2\":%lld}", (long long)a, (long long)b);
    }
  } else if (list) {
    kit_text t = kit_text_new(SIZE_MAX);
    const kit_json *values = kit_json_get(in, "values");
    if (!kit_json_first(values)) return wrong(text_f("%s needs values.", op)), NULL;
    for (const kit_json *v = kit_json_first(values); v; v = kit_json_next(v)) {
      const char *one = read_value(f, kit_json_text(v, ""));
      if (!one) return NULL;
      kit_addf(&t, "%s%s", v == kit_json_first(values) ? "[" : ",", one);
    }
    kit_add(&t, "]");
    value = t.data;
  } else if (!strcmp(op, "isbetween")) {
    const char *a = read_value(f, in_text(in, "value", "")), *b = a ? read_value(f, in_text(in, "value_to", "")) : NULL;
    if (!b) return NULL;
    value = text_f("{\"num1\":%s,\"num2\":%s}", a, b);
  } else {
    const char *s = in_text(in, "value", "");
    if (!has(in, "value")) return wrong(text_f("The condition on %s has no value.", f->name)), NULL;
    if (!*s && !is_one_of(op, equal)) return wrong(text_f("%s needs a value.", op)), NULL;
    value = is_one_of(op, contained) || is_one_of(op, tags) ? quoted(s) : read_value(f, s);
    if (!value) return NULL;
  }
  return text_f("{\"op\":\"%s\",\"field\":\"%s\",\"value\":%s%s}", op, f->inside, value, options);
}

static const char *read_action(const kit_json *in) {
  const char *op = in_text(in, "op", "set"), *s = in_text(in, "value", "");
  if (!strcmp(op, "delete-transaction")) return "{\"op\":\"delete-transaction\",\"value\":\"\"}";
  if (!strcmp(op, "append-notes") || !strcmp(op, "prepend-notes")) {
    if (!*s) return wrong(text_f("%s needs a value.", op)), NULL;
    return text_f("{\"op\":\"%s\",\"value\":%s}", op, quoted(s));
  }
  if (strcmp(op, "set")) return wrong("op of an action is set, prepend-notes, append-notes or delete-transaction."), NULL;
  const field *f = read_field(in);
  if (!f) return NULL;
  if (f->table == T_GROUPS || !strcmp(f->name, "imported_payee")) return wrong(text_f("A rule cannot set %s.", f->name)), NULL;
  const char *value;
  int64_t amount;
  if (f->kind == AMOUNTS) {
    if (!read_amount(in, "amount", &amount)) return NULL;
    value = text_f("%lld", (long long)amount);
  } else if (!has(in, "value")) {
    return wrong(text_f("The action on %s has no value.", f->name)), NULL;
  } else if (f->table == T_ACCOUNTS && !*s) {
    return wrong("An action cannot take the account away."), NULL;
  } else if (f->table == T_PAYEES && *s && !alive(find(T_PAYEES, s))) { /* a new name makes a new payee */
    const char *payee;
    kit_json *named = kit_json_read(text_f("{\"payee\":%s}", quoted(s)), strlen(quoted(s)) + 10);
    int fine = read_payee(named, &payee);
    kit_json_free(named);
    if (!fine) return NULL;
    value = quoted(payee);
  } else if (!(value = read_value(f, s))) {
    return NULL;
  }
  return text_f("{\"op\":\"set\",\"field\":\"%s\",\"value\":%s}", f->inside, value);
}

static const char *read_all(const kit_json *list, const char *(*read)(const kit_json *), const char *what) {
  kit_text t = kit_text_new(SIZE_MAX);
  if (!kit_json_first(list)) return wrong(text_f("A rule needs at least one of its %s.", what)), NULL;
  for (const kit_json *e = kit_json_first(list); e; e = kit_json_next(e)) {
    const char *one = read(e);
    if (!one) return NULL;
    kit_addf(&t, "%s%s", e == kit_json_first(list) ? "[" : ",", one);
  }
  kit_add(&t, "]");
  return t.data;
}

static int fill_rule(const kit_json *in, const row *r, int is_new) {
  const char *stage = in_text(in, "stage", ""), *match = in_text(in, "match", "");
  if (*stage && strcmp(stage, "pre") && strcmp(stage, "default") && strcmp(stage, "post")) return wrong("stage is pre, default or post.");
  if (*match && strcmp(match, "all") && strcmp(match, "any")) return wrong("match is all or any.");
  if (*stage || is_new) {
    const char *new = !*stage || !strcmp(stage, "default") ? NULL : stage, *old = text_of(r, RULE_STAGE);
    if (is_new || strcmp(new ? new : "", old ? old : "")) set_text(T_RULES, r->id, RULE_STAGE, new);
  }
  if (*match || is_new) {
    const char *new = !strcmp(match, "any") ? "or" : "and", *old = text_of(r, RULE_OP);
    if (strcmp(new, old ? old : "and") || is_new) set_text(T_RULES, r->id, RULE_OP, new);
  }
  if (has(in, "conditions") || is_new) {
    const char *json = read_all(kit_json_get(in, "conditions"), read_condition, "conditions");
    if (!json) return 0;
    set_json(r, RULE_CONDITIONS, json);
  }
  if (has(in, "actions") || is_new) {
    kit_json *old = read_list(r, RULE_ACTIONS);
    for (const kit_json *a = kit_json_first(old); a; a = kit_json_next(a)) {
      const kit_json *options = kit_json_get(a, "options");
      if (*in_text(options, "template", "") || *in_text(options, "formula", "") || in_number(options, "splitIndex", 0) > 0 ||
          !strcmp(in_text(a, "op", ""), "set-split-amount"))
        return wrong("This rule splits or uses a template; its actions can only be changed in Actual.");
    }
    kit_json_free(old);
    const char *json = read_all(kit_json_get(in, "actions"), read_action, "actions");
    if (!json) return 0;
    set_json(r, RULE_ACTIONS, json);
  }
  return 1;
}

static int add_rule_entry(const kit_json *in) {
  if (*in_text(in, "id", "")) return wrong("A new rule has no id; action update changes one that is there.");
  const char *id = new_id();
  const row *twin = NULL;
  set_text(T_RULES, id, RULE_STAGE, NULL);
  if (!fill_rule(in, find(T_RULES, id), 1)) return 0;
  kit_text new = kit_text_new(4000);
  add_rule(&new, find(T_RULES, id));
  each_row(T_RULES, r) {
    kit_text old = kit_text_new(4000);
    if (alive(r) && strcmp(r->id, id)) add_rule(&old, r);
    if (!strcmp(old.data, new.data)) twin = r;
    kit_text_free(&old);
  }
  if (twin) kit_addf(&lines, "  ! the next one is there already (id %s)\n", twin->id);
  kit_addf(&lines, "- new: %s (id %s)\n", new.data, id);
  return 1;
}

/* The living rule of that id that does not belong to a schedule. */
static const row *own_rule(const char *id) {
  const row *r = find(T_RULES, id), *s;
  if (!*id) return wrong("id is missing."), NULL;
  if (!alive(r)) return wrong(text_f("There is no rule with id %s.", id)), NULL;
  if (!(s = schedule_of(r))) return r;
  wrong(text_f("Rule %s belongs to the schedule %s (id %s) and stays as it is; change the schedule instead.", id, schedule_name(s), s->id));
  return NULL;
}

static int update_rule(const kit_json *in) {
  const row *r = own_rule(in_text(in, "id", ""));
  if (!r) return 0;
  int before = change_count;
  kit_text was = kit_text_new(4000);
  add_rule(&was, r);
  if (!fill_rule(in, r, 0)) return 0;
  if (change_count == before) return 1;
  kit_addf(&lines, "- before: %s\n  after:  ", was.data);
  add_rule(&lines, r);
  kit_addf(&lines, " (id %s)\n", r->id);
  return 1;
}

static int delete_rule(const char *id) {
  const row *r = own_rule(id);
  if (!r) return 0;
  kit_add(&lines, "- delete ");
  add_rule(&lines, r);
  kit_addf(&lines, " (id %s)\n", r->id);
  set_number(T_RULES, r->id, DEAD, 1);
  return 1;
}

/* ---- Many at once ---- */

static int32_t change_all(const kit_json *in, const char *list, const char *what, int (*add)(const kit_json *),
                          int (*update)(const kit_json *), int (*delete)(const char *)) {
  const char *action = in_text(in, "action", "");
  int n = 0, is_add = !strcmp(action, "add");
  if (!strcmp(action, "delete")) {
    for (const kit_json *id = kit_json_first(kit_json_get(in, "ids")); id && !problem; id = kit_json_next(id), n++)
      delete(kit_json_text(id, ""));
    if (!n) wrong("ids is missing.");
    return done(NULL);
  }
  if (!is_add && strcmp(action, "update")) wrong("action is add, update or delete.");
  for (const kit_json *e = kit_json_first(kit_json_get(in, list)); e && !problem; e = kit_json_next(e), n++)
    if (!(is_add ? add(e) : update(e)) && problem) problem = text_f("%s %d: %s", what, n + 1, problem);
  if (!n) wrong(text_f("%s is missing.", list));
  return done(NULL);
}

int32_t schedules_change(const kit_json *in) {
  return change_all(in, "schedules", "Schedule", add_schedule_entry, update_schedule, delete_schedule);
}

int32_t rules_change(const kit_json *in) { return change_all(in, "rules", "Rule", add_rule_entry, update_rule, delete_rule); }
