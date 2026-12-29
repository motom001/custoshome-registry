/* Zip archives (APPNOTE), DEFLATE (RFC 1951) and the b-trees of SQLite (sqlite.org/fileformat2.html), read only. */
#include "unpack.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "crypt.h"

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

/* ---- DEFLATE ---- */

#define FAST 10 /* codes up to this length are looked up in one step */

typedef struct {
  uint16_t count[16], symbol[288], fast[1 << FAST]; /* fast: symbol << 4 | length, 0 for longer codes */
} huffman;

typedef struct {
  const uint8_t *in, *end;
  uint64_t bits;
  int have, over; /* over: bytes taken after the end */
} bit_reader;

static uint32_t peek(bit_reader *b, int n) {
  while (b->have < n) {
    uint64_t byte = 0;
    if (b->in < b->end) byte = *b->in++;
    else b->over++;
    b->bits |= byte << b->have;
    b->have += 8;
  }
  return (uint32_t)(b->bits & ((1ull << n) - 1));
}

static void drop(bit_reader *b, int n) {
  b->bits >>= n;
  b->have -= n;
}

static uint32_t take(bit_reader *b, int n) {
  uint32_t v = n ? peek(b, n) : 0;
  drop(b, n);
  return v;
}

static int build(huffman *h, const uint8_t *lengths, int n) {
  uint16_t offset[16];
  memset(h, 0, sizeof *h);
  for (int i = 0; i < n; i++) h->count[lengths[i]]++;
  h->count[0] = 0;
  int left = 1;
  for (int i = 1; i < 16; i++) {
    left = left * 2 - h->count[i];
    if (left < 0) return 0;
  }
  offset[1] = 0;
  for (int i = 1; i < 15; i++) offset[i + 1] = offset[i] + h->count[i];
  for (int i = 0; i < n; i++)
    if (lengths[i]) h->symbol[offset[lengths[i]]++] = (uint16_t)i;
  int code = 0, index = 0;
  for (int len = 1; len <= FAST; len++, code <<= 1)
    for (int i = 0; i < h->count[len]; i++, code++, index++) {
      int reversed = 0;
      for (int j = 0; j < len; j++) reversed |= (code >> j & 1) << (len - 1 - j);
      for (int j = reversed; j < 1 << FAST; j += 1 << len) h->fast[j] = (uint16_t)(h->symbol[index] << 4 | len);
    }
  return 1;
}

static int symbol_of(bit_reader *b, const huffman *h) {
  uint32_t bits = peek(b, 15);
  uint16_t fast = h->fast[bits & ((1 << FAST) - 1)];
  if (fast) {
    drop(b, fast & 15);
    return fast >> 4;
  }
  int code = 0, first = 0, index = 0;
  for (int len = 1; len < 16; len++) {
    code |= bits >> (len - 1) & 1;
    int count = h->count[len];
    if (code - count < first) {
      drop(b, len);
      return h->symbol[index + code - first];
    }
    index += count;
    first = (first + count) << 1;
    code <<= 1;
  }
  return -1;
}

