/* The compact form of a document's text (documents.text with "compact": true). */
#ifndef COMPACT_H
#define COMPACT_H

/* A new string: no empty lines, at most two spaces in a row, columns of amounts set apart with "|". Where the
 * columns of amounts cannot be told for sure, the lines stay aligned and lose only what is blank in all of them.
 * NULL without memory. */
char *compact_text(const char *text);

#endif
