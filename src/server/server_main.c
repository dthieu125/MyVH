/*
 * server_main.c — MyVH-Server entry point
 *
 * Usage:
 *   MyVH-Server.exe [--config path\to\server.ini]
 *
 * The server:
 *  1. Loads configuration
 *  2. Enumerates USB devices accessible via WinUSB
 *  3. Starts the IOCP TCP listener
 *  4. Dispatches each client to usbip_session_handle()
 *  5. Waits for Ctrl-C or Windows SERVICE_STOP signal
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winsock2.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "server_config.h"
#include "device_enum.h"
#include "tcp_listener.h"
#include "usbip_session.h"
#include "../common/myvh_log.h"
#include "../common/myvh_socket.h"

/* ── Global state ──────────────────────────────────────────────────────────── */
static volatile int        g_stop        = 0;
static server_config_t     g_cfg         = {0};
static myvh_device_list_t  g_dev_list    = {0};
static tcp_listener_t     *g_listener    = NULL;
static CRITICAL_SECTION    g_dev_list_cs;

/* ── Client callback ──────────────────────────────────────────────────────── */
/* Called from a worker thread for each accepted connection */
static void on_client(SOCKET sock, const char *peer_addr, void *userdata)
{
    (void)userdata;

    /* Take a local copy-reference of the device list (protected by CS) */
    EnterCriticalSection(&g_dev_list_cs);
    myvh_device_list_t snap = g_dev_list;  /* shallow copy of pointer + count */
    LeaveCriticalSection(&g_dev_list_cs);

    usbip_session_handle(sock, peer_addr, &g_cfg, &snap);
}

/* ── Signal handler ──────────────────────────────────────────────────────── */
static void on_sigint(int sig)
{
    (void)sig;
    g_stop = 1;
    LOG_INFO("main", "Shutdown requested...");
}

/* ── main ─────────────────────────────────────────────────────────────────── */
int main(int argc, char *argv[])
{
    /* Parse arguments */
    const char *config_path = "server.ini";
    for (int i = 1; i < argc - 1; i++) {
        if (strcmp(argv[i], "--config") == 0)
            config_path = argv[i + 1];
    }

    /* Init socket subsystem */
    if (myvh_socket_init() != 0) return 1;

    /* Load config */
    if (server_config_load(config_path, &g_cfg) != 0) {
        fprintf(stderr, "Failed to load config.\n");
        return 1;
    }

    /* Apply log level */
    myvh_log_set_level((myvh_log_level_t)g_cfg.log_level);
    if (g_cfg.log_file[0]) {
        FILE *lf = fopen(g_cfg.log_file, "a");
        if (lf) myvh_log_set_file(lf);
    }

    LOG_INFO("main", "MyVH-Server v1.0.0 starting");

    /* Enumerate devices */
    InitializeCriticalSection(&g_dev_list_cs);
    if (myvh_device_list_enumerate(&g_dev_list) != 0) {
        LOG_WARN("main", "Device enumeration failed; no devices will be shared");
    }
    LOG_INFO("main", "Sharing %d device(s)", g_dev_list.count);
    for (int i = 0; i < g_dev_list.count; i++) {
        const myvh_usb_device_info_t *d = &g_dev_list.devices[i];
        if (server_config_device_allowed(&g_cfg, d->idVendor, d->idProduct)) {
            LOG_INFO("main", "  [%s] %04X:%04X  %s",
                     d->busid, d->idVendor, d->idProduct, d->friendly_name);
        }
    }

    /* Start listener */
    g_listener = tcp_listener_create(g_cfg.port, g_cfg.backlog,
                                     g_cfg.worker_threads,
                                     on_client, NULL);
    if (!g_listener) {
        LOG_ERR("main", "Failed to start TCP listener");
        myvh_device_list_free(&g_dev_list);
        myvh_socket_cleanup();
        return 1;
    }

    /* Add Windows Firewall exception (best-effort, requires admin) */
    char fw_cmd[256];
    snprintf(fw_cmd, sizeof(fw_cmd),
             "netsh advfirewall firewall add rule "
             "name=\"MyVH-Server\" dir=in protocol=TCP localport=%u action=allow >nul 2>&1",
             tcp_listener_port(g_listener));
    system(fw_cmd);

    /* Wait for Ctrl-C */
    signal(SIGINT,  on_sigint);
    signal(SIGTERM, on_sigint);
    LOG_INFO("main", "Press Ctrl-C to stop");

    while (!g_stop) Sleep(500);

    /* Cleanup */
    LOG_INFO("main", "Shutting down...");
    tcp_listener_destroy(g_listener);
    myvh_device_list_free(&g_dev_list);
    DeleteCriticalSection(&g_dev_list_cs);
    myvh_socket_cleanup();
    LOG_INFO("main", "Done");
    return 0;
}
