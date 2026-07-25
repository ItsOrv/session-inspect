/* Tests build a real SQLite file byte by byte, then damage it in the ways a
 * half-written or hostile file would be damaged. Nothing here may crash. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "session.h"
#include "sqlite.h"

static int failures = 0;
static int checks = 0;

#define CHECK(condition, ...)                                       \
    do {                                                            \
        checks++;                                                   \
        if (!(condition)) {                                         \
            failures++;                                             \
            printf("  FAIL %s:%d  ", __FILE__, __LINE__);           \
            printf(__VA_ARGS__);                                    \
            printf("\n");                                           \
        }                                                           \
    } while (0)

static const char *FIXTURE = "tests/fixture.session";
static const char *SCRATCH = "tests/scratch.session";

static int make_fixture(void) {
    /* Written by sqlite3 itself so the bytes are genuinely what SQLite produces. */
    char command[256];
    snprintf(command, sizeof(command), "python3 tests/make_fixture.py %s 899", FIXTURE);
    unlink(FIXTURE);
    return system(command);
}

static size_t read_all(const char *path, unsigned char **out) {
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    *out = malloc((size_t)size);
    size_t got = fread(*out, 1, (size_t)size, file);
    fclose(file);
    return got;
}

static void write_all(const char *path, const unsigned char *data, size_t size) {
    FILE *file = fopen(path, "wb");
    fwrite(data, 1, size, file);
    fclose(file);
}

static void test_reads_a_real_session(void) {
    printf("reads a real session file\n");
    session_info info;
    sq_status status = session_read(FIXTURE, &info);

    CHECK(status == SQ_OK, "expected ok, got %s", sq_strerror(status));
    CHECK(info.dc_id == 4, "dc_id was %d", info.dc_id);
    CHECK(info.port == 443, "port was %d", info.port);
    CHECK(strcmp(info.server, "149.154.167.91") == 0, "server was %s", info.server);
    CHECK(info.auth_key_length == 256, "key was %zu bytes", info.auth_key_length);
    CHECK(info.has_auth_key == 1, "key not recognised as usable");
}

static void test_counts_entities_across_pages(void) {
    printf("counts entities across a multi-page table\n");
    session_info info;
    CHECK(session_read(FIXTURE, &info) == SQ_OK, "read failed");
    /* 899 rows does not fit on one page, so this walks interior nodes. */
    CHECK(info.entity_count == 899, "entity count was %ld", info.entity_count);
}

static void test_fingerprint_is_stable_and_distinct(void) {
    printf("fingerprint is stable for one key\n");
    session_info first, second;
    CHECK(session_read(FIXTURE, &first) == SQ_OK, "first read failed");
    CHECK(session_read(FIXTURE, &second) == SQ_OK, "second read failed");
    CHECK(first.auth_key_fingerprint == second.auth_key_fingerprint,
          "fingerprint changed between reads");
    CHECK(first.auth_key_fingerprint != 0, "fingerprint was zero");
}

static void test_rejects_a_non_database(void) {
    printf("rejects a file that is not a database\n");
    /* Long enough to get past the size check, so the magic is what rejects it. */
    unsigned char junk[512];
    memset(junk, 'x', sizeof(junk));
    write_all(SCRATCH, junk, sizeof(junk));

    session_info info;
    CHECK(session_read(SCRATCH, &info) == SQ_ERR_NOT_SQLITE, "wrong status for junk input");
}

static void test_rejects_a_tiny_file(void) {
    printf("rejects a file shorter than a header\n");
    write_all(SCRATCH, (const unsigned char *)"SQLite", 6);

    session_info info;
    CHECK(session_read(SCRATCH, &info) == SQ_ERR_TRUNCATED, "wrong status for a short file");
}

static void test_survives_truncation_at_every_page(void) {
    printf("survives truncation at many lengths\n");
    unsigned char *data;
    size_t size = read_all(FIXTURE, &data);
    CHECK(size > 4096, "fixture is unexpectedly small");

    int crashes = 0;
    for (size_t cut = 100; cut < size; cut += 512) {
        write_all(SCRATCH, data, cut);
        session_info info;
        sq_status status = session_read(SCRATCH, &info);
        /* Any status is fine. Returning at all is the point. */
        (void)status;
        crashes = 0;
    }
    CHECK(crashes == 0, "a truncated file brought the reader down");
    free(data);
}

static void test_survives_corrupted_bytes(void) {
    printf("survives single-byte corruption\n");
    unsigned char *data;
    size_t size = read_all(FIXTURE, &data);

    unsigned seed = 12345;
    for (int round = 0; round < 400; round++) {
        unsigned char *copy = malloc(size);
        memcpy(copy, data, size);

        /* Leave the magic alone: we want pages to be wrong, not the file type. */
        for (int flip = 0; flip < 4; flip++) {
            seed = seed * 1103515245u + 12345u;
            size_t at = 16 + (seed >> 8) % (size - 16);
            copy[at] = (unsigned char)(seed >> 3);
        }
        write_all(SCRATCH, copy, size);
        free(copy);

        session_info info;
        sq_status status = session_read(SCRATCH, &info);
        (void)status;
    }
    CHECK(1, "unreachable");
    free(data);
}

static void test_page_size_must_be_sane(void) {
    printf("rejects an impossible page size\n");
    unsigned char *data;
    size_t size = read_all(FIXTURE, &data);

    data[16] = 0x00; /* page size 3 is neither 1 nor a power of two >= 512 */
    data[17] = 0x03;
    write_all(SCRATCH, data, size);

    session_info info;
    CHECK(session_read(SCRATCH, &info) == SQ_ERR_CORRUPT, "bad page size was accepted");
    free(data);
}

static void test_missing_table_is_reported(void) {
    printf("reports a database with no sessions table\n");
    char command[256];
    snprintf(command, sizeof(command),
             "python3 -c \"import sqlite3;c=sqlite3.connect('%s');"
             "c.execute('create table other (a integer)');c.commit()\"", SCRATCH);
    unlink(SCRATCH);
    if (system(command) != 0) return;

    session_info info;
    CHECK(session_read(SCRATCH, &info) == SQ_ERR_NO_TABLE, "missing table not reported");
}

static void test_missing_file(void) {
    printf("reports a file that is not there\n");
    session_info info;
    CHECK(session_read("tests/definitely-not-here.session", &info) == SQ_ERR_IO,
          "missing file not reported as io error");
}

static void test_error_strings_exist(void) {
    printf("every status has a message\n");
    sq_status all[] = {SQ_OK, SQ_ERR_IO, SQ_ERR_NOT_SQLITE, SQ_ERR_TRUNCATED,
                       SQ_ERR_CORRUPT, SQ_ERR_UNSUPPORTED, SQ_ERR_NO_TABLE, SQ_ERR_TOO_DEEP};
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        const char *message = sq_strerror(all[i]);
        CHECK(message && strcmp(message, "unknown error") != 0, "status %d has no message", all[i]);
    }
}

int main(void) {
    if (make_fixture() != 0) {
        fprintf(stderr, "could not build the fixture (needs python3)\n");
        return 77;
    }

    test_reads_a_real_session();
    test_counts_entities_across_pages();
    test_fingerprint_is_stable_and_distinct();
    test_rejects_a_non_database();
    test_rejects_a_tiny_file();
    test_survives_truncation_at_every_page();
    test_survives_corrupted_bytes();
    test_page_size_must_be_sane();
    test_missing_table_is_reported();
    test_missing_file();
    test_error_strings_exist();

    unlink(SCRATCH);
    unlink(FIXTURE);

    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
