/*
 * p2p_traversal.c — ICE/STUN/TURN implementation using libjuice
 */
#include "p2p_traversal.h"

#ifdef MYVH_ENABLE_NAT

#include "../common/myvh_log.h"

#include <juice/juice.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#  include <winsock2.h>
#  include <windows.h>
   typedef CONDITION_VARIABLE  nat_cond_t;
   typedef CRITICAL_SECTION    nat_mutex_t;
#  define nat_mutex_init(m)    InitializeCriticalSection(m)
#  define nat_mutex_lock(m)    EnterCriticalSection(m)
#  define nat_mutex_unlock(m)  LeaveCriticalSection(m)
#  define nat_mutex_destroy(m) DeleteCriticalSection(m)
#  define nat_cond_init(c)     InitializeConditionVariable(c)
#  define nat_cond_wait(c,m,ms) \
       SleepConditionVariableCS((c),(m),(DWORD)(ms))
#  define nat_cond_signal(c)   WakeConditionVariable(c)
#  define nat_cond_destroy(c)  ((void)0)
#else
#  include <pthread.h>
#  include <time.h>
   typedef pthread_cond_t   nat_cond_t;
   typedef pthread_mutex_t  nat_mutex_t;
#  define nat_mutex_init(m)    pthread_mutex_init((m), NULL)
#  define nat_mutex_lock(m)    pthread_mutex_lock(m)
#  define nat_mutex_unlock(m)  pthread_mutex_unlock(m)
#  define nat_mutex_destroy(m) pthread_mutex_destroy(m)
#  define nat_cond_init(c)     pthread_cond_init((c), NULL)
#  define nat_cond_signal(c)   pthread_cond_signal(c)
#  define nat_cond_destroy(c)  pthread_cond_destroy(c)
static inline int nat_cond_wait(nat_cond_t *c, nat_mutex_t *m, unsigned ms) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec  += ms / 1000;
    ts.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
    return pthread_cond_timedwait(c, m, &ts);
}
#endif

/* ── Internal agent struct ────────────────────────────────────────────────── */
struct nat_agent {
    juice_agent_t       *juice;
    nat_agent_cfg_t      cfg;          /* shallow copy of user config        */

    /* State shared between libjuice callbacks and the waiting thread */
    nat_mutex_t          lock;
    nat_cond_t           cond;
    int                  done;         /* 1 = connected or failed            */
    nat_socket_t         connected_sock;
};

/* ── libjuice callbacks ───────────────────────────────────────────────────── */

static void on_state_changed(juice_agent_t *agent,
                              juice_state_t  state,
                              void          *user_ptr)
{
    nat_agent_t *a = (nat_agent_t *)user_ptr;
    (void)agent;

    if (state == JUICE_STATE_CONNECTED || state == JUICE_STATE_COMPLETED) {
        LOG_INFO("nat", "ICE state: %s", juice_state_to_string(state));

        /* Retrieve the selected candidate pair to get the remote address    */
        char local[256], remote[256];
        juice_get_selected_candidates(a->juice, local, sizeof(local),
                                       remote, sizeof(remote));
        LOG_INFO("nat", "Selected pair  local=%s  remote=%s", local, remote);

        /* Create a connected UDP socket for this pair */
        /* libjuice provides juice_get_selected_addresses() for host:port   */
        char laddr[64], raddr[64];
        uint16_t lport = 0, rport = 0;
        if (juice_get_selected_addresses(a->juice,
                                          laddr, sizeof(laddr), &lport,
                                          raddr, sizeof(raddr), &rport) == 0) {
            /* Create a UDP socket and connect() it */
#ifdef _WIN32
            SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#else
            int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#endif
            if (s != NAT_INVALID_SOCKET) {
                struct sockaddr_in sin;
                memset(&sin, 0, sizeof(sin));
                sin.sin_family = AF_INET;
                sin.sin_port   = htons(rport);
#ifdef _WIN32
                sin.sin_addr.S_un.S_addr = inet_addr(raddr);
                connect(s, (SOCKADDR *)&sin, sizeof(sin));
#else
                inet_pton(AF_INET, raddr, &sin.sin_addr);
                connect(s, (struct sockaddr *)&sin, sizeof(sin));
#endif
                nat_mutex_lock(&a->lock);
                a->connected_sock = s;
                a->done           = 1;
                nat_cond_signal(&a->cond);
                nat_mutex_unlock(&a->lock);

                if (a->cfg.on_connected)
                    a->cfg.on_connected(s, a->cfg.userdata);
                return;
            }
        }
        LOG_ERR("nat", "Failed to create connected UDP socket");
    }

    if (state == JUICE_STATE_FAILED || state == JUICE_STATE_DISCONNECTED) {
        LOG_ERR("nat", "ICE failed/disconnected");
        nat_mutex_lock(&a->lock);
        a->connected_sock = NAT_INVALID_SOCKET;
        a->done           = 1;
        nat_cond_signal(&a->cond);
        nat_mutex_unlock(&a->lock);

        if (a->cfg.on_failed)
            a->cfg.on_failed(juice_state_to_string(state), a->cfg.userdata);
    }
}

static void on_candidate(juice_agent_t *agent,
                          const char    *sdp,
                          void          *user_ptr)
{
    (void)agent; (void)sdp; (void)user_ptr;
    /* Trickle ICE candidates — if the application wants them it can hook
     * on_local_sdp again after the gathering is complete. For simplicity
     * we do vanilla (non-trickle) ICE: gather all candidates first.       */
}

