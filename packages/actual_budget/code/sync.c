/* The server of Actual: sign-in, the budget file, the messages since, and sending new ones (protobuf, sync.proto). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "budget.h"
#include "crypt.h"
#include "unpack.h"

#define PIECE (8u << 20) /* a file comes in pieces: the app takes at most 10 MB per answer */
#define STAMP 46         /* length of a time such as 2026-12-29T18:48:31.123Z-0000-0123456789abcdef */

budget_file *files;
int file_count;
const budget_file *opened;

static const char *address, *token, *wanted, *password;
static int address_len, signed_in;
static const char *key_id = "";
static gcm_key key;
static const char *latest = "1970-01-01T00:00:00.000Z-0000-0000000000000000"; /* the newest time seen */

/* ---- HTTP ---- */

static const char *server_reason = ""; /* why the last request was refused */

/* An answer of the server; NULL with *status set when it is not 200 or 206. */
static uint8_t *ask(const char *path, const char *headers, const char *type, const void *body, size_t body_len,
                    size_t *len, int32_t *status) {
  kit_text q = kit_text_new(SIZE_MAX);
  kit_add(&q, "{\"url\":");
  kit_add_quoted(&q, text_f("%.*s%s", address_len, address, path));
  kit_addf(&q, ",\"method\":\"%s\",\"headers\":{\"Accept\":\"*/*\"", type ? "POST" : "GET");
  if (type) kit_addf(&q, ",\"Content-Type\":\"%s\"", type);
  if (token) {
    kit_add(&q, ",\"X-ACTUAL-TOKEN\":");
    kit_add_quoted(&q, token);
  }
  if (headers) kit_add(&q, headers);
  kit_add(&q, "}}");
  *status = basis_net(q.data, q.len, body, body_len);
  kit_text_free(&q);
  if (*status < 0) return NULL;
  uint8_t *answer = (uint8_t *)kit_answer(len);
  if (answer && (*status == 200 || *status == 206)) return answer;
  /* The server names its reason as text or as {"reason": …}; kept for explain(). */
  static char reason[200];
  kit_json *j = answer ? kit_json_read((char *)answer, *len) : NULL;
  snprintf(reason, sizeof reason, "%s", j ? in_text(j, "reason", "") : answer ? (char *)answer : "");
  kit_json_free(j);
  free(answer);
  *len = 0;
  server_reason = reason;
  return NULL;
}

static const char *explain(int32_t status) {
  const char *r = server_reason;
  if (status == -2)
    return "The address of Actual is not allowed or its certificate changed. Check it under Settings of the package.";
  if (status == -3) return "The answer of Actual is larger than CustosHome takes (10 MB).";
  if (status < 0) return "Actual cannot be reached at the address in the settings.";
  if (strstr(r, "invalid-password"))
    return "Actual does not accept the API key or password. An API key starts with \"actual_\"; check it under "
           "Settings of the package.";
  if (status == 401)
    return "Actual does not accept the API key (401). It may have been removed, or its budget deleted. Make a new one "
           "in Actual under Settings, API keys.";
  if (status == 429 && !strstr(r, "too-many-requests")) return "Too many requests at once for Actual. Try again in a minute.";
  if (status == 429) return "Too many failed sign-ins: Actual waits 15 minutes before it accepts another one.";
  if (status == 403) return "The API key or user has no access to this budget (403).";
  if (strstr(r, "file-has-reset"))
    return "The sync of this budget was reset just now. Try again.";
  if (strstr(r, "file-old-version") || strstr(r, "file-needs-upload") || strstr(r, "file-key-mismatch"))
    return "This budget is not ready to sync. Open it once in Actual; if it says so there, reset the sync under "
           "Settings, Advanced.";
  if (strstr(r, "file-has-new-key")) return "The encryption of this budget was changed just now. Try again.";
  if (strstr(r, "clock-drift")) return "The clock of CustosHome runs ahead of the one of Actual. Set it right first.";
  if (status == 404) return "Actual does not know this (404). Is the address the one you open Actual with?";
  return text_f("Actual answered %d%s%.120s.", (int)status, *r ? ": " : "", r);
}

