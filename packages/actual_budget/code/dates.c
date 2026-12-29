/*
 * What repeats: the rhythm of a schedule (RecurConfig of Actual) and the days it falls on, computed as
 * shared/schedules.ts and the library behind it do.
 */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "budget.h"

/* ---- Days counted from 1970-01-01 ---- */

static int day_number(int date) {
  int y = date / 10000, m = date / 100 % 100, d = date % 100;
  y -= m <= 2;
  int era = y / 400, of_era = y - era * 400, of_year = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  return era * 146097 + of_era * 365 + of_era / 4 - of_era / 100 + of_year - 719468;
}

static int date_of(int day) {
  day += 719468;
  int era = day / 146097, rest = day - era * 146097;
  int of_era = (rest - rest / 1460 + rest / 36524 - rest / 146096) / 365;
  int of_year = rest - (365 * of_era + of_era / 4 - of_era / 100), mp = (5 * of_year + 2) / 153;
  int d = of_year - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
  return (of_era + era * 400 + (m <= 2)) * 10000 + m * 100 + d;
}

int day_add(int date, int days) { return date_of(day_number(date) + days); }

static int weekday(int day) { return (day + 4) % 7; } /* 0 is Sunday; no day before 1970 comes here */

static int days_in(int month) {
  return day_number(month_add(month, 1) * 100 + 1) - day_number(month * 100 + 1);
}

/* ---- A rhythm ---- */

#define PATTERNS_MAX 40
static const char *const DAYS[7] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};
static const char *const DAY_NAMES[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};

typedef struct {
  char unit; /* d, w, m, y */
  int every, start, end, times; /* start and end as days; times 0: not counted */
  int weekend;                  /* -1 the Friday before, 1 the Monday after, 0 stays */
  struct {
    int weekday, value; /* weekday -1: a day of the month */
  } patterns[PATTERNS_MAX];
  int count;
} rhythm;

/* 0 when the value is no rhythm. */
static int read_rhythm(const kit_json *v, rhythm *r) {
  const char *unit = in_text(v, "frequency", ""), *mode = in_text(v, "endMode", "never");
  int start = date_read(in_text(v, "start", ""));
  if (!start || (strcmp(unit, "daily") && strcmp(unit, "weekly") && strcmp(unit, "monthly") && strcmp(unit, "yearly")))
    return 0;
  *r = (rhythm){.unit = *unit, .start = day_number(start), .end = INT_MAX};
  r->every = (int)in_number(v, "interval", 1);
  if (r->every < 1) r->every = 1;
  if (!strcmp(mode, "on_date")) {
    int end = date_read(in_text(v, "endDate", ""));
    if (!end) return 0;
    r->end = day_number(end);
  } else if (!strcmp(mode, "after_n_occurrences")) {
    r->times = (int)in_number(v, "endOccurrences", 1);
    if (r->times < 1) r->times = 1;
  }
  if (in_bool(v, "skipWeekend", 0)) r->weekend = !strcmp(in_text(v, "weekendSolveMode", ""), "before") ? -1 : 1;
  if (r->unit != 'm') return 1;
  for (const kit_json *p = kit_json_first(kit_json_get(v, "patterns")); p && r->count < PATTERNS_MAX; p = kit_json_next(p)) {
    const char *type = in_text(p, "type", "");
    int day = -1;
    for (int i = 0; i < 7; i++)
      if (!strcmp(type, DAYS[i])) day = i;
    if (day < 0 && strcmp(type, "day")) return 0;
    r->patterns[r->count].weekday = day;
    r->patterns[r->count++].value = (int)in_number(p, "value", 0);
  }
  return 1;
}

