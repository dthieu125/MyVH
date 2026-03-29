/*
 * server_config.c — Parse server.ini using inih
 */
#include "server_config.h"
#include "../common/myvh_log.h"

/* inih is included as a git submodule under third_party/inih */
#include <ini.h>

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* ── Default values ───────────────────────────────────────────────────────── */
static void set_defaults(server_config_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->port            = 3240;
    cfg->backlog         = 16;
    cfg->worker_threads  = 0;  /* auto */
    cfg->ipv6_only       = false;
    cfg->tls_enabled     = false;
    cfg->whitelist_mode  = false;
    cfg->log_level       = 1;  /* INFO */
}

/* ── inih callback ────────────────────────────────────────────────────────── */
typedef struct { server_config_t *cfg; int error; } parse_ctx_t;

static int config_handler(void *user, const char *section,
                          const char *name, const char *value)
{
    server_config_t *c = ((parse_ctx_t *)user)->cfg;

#define MATCH(s, n) (strcmp(section, (s)) == 0 && strcmp(name, (n)) == 0)

    if      (MATCH("network", "port"))           c->port           = (uint16_t)atoi(value);
    else if (MATCH("network", "backlog"))        c->backlog        = atoi(value);
    else if (MATCH("network", "worker_threads")) c->worker_threads = atoi(value);
    else if (MATCH("network", "ipv6_only"))      c->ipv6_only      = atoi(value) != 0;

    else if (MATCH("security", "tls_enabled"))   c->tls_enabled    = atoi(value) != 0;
    else if (MATCH("security", "tls_cert"))      strncpy(c->tls_cert_path, value, sizeof(c->tls_cert_path)-1);
    else if (MATCH("security", "tls_key"))       strncpy(c->tls_key_path,  value, sizeof(c->tls_key_path)-1);
    else if (MATCH("security", "tls_ca"))        strncpy(c->tls_ca_path,   value, sizeof(c->tls_ca_path)-1);
    else if (MATCH("security", "auth_token"))    strncpy(c->auth_token,    value, sizeof(c->auth_token)-1);

    else if (MATCH("devices", "whitelist_mode")) c->whitelist_mode = atoi(value) != 0;
    else if (MATCH("devices", "allow")) {
        /* allow=VID:PID  (hex) */
        if (c->whitelist_count < MYVH_MAX_FILTER_ENTRIES) {
            uint16_t v = 0, p = 0;
            if (sscanf(value, "%hx:%hx", &v, &p) == 2) {
                c->whitelist[c->whitelist_count].vid = v;
                c->whitelist[c->whitelist_count].pid = p;
                c->whitelist_count++;
            }
        }
    }
    else if (MATCH("devices", "block")) {
        if (c->blacklist_count < MYVH_MAX_FILTER_ENTRIES) {
            uint16_t v = 0, p = 0;
            if (sscanf(value, "%hx:%hx", &v, &p) == 2) {
                c->blacklist[c->blacklist_count].vid = v;
                c->blacklist[c->blacklist_count].pid = p;
                c->blacklist_count++;
            }
        }
    }

    else if (MATCH("logging", "level"))          c->log_level = atoi(value);
    else if (MATCH("logging", "file"))           strncpy(c->log_file, value, sizeof(c->log_file)-1);

    return 1; /* 1 = success */
#undef MATCH
}

/* ── Public API ───────────────────────────────────────────────────────────── */

int server_config_load(const char *path, server_config_t *cfg)
{
    if (!cfg) return -1;
    set_defaults(cfg);
    if (!path) return 0;

    parse_ctx_t ctx = { .cfg = cfg, .error = 0 };
    int ret = ini_parse(path, config_handler, &ctx);
    if (ret < 0) {
        LOG_WARN("config", "Config file '%s' not found; using defaults", path);
        return 0;  /* not a fatal error */
    }
    if (ret > 0) {
        LOG_ERR("config", "Parse error at line %d of '%s'", ret, path);
        return -1;
    }
    LOG_INFO("config", "Loaded config from %s", path);
    return 0;
}

bool server_config_device_allowed(const server_config_t *cfg,
                                   uint16_t vid, uint16_t pid)
{
    if (!cfg) return true;

    /* Blacklist check always runs first */
    for (int i = 0; i < cfg->blacklist_count; i++) {
        uint16_t bv = cfg->blacklist[i].vid;
        uint16_t bp = cfg->blacklist[i].pid;
        if ((bv == 0 || bv == vid) && (bp == 0 || bp == pid)) {
            LOG_DBG("config", "Device %04X:%04X blocked by blacklist", vid, pid);
            return false;
        }
    }

    if (!cfg->whitelist_mode) return true;  /* allow-all mode */

    /* Whitelist mode: device must match an entry */
    for (int i = 0; i < cfg->whitelist_count; i++) {
        uint16_t wv = cfg->whitelist[i].vid;
        uint16_t wp = cfg->whitelist[i].pid;
        if ((wv == 0 || wv == vid) && (wp == 0 || wp == pid))
            return true;
    }
    LOG_DBG("config", "Device %04X:%04X not in whitelist", vid, pid);
    return false;
}
