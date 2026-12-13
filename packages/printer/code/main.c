/*
 * The printer package of CustosHome: reads printers in the home network over IPP (Internet Printing Protocol, the
 * protocol of IPP Everywhere and AirPrint, also spoken by CUPS), never through a cloud of the maker. Every tool is
 * kind "read": state and its reasons, ink and toner levels, the jobs in the queue.
 *
 * The app calls the action "tool" (ABI.md of @basis-app/packages, "MCP tools"):
 *   {"action":"tool","tool":"status.get","input":{...},"preview":false,
 *    "settings":{"address":"http://192.168.1.40:631/ipp/print","address_2":"…","user":"…","password":"…"}}
 * and gets {"text": "…", "data": {…}} through `result`: the same content for the assistant and as data.
 *
 * IPP travels as HTTP POST with the binary body application/ipp (RFC 8010); the package writes the requests
 * Get-Printer-Attributes and Get-Jobs and reads the answers itself. It never sends an operation that changes
 * anything.
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "json.h"

#define IMPORT(name) __attribute__((import_module("basis"), import_name(name)))
#define EXPORT(name) __attribute__((export_name(name)))

IMPORT("net") int32_t basis_net(const char *json, int32_t len, const char *body, int32_t body_len);
IMPORT("answer_length") int32_t basis_answer_length(void);
IMPORT("answer_read") int32_t basis_answer_read(char *to, int32_t max);
IMPORT("result") int32_t basis_result(const char *text, int32_t len);
IMPORT("log") int32_t basis_log(int32_t level, const char *text, int32_t len);

/* The result may hold at most 64,000 characters: text and data share it. */
#define PART_MAX 29000
/* Printers named in the settings: address, address_2, address_3. */
#define PRINTERS 3

/* ---- Text built piece by piece ---- */

typedef struct {
  char *s;
  size_t len, cap;
  size_t max; /* 0: PART_MAX */
  int cut;
} Text;

static void put(Text *t, const char *s, size_t n) {
  if (t->cut) return;
  if (t->len + n > (t->max ? t->max : PART_MAX)) {
    t->cut = 1;
    return;
  }
  if (t->len + n + 1 > t->cap) {
    size_t cap = t->cap ? t->cap * 2 : 1024;
    while (cap < t->len + n + 1) cap *= 2;
    char *s2 = realloc(t->s, cap);
    if (!s2) return;
    t->s = s2;
    t->cap = cap;
  }
  memcpy(t->s + t->len, s, n);
  t->len += n;
  t->s[t->len] = 0;
}

static void add(Text *t, const char *fmt, ...) {
  char small[512];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(small, sizeof small, fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if ((size_t)n < sizeof small) {
    put(t, small, (size_t)n);
    return;
  }
  char *big = malloc((size_t)n + 1);
  if (!big) return;
  va_start(ap, fmt);
  vsnprintf(big, (size_t)n + 1, fmt, ap);
  va_end(ap);
  put(t, big, (size_t)n);
}

/* A JSON string, escaped. */
static void jstr(Text *t, const char *s) {
  put(t, "\"", 1);
  for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
    if (*p == '"' || *p == '\\') {
      char e[2] = {'\\', (char)*p};
      put(t, e, 2);
    } else if (*p < 0x20) {
      add(t, "\\u%04x", *p);
    } else {
      put(t, (const char *)p, 1);
    }
  }
  put(t, "\"", 1);
}

/* A string member, or null when s is NULL or empty. */
static void jopt(Text *t, const char *s) {
  if (s && *s) jstr(t, s);
  else put(t, "null", 4);
}

/* Sends {"text": text, "data": data}. */
static int32_t answer(Text *text, Text *data) {
  if (text->cut) {
    static const char more[] = "\n… (shortened: name one printer)";
    text->cut = 0;
    text->max = PART_MAX + sizeof more;
    put(text, more, sizeof more - 1);
  }
  Text escaped = {.max = 2 * PART_MAX};
  jstr(&escaped, text->s ? text->s : "");
  if (escaped.cut || !escaped.s) return 1;
  int whole = data->s && !data->cut;
  size_t need = escaped.len + (whole ? data->len : 4) + 32;
  char *s = malloc(need);
  if (!s) return 1;
  int n = snprintf(s, need, "{\"text\":%s,\"data\":%s}", escaped.s, whole ? data->s : "null");
  basis_result(s, n);
  return 0;
}

static int32_t say(const char *message) {
  Text t = {0}, d = {0};
  add(&t, "%s", message);
  put(&d, "null", 4);
  return answer(&t, &d);
}

