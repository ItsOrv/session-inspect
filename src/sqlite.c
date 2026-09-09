#include "sqlite.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define SQLITE_MAGIC "SQLite format 3"
#define HEADER_SIZE 100
#define MAX_DEPTH 32

const char *sq_strerror(sq_status status) {
    switch (status) {
        case SQ_OK: return "ok";
        case SQ_ERR_IO: return "cannot read file";
        case SQ_ERR_NOT_SQLITE: return "not a SQLite database";
        case SQ_ERR_TRUNCATED: return "file is shorter than its header claims";
        case SQ_ERR_CORRUPT: return "malformed page or record";
        case SQ_ERR_UNSUPPORTED: return "unsupported database feature";
        case SQ_ERR_NO_TABLE: return "table not found";
        case SQ_ERR_TOO_DEEP: return "b-tree nested deeper than expected";
    }
    return "unknown error";
}

static uint16_t read_u16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

static uint32_t read_u32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

/* SQLite varint: up to nine bytes, seven bits each except the last.
 * Returns bytes consumed, or 0 if the buffer ends first. */
static int read_varint(const uint8_t *p, const uint8_t *end, uint64_t *out) {
    uint64_t value = 0;
    for (int i = 0; i < 8; i++) {
        if (p + i >= end) return 0;
        value = (value << 7) | (p[i] & 0x7f);
        if (!(p[i] & 0x80)) {
            *out = value;
            return i + 1;
        }
    }
    if (p + 8 >= end) return 0;
    *out = (value << 8) | p[8];
    return 9;
}

