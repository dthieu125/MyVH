/*
 * myvh_log.c — Logger implementation
 */
#include "myvh_log.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#   define WIN32_LEAN_AND_MEAN
#   include <windows.h>
    typedef CRITICAL_SECTION myvh_mutex_t;
    static void mutex_init(myvh_mutex_t *m) { InitializeCriticalSection(m); }
    static void mutex_lock(myvh_mutex_t *m) { EnterCriticalSection(m); }
    static void mutex_unlock(myvh_mutex_t *m) { LeaveCriticalSection(m); }
    static void mutex_destroy(myvh_mutex_t *m) { DeleteCriticalSection(m); }
#else
#   include <pthread.h>
    typedef pthread_mutex_t myvh_mutex_t;
    static void mutex_init(myvh_mutex_t *m) { pthread_mutex_init(m, NULL); }
    static void mutex_lock(myvh_mutex_t *m) { pthread_mutex_lock(m); }
    static void mutex_unlock(myvh_mutex_t *m) { pthread_mutex_unlock(m); }
    static void mutex_destroy(myvh_mutex_t *m) { pthread_mutex_destroy(m); }
#endif

/* ── Module-level state ───────────────────────────────────────────────────── */

static myvh_log_level_t  s_min_level = LOG_LEVEL_INFO;
static FILE             *s_fp        = NULL;  /* NULL → use stderr */
static myvh_mutex_t      s_mutex;
static int               s_mutex_init = 0;

static const char *s_level_names[] = {
    "DEBUG", "INFO ", "WARN ", "ERROR"
};

/* ANSI color for stdout/stderr terminals (disabled on Windows unless VT is on) */
#ifdef _WIN32
static const char *s_level_colors[] = { "", "", "", "" };
static const char *s_reset_color    = "";
#else
static const char *s_level_colors[] = {
    "\033[0;37m",  /* DEBUG – grey  */
    "\033[0;32m",  /* INFO  – green */
    "\033[0;33m",  /* WARN  – yellow */
    "\033[0;31m"   /* ERROR – red   */
};
static const char *s_reset_color = "\033[0m";
#endif

/* ── Internal helpers ─────────────────────────────────────────────────────── */

static void ensure_mutex(void)
{
    if (!s_mutex_init) {
        mutex_init(&s_mutex);
        s_mutex_init = 1;
    }
}

static void get_timestamp(char *buf, size_t buflen)
{
#ifdef _WIN32
    SYSTEMTIME st;
    GetLocalTime(&st);
    snprintf(buf, buflen, "%04d-%02d-%02d %02d:%02d:%02d.%03d",
             st.wYear, st.wMonth, st.wDay,
             st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
#else
    struct timespec ts;
    struct tm       tm_info;
    clock_gettime(CLOCK_REALTIME, &ts);
    localtime_r(&ts.tv_sec, &tm_info);
    strftime(buf, buflen - 4, "%Y-%m-%d %H:%M:%S", &tm_info);
    /* append milliseconds */
    size_t len = strlen(buf);
    snprintf(buf + len, buflen - len, ".%03ld", ts.tv_nsec / 1000000L);
#endif
}

/* ── Public API ───────────────────────────────────────────────────────────── */

void myvh_log_set_level(myvh_log_level_t level)
{
    s_min_level = level;
}

void myvh_log_set_file(FILE *fp)
{
    s_fp = fp;
}

void myvh_log_write(myvh_log_level_t level,
                    const char       *component,
                    const char       *fmt, ...)
{
    if (level < s_min_level || level >= LOG_LEVEL_NONE)
        return;

    char ts[32];
    get_timestamp(ts, sizeof(ts));

    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    FILE *out = s_fp ? s_fp : stderr;

    ensure_mutex();
    mutex_lock(&s_mutex);

    fprintf(out, "%s[%s] [%s] [%s] %s%s\n",
            s_level_colors[level],
            ts,
            s_level_names[level],
            component ? component : "myvh",
            msg,
            s_reset_color);
    fflush(out);

    mutex_unlock(&s_mutex);
}
