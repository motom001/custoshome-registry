/*
 * The text of a PDF comes with the layout of the page: spaces put every word where it stands on paper. In a bank
 * statement most characters are such spaces, yet only the position says whether an amount is money out or money in.
 * So shortening the spaces alone would lose it. This finds the columns of amounts and writes one "|" for each,
 * also for an empty one:
 *
 *   Date  Text  | Out | In | Balance
 *   24.01  Groceries  | 5,99 | | 863,52 -
 *   29.01  Salary  | | 150,00 | 792,00 -
 *
 * A new header (at least two cells such as "Ausgaben", "Einnahmen", "Saldo") starts a new block, because the next
 * page may stand a little further left or right. A block whose columns are not clear keeps its alignment.
 */
#include "compact.h"

#include <stdlib.h>
#include <string.h>

/* A piece of a line between gaps of two or more spaces; from and to count characters, not bytes. */
typedef struct {
  const char *s;
  size_t n;
  int from, to;
  int line;
  int amount;
  int col; /* -1: text */
} Cell;

typedef struct {
  Cell *v;
  size_t n, cap;
} Cells;

/* A column of amounts: the characters its amounts cover. */
typedef struct {
  int from, to;
  int head;
} Column;

#define COLUMNS 48
/* So far (in characters) may a header stand beside the amounts of its column. */
#define HEADER_NEAR 6
/* So far may the right edge of an amount inside a text differ from the one of the column. */
#define EDGE_NEAR 3

typedef struct {
  char *s;
  size_t n, cap;
  int failed;
} Out;

static void put(Out *o, const char *s, size_t n) {
  if (o->failed) return;
  if (o->n + n + 1 > o->cap) {
    size_t cap = o->cap ? o->cap * 2 : 8192;
    while (cap < o->n + n + 1) cap *= 2;
    char *p = realloc(o->s, cap);
    if (!p) {
      o->failed = 1;
      return;
    }
    o->s = p;
    o->cap = cap;
  }
  memcpy(o->s + o->n, s, n);
  o->n += n;
  o->s[o->n] = 0;
}

static int add_cell(Cells *c, Cell cell) {
  if (c->n == c->cap) {
    size_t cap = c->cap ? c->cap * 2 : 256;
    Cell *v = realloc(c->v, cap * sizeof *v);
    if (!v) return 0;
    c->v = v;
    c->cap = cap;
  }
  c->v[c->n++] = cell;
  return 1;
}

/* Bytes of the blank at s: a space, a control character or a no-break space; 0 for anything else. */
static size_t blank(const char *s, const char *end) {
  unsigned char c = (unsigned char)*s;
  if (c <= ' ' || c == 0x7f) return 1;
  if (c == 0xC2 && end - s > 1 && (unsigned char)s[1] == 0xA0) return 2;
  return 0;
}

static int width(const char *s, size_t n) {
  int w = 0;
  for (size_t i = 0; i < n; i++) w += ((unsigned char)s[i] & 0xC0) != 0x80;
  return w;
}

static int digit(char c) { return c >= '0' && c <= '9'; }

static int digits(const char *s, const char *end) {
  int n = 0;
  while (s + n < end && digit(s[n])) n++;
  return n;
}

/* Bytes of the first of these words at s, or 0. */
static size_t one_of(const char *s, const char *end, const char *const *words) {
  for (; *words; words++) {
    size_t n = strlen(*words);
    if ((size_t)(end - s) >= n && !memcmp(s, *words, n)) return n;
  }
  return 0;
}

static const char *const SIGNS[] = {"-", "+", "\xe2\x88\x92", "\xe2\x80\x93", NULL};
static const char *const CURRENCIES[] = {"EUR", "USD", "CHF", "GBP", "\xe2\x82\xac", "$", "\xc2\xa3", NULL};
static const char *const SUFFIXES[] = {"-",   "+",   "\xe2\x88\x92", "\xe2\x80\x93", "EUR", "USD", "CHF", "GBP",
                                       "\xe2\x82\xac", "$", "\xc2\xa3", "CR", "DR", "Cr", "Dr", "S", "H", NULL};