static kit_json *ask_json(const char *path, const char *headers, const char *body, int32_t *status) {
  size_t len;
  uint8_t *answer = ask(path, headers, body ? "application/json" : NULL, body, body ? strlen(body) : 0, &len, status);
  kit_json *j = answer ? kit_json_read((char *)answer, len) : NULL;
  if (answer && !j) {
    *status = 404; /* a page instead of the API */
    server_reason = "";
  }
  free(answer);
  return j;
}

/* ---- Sign-in and the list of budgets ---- */

static int is_wanted(const budget_file *f) {
  return same_name(f->name, wanted) || !strcmp(f->id, wanted) || !strcmp(f->group, wanted);
}

const char *sync_open(const kit_json *settings) {
  address = in_text(settings, "address", "");
  const char *secret = in_text(settings, "key", "");
  wanted = in_text(settings, "budget", "");
  password = in_text(settings, "encryption_password", "");
  if (strncmp(address, "http://", 7) && strncmp(address, "https://", 8))
    return "The address of Actual is missing in the settings of the package.";
  if (!*secret) return "The API key or password of Actual is missing in the settings of the package.";
  address_len = (int)strlen(address);
  while (address_len && address[address_len - 1] == '/') address_len--;

  int32_t status;
  if (!strncmp(secret, "actual_", 7)) {
    token = secret;
  } else {
    kit_text body = kit_text_new(SIZE_MAX);
    kit_add(&body, "{\"loginMethod\":\"password\",\"password\":");
    kit_add_quoted(&body, secret);
    kit_add(&body, "}");
    kit_json *j = ask_json("/account/login", NULL, body.data, &status);
    if (!j) return explain(status);
    const char *t = in_text(kit_json_get(j, "data"), "token", "");
    if (!*t) return explain((server_reason = "invalid-password", 400));
    token = t;
    signed_in = 1;
  }

  kit_json *list = ask_json("/sync/list-user-files", NULL, NULL, &status);
  if (!list) return explain(status);
  const kit_json *data = kit_json_get(list, "data");
  files = keep((kit_json_count(data) + 1) * sizeof *files);
  for (const kit_json *f = kit_json_first(data); f; f = kit_json_next(f)) {
    if (in_number(f, "deleted", 0) || in_bool(f, "deleted", 0)) continue;
    budget_file *to = &files[file_count++];
    *to = (budget_file){in_text(f, "fileId", ""), in_text(f, "groupId", ""), in_text(f, "name", "?"),
                        *in_text(f, "encryptKeyId", "") != 0, 0};
    to->wanted = *wanted ? is_wanted(to) : 0;
  }
  if (!*wanted && file_count == 1) files[0].wanted = 1;
  return NULL;
}

void sync_close(void) {
  if (!signed_in) return;
  kit_text body = kit_text_new(SIZE_MAX);
  kit_add(&body, "{\"token\":");
  kit_add_quoted(&body, token);
  kit_add(&body, "}");
  int32_t status;
  kit_json_free(ask_json("/account/logout", NULL, body.data, &status));
  kit_text_free(&body);
  signed_in = 0;
}

/* ---- Protobuf ---- */

typedef struct {
  const uint8_t *p, *end;
} reader;

/* The next field: its number, 0 at the end, -1 when it is broken. A number comes in *n, bytes in *part. */
static int next_field(reader *r, uint64_t *n, reader *part) {
  uint64_t tag = 0, v = 0;
  if (r->p == r->end) return 0;
  for (int i = 0; i < 2; i++) {
    uint64_t *to = i ? &v : &tag;
    int shift = 0;
    for (;; shift += 7) {
      if (r->p == r->end || shift > 63) return -1;
      uint8_t b = *r->p++;
      *to |= (uint64_t)(b & 127) << shift;
      if (!(b & 128)) break;
    }
  }
  if ((tag & 7) == 2) {
    if (v > (uint64_t)(r->end - r->p)) return -1;
    *part = (reader){r->p, r->p + v};
    r->p += v;
  } else if ((tag & 7) == 0) {
    *n = v;
  } else {
    return -1;
  }
  return (int)(tag >> 3);
}

