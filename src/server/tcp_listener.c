/*
 * tcp_listener.c — IOCP-based TCP accept loop (Windows)
 *
 * Design notes:
 *  - Uses AcceptEx for overlapped accepts to integrate with IOCP.
 *  - Thread pool picks up accepted connections via GetQueuedCompletionStatus.
 *  - A dedicated accept thread continuously posts AcceptEx calls so the
 *    queue never drains.
 *  - Graceful stop: PostQueuedCompletionStatus(EXIT_KEY) wakes all workers.
 */
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>   /* AcceptEx, GetAcceptExSockaddrs */
#include <windows.h>
#include <process.h>   /* _beginthreadex */

#include <stdlib.h>
#include <string.h>

#include "tcp_listener.h"
#include "../common/myvh_log.h"

/* ── Constants ────────────────────────────────────────────────────────────── */
#define EXIT_KEY          ((ULONG_PTR)0xDEAD)
#define ACCEPT_ADDR_LEN   (sizeof(struct sockaddr_in6) + 16)
#define MAX_PENDING_ACCEPTS  16   /* overlapped AcceptEx operations in flight */

/* ── Per-accept context ────────────────────────────────────────────────────── */
typedef struct {
    OVERLAPPED    ov;            /* must be first */
    SOCKET        client_sock;
    char          addr_buf[ACCEPT_ADDR_LEN * 2]; /* local + remote addrs */
} accept_ctx_t;

/* ── Listener object ──────────────────────────────────────────────────────── */
struct tcp_listener {
    SOCKET           listen_sock;
    HANDLE           iocp;
    HANDLE          *workers;      /* thread handles */
    int              worker_cnt;
    HANDLE           accept_thread;
    volatile LONG    running;
    uint16_t         port;

    tcp_client_fn    on_client;
    void            *userdata;

    /* Cached AcceptEx function pointer */
    LPFN_ACCEPTEX         fnAcceptEx;
    LPFN_GETACCEPTEXSOCKADDRS fnGetSockaddrs;
};

/* ── Forward declarations ─────────────────────────────────────────────────── */
static unsigned __stdcall worker_thread(void *arg);
static unsigned __stdcall accept_thread(void *arg);
static SOCKET create_accept_socket(tcp_listener_t *l, accept_ctx_t *ctx);
static void   get_peer_str(tcp_listener_t *l, accept_ctx_t *ctx,
                           char *buf, size_t buflen);

/* ── Public API ───────────────────────────────────────────────────────────── */

