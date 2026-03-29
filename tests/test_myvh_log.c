/*
 * test_myvh_log.c — Unit tests for the MyVH logger
 *
 * Tests: log level filtering, output redirection, and log-level set/get cycle.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "../src/common/myvh_log.h"

/* ── Minimal test runner ──────────────────────────────────────────────────── */
static int g_total = 0;
static int g_failed = 0;

#define CHECK(expr) do { \
    ++g_total; \
    if (!(expr)) { \
        fprintf(stderr, "FAIL  %s:%d  %s\n", __FILE__, __LINE__, #expr); \
        ++g_failed; \
    } \
} while (0)

#define TEST(name) static void name(void)

/* ── Helpers ──────────────────────────────────────────────────────────────── */

/* Create a writable temp file; caller calls fclose() + DeleteFileA() + free() */
static FILE *open_tmp_file(char **out_path)
{
    char tmp_dir[MAX_PATH];
    char tmp_path[MAX_PATH];
    GetTempPathA(sizeof(tmp_dir), tmp_dir);
    GetTempFileNameA(tmp_dir, "mlog", 0, tmp_path);

    FILE *f = fopen(tmp_path, "w+");
    if (!f) return NULL;

    *out_path = (char *)malloc(MAX_PATH);
    if (!(*out_path)) { fclose(f); DeleteFileA(tmp_path); return NULL; }
    strncpy(*out_path, tmp_path, MAX_PATH - 1);
    return f;
}

/* Read file contents into a heap buffer. Caller must free(). */
static char *read_file_contents(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return NULL;

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);

    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }

    size_t read = fread(buf, 1, (size_t)sz, f);
    buf[read] = '\0';
    fclose(f);
    return buf;
}

/* ── Tests ────────────────────────────────────────────────────────────────── */

TEST(test_level_none_suppresses_all)
{
    char *path = NULL;
    FILE *f = open_tmp_file(&path);
    if (!f) { fprintf(stderr, "SKIP  open_tmp_file failed\n"); return; }

    myvh_log_set_level(LOG_LEVEL_NONE);
    myvh_log_set_file(f);

    LOG_ERR ("test", "this should be suppressed");
    LOG_WARN("test", "this too");
    LOG_INFO("test", "and this");
    LOG_DBG ("test", "and this");

    fflush(f);
    myvh_log_set_file(NULL);   /* restore stderr */
    myvh_log_set_level(LOG_LEVEL_INFO);
    fclose(f);

    char *contents = read_file_contents(path);
    CHECK(contents != NULL);
    if (contents) CHECK(strlen(contents) == 0);

    free(contents);
    DeleteFileA(path);
    free(path);
}

TEST(test_level_error_only)
{
    char *path = NULL;
    FILE *f = open_tmp_file(&path);
    if (!f) { fprintf(stderr, "SKIP  open_tmp_file failed\n"); return; }

    myvh_log_set_level(LOG_LEVEL_ERROR);
    myvh_log_set_file(f);

    LOG_DBG ("test", "debug message");
    LOG_INFO("test", "info message");
    LOG_WARN("test", "warn message");
    LOG_ERR ("test", "error message seen");  /* only this should appear */

    fflush(f);
    myvh_log_set_file(NULL);
    myvh_log_set_level(LOG_LEVEL_INFO);
    fclose(f);

    char *contents = read_file_contents(path);
    CHECK(contents != NULL);
    if (contents) {
        CHECK(strstr(contents, "debug")  == NULL);
        CHECK(strstr(contents, "info")   == NULL);
        CHECK(strstr(contents, "warn")   == NULL);
        CHECK(strstr(contents, "seen")   != NULL);
    }

    free(contents);
    DeleteFileA(path);
    free(path);
}

TEST(test_level_debug_shows_all)
{
    char *path = NULL;
    FILE *f = open_tmp_file(&path);
    if (!f) { fprintf(stderr, "SKIP  open_tmp_file failed\n"); return; }

    myvh_log_set_level(LOG_LEVEL_DEBUG);
    myvh_log_set_file(f);

    LOG_DBG ("test", "debug line");
    LOG_INFO("test", "info line");
    LOG_WARN("test", "warn line");
    LOG_ERR ("test", "error line");

    fflush(f);
    myvh_log_set_file(NULL);
    myvh_log_set_level(LOG_LEVEL_INFO);
    fclose(f);

    char *contents = read_file_contents(path);
    CHECK(contents != NULL);
    if (contents) {
        CHECK(strstr(contents, "debug line")  != NULL);
        CHECK(strstr(contents, "info line")   != NULL);
        CHECK(strstr(contents, "warn line")   != NULL);
        CHECK(strstr(contents, "error line")  != NULL);
    }

    free(contents);
    DeleteFileA(path);
    free(path);
}

TEST(test_component_tag_in_output)
{
    char *path = NULL;
    FILE *f = open_tmp_file(&path);
    if (!f) { fprintf(stderr, "SKIP  open_tmp_file failed\n"); return; }

    myvh_log_set_level(LOG_LEVEL_DEBUG);
    myvh_log_set_file(f);

    LOG_INFO("my_component", "hello");

    fflush(f);
    myvh_log_set_file(NULL);
    myvh_log_set_level(LOG_LEVEL_INFO);
    fclose(f);

    char *contents = read_file_contents(path);
    CHECK(contents != NULL);
    if (contents) {
        CHECK(strstr(contents, "my_component") != NULL);
        CHECK(strstr(contents, "hello")        != NULL);
    }

    free(contents);
    DeleteFileA(path);
    free(path);
}

TEST(test_level_warn_blocks_debug_info)
{
    char *path = NULL;
    FILE *f = open_tmp_file(&path);
    if (!f) { fprintf(stderr, "SKIP  open_tmp_file failed\n"); return; }

    myvh_log_set_level(LOG_LEVEL_WARN);
    myvh_log_set_file(f);

    LOG_DBG ("test", "hidden_debug");
    LOG_INFO("test", "hidden_info");
    LOG_WARN("test", "visible_warn");
    LOG_ERR ("test", "visible_err");

    fflush(f);
    myvh_log_set_file(NULL);
    myvh_log_set_level(LOG_LEVEL_INFO);
    fclose(f);

    char *contents = read_file_contents(path);
    CHECK(contents != NULL);
    if (contents) {
        CHECK(strstr(contents, "hidden_debug") == NULL);
        CHECK(strstr(contents, "hidden_info")  == NULL);
        CHECK(strstr(contents, "visible_warn") != NULL);
        CHECK(strstr(contents, "visible_err")  != NULL);
    }

    free(contents);
    DeleteFileA(path);
    free(path);
}

/* ── main ─────────────────────────────────────────────────────────────────── */
int main(void)
{
    test_level_none_suppresses_all();
    test_level_error_only();
    test_level_debug_shows_all();
    test_component_tag_in_output();
    test_level_warn_blocks_debug_info();

    printf("%s  (%d/%d passed)\n",
           (g_failed == 0) ? "PASS" : "FAIL",
           g_total - g_failed, g_total);

    return (g_failed == 0) ? 0 : 1;
}
