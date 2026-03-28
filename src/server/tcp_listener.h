/**
 * tcp_listener.h — IOCP-based asynchronous TCP server for MyVH-Server
 *
 * Architecture:
 *  - One listening thread accepts connections.
 *  - An IOCP (I/O Completion Port) dispatch loop drives all I/O
 *    across a thread pool (size = CPU count by default).
 *  - Each accepted connection gets a session context that is passed
 *    to a caller-supplied dispatch callback.
 *
 * Callback contract:
 *   void on_client(SOCKET sock, const char *peer_addr, void *userdata);
 *   The callback runs in a thread-pool thread.  The socket is handed
 *   over completely – the callback must close it when done.
 */
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*tcp_client_fn)(SOCKET sock,
                              const char *peer_addr,
                              void       *userdata);

typedef struct tcp_listener tcp_listener_t;

/**
 * Create and start a TCP listener.
 *
 * @param port        TCP port to bind (e.g. USBIP_DEFAULT_TCP_PORT = 3240)
 * @param backlog     listen() backlog (0 → SOMAXCONN)
 * @param thread_cnt  IOCP worker threads  (0 → CPU count)
 * @param on_client   callback fired for every accepted connection
 * @param userdata    opaque pointer forwarded to on_client
 * @return handle on success, NULL on failure
 */
tcp_listener_t *tcp_listener_create(uint16_t    port,
                                    int         backlog,
                                    int         thread_cnt,
                                    tcp_client_fn on_client,
                                    void        *userdata);

/** Stop accepting and wait for all worker threads to exit. */
void tcp_listener_destroy(tcp_listener_t *l);

/** Return the actual bound port (useful when port=0 was requested). */
uint16_t tcp_listener_port(const tcp_listener_t *l);

#ifdef __cplusplus
}
#endif