static int32_t fail(const char *message) {
  basis_log(2, message, (int32_t)strlen(message));
  return 1;
}

/* ---- IPP: requests ---- */

enum {
  TAG_OPERATION = 0x01,
  TAG_JOB = 0x02,
  TAG_END = 0x03,
  TAG_PRINTER = 0x04,
  TAG_INTEGER = 0x21,
  TAG_BOOLEAN = 0x22,
  TAG_ENUM = 0x23,
  TAG_DATETIME = 0x31,
  TAG_BEGIN_COLLECTION = 0x34,
  TAG_TEXT_LANG = 0x35,
  TAG_NAME_LANG = 0x36,
  TAG_END_COLLECTION = 0x37,
  TAG_TEXT = 0x41,
  TAG_NAME = 0x42,
  TAG_KEYWORD = 0x44,
  TAG_URI = 0x45,
  TAG_CHARSET = 0x47,
  TAG_LANGUAGE = 0x48,
  TAG_EXTENSION = 0x7f,
};

enum { OP_GET_JOBS = 0x000a, OP_GET_PRINTER_ATTRIBUTES = 0x000b };

typedef struct {
  unsigned char *b;
  size_t len, cap;
} Bytes;

static void bput(Bytes *x, const void *p, size_t n) {
  if (x->len + n > x->cap) {
    size_t cap = x->cap ? x->cap * 2 : 512;
    while (cap < x->len + n) cap *= 2;
    unsigned char *b = realloc(x->b, cap);
    if (!b) return;
    x->b = b;
    x->cap = cap;
  }
  memcpy(x->b + x->len, p, n);
  x->len += n;
}

static void b8(Bytes *x, int v) {
  unsigned char c = (unsigned char)v;
  bput(x, &c, 1);
}

static void b16(Bytes *x, int v) {
  b8(x, (v >> 8) & 0xff);
  b8(x, v & 0xff);
}

/* One value; name NULL adds a further value to the attribute before. */
static void battr(Bytes *x, int tag, const char *name, const void *value, size_t len) {
  b8(x, tag);
  size_t n = name ? strlen(name) : 0;
  b16(x, (int)n);
  bput(x, name, n);
  b16(x, (int)len);
  bput(x, value, len);
}

static void bstr(Bytes *x, int tag, const char *name, const char *value) {
  battr(x, tag, name, value, strlen(value));
}

static void bint(Bytes *x, int tag, const char *name, int32_t v) {
  unsigned char c[4] = {(unsigned char)(v >> 24), (unsigned char)(v >> 16), (unsigned char)(v >> 8),
                        (unsigned char)v};
  battr(x, tag, name, c, 4);
}

/* Starts a request with the operation attributes every request needs. */
static void bstart(Bytes *x, int op, const char *printer_uri) {
  b16(x, 0x0200); /* IPP/2.0 */
  b16(x, op);
  b16(x, 0);
  b16(x, 1); /* request-id 1 */
  b8(x, TAG_OPERATION);
  bstr(x, TAG_CHARSET, "attributes-charset", "utf-8");
  bstr(x, TAG_LANGUAGE, "attributes-natural-language", "en");
  bstr(x, TAG_URI, "printer-uri", printer_uri);
}

static void bwant(Bytes *x, const char *const *names) {
  for (int i = 0; names[i]; i++) bstr(x, TAG_KEYWORD, i ? NULL : "requested-attributes", names[i]);
}

/* ---- IPP: answers ---- */

typedef struct {
  int tag;
  int32_t num;   /* integer, enum, boolean */
  char *str;     /* text, name, keyword, uri, dateTime as ISO 8601 */
} Value;

typedef struct {
  int group; /* TAG_OPERATION, TAG_JOB, TAG_PRINTER … */
  int index; /* which job, counted from 0 within the answer */
  char *name;
  Value *v;
  int n;
} Attr;

typedef struct {
  int status; /* IPP status code */
  Attr *a;
  int n;
} Answer;

static char *dup_n(const unsigned char *p, size_t n) {
  char *s = malloc(n + 1);
  if (!s) return NULL;
  memcpy(s, p, n);
  s[n] = 0;
  return s;
}

