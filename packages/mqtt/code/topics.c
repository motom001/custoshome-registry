/* Topics and filters by the rules of MQTT, and the lists of what this connection may reach. */
#include "mqtt.h"

const char *topic_problem(const char *topic, int filter) {
  if (!*topic) return "is empty";
  if (strlen(topic) > 65535) return "is too long";
  for (const unsigned char *p = (const unsigned char *)topic; *p; p++)
    if (*p < 32 || *p == 127) return "holds a control character";
  if (!filter) return strpbrk(topic, "+#") ? "holds a wildcard (+ or #); a message goes to one exact topic" : NULL;
  for (const char *p = topic; *p; p++) {
    if (*p != '+' && *p != '#') continue;
    if ((p > topic && p[-1] != '/') || (p[1] && p[1] != '/')) return "holds a wildcard that is not a whole level";
    if (*p == '#' && p[1]) return "holds a # that is not at the end";
  }
  return NULL;
}

/*
 * Whether the filter `rule` covers all that `wanted` stands for. A wildcard at the start never covers topics that
 * begin with $ ($SYS, but also $share/… and $delayed/…, with which a broker reaches another topic).
 */
static int covers(const char *rule, const char *wanted) {
  if (*wanted == '$' && *rule != '$') return 0;
  for (;;) {
    size_t r = strcspn(rule, "/"), w = strcspn(wanted, "/");
    if (r == 1 && *rule == '#') return 1;
    if (w == 1 && *wanted == '#') return 0;
    if (!(r == 1 && *rule == '+') && (r != w || memcmp(rule, wanted, r))) return 0;
    rule += r;
    wanted += w;
    if (!*wanted) return !*rule || !strcmp(rule, "/#"); /* a/# covers a, too */
    if (!*rule) return 0;
    rule++;
    wanted++;
  }
}

void entries(const char *list, void (*each)(const char *entry, void *context), void *context) {
  while (*list) {
    size_t line = strcspn(list, "\r\n"), from = 0, to = line;
    while (from < to && (list[from] == ' ' || list[from] == '\t')) from++;
    while (to > from && (list[to - 1] == ' ' || list[to - 1] == '\t')) to--;
    char *entry = to > from ? strndup(list + from, to - from) : NULL;
    if (entry) each(entry, context);
    free(entry);
    list += line;
    while (*list == '\r' || *list == '\n') list++;
  }
}

typedef struct {
  const char *wanted;
  int yes;
} question;

static void ask(const char *entry, void *context) {
  question *q = context;
  if (!topic_problem(entry, 1) && covers(entry, q->wanted)) q->yes = 1;
}

int allowed(const char *list, const char *wanted) {
  question q = {wanted, 0};
  entries(list, ask, &q);
  return q.yes;
}

typedef struct {
  kit_text *t;
  int count;
} listing;

static void add_entry(const char *entry, void *context) {
  listing *l = context;
  const char *problem = topic_problem(entry, 1);
  kit_addf(l->t, "%s%s", l->count++ ? ", " : "", entry);
  if (problem) kit_addf(l->t, " (not valid, allows nothing: %s)", problem);
}

void add_entries(kit_text *t, const char *list) {
  listing l = {t, 0};
  entries(list, add_entry, &l);
  if (!l.count) kit_add(t, "none");
}
