/* Telethon .session specifics on top of the generic reader. */
#ifndef SESSION_H
#define SESSION_H

#include <stddef.h>
#include <stdint.h>

#include "sqlite.h"

typedef struct {
    int has_session;
    int dc_id;
    char server[64];
    int port;
    size_t auth_key_length;
    uint64_t auth_key_fingerprint;
    int has_auth_key;
    long entity_count; /* -1 when the table is missing or unreadable */
} session_info;

sq_status session_read(const char *path, session_info *info);
void session_print(const char *path, const session_info *info, int json);

#endif