sq_status sq_open(const char *path, sq_db *db) {
    memset(db, 0, sizeof(*db));

    int fd = open(path, O_RDONLY);
    if (fd < 0) return SQ_ERR_IO;

    struct stat info;
    if (fstat(fd, &info) != 0 || info.st_size < HEADER_SIZE) {
        close(fd);
        return info.st_size < HEADER_SIZE ? SQ_ERR_TRUNCATED : SQ_ERR_IO;
    }

    void *mapped = mmap(NULL, (size_t)info.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (mapped == MAP_FAILED) return SQ_ERR_IO;

    db->data = mapped;
    db->size = (size_t)info.st_size;

    if (memcmp(db->data, SQLITE_MAGIC, sizeof(SQLITE_MAGIC)) != 0) {
        sq_close(db);
        return SQ_ERR_NOT_SQLITE;
    }

    uint32_t page_size = read_u16(db->data + 16);
    /* 1 is the documented encoding of a 65536-byte page. */
    if (page_size == 1) page_size = 65536;
    if (page_size < 512 || (page_size & (page_size - 1)) != 0) {
        sq_close(db);
        return SQ_ERR_CORRUPT;
    }

    db->page_size = page_size;
    db->page_count = (uint32_t)(db->size / page_size);
    if (db->page_count == 0) {
        sq_close(db);
        return SQ_ERR_TRUNCATED;
    }
    return SQ_OK;
}

void sq_close(sq_db *db) {
    if (db->data) munmap(db->data, db->size);
    memset(db, 0, sizeof(*db));
}

/* Pages are one-based. Page 1 carries the 100-byte file header. */
static const uint8_t *page_at(const sq_db *db, uint32_t page, size_t *usable) {
    if (page == 0 || page > db->page_count) return NULL;
    const uint8_t *base = db->data + (size_t)(page - 1) * db->page_size;
    *usable = db->page_size;
    return base;
}

static sq_status parse_record(const uint8_t *payload, size_t length, int64_t rowid, sq_row *row) {
    const uint8_t *end = payload + length;
    uint64_t header_size = 0;

    int used = read_varint(payload, end, &header_size);
    if (used == 0 || header_size > length) return SQ_ERR_CORRUPT;

    const uint8_t *type_cursor = payload + used;
    const uint8_t *header_end = payload + header_size;
    const uint8_t *body = header_end;
    if (header_end > end) return SQ_ERR_CORRUPT;

    row->column_count = 0;

    while (type_cursor < header_end && row->column_count < SQ_MAX_COLUMNS) {
        uint64_t serial = 0;
        int consumed = read_varint(type_cursor, header_end, &serial);
        if (consumed == 0) return SQ_ERR_CORRUPT;
        type_cursor += consumed;

        sq_value *value = &row->columns[row->column_count++];
        memset(value, 0, sizeof(*value));

        size_t width;
        switch (serial) {
            case 0: value->type = SQ_NULL; width = 0; break;
            case 1: case 2: case 3: case 4: case 5: case 6:
                value->type = SQ_INT;
                width = (serial <= 4) ? (size_t)serial : (serial == 5 ? 6 : 8);
                break;
            case 7: value->type = SQ_FLOAT; width = 8; break;
            case 8: value->type = SQ_INT; value->integer = 0; width = 0; break;
            case 9: value->type = SQ_INT; value->integer = 1; width = 0; break;
            case 10: case 11: return SQ_ERR_CORRUPT; /* reserved */
            default:
                value->type = (serial % 2 == 0) ? SQ_BLOB : SQ_TEXT;
                width = (size_t)((serial - (serial % 2 == 0 ? 12 : 13)) / 2);
                break;
        }

        if (body + width > end) return SQ_ERR_CORRUPT;

        if (value->type == SQ_INT && width > 0) {
            int64_t number = (body[0] & 0x80) ? -1 : 0; /* sign-extend */
            for (size_t i = 0; i < width; i++) number = (number << 8) | body[i];
            value->integer = number;
        } else if (value->type == SQ_FLOAT) {
            uint64_t bits = 0;
            for (size_t i = 0; i < 8; i++) bits = (bits << 8) | body[i];
            memcpy(&value->real, &bits, sizeof(double));
        } else if (value->type == SQ_TEXT || value->type == SQ_BLOB) {
            value->bytes = body;
            value->length = width;
        }
        body += width;
    }

    /* An INTEGER PRIMARY KEY column is stored as NULL and aliases the rowid. */
    if (row->column_count > 0 && row->columns[0].type == SQ_NULL) {
        row->columns[0].type = SQ_INT;
        row->columns[0].integer = rowid;
    }
    return SQ_OK;
}

static sq_status walk_page(const sq_db *db, uint32_t page, int depth,
                           sq_row_fn callback, void *user_data, int *stop) {
    if (depth > MAX_DEPTH) return SQ_ERR_TOO_DEEP;
    if (*stop) return SQ_OK;

    size_t usable;
    const uint8_t *base = page_at(db, page, &usable);
    if (!base) return SQ_ERR_CORRUPT;

    /* Page 1 keeps its b-tree header after the 100-byte file header. */
    size_t offset = (page == 1) ? HEADER_SIZE : 0;
    const uint8_t *header = base + offset;
    if (offset + 8 > usable) return SQ_ERR_CORRUPT;

    uint8_t page_type = header[0];
    uint16_t cell_count = read_u16(header + 3);

    size_t header_len = (page_type == 0x02 || page_type == 0x05) ? 12 : 8;
    if (offset + header_len + (size_t)cell_count * 2 > usable) return SQ_ERR_CORRUPT;

    const uint8_t *pointers = header + header_len;

    if (page_type == 0x05) { /* interior table page */
        for (uint16_t i = 0; i < cell_count && !*stop; i++) {
            size_t cell_offset = read_u16(pointers + i * 2);
            if (cell_offset + 4 > usable) return SQ_ERR_CORRUPT;
            uint32_t child = read_u32(base + cell_offset);
            sq_status status = walk_page(db, child, depth + 1, callback, user_data, stop);
            if (status != SQ_OK) return status;
        }
        uint32_t rightmost = read_u32(header + 8);
        if (rightmost && !*stop) {
            return walk_page(db, rightmost, depth + 1, callback, user_data, stop);
        }
        return SQ_OK;
    }

    if (page_type != 0x0d) return SQ_ERR_UNSUPPORTED; /* leaf table page */

    for (uint16_t i = 0; i < cell_count && !*stop; i++) {
        size_t cell_offset = read_u16(pointers + i * 2);
        if (cell_offset >= usable) return SQ_ERR_CORRUPT;

        const uint8_t *cell = base + cell_offset;
        const uint8_t *cell_end = base + usable;

        uint64_t payload_size = 0, rowid = 0;
        int used = read_varint(cell, cell_end, &payload_size);
        if (used == 0) return SQ_ERR_CORRUPT;
        cell += used;

        used = read_varint(cell, cell_end, &rowid);
        if (used == 0) return SQ_ERR_CORRUPT;
        cell += used;

        /* Payloads longer than the page spill onto overflow pages. Sessions and
         * entities rows are small, so refuse rather than reassemble wrongly. */
        if (cell + payload_size > cell_end) return SQ_ERR_UNSUPPORTED;

        sq_row row;
        sq_status status = parse_record(cell, (size_t)payload_size, (int64_t)rowid, &row);
        if (status != SQ_OK) return status;

        if (callback(&row, user_data)) *stop = 1;
    }
    return SQ_OK;
}

sq_status sq_walk_table(const sq_db *db, uint32_t root_page, sq_row_fn callback, void *user_data) {
    int stop = 0;
    return walk_page(db, root_page, 0, callback, user_data, &stop);
}

typedef struct {
    const char *wanted;
    uint32_t root_page;
    int found;
} schema_search;

static int schema_callback(const sq_row *row, void *user_data) {
    schema_search *search = user_data;
    /* sqlite_schema: type, name, tbl_name, rootpage, sql */
    if (row->column_count < 4) return 0;
    if (row->columns[0].type != SQ_TEXT || row->columns[1].type != SQ_TEXT) return 0;

    const sq_value *type = &row->columns[0];
    const sq_value *name = &row->columns[1];

    if (type->length != 5 || memcmp(type->bytes, "table", 5) != 0) return 0;

    size_t wanted_len = strlen(search->wanted);
    if (name->length != wanted_len || memcmp(name->bytes, search->wanted, wanted_len) != 0) return 0;
    if (row->columns[3].type != SQ_INT) return 0;

    search->root_page = (uint32_t)row->columns[3].integer;
    search->found = 1;
    return 1;
}

sq_status sq_find_table(const sq_db *db, const char *name, uint32_t *root_page) {
    schema_search search = {.wanted = name, .root_page = 0, .found = 0};
    sq_status status = sq_walk_table(db, 1, schema_callback, &search);
    if (status != SQ_OK) return status;
    if (!search.found) return SQ_ERR_NO_TABLE;
    *root_page = search.root_page;
    return SQ_OK;
}
