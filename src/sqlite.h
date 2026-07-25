/* Minimal read-only SQLite reader: enough of the file format to walk a table
 * b-tree and pull rows out, without linking libsqlite3.
 *
 * Reading the file directly means this still works on a session database that
 * a running client holds a lock on, or one that was truncated mid-write. */
#ifndef SQLITE_H
#define SQLITE_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    SQ_OK = 0,
    SQ_ERR_IO,
    SQ_ERR_NOT_SQLITE,
    SQ_ERR_TRUNCATED,
    SQ_ERR_CORRUPT,
    SQ_ERR_UNSUPPORTED,
    SQ_ERR_NO_TABLE,
    SQ_ERR_TOO_DEEP
} sq_status;

const char *sq_strerror(sq_status status);

typedef struct {
    uint8_t *data;
    size_t size;
    uint32_t page_size;
    uint32_t page_count;
} sq_db;

/* Column value as stored. Text and blob point into the mapped file and stay
 * valid until sq_close. */
typedef enum { SQ_NULL, SQ_INT, SQ_FLOAT, SQ_TEXT, SQ_BLOB } sq_type;

typedef struct {
    sq_type type;
    int64_t integer;
    double real;
    const uint8_t *bytes;
    size_t length;
} sq_value;

#define SQ_MAX_COLUMNS 32

typedef struct {
    sq_value columns[SQ_MAX_COLUMNS];
    int column_count;
} sq_row;

/* Called for each row. Return non-zero to stop the walk early. */
typedef int (*sq_row_fn)(const sq_row *row, void *user_data);

sq_status sq_open(const char *path, sq_db *db);
void sq_close(sq_db *db);

/* Root page of a table by name, from the schema on page 1. */
sq_status sq_find_table(const sq_db *db, const char *name, uint32_t *root_page);

/* Walk every row of the table rooted at root_page. */
sq_status sq_walk_table(const sq_db *db, uint32_t root_page, sq_row_fn callback, void *user_data);

#endif