/* Bytes of the amount at s ("1.235,27", "829,91 -", "EUR 5.00"), or 0. It ends at a blank or at the end. */
static size_t amount(const char *s, const char *end) {
  const char *p = s;
  for (int i = 0; i < 3 && p < end; i++) {
    size_t n = one_of(p, end, SIGNS);
    if (!n) n = one_of(p, end, CURRENCIES);
    if (!n) break;
    p += n;
    if (p < end) p += blank(p, end);
  }
  int n = digits(p, end);
  if (!n) return 0;
  p += n;
  if (n <= 3) {
    for (;;) {
      if (p >= end) return 0;
      size_t gap = *p == '.' || *p == ',' || *p == '\'' ? 1 : blank(p, end);
      if (!gap || digits(p + gap, end) != 3) break;
      p += gap + 3;
    }
  }
  if (p >= end || (*p != '.' && *p != ',') || digits(p + 1, end) != 2) return 0;
  p += 3;
  for (int i = 0; i < 2 && p < end; i++) {
    const char *q = p + blank(p, end);
    size_t m = q < end ? one_of(q, end, SUFFIXES) : 0;
    if (!m || (q + m < end && !blank(q + m, end))) break;
    p = q + m;
  }
  return p == end || blank(p, end) ? (size_t)(p - s) : 0;
}

/* "24.01" at the start of a line is a day, not an amount. */
static int day_like(const Cell *c) {
  return c->n == 5 && c->s[2] == '.' && digits(c->s, c->s + 2) == 2 && (c->s[3] == '0' || c->s[3] == '1');
}

/* Words a column of amounts is headed with. */
static int header_word(const Cell *c) {
  static const char *const words[] = {
      "ausgaben",  "ausgang", "ausg\xc3\xa4nge", "einnahmen", "eingang",  "eing\xc3\xa4nge", "guthaben", "saldo",
      "kontostand", "soll",   "haben",   "belastung", "belastungen", "lastschrift", "lastschriften", "gutschrift",
      "gutschriften", "betrag", "umsatz", "auszahlung", "auszahlungen", "einzahlung", "einzahlungen", "debit",
      "debits", "credit", "credits", "balance", "amount", "withdrawal", "withdrawals", "deposit", "deposits",
      "paid out", "paid in", "money out", "money in", "d\xc3\xa9" "bit", "cr\xc3\xa9" "dit", "solde", NULL};
  for (const char *const *w = words; *w; w++) {
    size_t n = strlen(*w), i = 0;
    if (c->n < n) continue;
    while (i < n) {
      char a = c->s[i];
      if (a >= 'A' && a <= 'Z') a += 32;
      /* Capital letters with an accent: C3 80…9E, 32 below the small ones. */
      if (i && (unsigned char)c->s[i - 1] == 0xC3 && (unsigned char)a >= 0x80 && (unsigned char)a <= 0x9E) a += 32;
      if (a != (*w)[i]) break;
      i++;
    }
    if (i < n) continue;
    if (c->n == n) return 1;
    unsigned char after = (unsigned char)c->s[n];
    if (!((after >= 'a' && after <= 'z') || (after >= 'A' && after <= 'Z') || after >= 0x80)) return 1;
  }
  return 0;
}

/* Cuts a line into cells. */
static int cut_line(Cells *cells, const char *s, const char *end, int line) {
  int col = 0;
  size_t first = cells->n;
  const char *p = s;
  while (p < end) {
    size_t b = blank(p, end);
    if (b) {
      col += *p == '\t' ? 2 : 1;
      p += b;
      continue;
    }
    Cell c = {.s = p, .from = col, .line = line, .col = -1};
    const char *last = p; /* behind the last character that is not blank */
    int gap = 0;
    while (p < end && gap < 2) {
      b = blank(p, end);
      if (b) {
        gap += *p == '\t' ? 2 : 1;
        p += b;
      } else {
        gap = 0;
        p++;
        last = p;
      }
    }
    c.n = (size_t)(last - c.s);
    c.to = c.from + width(c.s, c.n);
    col = c.to + gap;
    c.amount = amount(c.s, last) == c.n && !(cells->n == first && day_like(&c));
    if (!add_cell(cells, c)) return 0;
  }
  return 1;
}

static int overlap(int from, int to, const Column *c) { return from < c->to && c->from < to; }

static int by_place(const void *a, const void *b) { return ((const Column *)a)->from - ((const Column *)b)->from; }

/* The column that covers these characters, or the nearest at most `near` away; -1: none. */
static int column_at(const Column *cols, int n, int from, int to, int near) {
  int best = -1, distance = near + 1;
  for (int i = 0; i < n; i++) {
    if (overlap(from, to, &cols[i])) return i;
    int d = cols[i].from >= to ? cols[i].from - to : from - cols[i].to;
    if (d < distance) {
      distance = d;
      best = i;
    }
  }
  return best;
}

