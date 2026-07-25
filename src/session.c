#include "session.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define AUTH_KEY_BYTES 256

/* FNV-1a. Not a cryptographic hash and not meant to be: it exists so two
 * session files carrying the same auth key show the same short string, which
 * is how you find duplicates across a directory without printing the key. */
static uint64_t fingerprint(const uint8_t *data, size_t length) {
    uint64_t hash = 1469598103934665603ULL;
    for (size_t i = 0; i < length; i++) {
        hash ^= data[i];
        hash *= 1099511628211ULL;
    }
    return hash;
}

static int session_callback(const sq_row *row, void *user_data) {
    session_info *info = user_data;
    /* sessions: dc_id, server_address, port, auth_key, [takeout_id] */
    if (row->column_count < 4) return 0;

    if (row->columns[0].type == SQ_INT) info->dc_id = (int)row->columns[0].integer;

    if (row->columns[1].type == SQ_TEXT) {
        size_t length = row->columns[1].length;
        if (length >= sizeof(info->server)) length = sizeof(info->server) - 1;
        memcpy(info->server, row->columns[1].bytes, length);
        info->server[length] = '\0';
    }

    if (row->columns[2].type == SQ_INT) info->port = (int)row->columns[2].integer;

    if (row->columns[3].type == SQ_BLOB) {
        info->auth_key_length = row->columns[3].length;
        info->auth_key_fingerprint = fingerprint(row->columns[3].bytes, row->columns[3].length);
        info->has_auth_key = row->columns[3].length == AUTH_KEY_BYTES;
    }

    info->has_session = 1;
    return 1; /* Telethon keeps one row here. */
}

static int count_callback(const sq_row *row, void *user_data) {
    (void)row;
    (*(long *)user_data)++;
    return 0;
}

sq_status session_read(const char *path, session_info *info) {
    memset(info, 0, sizeof(*info));
    info->dc_id = -1;
    info->port = -1;

    sq_db db;
    sq_status status = sq_open(path, &db);
    if (status != SQ_OK) return status;

    uint32_t root;
    status = sq_find_table(&db, "sessions", &root);
    if (status != SQ_OK) {
        sq_close(&db);
        return status;
    }

    status = sq_walk_table(&db, root, session_callback, info);
    if (status != SQ_OK) {
        sq_close(&db);
        return status;
    }

    /* Entities are a cache of every chat the account has seen. A high count on
     * a leaked file is what turns "a dead key" into "a map of the account". */
    if (sq_find_table(&db, "entities", &root) == SQ_OK) {
        info->entity_count = 0;
        if (sq_walk_table(&db, root, count_callback, &info->entity_count) != SQ_OK) {
            info->entity_count = -1;
        }
    } else {
        info->entity_count = -1;
    }

    sq_close(&db);
    return SQ_OK;
}

void session_print(const char *path, const session_info *info, int json) {
    if (json) {
        printf("{\"file\":\"%s\",\"dc_id\":%d,\"server\":\"%s\",\"port\":%d,"
               "\"auth_key_bytes\":%zu,\"auth_key_fingerprint\":\"%016" PRIx64 "\","
               "\"usable\":%s,\"entities\":%ld}\n",
               path, info->dc_id, info->server, info->port,
               info->auth_key_length, info->auth_key_fingerprint,
               info->has_auth_key ? "true" : "false", info->entity_count);
        return;
    }

    printf("%s\n", path);
    printf("  dc            %d (%s:%d)\n", info->dc_id, info->server, info->port);
    printf("  auth key      %zu bytes, fingerprint %016" PRIx64 "%s\n",
           info->auth_key_length, info->auth_key_fingerprint,
           info->has_auth_key ? "" : "  [not a full 256-byte key]");
    if (info->entity_count >= 0) {
        printf("  entities      %ld cached\n", info->entity_count);
    } else {
        printf("  entities      unreadable\n");
    }
}