/* Parses an IPP answer; 0 if it is not one. Collections are skipped: the package asks for none. */
static int parse(const unsigned char *p, size_t len, Answer *out) {
  memset(out, 0, sizeof *out);
  if (len < 9) return 0;
  out->status = (p[2] << 8) | p[3];
  size_t i = 8;
  int group = 0, depth = 0, jobs = -1, cap = 0;
  Attr *last = NULL;
  while (i < len) {
    int tag = p[i++];
    if (tag == TAG_END) return 1;
    if (tag < 0x10) {
      group = tag;
      if (group == TAG_JOB) jobs++;
      last = NULL;
      continue;
    }
    if (i + 2 > len) return 0;
    size_t nlen = (size_t)((p[i] << 8) | p[i + 1]);
    i += 2;
    if (i + nlen + 2 > len) return 0;
    const unsigned char *name = p + i;
    i += nlen;
    size_t vlen = (size_t)((p[i] << 8) | p[i + 1]);
    i += 2;
    if (i + vlen > len) return 0;
    const unsigned char *v = p + i;
    i += vlen;
    if (tag == TAG_BEGIN_COLLECTION) {
      depth++;
      last = NULL;
      continue;
    }
    if (tag == TAG_END_COLLECTION) {
      if (depth) depth--;
      continue;
    }
    if (depth) continue;
    if (nlen) {
      if (out->n == cap) {
        cap = cap ? cap * 2 : 32;
        Attr *a = realloc(out->a, (size_t)cap * sizeof *a);
        if (!a) return 0;
        out->a = a;
      }
      last = &out->a[out->n++];
      memset(last, 0, sizeof *last);
      last->group = group;
      last->index = group == TAG_JOB ? jobs : 0;
      last->name = dup_n(name, nlen);
    }
    if (!last) continue;
    Value *vs = realloc(last->v, (size_t)(last->n + 1) * sizeof *vs);
    if (!vs) return 0;
    last->v = vs;
    Value *x = &last->v[last->n++];
    memset(x, 0, sizeof *x);
    x->tag = tag;
    if ((tag == TAG_INTEGER || tag == TAG_ENUM) && vlen == 4)
      x->num = (int32_t)(((uint32_t)v[0] << 24) | ((uint32_t)v[1] << 16) | ((uint32_t)v[2] << 8) | v[3]);
    else if (tag == TAG_BOOLEAN && vlen == 1)
      x->num = v[0];
    else if (tag == TAG_DATETIME && vlen == 11) {
      /* RFC 2579: year, month, day, hour, minute, second, decisecond, direction, hours and minutes from UTC */
      struct tm tm = {0};
      tm.tm_year = ((v[0] << 8) | v[1]) - 1900;
      tm.tm_mon = v[2] - 1;
      tm.tm_mday = v[3];
      tm.tm_hour = v[4];
      tm.tm_min = v[5];
      tm.tm_sec = v[6];
      time_t t = timegm(&tm);
      int offset = (v[9] * 60 + v[10]) * 60;
      t += v[8] == '+' ? -offset : offset;
      struct tm u;
      gmtime_r(&t, &u);
      char iso[24];
      strftime(iso, sizeof iso, "%Y-%m-%dT%H:%M:%SZ", &u);
      x->str = dup_n((const unsigned char *)iso, strlen(iso));
    } else if ((tag == TAG_TEXT_LANG || tag == TAG_NAME_LANG) && vlen >= 4) {
      size_t l = (size_t)((v[0] << 8) | v[1]);
      if (2 + l + 2 <= vlen) {
        size_t t = (size_t)((v[2 + l] << 8) | v[3 + l]);
        if (4 + l + t <= vlen) x->str = dup_n(v + 4 + l, t);
      }
    } else if (tag >= 0x40 && tag < TAG_EXTENSION)
      x->str = dup_n(v, vlen);
  }
  return 1;
}

static const Attr *find(const Answer *a, int group, int index, const char *name) {
  for (int i = 0; i < a->n; i++)
    if (a->a[i].group == group && a->a[i].index == index && a->a[i].name && !strcmp(a->a[i].name, name))
      return &a->a[i];
  return NULL;
}

static const char *text_of(const Answer *a, int group, int index, const char *name) {
  const Attr *x = find(a, group, index, name);
  return x && x->n && x->v[0].str && *x->v[0].str ? x->v[0].str : NULL;
}

static int32_t num_of(const Answer *a, int group, int index, const char *name, int32_t fallback) {
  const Attr *x = find(a, group, index, name);
  return x && x->n && !x->v[0].str ? x->v[0].num : fallback;
}

static int jobs_in(const Answer *a) {
  int n = 0;
  for (int i = 0; i < a->n; i++)
    if (a->a[i].group == TAG_JOB && a->a[i].index + 1 > n) n = a->a[i].index + 1;
  return n;
}

/* ---- The printers of the settings ---- */

typedef struct {
  const char *address; /* http(s)://host:port/path, as confirmed by the admin */
  char *uri;           /* the same as ipp(s)://, for printer-uri */
  int number;          /* 1 to 3, as in the settings */
} Printer;