/* Adds an amount to the columns; columns it connects become one. Returns 0 when there are too many. */
static int widen(Column *cols, int *n, int from, int to) {
  Column c = {from, to, 0};
  for (int i = 0; i < *n;) {
    if (overlap(c.from, c.to, &cols[i])) {
      if (cols[i].from < c.from) c.from = cols[i].from;
      if (cols[i].to > c.to) c.to = cols[i].to;
      cols[i] = cols[--*n];
      i = 0;
    } else {
      i++;
    }
  }
  if (*n == COLUMNS) return 0;
  cols[(*n)++] = c;
  return 1;
}

static size_t line_end(const Cells *c, size_t i) {
  size_t j = i;
  while (j < c->n && c->v[j].line == c->v[i].line) j++;
  return j;
}

static int is_header(const Cells *c, size_t from, size_t to) {
  int words = 0;
  for (size_t i = from; i < to; i++) {
    if (c->v[i].amount) return 0;
    words += header_word(&c->v[i]);
  }
  return words >= 2;
}

/* Sets apart an amount that only one space separates from the text before or behind it. */
static int split_cell(Cells *out, Cell c, const Column *cols, int n) {
  const char *end = c.s + c.n;
  for (const char *p = c.s; p < end; p++) {
    if (p > c.s && p[-1] != ' ') continue;
    size_t len = amount(p, end);
    if (!len) continue;
    int from = c.from + width(c.s, (size_t)(p - c.s)), to = from + width(p, len);
    int col = column_at(cols, n, from, to, 0);
    int edge = col < 0 ? EDGE_NEAR + 1 : to - cols[col].to;
    if (edge > EDGE_NEAR || edge < -EDGE_NEAR) {
      p += len - 1;
      continue;
    }
    if (p > c.s) {
      Cell before = c;
      before.n = (size_t)(p - c.s) - 1;
      before.to = from - 1;
      if (!add_cell(out, before)) return 0;
    }
    Cell hit = {.s = p, .n = len, .from = from, .to = to, .line = c.line, .amount = 1, .col = -1};
    if (!add_cell(out, hit)) return 0;
    p += len;
    if (p >= end) return 1;
    p += blank(p, end);
    c.n = (size_t)(end - p);
    c.s = p;
    c.from = to + 1;
    p--;
  }
  return add_cell(out, c);
}

/* Finds the columns of a block and gives every amount and header its column. Returns the number of columns, 0 when
 * there is nothing to tell apart, -1 when it is not clear. */
static int find_columns(Cells *cells, int headed) {
  Column cols[COLUMNS];
  int n = 0;
  size_t head_end = headed && cells->n ? line_end(cells, 0) : 0;
  for (size_t i = head_end; i < cells->n; i++)
    if (cells->v[i].amount && !widen(cols, &n, cells->v[i].from, cells->v[i].to)) return -1;
  for (size_t i = 0; i < head_end; i++) {
    Cell *c = &cells->v[i];
    if (!header_word(c) || column_at(cols, n, c->from, c->to, HEADER_NEAR) >= 0) continue;
    if (n == COLUMNS) return -1;
    cols[n++] = (Column){c->from, c->to, 0};
  }
  qsort(cols, (size_t)n, sizeof cols[0], by_place);
  if (n < 2) return 0;

  Cells all = {0};
  for (size_t i = 0; i < cells->n; i++) {
    int ok = i < head_end || cells->v[i].amount ? add_cell(&all, cells->v[i]) : split_cell(&all, cells->v[i], cols, n);
    if (!ok) {
      free(all.v);
      return -1;
    }
  }
  free(cells->v);
  *cells = all;

  for (size_t i = 0; i < head_end; i++) {
    Cell *c = &cells->v[i];
    c->col = column_at(cols, n, c->from, c->to, header_word(c) ? HEADER_NEAR : 0);
    if (c->col < 0) continue;
    if (cols[c->col].head) return -1; /* two headers for one column */
    cols[c->col].head = 1;
  }
  int first = 0;
  if (headed) {
    while (first < n && !cols[first].head) first++;
    /* Amounts between or behind the headed columns that belong to none of them. */
    for (int i = first; i < n; i++)
      if (!cols[i].head) return -1;
  }
  for (size_t i = head_end; i < cells->n;) {
    size_t end = line_end(cells, i);
    int amounts = 0, last = -1, hits = 0;
    for (size_t j = i; j < end; j++) amounts += cells->v[j].amount;
    for (size_t j = i; j < end; j++) {
      Cell *c = &cells->v[j];
      if (amounts && !c->amount) continue;
      int col = column_at(cols, n, c->from, c->to, 0);
      if (col < 0) continue;
      if (col <= last) {
        if (amounts) return -1; /* two amounts of one line in one column */
        hits = 0;
        break;
      }
      c->col = last = col;
      hits++;
    }
    /* A line without amounts is text, unless it stands over several columns like a header. */
    if (!amounts && hits < 2)
      for (size_t j = i; j < end; j++) cells->v[j].col = -1;
    i = end;
  }
  /* Amounts left of the headed columns belong to the text. */
  for (size_t i = 0; i < cells->n; i++)
    if (cells->v[i].col >= 0) cells->v[i].col = cells->v[i].col < first ? -1 : cells->v[i].col - first;
  return n - first;
}