/* Exactly `size` bytes, or 0. */
static int inflate(const uint8_t *in, size_t len, uint8_t *out, size_t size) {
  static const uint16_t length_base[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                           31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
  static const uint8_t length_more[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  static const uint16_t back_base[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                         193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
  static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  static huffman literals, backs;
  bit_reader b = {in, in + len, 0, 0, 0};
  size_t at = 0;
  for (int last = 0; !last;) {
    last = (int)take(&b, 1);
    uint32_t type = take(&b, 2);
    if (b.over > 8 || type == 3) return 0;
    if (type == 0) {
      drop(&b, b.have % 8);
      uint32_t n = take(&b, 16);
      if ((take(&b, 16) ^ 0xffff) != n || n > size - at) return 0;
      while (n--) out[at++] = (uint8_t)take(&b, 8);
      continue;
    }
    uint8_t lengths[320] = {0};
    int literal_count = 288, back_count = 30;
    if (type == 1) {
      for (int i = 0; i < 288; i++) lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
      memset(lengths + 288, 5, 30);
    } else {
      literal_count = (int)take(&b, 5) + 257;
      back_count = (int)take(&b, 5) + 1;
      int n = (int)take(&b, 4) + 4;
      if (literal_count > 286 || back_count > 30) return 0;
      for (int i = 0; i < n; i++) lengths[order[i]] = (uint8_t)take(&b, 3);
      if (!build(&literals, lengths, 19)) return 0;
      memset(lengths, 0, sizeof lengths);
      for (int i = 0; i < literal_count + back_count;) {
        int s = symbol_of(&b, &literals);
        if (s < 0 || b.over > 8) return 0;
        if (s < 16) {
          lengths[i++] = (uint8_t)s;
          continue;
        }
        if (s == 16 && !i) return 0;
        uint8_t value = s == 16 ? lengths[i - 1] : 0;
        int times = s == 16 ? 3 + (int)take(&b, 2) : s == 17 ? 3 + (int)take(&b, 3) : 11 + (int)take(&b, 7);
        if (i + times > literal_count + back_count) return 0;
        while (times--) lengths[i++] = value;
      }
    }
    if (!build(&literals, lengths, literal_count) || !build(&backs, lengths + literal_count, back_count)) return 0;
    for (;;) {
      int s = symbol_of(&b, &literals);
      if (s < 0 || b.over > 8) return 0;
      if (s == 256) break;
      if (s < 256) {
        if (at == size) return 0;
        out[at++] = (uint8_t)s;
        continue;
      }
      s -= 257;
      if (s > 28) return 0;
      size_t n = length_base[s] + take(&b, length_more[s]);
      int d = symbol_of(&b, &backs);
      if (d < 0 || d > 29) return 0;
      size_t back = back_base[d] + take(&b, d < 4 ? 0 : d / 2 - 1);
      if (back > at || n > size - at) return 0;
      for (; n; n--, at++) out[at] = out[at - back];
    }
  }
  return at == size;
}

/* ---- Zip ---- */

uint8_t *zip_file(const uint8_t *zip, size_t len, const char *name, size_t *size) {
  if (len < 22) return NULL;
  size_t end = len - 22, lowest = len > 22 + 65535 ? len - 22 - 65535 : 0;
  while (le32(zip + end) != 0x06054b50) {
    if (end == lowest) return NULL;
    end--;
  }
  size_t at = le32(zip + end + 16), name_len = strlen(name);
  for (uint32_t i = le16(zip + end + 10); i; i--) {
    if (at + 46 > len || le32(zip + at) != 0x02014b50) return NULL;
    const uint8_t *e = zip + at;
    size_t n = le16(e + 28), packed = le32(e + 20), full = le32(e + 24), from = le32(e + 42);
    if (at + 46 + n > len) return NULL;
    const char *own = (const char *)e + 46;
    at += 46 + n + le16(e + 30) + le16(e + 32);
    if (n < name_len || memcmp(own + n - name_len, name, name_len) || (n > name_len && own[n - name_len - 1] != '/'))
      continue;
    if (from + 30 > len) return NULL;
    size_t data = from + 30 + le16(zip + from + 26) + le16(zip + from + 28);
    if (data > len || packed > len - data) return NULL;
    uint8_t *out = malloc(full + 1);
    if (!out) return NULL;
    uint32_t method = le16(e + 10);
    int ok = method == 8 ? inflate(zip + data, packed, out, full) : method == 0 && packed == full;
    if (ok && method == 0) memcpy(out, zip + data, full);
    if (!ok || crc32_of(out, full) != le32(e + 16)) {
      free(out);
      return NULL;
    }
    out[full] = 0;
    *size = full;
    return out;
  }
  return NULL;
}

/* ---- SQLite ---- */

static const uint8_t *db;
static size_t page_size, usable;
static uint32_t page_count;

static uint32_t be(const uint8_t *p, int bytes) {
  uint32_t v = 0;
  while (bytes--) v = v << 8 | *p++;
  return v;
}

int db_open(const uint8_t *data, size_t len) {
  if (len < 512 || memcmp(data, "SQLite format 3", 16)) return 0;
  db = data;
  page_size = be(data + 16, 2);
  if (page_size == 1) page_size = 65536;
  if (page_size < 512 || page_size & (page_size - 1)) return 0;
  usable = page_size - data[20];
  page_count = (uint32_t)(len / page_size);
  return usable >= 480 && be(data + 56, 4) == 1; /* UTF-8 */
}

static const uint8_t *page(uint32_t n) { return n && n <= page_count ? db + (size_t)(n - 1) * page_size : NULL; }

/* A varint; NULL when it does not end before `end`. */
static const uint8_t *varint(const uint8_t *p, const uint8_t *end, uint64_t *v) {
  *v = 0;
  for (int i = 0; i < 9; i++, p++) {
    if (p >= end) return NULL;
    if (i == 8) {
      *v = *v << 8 | *p;
      return p + 1;
    }
    *v = *v << 7 | (*p & 127);
    if (!(*p & 128)) return p + 1;
  }
  return NULL;
}

typedef struct {
  const int *at;
  void (*row)(void *, const db_cell *, const int *);
  void *context;
  int columns;
  uint32_t visited;
  uint8_t *joined; /* room for a row that goes over several pages */
  size_t room;
} walk;

static int record(walk *w, const uint8_t *p, size_t len) {
  db_cell cells[DB_COLUMNS_MAX];
  const uint8_t *end = p + len, *head = p, *body;
  uint64_t head_len, type;
  if (!(head = varint(head, end, &head_len)) || head_len > len) return 0;
  body = p + head_len;
  const uint8_t *head_end = body;
  int n = 0;
  while (head < head_end && n < DB_COLUMNS_MAX) {
    if (!(head = varint(head, head_end, &type))) return 0;
    static const uint8_t sizes[12] = {0, 1, 2, 3, 4, 6, 8, 8, 0, 0, 0, 0};
    uint64_t size = type < 12 ? sizes[type] : (type - 12) / 2;
    if (size > (uint64_t)(end - body)) return 0;
    db_cell *c = &cells[n++];
    memset(c, 0, sizeof *c);
    if (type >= 12) {
      c->kind = CELL_TEXT;
      c->text = (const char *)body;
      c->len = (size_t)size;
    } else if (type) {
      c->kind = CELL_NUMBER;
      uint64_t bits = size && body[0] & 128 && type != 7 ? ~0ull : 0;
      for (uint64_t i = 0; i < size; i++) bits = bits << 8 | body[i];
      if (type == 7) memcpy(&c->number, &bits, 8);
      else c->number = type == 9 ? 1 : (double)(int64_t)bits;
    }
    body += size;
  }
  int at[DB_COLUMNS_MAX];
  for (int i = 0; i < w->columns; i++) at[i] = w->at[i] < n ? w->at[i] : -1;
  w->row(w->context, cells, at);
  return 1;
}

static int leaf_cell(walk *w, const uint8_t *p, const uint8_t *end) {
  uint64_t len, id;
  if (!(p = varint(p, end, &len)) || !(p = varint(p, end, &id)) || len > (uint64_t)page_count * page_size) return 0;
  size_t most = usable - 35, local = (size_t)len;
  if (len > most) {
    size_t least = (usable - 12) * 32 / 255 - 23;
    local = least + (size_t)(len - least) % (usable - 4);
    if (local > most) local = least;
  }
  if (local > (size_t)(end - p)) return 0;
  if (local == len) return record(w, p, local);
  if (w->room < len) {
    free(w->joined);
    w->joined = malloc(w->room = (size_t)len);
    if (!w->joined) return 0;
  }
  if (end - p < (ptrdiff_t)local + 4) return 0;
  memcpy(w->joined, p, local);
  uint32_t next = be(p + local, 4);
  while (local < len) {
    const uint8_t *more = page(next);
    if (!more) return 0;
    size_t n = usable - 4 < len - local ? usable - 4 : (size_t)len - local;
    memcpy(w->joined + local, more + 4, n);
    local += n;
    next = be(more, 4);
  }
  return record(w, w->joined, (size_t)len);
}

static int tree(walk *w, uint32_t number, int depth) {
  const uint8_t *p = page(number);
  if (!p || depth > 30 || ++w->visited > page_count) return 0;
  const uint8_t *end = p + usable, *head = number == 1 ? p + 100 : p;
  int inner = head[0] == 5;
  if (!inner && head[0] != 13) return 0;
  uint32_t cells = be(head + 3, 2);
  const uint8_t *list = head + (inner ? 12 : 8);
  if (list + cells * 2 > end) return 0;
  for (uint32_t i = 0; i < cells; i++) {
    const uint8_t *cell = p + be(list + i * 2, 2);
    if (cell + 4 > end) return 0;
    if (!(inner ? tree(w, be(cell, 4), depth + 1) : leaf_cell(w, cell, end))) return 0;
  }
  return !inner || tree(w, be(head + 8, 4), depth + 1);
}

/* Which column of CREATE TABLE has which name. */
static void find_columns(const char *sql, size_t len, const char *const *columns, int count, int *at) {
  const char *end = sql + len, *p = memchr(sql, '(', len);
  for (int i = 0; i < count; i++) at[i] = -1;
  if (!p) return;
  p++;
  for (int number = 0; p < end; number++) {
    for (;;) { /* spaces and comments before the name */
      while (p < end && strchr(" \t\r\n", *p)) p++;
      if (end - p < 2 || p[0] != '-' || p[1] != '-') break;
      while (p < end && *p != '\n') p++;
    }
    if (p >= end) return;
    char quote = *p == '[' ? ']' : strchr("\"'`", *p) ? *p : 0;
    const char *name = quote ? ++p : p;
    while (p < end && (quote ? *p != quote : !strchr(" \t\r\n,()", *p))) p++;
    size_t n = (size_t)(p - name);
    if (quote) p++;
    for (int i = 0; i < count; i++)
      if (strlen(columns[i]) == n && !strncasecmp(columns[i], name, n) && number < DB_COLUMNS_MAX) at[i] = number;
    int open = 0;
    for (char inside = 0; p < end; p++) { /* on to the comma that ends this column */
      if (inside) {
        if (*p == inside) inside = 0;
      } else if (*p == '\'' || *p == '"') {
        inside = *p;
      } else if (*p == '(') {
        open++;
      } else if (*p == ')' && !open--) {
        return;
      } else if (*p == ',' && !open) {
        p++;
        break;
      }
    }
  }
}

typedef struct {
  const char *table;
  const char *const *columns;
  int count, *at;
  uint32_t root;
} lookup;

static void schema_row(void *context, const db_cell *cells, const int *at) {
  lookup *l = context;
  for (int i = 0; i < 4; i++)
    if (at[i] < 0) return;
  const db_cell *type = &cells[at[0]], *name = &cells[at[1]], *root = &cells[at[2]], *sql = &cells[at[3]];
  if (type->len != 5 || memcmp(type->text, "table", 5) || sql->kind != CELL_TEXT || root->number < 1) return;
  if (name->len != strlen(l->table) || memcmp(name->text, l->table, name->len)) return;
  l->root = (uint32_t)root->number;
  find_columns(sql->text, sql->len, l->columns, l->count, l->at);
}

int db_rows(const char *table, const char *const *columns, int count,
            void (*row)(void *, const db_cell *, const int *), void *context) {
  static const int schema_at[4] = {0, 1, 3, 4}; /* type, name, rootpage, sql */
  int at[DB_COLUMNS_MAX];
  lookup l = {table, columns, count, at, 0};
  walk schema = {schema_at, schema_row, &l, 4, 0, NULL, 0};
  int ok = tree(&schema, 1, 0);
  free(schema.joined);
  if (!ok) return -1;
  if (!l.root) return 0;
  walk w = {at, row, context, count, 0, NULL, 0};
  ok = tree(&w, l.root, 0);
  free(w.joined);
  return ok ? 1 : -1;
}