static Printer printers[PRINTERS];
static int printer_count;
static char *authorization; /* "Basic …" or NULL */

static char *base64(const char *s) {
  static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t n = strlen(s);
  char *o = malloc(4 * ((n + 2) / 3) + 1), *q = o;
  if (!o) return NULL;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)(unsigned char)s[i] << 16;
    if (i + 1 < n) v |= (uint32_t)(unsigned char)s[i + 1] << 8;
    if (i + 2 < n) v |= (unsigned char)s[i + 2];
    *q++ = abc[(v >> 18) & 63];
    *q++ = abc[(v >> 12) & 63];
    *q++ = i + 1 < n ? abc[(v >> 6) & 63] : '=';
    *q++ = i + 2 < n ? abc[v & 63] : '=';
  }
  *q = 0;
  return o;
}

/* Takes one address from the settings; a bare origin gets the path of IPP Everywhere, /ipp/print. */
static void take(const char *address, int number) {
  if (!address || (strncmp(address, "http://", 7) && strncmp(address, "https://", 8))) return;
  const char *rest = address + (address[4] == 's' ? 8 : 7);
  const char *slash = strchr(rest, '/');
  int bare = !slash || !slash[1];
  Text a = {0}, u = {0};
  if (bare) add(&a, "%.*s/ipp/print", (int)(slash ? slash - address : (long)strlen(address)), address);
  else add(&a, "%s", address);
  const char *r = a.s + (a.s[4] == 's' ? 8 : 7);
  add(&u, "%s://%s", a.s[4] == 's' ? "ipps" : "ipp", r);
  printers[printer_count].address = a.s;
  printers[printer_count].uri = u.s;
  printers[printer_count].number = number;
  printer_count++;
}

/* Sends an IPP request; 0 and the parsed answer, or the HTTP status (or a negative network error). */
static int32_t ipp(const Printer *p, Bytes *req, Answer *out) {
  Text request = {0};
  add(&request, "{\"url\":");
  jstr(&request, p->address);
  add(&request, ",\"method\":\"POST\",\"headers\":{\"Content-Type\":\"application/ipp\",\"Accept\":\"application/ipp\"");
  if (authorization) {
    add(&request, ",\"Authorization\":");
    jstr(&request, authorization);
  }
  add(&request, "}}");
  int32_t status = basis_net(request.s, (int32_t)request.len, (const char *)req->b, (int32_t)req->len);
  if (status != 200) return status ? status : -4;
  int32_t len = basis_answer_length();
  unsigned char *body = malloc((size_t)len + 1);
  if (!body) return -4;
  size_t got = (size_t)basis_answer_read((char *)body, len);
  if (!parse(body, got, out)) return -5;
  return 0;
}

static const char *const PRINTER_ATTRIBUTES[] = {
    "printer-name",
    "printer-info",
    "printer-make-and-model",
    "printer-location",
    "printer-state",
    "printer-state-reasons",
    "printer-state-message",
    "printer-is-accepting-jobs",
    "queued-job-count",
    "printer-up-time",
    "printer-firmware-string-version",
    "marker-names",
    "marker-colors",
    "marker-types",
    "marker-levels",
    "marker-low-levels",
    "marker-high-levels",
    NULL,
};

static int32_t printer_attributes(const Printer *p, Answer *out) {
  Bytes req = {0};
  bstart(&req, OP_GET_PRINTER_ATTRIBUTES, p->uri);
  bwant(&req, PRINTER_ATTRIBUTES);
  b8(&req, TAG_END);
  return ipp(p, &req, out);
}

/* Why a printer could not be read, in one line. */
static void problem(Text *t, int32_t status) {
  if (status == 401) add(t, "asks for a user name and password (401); set them under Settings of the package");
  else if (status == 403) add(t, "refuses this (403)");
  else if (status == 404) add(t, "has no IPP printer at this path (404); for many printers it is /ipp/print");
  else if (status == -2) add(t, "is refused by CustosHome: the address or its certificate must be confirmed again");
  else if (status == -5) add(t, "did not answer in IPP");
  else if (status < 0) add(t, "cannot be reached at the address in the settings");
  else add(t, "answered HTTP %d", (int)status);
}

/* The name of a printer for the text: printer-info, else printer-name, else the model, else "Printer n". */
static const char *name_of(const Answer *a, const Printer *p) {
  const char *n = text_of(a, TAG_PRINTER, 0, "printer-info");
  if (!n) n = text_of(a, TAG_PRINTER, 0, "printer-name");
  if (!n) n = text_of(a, TAG_PRINTER, 0, "printer-make-and-model");
  if (n) return n;
  static char fallback[PRINTERS][16];
  snprintf(fallback[p->number - 1], sizeof fallback[0], "Printer %d", p->number);
  return fallback[p->number - 1];
}