/* The lines of a block with "|" before every column of amounts. */
static void write_columns(Out *o, const Cells *cells, int columns) {
  for (size_t i = 0; i < cells->n;) {
    size_t end = line_end(cells, i);
    int done = 0;
    for (size_t j = i; j < end; j++) {
      const Cell *c = &cells->v[j];
      if (columns > 1 && c->col >= 0) {
        if (j > i) put(o, done ? " " : "  ", done ? 1 : 2);
        for (; done <= c->col; done++) put(o, "| ", 2);
      } else if (j > i) {
        put(o, "  ", 2);
      }
      put(o, c->s, c->n);
    }
    put(o, "\n", 1);
    i = end;
  }
}

/* The lines of a block as they stand, without what is blank in all of them (two spaces stay). */
static void write_aligned(Out *o, const Cells *cells) {
  int w = 0;
  for (size_t i = 0; i < cells->n; i++)
    if (cells->v[i].to > w) w = cells->v[i].to;
  int *place = calloc((size_t)w + 1, sizeof *place);
  if (!place) {
    o->failed = 1;
    return;
  }
  for (size_t i = 0; i < cells->n; i++)
    for (int k = cells->v[i].from; k < cells->v[i].to; k++) place[k] = 1;
  int at = 0, gap = 2;
  for (int k = 0; k <= w; k++) {
    int used = place[k];
    place[k] = at;
    gap = used ? 0 : gap + 1;
    if (gap <= 2) at++;
  }
  for (size_t i = 0; i < cells->n;) {
    size_t end = line_end(cells, i);
    int col = 0;
    for (size_t j = i; j < end; j++) {
      const Cell *c = &cells->v[j];
      for (; col < place[c->from]; col++) put(o, " ", 1);
      put(o, c->s, c->n);
      col = place[c->from] + c->to - c->from;
    }
    put(o, "\n", 1);
    i = end;
  }
  free(place);
}

static void write_block(Out *o, Cells *cells, int headed) {
  if (!cells->n) return;
  int bars = 0;
  for (size_t i = 0; i < cells->n && !bars; i++) bars = memchr(cells->v[i].s, '|', cells->v[i].n) != NULL;
  int columns = find_columns(cells, headed);
  /* A "|" of the document itself could be taken for a column. */
  if (columns < 0 || (columns > 1 && bars)) write_aligned(o, cells);
  else write_columns(o, cells, columns);
  cells->n = 0;
}

char *compact_text(const char *text) {
  Out o = {0};
  Cells block = {0};
  int headed = 0, line = 0;
  put(&o, "", 0);
  for (const char *p = text; *p;) {
    const char *end = p + strcspn(p, "\n\f");
    size_t before = block.n;
    if (!cut_line(&block, p, end, line++)) o.failed = 1;
    if (block.n > before && is_header(&block, before, block.n)) {
      /* The header opens the next block. */
      Cells next = {0};
      for (size_t i = before; i < block.n; i++)
        if (!add_cell(&next, block.v[i])) o.failed = 1;
      block.n = before;
      write_block(&o, &block, headed);
      free(block.v);
      block = next;
      headed = 1;
    }
    if (o.failed) break;
    p = *end ? end + 1 : end;
  }
  if (!o.failed) write_block(&o, &block, headed);
  free(block.v);
  if (o.failed) {
    free(o.s);
    return NULL;
  }
  if (o.n && o.s[o.n - 1] == '\n') o.s[--o.n] = 0;
  return o.s;
}