static int in_order(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

/* The days in one month; names says whether the patterns are weekdays or days. */
static int days_of_month(const rhythm *r, int month, int names, int *to) {
  int length = days_in(month), first = day_number(month * 100 + 1), n = 0;
  if (!r->count) {
    int d = date_of(r->start) % 100;
    if (d <= length) to[n++] = first + d - 1; /* a month without a 31st is left out */
    return n;
  }
  for (int i = 0; i < r->count; i++) {
    int value = r->patterns[i].value, d;
    if ((r->patterns[i].weekday >= 0) != names || !value) continue;
    if (!names) {
      d = value > 0 ? value : length + value + 1;
    } else if (value > 0) {
      d = 1 + (r->patterns[i].weekday - weekday(first) + 7) % 7 + (value - 1) * 7;
    } else {
      d = length - (weekday(first + length - 1) - r->patterns[i].weekday + 7) % 7 + (value + 1) * 7;
    }
    if (d >= 1 && d <= length) to[n++] = first + d - 1;
  }
  qsort(to, (size_t)n, sizeof *to, in_order);
  int kept = 0;
  for (int i = 0; i < n; i++)
    if (!kept || to[kept - 1] != to[i]) to[kept++] = to[i];
  return kept;
}

/* The first day from `from` on; `last` becomes the last one before that if there is none. 0 when there is none. */
static int first_of_kind(const rhythm *r, int names, int from, int *last) {
  int seen = 0, first_month = date_of(r->start) / 100;
  for (int step = 0; step < 100000; step++) {
    int days[PATTERNS_MAX], n = 1;
    if (r->unit == 'd' || r->unit == 'w') {
      days[0] = r->start + step * r->every * (r->unit == 'w' ? 7 : 1);
    } else {
      int month = month_add(first_month, step * r->every * (r->unit == 'y' ? 12 : 1));
      if (month > 240000) return 0; /* such a day never comes */
      n = days_of_month(r, month, names, days);
      if (day_number(month * 100 + 1) > r->end) return 0;
    }
    for (int i = 0; i < n; i++) {
      if (days[i] < r->start) continue;
      if (days[i] > r->end || (r->times && seen++ >= r->times)) return 0;
      if (days[i] >= from) return days[i];
      if (days[i] > *last) *last = days[i];
    }
  }
  return 0;
}

/* Days and weekdays count each for themselves, as in Actual. */
static int first_from(const rhythm *r, int from, int *last) {
  int days = !r->count, names = 0, a = 0, b = 0;
  for (int i = 0; i < r->count; i++) *(r->patterns[i].weekday < 0 ? &days : &names) = 1;
  *last = 0;
  if (days) a = first_of_kind(r, 0, from, last);
  if (names) b = first_of_kind(r, 1, from, last);
  return a && b ? (a < b ? a : b) : a ? a : b;
}

static int off_weekend(const rhythm *r, int day) {
  int w = weekday(day);
  if (!r->weekend || (w && w != 6)) return day;
  return r->weekend < 0 ? day - (w ? 1 : 2) : day + (w ? 2 : 1);
}

/* Like getNextDateAfter: also finds a day that a weekend moved past `after`. */
static int first_after(const rhythm *r, int after) {
  int from = after - 1, last;
  for (int attempt = 0; attempt < 7; attempt++) {
    int day = first_from(r, from, &last);
    if (!day) return 0;
    if (off_weekend(r, day) > after) return off_weekend(r, day);
    from = day + 1;
  }
  return 0;
}

int next_date_of(const kit_json *value, int from) {
  rhythm r;
  int last;
  if (kit_json_kind_of(value) == KIT_JSON_TEXT) return date_read(kit_json_text(value, ""));
  if (!read_rhythm(value, &r)) return 0;
  int today = day_number(from), next = first_from(&r, today, &last), moved = first_after(&r, today - 1);
  if (!next) next = last; /* it is over: the last one */
  if (!next) return 0;
  next = off_weekend(&r, next);
  return date_of(moved && moved < next ? moved : next);
}

int last_date_of(const kit_json *value) {
  rhythm r;
  int last;
  if (kit_json_kind_of(value) == KIT_JSON_TEXT) return date_read(kit_json_text(value, ""));
  if (!read_rhythm(value, &r) || (!r.times && r.end == INT_MAX)) return 0;
  first_from(&r, INT_MAX, &last);
  return last ? date_of(off_weekend(&r, last)) : 0;
}

int is_date_of(const kit_json *value, int date) {
  rhythm r;
  int last;
  if (kit_json_kind_of(value) == KIT_JSON_TEXT) return date_read(kit_json_text(value, "")) == date;
  return read_rhythm(value, &r) && first_from(&r, day_number(date), &last) == day_number(date);
}

/* ---- In words ---- */

static void add_place(kit_text *t, int value) {
  static const char *const places[] = {"", "1st", "2nd", "3rd", "4th", "5th"};
  if (value == -1) kit_add(t, "last");
  else if (value > 0 && value < 6) kit_add(t, places[value]);
  else kit_addf(t, "%d.", value);
}

void add_rhythm(kit_text *t, const kit_json *value) {
  static const char *const words[4][2] = {{"daily", "days"}, {"weekly", "weeks"}, {"monthly", "months"}, {"yearly", "years"}};
  rhythm r;
  if (!read_rhythm(value, &r)) {
    kit_add_json(t, value);
    return;
  }
  int start = date_of(r.start), unit = r.unit == 'd' ? 0 : r.unit == 'w' ? 1 : r.unit == 'm' ? 2 : 3;
  if (r.every > 1) kit_addf(t, "every %d %s", r.every, words[unit][1]);
  else kit_add(t, words[unit][0]);
  if (r.unit == 'w') kit_addf(t, " on %s", DAY_NAMES[weekday(r.start)]);
  if (r.unit == 'm' && !r.count) kit_addf(t, " on day %d", start % 100);
  for (int i = 0; i < r.count; i++) {
    kit_add(t, i ? " and " : " on ");
    if (r.patterns[i].weekday >= 0) {
      kit_add(t, "the ");
      add_place(t, r.patterns[i].value);
      kit_addf(t, " %s", DAY_NAMES[r.patterns[i].weekday]);
    } else if (r.patterns[i].value == -1) {
      kit_add(t, "the last day");
    } else {
      kit_addf(t, "day %d", r.patterns[i].value);
    }
  }
  kit_addf(t, " from %s", date_text(start));
  if (r.times) {
    int last = last_date_of(value);
    kit_addf(t, ", ends after %d time%s%s%s", r.times, plural(r.times), last ? " on " : "", last ? date_text(last) : "");
  } else if (r.end != INT_MAX) {
    kit_addf(t, ", ends on %s", date_text(date_of(r.end)));
  } else {
    kit_add(t, ", without end");
  }
  if (r.weekend) kit_addf(t, ", from weekends to the %s", r.weekend < 0 ? "Friday before" : "Monday after");
}