tcp_listener_t *tcp_listener_create(uint16_t    port,
                                    int         backlog,
                                    int         thread_cnt,
                                    tcp_client_fn on_client,
                                    void        *userdata)
{
    if (!on_client) return NULL;
    if (backlog   <= 0) backlog    = SOMAXCONN;
    if (thread_cnt <= 0) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        thread_cnt = (int)si.dwNumberOfProcessors;
        if (thread_cnt < 2) thread_cnt = 2;
    }

    tcp_listener_t *l = (tcp_listener_t *)calloc(1, sizeof(*l));
    if (!l) return NULL;

    l->on_client  = on_client;
    l->userdata   = userdata;
    l->worker_cnt = thread_cnt;
    l->running    = 1;

    /* ── Create listening socket ── */
    l->listen_sock = WSASocketW(AF_INET6, SOCK_STREAM, IPPROTO_TCP,
                                NULL, 0, WSA_FLAG_OVERLAPPED);
    if (l->listen_sock == INVALID_SOCKET) {
        LOG_ERR("tcp", "WSASocket(listen) failed: %d", WSAGetLastError());
        goto fail;
    }
    /* Dual-stack: accept both IPv4 and IPv6 */
    DWORD ipv6only = 0;
    setsockopt(l->listen_sock, IPPROTO_IPV6, IPV6_V6ONLY,
               (char *)&ipv6only, sizeof(ipv6only));
    DWORD reuse = 1;
    setsockopt(l->listen_sock, SOL_SOCKET, SO_REUSEADDR,
               (char *)&reuse, sizeof(reuse));

    struct sockaddr_in6 addr = {0};
    addr.sin6_family = AF_INET6;
    addr.sin6_addr   = in6addr_any;
    addr.sin6_port   = htons(port);

    if (bind(l->listen_sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        LOG_ERR("tcp", "bind() failed: %d", WSAGetLastError());
        goto fail;
    }
    if (listen(l->listen_sock, backlog) != 0) {
        LOG_ERR("tcp", "listen() failed: %d", WSAGetLastError());
        goto fail;
    }

    /* Read back actual port */
    int addrlen = sizeof(addr);
    getsockname(l->listen_sock, (struct sockaddr *)&addr, &addrlen);
    l->port = ntohs(addr.sin6_port);

    /* ── Load AcceptEx ── */
    GUID guid_acceptex       = WSAID_ACCEPTEX;
    GUID guid_getsockaddrs   = WSAID_GETACCEPTEXSOCKADDRS;
    DWORD bytes = 0;
    WSAIoctl(l->listen_sock, SIO_GET_EXTENSION_FUNCTION_POINTER,
             &guid_acceptex, sizeof(guid_acceptex),
             &l->fnAcceptEx, sizeof(l->fnAcceptEx), &bytes, NULL, NULL);
    WSAIoctl(l->listen_sock, SIO_GET_EXTENSION_FUNCTION_POINTER,
             &guid_getsockaddrs, sizeof(guid_getsockaddrs),
             &l->fnGetSockaddrs, sizeof(l->fnGetSockaddrs), &bytes, NULL, NULL);
    if (!l->fnAcceptEx || !l->fnGetSockaddrs) {
        LOG_ERR("tcp", "Failed to get AcceptEx function pointer");
        goto fail;
    }

    /* ── Create IOCP ── */
    l->iocp = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, thread_cnt);
    if (!l->iocp) {
        LOG_ERR("tcp", "CreateIoCompletionPort failed: %lu", GetLastError());
        goto fail;
    }
    /* Attach listen socket to IOCP */
    CreateIoCompletionPort((HANDLE)l->listen_sock, l->iocp, 0, 0);

    /* ── Start worker threads ── */
    l->workers = (HANDLE *)calloc(thread_cnt, sizeof(HANDLE));
    if (!l->workers) goto fail;
    for (int i = 0; i < thread_cnt; i++) {
        l->workers[i] = (HANDLE)_beginthreadex(NULL, 0, worker_thread, l, 0, NULL);
        if (!l->workers[i]) {
            LOG_ERR("tcp", "Failed to start worker thread %d", i);
            goto fail;
        }
    }

    /* ── Start accept thread ── */
    l->accept_thread = (HANDLE)_beginthreadex(NULL, 0, accept_thread, l, 0, NULL);
    if (!l->accept_thread) {
        LOG_ERR("tcp", "Failed to start accept thread");
        goto fail;
    }

    LOG_INFO("tcp", "Listening on port %u (%d worker threads)", l->port, thread_cnt);
    return l;

fail:
    tcp_listener_destroy(l);
    return NULL;
}

void tcp_listener_destroy(tcp_listener_t *l)
{
    if (!l) return;
    InterlockedExchange(&l->running, 0);

    /* Unblock accept thread */
    if (l->listen_sock != INVALID_SOCKET) {
        closesocket(l->listen_sock);
        l->listen_sock = INVALID_SOCKET;
    }
    if (l->accept_thread) {
        WaitForSingleObject(l->accept_thread, 5000);
        CloseHandle(l->accept_thread);
    }

    /* Signal all worker threads to exit */
    if (l->iocp && l->workers) {
        for (int i = 0; i < l->worker_cnt; i++)
            PostQueuedCompletionStatus(l->iocp, 0, EXIT_KEY, NULL);
        WaitForMultipleObjects(l->worker_cnt, l->workers, TRUE, 5000);
        for (int i = 0; i < l->worker_cnt; i++)
            if (l->workers[i]) CloseHandle(l->workers[i]);
        free(l->workers);
    }
    if (l->iocp) CloseHandle(l->iocp);
    free(l);
}

uint16_t tcp_listener_port(const tcp_listener_t *l)
{
    return l ? l->port : 0;
}

/* ── Accept thread: posts overlapped AcceptEx calls continuously ──────────── */