static int contains(const char *hay, const char *needle) {
  if (!hay || !needle) return 0;
  size_t n = strlen(needle);
  for (; *hay; hay++) {
    size_t i = 0;
    while (i < n && hay[i] && (hay[i] | 32) == (needle[i] | 32)) i++;
    if (i == n) return 1;
  }
  return 0;
}

/* Whether a printer fits the input "printer": its number or part of its name or model. */
static int fits(const char *want, const Answer *a, const Printer *p) {
  if (!want || !*want) return 1;
  char num[4];
  snprintf(num, sizeof num, "%d", p->number);
  if (!strcmp(want, num)) return 1;
  return contains(text_of(a, TAG_PRINTER, 0, "printer-info"), want) ||
         contains(text_of(a, TAG_PRINTER, 0, "printer-name"), want) ||
         contains(text_of(a, TAG_PRINTER, 0, "printer-make-and-model"), want) ||
         contains(text_of(a, TAG_PRINTER, 0, "printer-location"), want);
}

/* ---- Words for states and reasons ---- */

static const char *printer_state(int32_t s) {
  return s == 3 ? "idle" : s == 4 ? "printing" : s == 5 ? "stopped" : "unknown";
}

static const char *job_state(int32_t s) {
  switch (s) {
    case 3: return "pending";
    case 4: return "held";
    case 5: return "printing";
    case 6: return "stopped";
    case 7: return "canceled";
    case 8: return "aborted";
    case 9: return "completed";
    default: return "unknown";
  }
}

typedef struct {
  const char *keyword;
  const char *words;
} Reason;

/* RFC 8011 and PWG 5100: the reasons a person is most likely to meet. */
static const Reason REASONS[] = {
    {"media-empty", "out of paper"},
    {"media-needed", "needs paper"},
    {"media-low", "paper running low"},
    {"media-jam", "paper jam"},
    {"input-tray-missing", "a paper tray is missing"},
    {"output-area-full", "output tray full"},
    {"output-area-almost-full", "output tray almost full"},
    {"toner-empty", "toner empty"},
    {"toner-low", "toner low"},
    {"marker-supply-empty", "ink or toner empty"},
    {"marker-supply-low", "ink or toner low"},
    {"marker-waste-full", "waste container full"},
    {"marker-waste-almost-full", "waste container almost full"},
    {"developer-empty", "developer empty"},
    {"developer-low", "developer low"},
    {"door-open", "a door is open"},
    {"cover-open", "a cover is open"},
    {"interlock-open", "an interlock is open"},
    {"offline", "offline"},
    {"paused", "paused"},
    {"shutdown", "shut down"},
    {"stopped-partly", "partly stopped"},
    {"stopping", "stopping"},
    {"spool-area-full", "memory for jobs full"},
    {"connecting-to-device", "connecting to the device"},
    {"timed-out", "the device does not answer"},
    {"fuser-over-temp", "fuser too hot"},
    {"fuser-under-temp", "fuser warming up"},
    {"opc-near-eol", "drum near its end"},
    {"opc-life-over", "drum at its end"},
    {"moving-to-paused", "pausing"},
    {"cups-missing-filter", "CUPS lacks a filter for this printer"},
    {NULL, NULL},
};

/* "toner-low-warning" → keyword "toner-low", severity "warning", words "toner low". */
static void reason_words(const char *r, char *keyword, size_t kmax, const char **severity, const char **words) {
  size_t n = strlen(r);
  *severity = NULL;
  static const char *const SUFFIX[] = {"-error", "-warning", "-report"};
  for (int i = 0; i < 3; i++) {
    size_t l = strlen(SUFFIX[i]);
    if (n > l && !strcmp(r + n - l, SUFFIX[i])) {
      n -= l;
      *severity = SUFFIX[i] + 1;
      break;
    }
  }
  snprintf(keyword, kmax, "%.*s", (int)n, r);
  *words = NULL;
  for (const Reason *x = REASONS; x->keyword; x++)
    if (!strcmp(x->keyword, keyword)) *words = x->words;
}

/* ---- Supplies ---- */

typedef struct {
  const char *name, *color, *type;
  int level; /* % or -1 unknown, -3 some left */
  int low;   /* 1: at or below the low mark */
} Supply;

