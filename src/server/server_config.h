/**
 * server_config.h — MyVH-Server configuration (parsed from server.ini via inih)
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MYVH_MAX_FILTER_ENTRIES   64
#define MYVH_MAX_AUTH_TOKEN_LEN   128
#define MYVH_MAX_CERT_PATH_LEN    512

typedef struct {
    /* [network] */
    uint16_t port;           /* default: 3240 */
    int      backlog;        /* default: 16   */
    int      worker_threads; /* default: 0 (auto) */
    bool     ipv6_only;      /* default: false */

    /* [security] */
    bool     tls_enabled;
    char     tls_cert_path[MYVH_MAX_CERT_PATH_LEN];
    char     tls_key_path[MYVH_MAX_CERT_PATH_LEN];
    char     tls_ca_path[MYVH_MAX_CERT_PATH_LEN];
    char     auth_token[MYVH_MAX_AUTH_TOKEN_LEN];

    /* [devices] */
    /* VID/PID whitelist: 0x0000 means wildcard */
    struct {
        uint16_t vid;
        uint16_t pid;
    } whitelist[MYVH_MAX_FILTER_ENTRIES];
    int  whitelist_count;

    /* If true: only whitelist entries are shared; if false: all except blacklist */
    bool whitelist_mode;

    struct {
        uint16_t vid;
        uint16_t pid;
    } blacklist[MYVH_MAX_FILTER_ENTRIES];
    int  blacklist_count;

    /* [logging] */
    int  log_level;    /* 0=debug 1=info 2=warn 3=error */
    char log_file[MYVH_MAX_CERT_PATH_LEN];
} server_config_t;

/**
 * Load configuration from an INI file.
 * Missing keys get sensible defaults.
 *
 * @param path  Path to server.ini (NULL → use defaults only)
 * @param cfg   Output config struct
 * @return 0 on success, -1 on parse error
 */
int server_config_load(const char *path, server_config_t *cfg);

/**
 * Check if a device (VID/PID) is allowed by the current filter policy.
 * @return true if allowed
 */
bool server_config_device_allowed(const server_config_t *cfg,
                                  uint16_t vid, uint16_t pid);

#ifdef __cplusplus
}
#endif