typedef struct {
  uint8_t *data;
  size_t len, room;
} writer;

static void put(writer *w, const void *data, size_t len) {
  if (w->len + len > w->room) {
    w->room = (w->len + len) * 2 + 256;
    w->data = realloc(w->data, w->room);
    if (!w->data) abort();
  }
  if (len) memcpy(w->data + w->len, data, len);
  w->len += len;
}

static void put_varint(writer *w, uint64_t v) {
  do {
    uint8_t b = (uint8_t)((v & 127) | (v > 127 ? 128 : 0));
    put(w, &b, 1);
    v >>= 7;
  } while (v);
}

static void put_bytes(writer *w, int field, const void *data, size_t len) {
  put_varint(w, (uint64_t)field << 3 | 2);
  put_varint(w, len);
  put(w, data, len);
}

static void put_string(writer *w, int field, const char *s) {
  if (*s) put_bytes(w, field, s, strlen(s));
}

/* ---- Times and the hash tree over them (merkle.ts of @actual-app/crdt) ---- */

int64_t now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_REALTIME, &t);
  return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static const char *stamp_text(int64_t ms, int counter, const char *node) {
  time_t s = (time_t)(ms / 1000);
  struct tm d;
  gmtime_r(&s, &d);
  return text_f("%04d-%02d-%02dT%02d:%02d:%02d.%03dZ-%04X-%s", d.tm_year + 1900, d.tm_mon + 1, d.tm_mday, d.tm_hour,
                d.tm_min, d.tm_sec, (int)(ms % 1000), (unsigned)counter, node);
}

