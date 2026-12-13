/*
 * A small XML reader for the package: parses a whole document into a tree of elements. Enough for the answers of
 * TR-064 (SOAP envelopes, the device description, the lists the FRITZ!Box serves as files); no namespaces beyond
 * dropping the prefix, no DTD, no writing. Memory is never freed: every call runs in a fresh module instance.
 */
#ifndef PACKAGE_XML_H
#define PACKAGE_XML_H

#include <stddef.h>

typedef struct XNode XNode;
struct XNode {
  char *name;   /* local name, without a prefix such as "s:" */
  char *attrs;  /* the attributes as written, entities not decoded */
  char *text;   /* the decoded text directly inside the element, "" if none */
  XNode *child; /* first child element */
  XNode *next;  /* next sibling */
};

/* Parses text of length len; NULL if it is not XML. The result is a node without name holding the root. */
XNode *xml_parse(const char *text, size_t len);
/* The first child element of that name, or NULL. */
XNode *xml_child(const XNode *node, const char *name);
/* The first element of that name below node (depth first), or NULL. */
XNode *xml_find(const XNode *node, const char *name);
/* The text of a child element, or fallback. */
const char *xml_text(const XNode *node, const char *name, const char *fallback);
/* Whether an attribute has that value (as in last="1"). */
int xml_attr_is(const XNode *node, const char *name, const char *value);
/* Writes s escaped for XML text into out (at most size bytes, always zero-terminated); 0 if it did not fit. */
int xml_escape(const char *s, char *out, size_t size);

#endif