static int supplies_of(const Answer *a, Supply *out, int max) {
  const Attr *names = find(a, TAG_PRINTER, 0, "marker-names");
  const Attr *levels = find(a, TAG_PRINTER, 0, "marker-levels");
  const Attr *colors = find(a, TAG_PRINTER, 0, "marker-colors");
  const Attr *types = find(a, TAG_PRINTER, 0, "marker-types");
  const Attr *lows = find(a, TAG_PRINTER, 0, "marker-low-levels");
  const Attr *highs = find(a, TAG_PRINTER, 0, "marker-high-levels");
  int n = names ? names->n : levels ? levels->n : 0;
  if (n > max) n = max;
  for (int i = 0; i < n; i++) {
    Supply *s = &out[i];
    s->name = names && i < names->n && names->v[i].str ? names->v[i].str : "supply";
    s->color = colors && i < colors->n ? colors->v[i].str : NULL;
    s->type = types && i < types->n ? types->v[i].str : NULL;
    int level = levels && i < levels->n ? levels->v[i].num : -1;
    int high = highs && i < highs->n ? highs->v[i].num : 100;
    int low = lows && i < lows->n ? lows->v[i].num : -1;
    if (level >= 0 && high > 0) {
      s->level = (int)((level * 100L + high / 2) / high);
      if (s->level > 100) s->level = 100;
      s->low = low >= 0 && level <= low;
    } else {
      s->level = level == -3 ? -3 : -1;
      s->low = 0;
    }
  }
  return n;
}

static void supply_text(Text *t, const Supply *s) {
  if (s->level >= 0) add(t, "%s %d%%%s", s->name, s->level, s->low ? " (low)" : "");
  else if (s->level == -3) add(t, "%s some left", s->name);
  else add(t, "%s level unknown", s->name);
}

static void supply_data(Text *d, const Supply *s) {
  add(d, "{\"name\":");
  jstr(d, s->name);
  add(d, ",\"type\":");
  jopt(d, s->type);
  add(d, ",\"color\":");
  jopt(d, s->color);
  add(d, ",\"level\":");
  if (s->level >= 0) add(d, "%d", s->level);
  else put(d, "null", 4);
  add(d, ",\"unit\":\"%%\",\"low\":%s,\"known\":%s}", s->low ? "true" : "false",
      s->level >= 0 ? "true" : s->level == -3 ? "\"some left\"" : "false");
}

/* ---- Tools ---- */

static int32_t status_get(const JValue *in) {
  const char *want = json_str(in, "printer", NULL);
  Text t = {0}, d = {0};
  add(&d, "{\"printers\":[");
  int shown = 0;
  for (int i = 0; i < printer_count; i++) {
    const Printer *p = &printers[i];
    Answer a;
    int32_t status = printer_attributes(p, &a);
    if (status) {
      if (want && *want) {
        char num[4];
        snprintf(num, sizeof num, "%d", p->number);
        if (strcmp(want, num)) continue;
      }
      add(&t, "%sPrinter %d ", shown ? "\n" : "", p->number);
      problem(&t, status);
      add(&t, ".\n");
      add(&d, "%s{\"printer\":%d,\"reachable\":false}", shown++ ? "," : "", p->number);
      continue;
    }
    if (!fits(want, &a, p)) continue;
    const char *name = name_of(&a, p);
    int32_t state = num_of(&a, TAG_PRINTER, 0, "printer-state", 0);
    int accepting = num_of(&a, TAG_PRINTER, 0, "printer-is-accepting-jobs", 1);
    int32_t queued = num_of(&a, TAG_PRINTER, 0, "queued-job-count", -1);
    const char *model = text_of(&a, TAG_PRINTER, 0, "printer-make-and-model");
    const char *location = text_of(&a, TAG_PRINTER, 0, "printer-location");
    const char *message = text_of(&a, TAG_PRINTER, 0, "printer-state-message");
    const char *firmware = text_of(&a, TAG_PRINTER, 0, "printer-firmware-string-version");
    int32_t up = num_of(&a, TAG_PRINTER, 0, "printer-up-time", -1);

    add(&t, "%s%s", shown ? "\n" : "", name);
    if (model && strcmp(model, name)) add(&t, " (%s)", model);
    if (location) add(&t, ", %s", location);
    add(&t, ": %s", printer_state(state));
    if (!accepting) add(&t, ", not accepting jobs");
    if (queued >= 0) add(&t, ", %d job%s waiting", (int)queued, queued == 1 ? "" : "s");
    add(&t, ".\n");
    if (message) add(&t, "Message: %s\n", message);

    add(&d, "%s{\"printer\":%d,\"name\":", shown++ ? "," : "", p->number);
    jstr(&d, name);
    add(&d, ",\"model\":");
    jopt(&d, model);
    add(&d, ",\"location\":");
    jopt(&d, location);
    add(&d, ",\"reachable\":true,\"state\":\"%s\",\"accepting\":%s,\"queued\":", printer_state(state),
        accepting ? "true" : "false");
    if (queued >= 0) add(&d, "%d", (int)queued);
    else put(&d, "null", 4);
    add(&d, ",\"message\":");
    jopt(&d, message);
    add(&d, ",\"firmware\":");
    jopt(&d, firmware);
    add(&d, ",\"up_since_seconds\":");
    if (up >= 0) add(&d, "%d", (int)up);
    else put(&d, "null", 4);

    add(&d, ",\"reasons\":[");
    const Attr *reasons = find(&a, TAG_PRINTER, 0, "printer-state-reasons");
    int listed = 0;
    for (int r = 0; reasons && r < reasons->n; r++) {
      const char *raw = reasons->v[r].str;
      if (!raw || !strcmp(raw, "none")) continue;
      char keyword[80];
      const char *severity, *words;
      reason_words(raw, keyword, sizeof keyword, &severity, &words);
      if (severity && !strcmp(severity, "report")) continue;
      add(&t, "%s%s", listed ? ", " : "Reasons: ", words ? words : keyword);
      if (severity) add(&t, " (%s)", severity);
      add(&d, "%s{\"reason\":", listed++ ? "," : "");
      jstr(&d, keyword);
      add(&d, ",\"severity\":");
      jopt(&d, severity);
      add(&d, ",\"words\":");
      jopt(&d, words);
      add(&d, "}");
    }
    if (listed) add(&t, "\n");
    add(&d, "],\"supplies\":[");
    Supply s[32];
    int n = supplies_of(&a, s, 32);
    for (int k = 0; k < n; k++) {
      add(&t, "%s", k ? ", " : "Supplies: ");
      supply_text(&t, &s[k]);
      if (k) add(&d, ",");
      supply_data(&d, &s[k]);
    }
    if (n) add(&t, "\n");
    add(&d, "]}");
  }
  add(&d, "]}");
  if (!shown) return say("No printer fits. Without \"printer\", all printers of the settings are shown.");
  return answer(&t, &d);
}

