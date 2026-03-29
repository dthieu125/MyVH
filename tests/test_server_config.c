/*
 * test_server_config.c — Unit tests for server INI configuration parsing
 *
 * Tests: default values, value parsing, whitelist/blacklist device filtering.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

#include "../src/common/usbip_protocol.h"
#include "../src/server/server_config.h"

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

/*
 * Write a temporary INI file and return its path.
 * Caller must call DeleteFileA(path) and free(path) after use.
 */
static char *write_tmp_ini(const char *content)
{
    char tmp_dir[MAX_PATH];
    char tmp_path[MAX_PATH];
    GetTempPathA(sizeof(tmp_dir), tmp_dir);
    GetTempFileNameA(tmp_dir, "myvh", 0, tmp_path);

    FILE *f = fopen(tmp_path, "w");
    if (!f) return NULL;
    fputs(content, f);
    fclose(f);

    char *out = (char *)malloc(MAX_PATH);
    if (!out) { DeleteFileA(tmp_path); return NULL; }
    strncpy(out, tmp_path, MAX_PATH - 1);
    return out;
}

/* ── Tests ────────────────────────────────────────────────────────────────── */

TEST(test_defaults_when_null_path)
{
    server_config_t cfg;
    int ret = server_config_load(NULL, &cfg);

    CHECK(ret == 0);
    CHECK(cfg.port           == USBIP_DEFAULT_TCP_PORT);
    CHECK(cfg.backlog        >= 4);         /* at least some backlog */
    CHECK(cfg.tls_enabled    == false);
    CHECK(cfg.whitelist_count == 0);
    CHECK(cfg.blacklist_count == 0);
}

TEST(test_custom_port)
{
    const char ini[] =
        "[network]\n"
        "port = 4000\n";

    char *path = write_tmp_ini(ini);
    if (!path) { fprintf(stderr, "SKIP  write_tmp_ini failed\n"); return; }

    server_config_t cfg;
    int ret = server_config_load(path, &cfg);

    CHECK(ret == 0);
    CHECK(cfg.port == 4000);

    DeleteFileA(path);
    free(path);
}

TEST(test_custom_backlog_and_threads)
{
    const char ini[] =
        "[network]\n"
        "backlog = 32\n"
        "threads = 8\n";

    char *path = write_tmp_ini(ini);
    if (!path) { fprintf(stderr, "SKIP  write_tmp_ini failed\n"); return; }

    server_config_t cfg;
    int ret = server_config_load(path, &cfg);

    CHECK(ret == 0);
    CHECK(cfg.backlog        == 32);
    CHECK(cfg.worker_threads == 8);

    DeleteFileA(path);
    free(path);
}

TEST(test_log_level_parsing)
{
    const char ini_debug[] = "[logging]\nlevel = debug\n";
    const char ini_warn[]  = "[logging]\nlevel = warn\n";
    const char ini_error[] = "[logging]\nlevel = error\n";
    const char ini_info[]  = "[logging]\nlevel = info\n";

    server_config_t cfg;
    char *p;

    p = write_tmp_ini(ini_debug);
    if (p) {
        server_config_load(p, &cfg);
        CHECK(cfg.log_level == 0);   /* LOG_LEVEL_DEBUG */
        DeleteFileA(p); free(p);
    }

    p = write_tmp_ini(ini_info);
    if (p) {
        server_config_load(p, &cfg);
        CHECK(cfg.log_level == 1);   /* LOG_LEVEL_INFO */
        DeleteFileA(p); free(p);
    }

    p = write_tmp_ini(ini_warn);
    if (p) {
        server_config_load(p, &cfg);
        CHECK(cfg.log_level == 2);   /* LOG_LEVEL_WARN */
        DeleteFileA(p); free(p);
    }

    p = write_tmp_ini(ini_error);
    if (p) {
        server_config_load(p, &cfg);
        CHECK(cfg.log_level == 3);   /* LOG_LEVEL_ERROR */
        DeleteFileA(p); free(p);
    }
}

TEST(test_whitelist_allows_only_listed)
{
    const char ini[] =
        "[devices]\n"
        "whitelist = 05C6:9008, 0BDA:8153\n";

    char *path = write_tmp_ini(ini);
    if (!path) { fprintf(stderr, "SKIP  write_tmp_ini failed\n"); return; }

    server_config_t cfg;
    int ret = server_config_load(path, &cfg);
    CHECK(ret == 0);

    /* Listed devices must be allowed */
    CHECK(server_config_device_allowed(&cfg, 0x05C6, 0x9008) == true);
    CHECK(server_config_device_allowed(&cfg, 0x0BDA, 0x8153) == true);

    /* Unknown device must be denied (whitelist mode) */
    CHECK(server_config_device_allowed(&cfg, 0x1234, 0x5678) == false);

    DeleteFileA(path);
    free(path);
}

TEST(test_blacklist_blocks_listed)
{
    const char ini[] =
        "[devices]\n"
        "blacklist = 0951:1666\n";

    char *path = write_tmp_ini(ini);
    if (!path) { fprintf(stderr, "SKIP  write_tmp_ini failed\n"); return; }

    server_config_t cfg;
    int ret = server_config_load(path, &cfg);
    CHECK(ret == 0);

    /* Blacklisted device must be denied */
    CHECK(server_config_device_allowed(&cfg, 0x0951, 0x1666) == false);

    /* Other devices must be allowed */
    CHECK(server_config_device_allowed(&cfg, 0x05C6, 0x9008) == true);

    DeleteFileA(path);
    free(path);
}

TEST(test_empty_ini_file)
{
    const char ini[] = "\n";

    char *path = write_tmp_ini(ini);
    if (!path) { fprintf(stderr, "SKIP  write_tmp_ini failed\n"); return; }

    server_config_t cfg;
    int ret = server_config_load(path, &cfg);

    CHECK(ret == 0);
    /* Defaults must survive an empty file */
    CHECK(cfg.port == USBIP_DEFAULT_TCP_PORT);

    DeleteFileA(path);
    free(path);
}

TEST(test_all_devices_allowed_with_no_filter)
{
    server_config_t cfg;
    server_config_load(NULL, &cfg);

    /* No whitelist, no blacklist → all devices allowed */
    CHECK(server_config_device_allowed(&cfg, 0x05C6, 0x9008) == true);
    CHECK(server_config_device_allowed(&cfg, 0x0000, 0x0000) == true);
    CHECK(server_config_device_allowed(&cfg, 0xFFFF, 0xFFFF) == true);
}

/* ── main ─────────────────────────────────────────────────────────────────── */
int main(void)
{
    test_defaults_when_null_path();
    test_custom_port();
    test_custom_backlog_and_threads();
    test_log_level_parsing();
    test_whitelist_allows_only_listed();
    test_blacklist_blocks_listed();
    test_empty_ini_file();
    test_all_devices_allowed_with_no_filter();

    printf("%s  (%d/%d passed)\n",
           (g_failed == 0) ? "PASS" : "FAIL",
           g_total - g_failed, g_total);

    return (g_failed == 0) ? 0 : 1;
}
