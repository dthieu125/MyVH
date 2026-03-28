/**
 * myvh_socket.h — Cross-platform socket helpers (Winsock2 / POSIX)
 *
 * Provides:
 *  - myvh_socket_init  / myvh_socket_cleanup  (Winsock startup/teardown)
 *  - myvh_socket_t typedef
 *  - myvh_recv_all / myvh_send_all  (guaranteed full read/write)
 *  - myvh_set_tcp_nodelay
 *  - myvh_set_keepalive
 *  - myvh_socket_close
 *  - myvh_last_error_str
 */
#pragma once

#ifdef _WIN32
#   define WIN32_LEAN_AND_MEAN
#   include <winsock2.h>
#   include <ws2tcpip.h>
#   pragma comment(lib, "Ws2_32.lib")
    typedef SOCKET myvh_socket_t;
#   define MYVH_INVALID_SOCKET INVALID_SOCKET
#   define MYVH_SOCKET_ERROR   SOCKET_ERROR
#else
#   include <sys/socket.h>
#   include <netinet/in.h>
#   include <netinet/tcp.h>
#   include <arpa/inet.h>
#   include <unistd.h>
#   include <errno.h>
    typedef int myvh_socket_t;
#   define MYVH_INVALID_SOCKET (-1)
#   define MYVH_SOCKET_ERROR   (-1)
#endif

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Initialize socket subsystem (required once at application start on Windows).
 * Returns 0 on success, negative on error.
 */
int  myvh_socket_init(void);

/** Cleanup socket subsystem (call at application exit). */
void myvh_socket_cleanup(void);

/**
 * Receive exactly 'len' bytes into 'buf'.
 * Returns 0 on success, -1 on error or connection closed.
 */
int myvh_recv_all(myvh_socket_t sock, void *buf, size_t len);

/**
 * Send exactly 'len' bytes from 'buf'.
 * Returns 0 on success, -1 on error.
 */
int myvh_send_all(myvh_socket_t sock, const void *buf, size_t len);

/** Disable Nagle's algorithm for lower latency. */
int myvh_set_tcp_nodelay(myvh_socket_t sock);

/**
 * Enable TCP keep-alive probes.
 * idle_sec  – seconds before first probe
 * interval  – seconds between subsequent probes
 * count     – number of probes before dropping connection
 */
int myvh_set_keepalive(myvh_socket_t sock, int idle_sec, int interval, int count);

/** Close and invalidate a socket. */
void myvh_socket_close(myvh_socket_t *sock);

/**
 * Return a human-readable string for the last socket error.
 * The buffer is caller-supplied (at least 128 bytes).
 */
void myvh_last_error_str(char *buf, size_t buflen);

#ifdef __cplusplus
}
#endif
