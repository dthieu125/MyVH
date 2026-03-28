/*
 * myvh_socket.c — Cross-platform socket helpers implementation
 */
#include "myvh_socket.h"
#include "myvh_log.h"

#include <string.h>
#include <stdio.h>

#ifdef _WIN32
#   include <mstcpip.h>   /* tcp_keepalive struct */
#else
#   include <netinet/tcp.h>
#endif

/* ── Subsystem init / cleanup ─────────────────────────────────────────────── */

int myvh_socket_init(void)
{
#ifdef _WIN32
    WSADATA wsa;
    int ret = WSAStartup(MAKEWORD(2, 2), &wsa);
    if (ret != 0) {
        LOG_ERR("socket", "WSAStartup failed: %d", ret);
        return -1;
    }
#endif
    return 0;
}

void myvh_socket_cleanup(void)
{
#ifdef _WIN32
    WSACleanup();
#endif
}

/* ── Reliable recv / send ─────────────────────────────────────────────────── */

int myvh_recv_all(myvh_socket_t sock, void *buf, size_t len)
{
    uint8_t *ptr  = (uint8_t *)buf;
    size_t   left = len;

    while (left > 0) {
        int n = recv(sock, (char *)ptr, (int)left, 0);
        if (n <= 0) {
            if (n == 0) {
                LOG_DBG("socket", "Connection closed by peer");
            } else {
                char err[128];
                myvh_last_error_str(err, sizeof(err));
                LOG_ERR("socket", "recv() failed: %s", err);
            }
            return -1;
        }
        ptr  += n;
        left -= (size_t)n;
    }
    return 0;
}

int myvh_send_all(myvh_socket_t sock, const void *buf, size_t len)
{
    const uint8_t *ptr  = (const uint8_t *)buf;
    size_t         left = len;

    while (left > 0) {
        int n = send(sock, (const char *)ptr, (int)left, 0);
        if (n <= 0) {
            char err[128];
            myvh_last_error_str(err, sizeof(err));
            LOG_ERR("socket", "send() failed: %s", err);
            return -1;
        }
        ptr  += n;
        left -= (size_t)n;
    }
    return 0;
}

/* ── Socket options ───────────────────────────────────────────────────────── */

int myvh_set_tcp_nodelay(myvh_socket_t sock)
{
    int flag = 1;
    if (setsockopt(sock, IPPROTO_TCP, TCP_NODELAY,
                   (const char *)&flag, sizeof(flag)) != 0) {
        char err[128];
        myvh_last_error_str(err, sizeof(err));
        LOG_WARN("socket", "TCP_NODELAY failed: %s", err);
        return -1;
    }
    return 0;
}

int myvh_set_keepalive(myvh_socket_t sock,
                       int idle_sec, int interval, int count)
{
#ifdef _WIN32
    /* Windows uses SIO_KEEPALIVE_VALS for controlling intervals */
    struct tcp_keepalive ka = {0};
    ka.onoff             = 1;
    ka.keepalivetime     = (ULONG)(idle_sec  * 1000);
    ka.keepaliveinterval = (ULONG)(interval  * 1000);
    DWORD bytes_returned = 0;

    if (WSAIoctl(sock, SIO_KEEPALIVE_VALS,
                 &ka, sizeof(ka),
                 NULL, 0, &bytes_returned,
                 NULL, NULL) != 0) {
        char err[128];
        myvh_last_error_str(err, sizeof(err));
        LOG_WARN("socket", "SIO_KEEPALIVE_VALS failed: %s", err);
        return -1;
    }
    (void)count; /* Windows doesn't expose probe count via public API */
#else
    int opt = 1;
    setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, &opt, sizeof(opt));
    setsockopt(sock, IPPROTO_TCP, TCP_KEEPIDLE,  &idle_sec, sizeof(idle_sec));
    setsockopt(sock, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof(interval));
    setsockopt(sock, IPPROTO_TCP, TCP_KEEPCNT,   &count,    sizeof(count));
#endif
    return 0;
}

/* ── Close ────────────────────────────────────────────────────────────────── */

void myvh_socket_close(myvh_socket_t *sock)
{
    if (!sock || *sock == MYVH_INVALID_SOCKET)
        return;
#ifdef _WIN32
    closesocket(*sock);
#else
    close(*sock);
#endif
    *sock = MYVH_INVALID_SOCKET;
}

/* ── Error string ─────────────────────────────────────────────────────────── */

void myvh_last_error_str(char *buf, size_t buflen)
{
#ifdef _WIN32
    DWORD code = WSAGetLastError();
    FormatMessageA(
        FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        NULL, code,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        buf, (DWORD)buflen, NULL);
    /* strip trailing newline that FormatMessage sometimes adds */
    size_t len = strlen(buf);
    while (len > 0 && (buf[len-1] == '\r' || buf[len-1] == '\n'))
        buf[--len] = '\0';
#else
    snprintf(buf, buflen, "%s", strerror(errno));
#endif
}