static int32_t supplies_list(const JValue *in) {
  const char *want = json_str(in, "printer", NULL);
  Text t = {0}, d = {0};
  add(&d, "{\"printers\":[");
  int shown = 0;
  for (int i = 0; i < printer_count; i++) {
    const Printer *p = &printers[i];
    Answer a;
    int32_t status = printer_attributes(p, &a);
    if (status) {
      if (want && *want) continue;
      add(&t, "Printer %d ", p->number);
      problem(&t, status);
      add(&t, ".\n");
      continue;
    }
    if (!fits(want, &a, p)) continue;
    Supply s[32];
    int n = supplies_of(&a, s, 32);
    const char *name = name_of(&a, p);
    add(&t, "%s:", name);
    if (!n) add(&t, " reports no ink or toner levels.\n");
    else add(&t, "\n");
    for (int k = 0; k < n; k++) {
      add(&t, "- ");
      supply_text(&t, &s[k]);
      add(&t, "\n");
    }
    add(&d, "%s{\"printer\":%d,\"name\":", shown++ ? "," : "", p->number);
    jstr(&d, name);
    add(&d, ",\"supplies\":[");
    for (int k = 0; k < n; k++) {
      if (k) add(&d, ",");
      supply_data(&d, &s[k]);
    }
    add(&d, "]}");
  }
  add(&d, "]}");
  if (!shown && !t.len) return say("No printer fits. Without \"printer\", all printers of the settings are shown.");
  return answer(&t, &d);
}

static const char *const JOB_ATTRIBUTES[] = {
    "job-id",
    "job-name",
    "job-state",
    "job-state-reasons",
    "job-originating-user-name",
    "date-time-at-creation",
    "date-time-at-completed",
    "job-k-octets",
    "job-impressions-completed",
    NULL,
};

