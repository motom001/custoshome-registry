/* Topics and who listens to them. EMQX can only filter subscriptions by a pattern over their filters, not say which
 * filters a topic reaches, so the package compares them itself by the rules of MQTT. */
#include "emqx.h"

/* The filter without "$share/<group>/", "$queue/" or "$exclusive/". */
static const char *bare(const char *filter) {
  if (!strncmp(filter, "$share/", 7)) {
    const char *slash = strchr(filter + 7, '/');
    return slash ? slash + 1 : filter;
  }
  if (!strncmp(filter, "$queue/", 7)) return filter + 7;
  if (!strncmp(filter, "$exclusive/", 11)) return filter + 11;
  return filter;
}

int topic_fits(const char *filter, const char *topic) {
  const char *f = bare(filter), *t = topic;
  if (*t == '$' && (*f == '#' || *f == '+')) return 0; /* wildcards at the start leave out $SYS */
  for (;;) {
    size_t fl = strcspn(f, "/"), tl = strcspn(t, "/");
    if (fl == 1 && *f == '#') return 1;
    if (!(fl == 1 && *f == '+') && (fl != tl || memcmp(f, t, fl))) return 0;
    f += fl;
    t += tl;
    if (!*t) return !*f || !strcmp(f, "/#"); /* "a/#" also fits "a" */
    if (!*f) return 0;
    f++;
    t++;
  }
}

const char *topic_problem(const char *topic, int filter) {
  if (!*topic) return "Give a topic.";
  if (strlen(topic) > 4096) return "The topic is too long.";
  for (const char *p = topic; *p;) {
    size_t n = strcspn(p, "/");
    int wild = memchr(p, '+', n) || memchr(p, '#', n);
    if (wild && !filter) return "This needs one exact topic, without the wildcards + and #.";
    if (wild && (n != 1 || (*p == '#' && p[1])))
      return "In a filter, + stands for one whole level and # only at the very end.";
    p += n;
    if (*p) p++;
  }
  return NULL;
}

static int keep(const kit_json *e, void *context) {
  subscriptions *s = context;
  if (s->count == s->room) {
    int room = s->room ? s->room * 2 : 256;
    subscription *more = realloc(s->list, (size_t)room * sizeof *more);
    if (!more) return 0;
    s->list = more;
    s->room = room;
  }
  char *client = strdup(str(e, "clientid", "?")), *filter = strdup(str(e, "topic", ""));
  if (!client || !filter) return 0;
  s->list[s->count++] = (subscription){client, filter, (int)num(e, "qos", 0)};
  return 1;
}

int32_t load_subscriptions(subscriptions *s) {
  *s = (subscriptions){0};
  return pages("/subscriptions", keep, s);
}

/* A client counts once, however many of its filters fit; only its first is named. */
static int first_of_client(const subscriptions *s, int at, const char *topic) {
  for (int i = 0; i < at; i++)
    if (!strcmp(s->list[i].client, s->list[at].client) && topic_fits(s->list[i].filter, topic)) return 0;
  return 1;
}

int listeners(const subscriptions *s, const char *topic) {
  int n = 0;
  for (int i = 0; i < s->count; i++) n += topic_fits(s->list[i].filter, topic) && first_of_client(s, i, topic);
  return n;
}

void add_listeners(kit_text *t, const subscriptions *s, const char *topic) {
  int n = listeners(s, topic), shown = 0;
  if (!n) {
    kit_add(t, "Nobody listens to this topic right now.\n");
    return;
  }
  kit_addf(t, "%d %s to this topic: ", n, plural(n, "client listens", "clients listen"));
  for (int i = 0; i < s->count && shown < 20; i++) {
    if (!topic_fits(s->list[i].filter, topic) || !first_of_client(s, i, topic)) continue;
    kit_addf(t, "%s%s (%s)", shown++ ? ", " : "", s->list[i].client, s->list[i].filter);
  }
  kit_addf(t, "%s\n", n > shown ? ", …" : "");
}
