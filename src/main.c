/* session-inspect: report what a Telethon .session file contains, without
 * connecting to anything and without printing the key itself. */
#include <stdio.h>
#include <string.h>

#include "session.h"

static void usage(void) {
    fprintf(stderr,
            "usage: session-inspect [--json] FILE...\n"
            "\n"
            "  --json   one JSON object per file\n"
            "  --help   this message\n");
}

int main(int argc, char **argv) {
    int json = 0;
    int first = 1;

    for (; first < argc; first++) {
        if (strcmp(argv[first], "--json") == 0) {
            json = 1;
        } else if (strcmp(argv[first], "--help") == 0) {
            usage();
            return 0;
        } else if (argv[first][0] == '-' && argv[first][1] != '\0') {
            fprintf(stderr, "session-inspect: unknown option %s\n", argv[first]);
            usage();
            return 2;
        } else {
            break;
        }
    }

    if (first >= argc) {
        usage();
        return 2;
    }

    int failures = 0;
    for (int i = first; i < argc; i++) {
        session_info info;
        sq_status status = session_read(argv[i], &info);

        if (status != SQ_OK) {
            fprintf(stderr, "session-inspect: %s: %s\n", argv[i], sq_strerror(status));
            failures++;
            continue;
        }
        session_print(argv[i], &info, json);
    }
    return failures ? 1 : 0;
}