static int64_t stamp_ms(const char *s) {
  int y, mo, d, h, mi, sec, ms;
  if (strlen(s) != STAMP || sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d.%3dZ", &y, &mo, &d, &h, &mi, &sec, &ms) != 7) return -1;
  struct tm t = {.tm_year = y - 1900, .tm_mon = mo - 1, .tm_mday = d, .tm_hour = h, .tm_min = mi, .tm_sec = sec};
  return (int64_t)timegm(&t) * 1000 + ms;
}

typedef struct node {
  struct node *next[3];
  int32_t hash;
} node;

static node *tree_read(const kit_json *j) {
  node *n = keep(sizeof *n);
  n->hash = (int32_t)(int64_t)in_number(j, "hash", 0);
  for (int i = 0; i < 3; i++) {
    const kit_json *child = kit_json_get(j, i == 0 ? "0" : i == 1 ? "1" : "2");
    if (kit_json_kind_of(child) == KIT_JSON_OBJECT) n->next[i] = tree_read(child);
  }
  return n;
}

static void tree_add(node *n, const char *stamp) {
  int32_t hash = (int32_t)murmur3(stamp, strlen(stamp));
  int digits[40], count = 0;
  for (int64_t m = stamp_ms(stamp) / 60000; m > 0 || !count; m /= 3) digits[count++] = (int)(m % 3);
  n->hash ^= hash;
  while (count--) {
    node **next = &n->next[digits[count]];
    if (!*next) *next = keep(sizeof(node));
    n = *next;
    n->hash ^= hash;
  }
}

static void tree_prune(node *n) {
  if (!n->hash) return;
  if (n->next[0] && n->next[1] && n->next[2]) n->next[0] = NULL;
  for (int i = 0; i < 3; i++)
    if (n->next[i]) tree_prune(n->next[i]);
}

/* From when on the two differ, in ms; -1 when they are the same. */
static int64_t tree_difference(const node *a, const node *b) {
  if (a->hash == b->hash) return -1;
  int64_t minutes = 0;
  int depth = 0;
  while (depth < 16) {
    int way = -1;
    for (int i = 0; i < 3 && way < 0; i++) {
      if (!a->next[i] && !b->next[i]) continue;
      if (!a->next[i] || !b->next[i]) break;
      if (a->next[i]->hash != b->next[i]->hash) way = i;
    }
    if (way < 0) break;
    minutes = minutes * 3 + way;
    depth++;
    a = a->next[way];
    b = b->next[way];
  }
  for (; depth < 16; depth++) minutes *= 3;
  return minutes * 60000;
}

/* ---- Messages ---- */

typedef struct {
  const char *stamp, *dataset, *id, *column, *value;
  const char *newest; /* the newest time the file has for this cell */
  int known;          /* the file has this very message */
} message;

static message *received;
static int received_count;
static int32_t *by_stamp, *by_cell; /* open addressing: message number + 1 */
static uint32_t slots;

static uint32_t cell_hash(const char *a, size_t a_len, const char *b, size_t b_len, const char *c, size_t c_len) {
  return murmur3(a, a_len) * 31 + murmur3(b, b_len) * 17 + murmur3(c, c_len);
}

static int is(const db_cell *c, const char *s) { return strlen(s) == c->len && !memcmp(c->text, s, c->len); }

/* A message of the file: is it among the received ones, or newer than one for the same cell? */
static void compare_row(void *context, const db_cell *cells, const int *at) {
  (void)context;
  for (int i = 0; i < 4; i++)
    if (at[i] < 0 || cells[at[i]].kind != CELL_TEXT) return;
  const db_cell *stamp = &cells[at[0]], *dataset = &cells[at[1]], *id = &cells[at[2]], *column = &cells[at[3]];
  for (uint32_t i = murmur3(stamp->text, stamp->len) & (slots - 1); by_stamp[i]; i = (i + 1) & (slots - 1))
    if (is(stamp, received[by_stamp[i] - 1].stamp)) received[by_stamp[i] - 1].known = 1;
  uint32_t i = cell_hash(dataset->text, dataset->len, id->text, id->len, column->text, column->len) & (slots - 1);
  for (; by_cell[i]; i = (i + 1) & (slots - 1)) {
    message *m = &received[by_cell[i] - 1];
    if (!is(dataset, m->dataset) || !is(id, m->id) || !is(column, m->column)) continue;
    if (stamp->len == STAMP && (!m->newest || memcmp(stamp->text, m->newest, STAMP) > 0))
      m->newest = keep_text(stamp->text, stamp->len);
    return;
  }
}

static void compare_with_file(void) {
  static const char *const columns[4] = {"timestamp", "dataset", "row", "column"};
  for (slots = 64; slots < (uint32_t)received_count * 2; slots *= 2) {}
  by_stamp = calloc(slots, sizeof *by_stamp);
  by_cell = calloc(slots, sizeof *by_cell);
  int32_t *cell_of_message = calloc((size_t)received_count + 1, sizeof *cell_of_message);
  if (!by_stamp || !by_cell || !cell_of_message) abort();
  for (int n = 0; n < received_count; n++) {
    message *m = &received[n];
    uint32_t i = murmur3(m->stamp, strlen(m->stamp)) & (slots - 1);
    while (by_stamp[i]) i = (i + 1) & (slots - 1);
    by_stamp[i] = n + 1;
    i = cell_hash(m->dataset, strlen(m->dataset), m->id, strlen(m->id), m->column, strlen(m->column)) & (slots - 1);
    for (; by_cell[i]; i = (i + 1) & (slots - 1)) {
      const message *o = &received[by_cell[i] - 1];
      if (!strcmp(o->dataset, m->dataset) && !strcmp(o->id, m->id) && !strcmp(o->column, m->column)) break;
    }
    if (!by_cell[i]) by_cell[i] = n + 1;
    cell_of_message[n] = by_cell[i] - 1;
  }
  db_rows("messages_crdt", columns, 4, compare_row, NULL);
  for (int n = 0; n < received_count; n++) received[n].newest = received[cell_of_message[n]].newest;
  free(by_stamp);
  free(by_cell);
  free(cell_of_message);
}

static const char *field_text(reader part) { return keep_text((const char *)part.p, (size_t)(part.end - part.p)); }

/* One MessageEnvelope; 0 when it is broken or the key does not fit. */
static int read_message(reader r, message *m) {
  uint64_t n = 0, encrypted = 0;
  reader part = {0}, content = {0};
  *m = (message){"", "", "", "", "", NULL, 0};
  for (int f; (f = next_field(&r, &n, &part));) {
    if (f < 0) return 0;
    if (f == 1) m->stamp = field_text(part);
    if (f == 2) encrypted = n;
    if (f == 3) content = part;
  }
  if (encrypted) {
    reader iv = {0}, tag = {0}, data = {0};
    for (int f; (f = next_field(&content, &n, &part));) {
      if (f < 0) return 0;
      if (f == 1) iv = part;
      if (f == 2) tag = part;
      if (f == 3) data = part;
    }
    size_t len = (size_t)(data.end - data.p);
    uint8_t *plain = keep(len + 1);
    if (len) memcpy(plain, data.p, len);
    if (!*key_id || iv.end - iv.p != 12 || tag.end - tag.p != 16 || !gcm_decrypt(&key, iv.p, plain, len, tag.p))
      return 0;
    content = (reader){plain, plain + len};
  }
  for (int f; (f = next_field(&content, &n, &part));) {
    if (f < 0) return 0;
    if (f == 1) m->dataset = field_text(part);
    if (f == 2) m->id = field_text(part);
    if (f == 3) m->column = field_text(part);
    if (f == 4) m->value = field_text(part);
  }
  return stamp_ms(m->stamp) >= 0;
}

/* Everything the server has after `since`; its hash tree in *theirs. */
static const char *fetch_since(const char *since, node **theirs) {
  writer w = {0};
  put_string(&w, 2, opened->id);
  put_string(&w, 3, opened->group);
  put_string(&w, 5, key_id);
  put_string(&w, 6, since);
  size_t len;
  int32_t status;
  uint8_t *answer = ask("/sync/sync", NULL, "application/actual-sync", w.data, w.len, &len, &status);
  free(w.data);
  if (status == -3)
    return "Too much was changed in this budget since Actual last uploaded it as a whole. Reset the sync in Actual "
           "under Settings, Advanced; it then uploads a fresh copy.";
  if (!answer) return explain(status);
  reader r = {answer, answer + len}, part = {0};
  uint64_t n;
  int count = 0, broken = 0;
  for (int f; (f = next_field(&r, &n, &part)) > 0;) count += f == 1;
  received = keep(((size_t)count + 1) * sizeof *received);
  received_count = 0;
  *theirs = NULL;
  r = (reader){answer, answer + len};
  for (int f; !broken && (f = next_field(&r, &n, &part));) {
    if (f < 0) broken = 1;
    else if (f == 1) broken = !read_message(part, &received[received_count++]);
    else if (f == 2) {
      kit_json *j = kit_json_read((const char *)part.p, (size_t)(part.end - part.p));
      *theirs = tree_read(j);
      kit_json_free(j);
    }
  }
  free(answer);
  if (broken || !*theirs) return "The changes Actual sent cannot be read. The package may need an update.";
  return NULL;
}

static void clock_row(void *context, const db_cell *cells, const int *at) {
  if (at[0] >= 0 && cells[at[0]].kind == CELL_TEXT)
    *(kit_json **)context = kit_json_read(cells[at[0]].text, cells[at[0]].len);
}

static int in_time(const void *a, const void *b) {
  return strcmp(((const message *)a)->stamp, ((const message *)b)->stamp);
}

static const char *load_messages(void) {
  static const char *const columns[1] = {"clock"};
  static const char start[] = "1970-01-01T00:00:00.000Z-0000-0000000000000000";
  kit_json *clock = NULL;
  db_rows("messages_clock", columns, 1, clock_row, &clock);
  const char *stamp = in_text(clock, "timestamp", start);
  int64_t at = stamp_ms(stamp);
  if (at > 0) latest = stamp;
  /* A little earlier than the file, as Actual does: others may have synced late. The trees tell whether that was
   * enough; if not, ask again from where they differ, and in the end for everything. */
  at = at > 300000 ? at - 300000 : 0;
  for (int round = 0;; round++) {
    node *own = tree_read(kit_json_get(clock, "merkle")), *theirs;
    const char *problem = fetch_since(at ? stamp_text(at, 0, "0000000000000000") : start, &theirs);
    if (problem) return problem;
    if (received_count) compare_with_file();
    for (int i = 0; i < received_count; i++)
      if (!received[i].known) tree_add(own, received[i].stamp);
    tree_prune(own);
    int64_t from = tree_difference(own, theirs);
    if (from < 0 || !at) break; /* with everything the server has there is nothing left to ask for */
    at = round < 8 && from < at ? from : 0;
  }
  if (received_count) qsort(received, (size_t)received_count, sizeof *received, in_time);
  for (int i = 0; i < received_count; i++) {
    const message *m = &received[i];
    if (strcmp(m->stamp, latest) > 0) latest = m->stamp;
    if (!m->known && (!m->newest || strcmp(m->newest, m->stamp) < 0))
      store_apply(m->dataset, m->id, m->column, m->value);
  }
  return NULL;
}

/* ---- The budget file ---- */

static uint8_t *download(const char *file_header, size_t *len, int32_t *status) {
  uint8_t *all = NULL;
  *len = 0;
  for (;;) {
    size_t n;
    uint8_t *piece = ask("/sync/download-user-file",
                         text_f("%s,\"Range\":\"bytes=%zu-%zu\"", file_header, *len, *len + PIECE - 1), NULL, NULL, 0, &n,
                         status);
    if (!piece && *status == 416 && all) return all; /* the last piece was exactly full */
    if (!piece) {
      free(all);
      return NULL;
    }
    if (*status == 200) { /* the whole file at once, whatever was asked */
      free(all);
      *len = n;
      return piece;
    }
    uint8_t *more = realloc(all, *len + n + 1);
    if (!more) abort();
    all = more;
    memcpy(all + *len, piece, n);
    free(piece);
    *len += n;
    if (n < PIECE) return all;
  }
}

static const char *make_key(void) {
  if (!*password)
    return "This budget is end-to-end encrypted. Enter its encryption password under Settings of the package.";
  kit_text body = kit_text_new(SIZE_MAX);
  kit_add(&body, "{\"fileId\":");
  kit_add_quoted(&body, opened->id);
  kit_add(&body, "}");
  int32_t status;
  kit_json *j = ask_json("/sync/user-get-key", NULL, body.data, &status);
  if (!j) return explain(status);
  const kit_json *data = kit_json_get(j, "data");
  key_id = in_text(data, "id", "");
  uint8_t raw[32];
  pbkdf2_sha512(password, in_text(data, "salt", ""), 10000, raw, sizeof raw);
  gcm_init(&key, raw);
  return NULL;
}

const char *sync_load(void) {
  int fits = 0;
  for (int i = 0; i < file_count; i++)
    if (files[i].wanted) {
      opened = &files[i];
      fits++;
    }
  if (fits != 1) {
    opened = NULL;
    if (!file_count) return "There is no budget on this server that the API key or user may open.";
    kit_text t = kit_text_new(2000);
    kit_add(&t, fits             ? "Several budgets have this name; put the Sync ID into the settings of the package:"
                : wanted && *wanted ? "The budget named in the settings of the package is not there. There are:"
                                    : "There are several budgets. Name one under Settings of the package:");
    for (int i = 0; i < file_count; i++) kit_addf(&t, "\n- %s (Sync ID %s)", files[i].name, files[i].group);
    return t.data;
  }
  int32_t status;
  size_t len, size;
  const char *header = text_f(",\"X-ACTUAL-FILE-ID\":\"%s\"", opened->id);
  if (strchr(opened->id, '"') || strchr(opened->id, '\\')) return "The server names a budget with a broken id.";
  kit_json *info = ask_json("/sync/get-user-file-info", header, NULL, &status);
  if (!info) return explain(status);
  const kit_json *meta = kit_json_get(kit_json_get(info, "data"), "encryptMeta");
  int sealed = kit_json_kind_of(meta) == KIT_JSON_OBJECT;
  if (sealed || opened->encrypted) {
    const char *problem = make_key();
    if (problem) return problem;
  }
  uint8_t *zip = download(header, &len, &status);
  if (!zip) return explain(status);
  if (sealed) {
    uint8_t iv[12], tag[16];
    if (base64_read(in_text(meta, "iv", ""), iv, 12) != 12 ||
        base64_read(in_text(meta, "authTag", ""), tag, 16) != 16)
      return "The encryption of this budget is of a kind the package does not know.";
    if (!gcm_decrypt(&key, iv, zip, len, tag))
      return "The encryption password does not fit this budget. Check it under Settings of the package.";
  }
  uint8_t *file = zip_file(zip, len, "db.sqlite", &size);
  free(zip);
  if (!file || !store_load(file, size))
    return "The budget file of the server cannot be read. If Actual opens it, the package may need an update.";
  const char *problem = load_messages();
  free(file);
  return problem;
}

/* ---- Sending ---- */

const char *sync_send(void) {
  if (!change_count) return NULL;
  int64_t now = now_ms(), last = stamp_ms(latest);
  if (last - now > 300000)
    return "The clock of CustosHome is more than five minutes behind the newest change of this budget. Set it right "
           "first; nothing was changed.";
  int counter = 0;
  if (last >= now) {
    now = last;
    counter = (int)strtol(latest + 25, NULL, 16) + 1;
  }
  uint8_t random[8];
  if (getentropy(random, sizeof random)) abort();
  const char *own = text_f("%02x%02x%02x%02x%02x%02x%02x%02x", random[0], random[1], random[2], random[3], random[4],
                           random[5], random[6], random[7]);
  writer w = {0}, content = {0}, envelope = {0}, sealed = {0};
  for (int i = 0; i < change_count; i++, counter++) {
    if (counter > 0xffff) {
      counter = 0;
      now++;
    }
    const change *c = &changes[i];
    content.len = envelope.len = sealed.len = 0;
    put_string(&content, 1, c->dataset);
    put_string(&content, 2, c->id);
    put_string(&content, 3, c->column);
    put_string(&content, 4, c->value);
    put_string(&envelope, 1, stamp_text(now, counter, own));
    if (*key_id) {
      uint8_t iv[12], tag[16], one = 1;
      if (getentropy(iv, sizeof iv)) abort();
      gcm_encrypt(&key, iv, content.data, content.len, tag);
      put_bytes(&sealed, 1, iv, 12);
      put_bytes(&sealed, 2, tag, 16);
      put_bytes(&sealed, 3, content.data, content.len);
      put_varint(&envelope, 2 << 3);
      put(&envelope, &one, 1);
      put_bytes(&envelope, 3, sealed.data, sealed.len);
    } else {
      put_bytes(&envelope, 3, content.data, content.len);
    }
    put_bytes(&w, 1, envelope.data, envelope.len);
  }
  put_string(&w, 2, opened->id);
  put_string(&w, 3, opened->group);
  put_string(&w, 5, key_id);
  put_string(&w, 6, latest);
  size_t len;
  int32_t status;
  uint8_t *answer = ask("/sync/sync", NULL, "application/actual-sync", w.data, w.len, &len, &status);
  if (answer) return NULL;
  if (status == -3 || status == -4)
    return "The connection broke while the changes were sent. Look first whether they arrived before you try again.";
  return text_f("Nothing was changed. %s", explain(status));
}