static SOCKET create_accept_socket(tcp_listener_t *l, accept_ctx_t *ctx)
{
    SOCKET s = WSASocketW(AF_INET6, SOCK_STREAM, IPPROTO_TCP,
                          NULL, 0, WSA_FLAG_OVERLAPPED);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;

    memset(ctx, 0, sizeof(*ctx));
    ctx->client_sock = s;

    DWORD bytes = 0;
    BOOL ok = l->fnAcceptEx(l->listen_sock, s,
                            ctx->addr_buf, 0,
                            ACCEPT_ADDR_LEN, ACCEPT_ADDR_LEN,
                            &bytes, &ctx->ov);
    if (!ok && WSAGetLastError() != ERROR_IO_PENDING) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

static unsigned __stdcall accept_thread(void *arg)
{
    tcp_listener_t *l = (tcp_listener_t *)arg;

    /* Pre-post several AcceptEx calls */
    accept_ctx_t ctxs[MAX_PENDING_ACCEPTS];
    for (int i = 0; i < MAX_PENDING_ACCEPTS; i++) {
        if (create_accept_socket(l, &ctxs[i]) == INVALID_SOCKET && l->running) {
            LOG_WARN("tcp", "Could only pre-post %d AcceptEx ops", i);
            break;
        }
        /* Associate accepted socket with IOCP */
        CreateIoCompletionPort((HANDLE)ctxs[i].client_sock, l->iocp,
                               (ULONG_PTR)&ctxs[i], 0);
    }
    /* Accept thread just waits until the listener is stopped */
    WaitForSingleObject(l->accept_thread, INFINITE);
    return 0;
}

/* ── Worker thread: processes IOCP completions ───────────────────────────── */

static void get_peer_str(tcp_listener_t *l, accept_ctx_t *ctx,
                         char *buf, size_t buflen)
{
    struct sockaddr *local  = NULL;
    struct sockaddr *remote = NULL;
    int local_len = 0, remote_len = 0;

    l->fnGetSockaddrs(ctx->addr_buf, 0,
                      ACCEPT_ADDR_LEN, ACCEPT_ADDR_LEN,
                      &local,  &local_len,
                      &remote, &remote_len);

    if (remote && remote->sa_family == AF_INET6) {
        struct sockaddr_in6 *r6 = (struct sockaddr_in6 *)remote;
        char ip[INET6_ADDRSTRLEN] = {0};
        inet_ntop(AF_INET6, &r6->sin6_addr, ip, sizeof(ip));
        snprintf(buf, buflen, "[%s]:%u", ip, ntohs(r6->sin6_port));
    } else if (remote && remote->sa_family == AF_INET) {
        struct sockaddr_in *r4 = (struct sockaddr_in *)remote;
        char ip[INET_ADDRSTRLEN] = {0};
        inet_ntop(AF_INET, &r4->sin_addr, ip, sizeof(ip));
        snprintf(buf, buflen, "%s:%u", ip, ntohs(r4->sin_port));
    } else {
        snprintf(buf, buflen, "(unknown)");
    }
}

static unsigned __stdcall worker_thread(void *arg)
{
    tcp_listener_t *l = (tcp_listener_t *)arg;

    for (;;) {
        DWORD      bytes    = 0;
        ULONG_PTR  key      = 0;
        OVERLAPPED *pov     = NULL;
        BOOL        ok      = GetQueuedCompletionStatus(l->iocp, &bytes,
                                                        &key, &pov, INFINITE);

        if (key == EXIT_KEY) break;  /* shutdown signal */

        if (!pov) {
            LOG_WARN("tcp", "IOCP: NULL overlapped, error %lu", GetLastError());
            continue;
        }

        accept_ctx_t *ctx = (accept_ctx_t *)pov;

        if (!ok || !l->running) {
            closesocket(ctx->client_sock);
            /* Re-use slot: post a new AcceptEx */
            create_accept_socket(l, ctx);
            CreateIoCompletionPort((HANDLE)ctx->client_sock, l->iocp,
                                   (ULONG_PTR)ctx, 0);
            continue;
        }

        /* Update SO_UPDATE_ACCEPT_CONTEXT so socket inherits listen properties */
        setsockopt(ctx->client_sock, SOL_SOCKET, SO_UPDATE_ACCEPT_CONTEXT,
                   (char *)&l->listen_sock, sizeof(l->listen_sock));

        char peer[64] = {0};
        get_peer_str(l, ctx, peer, sizeof(peer));
        LOG_INFO("tcp", "New connection from %s", peer);

        /* Save socket before re-posting (ctx will be reused) */
        SOCKET client = ctx->client_sock;

        /* Re-post AcceptEx for the reused slot */
        create_accept_socket(l, ctx);
        CreateIoCompletionPort((HANDLE)ctx->client_sock, l->iocp,
                               (ULONG_PTR)ctx, 0);

        /* Hand client off to the application callback (blocks this worker
         * until the callback returns – for long-lived connections the
         * callback should spawn its own thread). */
        l->on_client(client, peer, l->userdata);
    }
    return 0;
}
