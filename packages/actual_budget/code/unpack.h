/* Reading a budget file: the zip archive around it and the SQLite database in it. Foreign data: every access is checked. */
#ifndef UNPACK_H
#define UNPACK_H
#include <stddef.h>
#include <stdint.h>

/* The file `name` of a zip archive, also inside one folder; NULL when it is missing or broken. To be freed. */
uint8_t *zip_file(const uint8_t *zip, size_t len, const char *name, size_t *size);

typedef enum { CELL_NULL, CELL_NUMBER, CELL_TEXT } cell_kind;
typedef struct {
  cell_kind kind; /* a blob counts as text */
  double number;
  const char *text; /* not ended by a zero byte; valid only during the call */
  size_t len;
} db_cell;

#define DB_COLUMNS_MAX 64
/* 0 when this is no SQLite database with UTF-8 text. The data must stay as long as the database is read. */
int db_open(const uint8_t *data, size_t len);
/*
 * Reads all rows of a table; `at[i]` tells `row` which cell holds `columns[i]` (-1: the table has no such column or
 * the row is older than the column). Returns 1, 0 when there is no such table, or -1 when the database is broken.
 */
int db_rows(const char *table, const char *const *columns, int count,
            void (*row)(void *context, const db_cell *cells, const int *at), void *context);
#endif
