/**
 * myvh_log.h — Lightweight thread-safe logger for MyVH
 *
 * Usage:
 *   LOG_INFO("server", "Listening on port %d", port);
 *   LOG_ERR ("server", "bind() failed: %s", strerror(errno));
 *
 * Output (stderr by default):
 *   [2026-03-28 10:15:30.123] [INFO ] [server] Listening on port 3240
 */
#pragma once

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#ifdef _WIN32
#   include <windows.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LOG_LEVEL_DEBUG = 0,
    LOG_LEVEL_INFO  = 1,
    LOG_LEVEL_WARN  = 2,
    LOG_LEVEL_ERROR = 3,
    LOG_LEVEL_NONE  = 4
} myvh_log_level_t;

/**
 * Set the minimum log level (default: LOG_LEVEL_INFO).
 * Messages below this level are silently dropped.
 */
void myvh_log_set_level(myvh_log_level_t level);

/**
 * Redirect log output to a file (pass NULL to revert to stderr).
 * Does NOT take ownership of the FILE*.
 */
void myvh_log_set_file(FILE *fp);

/**
 * Core log function – prefer the macros below.
 */
void myvh_log_write(myvh_log_level_t level,
                    const char       *component,
                    const char       *fmt, ...);

/* ── Convenience macros ───────────────────────────────────────────────────── */
#define LOG_DBG(comp, fmt, ...) \
    myvh_log_write(LOG_LEVEL_DEBUG, (comp), (fmt), ##__VA_ARGS__)

#define LOG_INFO(comp, fmt, ...) \
    myvh_log_write(LOG_LEVEL_INFO,  (comp), (fmt), ##__VA_ARGS__)

#define LOG_WARN(comp, fmt, ...) \
    myvh_log_write(LOG_LEVEL_WARN,  (comp), (fmt), ##__VA_ARGS__)

#define LOG_ERR(comp, fmt, ...) \
    myvh_log_write(LOG_LEVEL_ERROR, (comp), (fmt), ##__VA_ARGS__)

#ifdef __cplusplus
}
#endif