static void on_gathering_done(juice_agent_t *agent, void *user_ptr)
{
    nat_agent_t *a = (nat_agent_t *)user_ptr;
    (void)agent;

    /* Full local SDP now available — pass to application for signalling */
    char sdp[4096];
    if (juice_get_local_description(a->juice, sdp, sizeof(sdp)) == 0) {
        LOG_DBG("nat", "Local SDP ready (%zu bytes)", strlen(sdp));
        if (a->cfg.on_local_sdp)
            a->cfg.on_local_sdp(sdp, a->cfg.userdata);
    } else {
        LOG_ERR("nat", "juice_get_local_description failed");
    }
}

static void on_recv(juice_agent_t *agent,
                    const char    *data, size_t size,
                    void          *user_ptr)
{
    /* Data path is handled through the connected UDP socket; this callback
     * is not used in normal operation.                                     */
    (void)agent; (void)data; (void)size; (void)user_ptr;
}

/* ── Global init/cleanup ──────────────────────────────────────────────────── */

int nat_init(void)
{
    juice_set_log_level(JUICE_LOG_LEVEL_WARN);
    LOG_INFO("nat", "libjuice %s initialised", juice_version());
    return 0;
}

void nat_cleanup(void) { /* nothing required */ }

/* ── Agent lifecycle ──────────────────────────────────────────────────────── */

nat_agent_t *nat_agent_create(const nat_agent_cfg_t *cfg)
{
    nat_agent_t *a = (nat_agent_t *)calloc(1, sizeof(*a));
    if (!a) return NULL;

    a->cfg           = *cfg;
    a->connected_sock = NAT_INVALID_SOCKET;
    nat_mutex_init(&a->lock);
    nat_cond_init(&a->cond);

    juice_config_t jcfg;
    memset(&jcfg, 0, sizeof(jcfg));

    if (cfg->stun_server && cfg->stun_server[0]) {
        jcfg.stun_server_host = cfg->stun_server;
        jcfg.stun_server_port = cfg->stun_port ? cfg->stun_port : 19302;
    }

    if (cfg->turn_server && cfg->turn_server[0]) {
        static juice_turn_server_t ts; /* one relay server */
        memset(&ts, 0, sizeof(ts));
        ts.host       = cfg->turn_server;
        ts.username   = cfg->turn_user;
        ts.password   = cfg->turn_pass;
        ts.port       = cfg->turn_port ? cfg->turn_port : 3478;
        jcfg.turn_servers      = &ts;
        jcfg.turn_servers_count = 1;
    }

    jcfg.cb_state_changed  = on_state_changed;
    jcfg.cb_candidate      = on_candidate;
    jcfg.cb_gathering_done = on_gathering_done;
    jcfg.cb_recv           = on_recv;
    jcfg.user_ptr          = a;

    a->juice = juice_create(&jcfg);
    if (!a->juice) {
        LOG_ERR("nat", "juice_create failed");
        free(a);
        return NULL;
    }

    /* Kick off candidate gathering — on_gathering_done fires when complete */
    juice_gather_candidates(a->juice);
    return a;
}

int nat_agent_set_remote_sdp(nat_agent_t *agent, const char *remote_sdp)
{
    int ret = juice_set_remote_description(agent->juice, remote_sdp);
    if (ret != 0) {
        LOG_ERR("nat", "juice_set_remote_description: %d", ret);
        return -1;
    }
    return 0;
}

nat_socket_t nat_agent_wait(nat_agent_t *agent, unsigned timeout_ms)
{
    nat_mutex_lock(&agent->lock);
    if (!agent->done)
        nat_cond_wait(&agent->cond, &agent->lock, timeout_ms);
    nat_socket_t s = agent->connected_sock;
    nat_mutex_unlock(&agent->lock);
    return s;
}

void nat_agent_destroy(nat_agent_t *agent)
{
    if (!agent) return;
    if (agent->juice) juice_destroy(agent->juice);
    nat_mutex_destroy(&agent->lock);
    nat_cond_destroy(&agent->cond);
    free(agent);
}

/* ── Framing helpers ──────────────────────────────────────────────────────── */

/*
 * Wire format: [ uint32_t len (big-endian) ][ payload bytes ]
 */
static int send_all_udp(nat_socket_t s, const void *buf, size_t len)
{
#ifdef _WIN32
    int sent = send(s, (const char *)buf, (int)len, 0);
    return (sent == (int)len) ? 0 : -1;
#else
    ssize_t sent = send(s, buf, len, 0);
    return (sent == (ssize_t)len) ? 0 : -1;
#endif
}

static int recv_all_udp(nat_socket_t s, void *buf, size_t len)
{
#ifdef _WIN32
    int r = recv(s, (char *)buf, (int)len, MSG_WAITALL);
    return (r == (int)len) ? 0 : -1;
#else
    /* MSG_WAITALL may not be available on all platforms for UDP,
     * but is fine for loopback/connected UDP on Linux.          */
    ssize_t r = recv(s, buf, len, MSG_WAITALL);
    return (r == (ssize_t)len) ? 0 : -1;
#endif
}

int nat_send_framed(nat_socket_t sock, const void *buf, uint32_t len)
{
    uint32_t hdr = htonl(len);
    if (send_all_udp(sock, &hdr, 4) != 0) return -1;
    return send_all_udp(sock, buf, len);
}

int nat_recv_framed(nat_socket_t sock, void **buf_out, uint32_t *len_out)
{
    uint32_t hdr;
    if (recv_all_udp(sock, &hdr, 4) != 0) return -1;

    uint32_t len = ntohl(hdr);
    if (len == 0 || len > 512 * 1024) {
        LOG_ERR("nat", "framed recv: invalid length %u", len);
        return -1;
    }

    void *buf = malloc(len);
    if (!buf) return -1;

    if (recv_all_udp(sock, buf, len) != 0) {
        free(buf);
        return -1;
    }

    *buf_out = buf;
    *len_out = len;
    return 0;
}

#endif /* MYVH_ENABLE_NAT */