static int32_t jobs_list(const JValue *in) {
  const char *want = json_str(in, "printer", NULL);
  int done = json_true(in, "completed");
  Text t = {0}, d = {0};
  add(&d, "{\"which\":\"%s\",\"printers\":[", done ? "completed" : "not-completed");
  int shown = 0;
  for (int i = 0; i < printer_count; i++) {
    const Printer *p = &printers[i];
    Answer pa;
    int32_t status = printer_attributes(p, &pa);
    if (status) {
      if (want && *want) continue;
      add(&t, "Printer %d ", p->number);
      problem(&t, status);
      add(&t, ".\n");
      continue;
    }
    if (!fits(want, &pa, p)) continue;
    const char *name = name_of(&pa, p);
    Bytes req = {0};
    bstart(&req, OP_GET_JOBS, p->uri);
    bint(&req, TAG_INTEGER, "limit", 20);
    bstr(&req, TAG_KEYWORD, "which-jobs", done ? "completed" : "not-completed");
    bwant(&req, JOB_ATTRIBUTES);
    b8(&req, TAG_END);
    Answer a;
    status = ipp(p, &req, &a);
    if (!status && a.status >= 0x0100) status = a.status == 0x0401 || a.status == 0x0402 ? 401 : 403;
    if (status) {
      add(&t, "%s: the queue cannot be read, the printer ", name);
      problem(&t, status);
      add(&t, ".\n");
      continue;
    }
    int n = jobs_in(&a);
    if (!n) add(&t, "%s: no %s jobs.\n", name, done ? "completed" : "waiting");
    else add(&t, "%s: %d %s job%s:\n", name, n, done ? "completed" : "waiting", n == 1 ? "" : "s");
    add(&d, "%s{\"printer\":%d,\"name\":", shown++ ? "," : "", p->number);
    jstr(&d, name);
    add(&d, ",\"jobs\":[");
    for (int j = 0; j < n; j++) {
      int32_t id = num_of(&a, TAG_JOB, j, "job-id", 0);
      const char *title = text_of(&a, TAG_JOB, j, "job-name");
      const char *by = text_of(&a, TAG_JOB, j, "job-originating-user-name");
      const char *created = text_of(&a, TAG_JOB, j, "date-time-at-creation");
      const char *finished = text_of(&a, TAG_JOB, j, "date-time-at-completed");
      int32_t state = num_of(&a, TAG_JOB, j, "job-state", 0);
      int32_t kb = num_of(&a, TAG_JOB, j, "job-k-octets", -1);
      int32_t pages = num_of(&a, TAG_JOB, j, "job-impressions-completed", -1);
      add(&t, "- #%d %s: %s", (int)id, title ? title : "(no name)", job_state(state));
      if (by) add(&t, ", by %s", by);
      if (created) add(&t, ", sent %.16s", created);
      if (pages > 0) add(&t, ", %d page%s printed", (int)pages, pages == 1 ? "" : "s");
      add(&t, "\n");
      add(&d, "%s{\"id\":%d,\"name\":", j ? "," : "", (int)id);
      jopt(&d, title);
      add(&d, ",\"state\":\"%s\",\"by\":", job_state(state));
      jopt(&d, by);
      add(&d, ",\"created\":");
      jopt(&d, created);
      add(&d, ",\"completed\":");
      jopt(&d, finished);
      add(&d, ",\"size_kb\":");
      if (kb >= 0) add(&d, "%d", (int)kb);
      else put(&d, "null", 4);
      add(&d, ",\"pages_printed\":");
      if (pages >= 0) add(&d, "%d", (int)pages);
      else put(&d, "null", 4);
      add(&d, "}");
    }
    add(&d, "]}");
  }
  add(&d, "]}");
  if (!shown && !t.len) return say("No printer fits. Without \"printer\", all printers of the settings are shown.");
  return answer(&t, &d);
}

/* ---- ABI ---- */

EXPORT("buffer") void *buffer(int32_t len) { return malloc((size_t)len + 1); }

/* The package reacts to no event of the app. */
EXPORT("event") int32_t event(char *input, int32_t len) {
  (void)input;
  (void)len;
  return 0;
}

EXPORT("action") int32_t action(char *input, int32_t len) {
  JValue *call = json_parse(input, (size_t)len);
  if (!call) return fail("The call is not JSON.");
  if (strcmp(json_str(call, "action", ""), "tool") != 0) return fail("Unknown action.");
  JValue *settings = json_get(call, "settings");
  take(json_str(settings, "address", NULL), 1);
  take(json_str(settings, "address_2", NULL), 2);
  take(json_str(settings, "address_3", NULL), 3);
  if (!printer_count) return say("The address of the printer is missing in the settings of the package.");
  const char *user = json_str(settings, "user", NULL);
  const char *password = json_str(settings, "password", NULL);
  if (user && *user) {
    Text both = {0};
    add(&both, "%s:%s", user, password ? password : "");
    char *b = base64(both.s);
    Text h = {0};
    add(&h, "Basic %s", b ? b : "");
    authorization = h.s;
  }

  const char *tool = json_str(call, "tool", "");
  const JValue *in = json_get(call, "input");
  if (!strcmp(tool, "status.get")) return status_get(in);
  if (!strcmp(tool, "supplies.list")) return supplies_list(in);
  if (!strcmp(tool, "jobs.list")) return jobs_list(in);
  return fail("Unknown tool.");
}
