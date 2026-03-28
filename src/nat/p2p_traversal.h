/*
 * p2p_traversal.h — ICE/STUN/TURN NAT traversal via libjuice
 *
 * Provides a socket-like abstraction: after nat_connect() you get a
 * plain OS socket fd/SOCKET that the USB/IP session can use in place
 * of a direct TCP socket.
 *
 * Build requires MYVH_ENABLE_NAT and third_party/libjuice.
 */
#pragma once

#ifdef MYVH_ENABLE_NAT

#include <stdint.h>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <winsock2.h>
   typedef SOCKET nat_socket_t;
#  define NAT_INVALID_SOCKET INVALID_SOCKET
#else
   typedef int    nat_socket_t;
#  define NAT_INVALID_SOCKET (-1)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------------
 * Types
 * --------------------------------------------------------------------------*/

typedef struct nat_agent nat_agent_t;

/* Signalling callback — the application must exchange SDPs out-of-band
 * (e.g. via a shared relay HTTP endpoint or a side-channel TCP connection).
 * Called once per local SDP offer/answer generation.                        */
typedef void (*nat_sdp_cb_t)(const char *local_sdp,
                              void       *userdata);

/* Called when the peer-to-peer connection succeeds and a raw UDP channel
 * (or a TURN relay) is established. `sock` is a connected UDP socket.       */
typedef void (*nat_connected_cb_t)(nat_socket_t sock, void *userdata);

/* Called on failure. */
typedef void (*nat_failed_cb_t)(const char *reason, void *userdata);

/* --------------------------------------------------------------------------
 * Global init / cleanup
 * --------------------------------------------------------------------------*/

/** Must be called once before any other nat_* function. */
int  nat_init(void);

/** Must be called once at application exit. */
void nat_cleanup(void);

/* --------------------------------------------------------------------------
 * Agent lifecycle
 * --------------------------------------------------------------------------*/

typedef struct {
    const char *stun_server;   /* e.g. "stun.l.google.com" — NULL to skip  */
    uint16_t    stun_port;     /* 19302                                      */
    const char *turn_server;   /* NULL to skip relay                         */
    uint16_t    turn_port;     /* 3478                                       */
    const char *turn_user;
    const char *turn_pass;
    int         is_controlling;/* 1 = outgoing (client side), 0 = server    */
    nat_sdp_cb_t       on_local_sdp;
    nat_connected_cb_t on_connected;
    nat_failed_cb_t    on_failed;
    void *userdata;
} nat_agent_cfg_t;

/**
 * Create an ICE agent.  Returns NULL on error.
 * The on_local_sdp callback is invoked synchronously before returning
 * (with the local SDP that must be sent to the peer).
 */
nat_agent_t *nat_agent_create(const nat_agent_cfg_t *cfg);

/**
 * Feed the remote peer's SDP into the agent and begin connectivity checks.
 * on_connected / on_failed will be called from an internal thread.
 */
int nat_agent_set_remote_sdp(nat_agent_t *agent, const char *remote_sdp);

/**
 * Blocking convenience: waits up to `timeout_ms` for on_connected.
 * Returns a connected socket on success, NAT_INVALID_SOCKET on failure/timeout.
 */
nat_socket_t nat_agent_wait(nat_agent_t *agent, unsigned timeout_ms);

/** Destroy the agent and release all resources. */
void nat_agent_destroy(nat_agent_t *agent);

/* --------------------------------------------------------------------------
 * Framing helpers
 *
 * libjuice exposes a raw UDP channel.  USB/IP is a stream protocol, so we
 * add a minimal 4-byte length prefix to each message to preserve framing.
 * --------------------------------------------------------------------------*/

/** Write `len` bytes through the nat socket with a 4-byte big-endian header. */
int nat_send_framed(nat_socket_t sock, const void *buf, uint32_t len);

/** Read exactly one framed message. `*buf` is malloc'd; caller must free. */
int nat_recv_framed(nat_socket_t sock, void **buf, uint32_t *len);

#ifdef __cplusplus
}
#endif

#endif /* MYVH_ENABLE_NAT */
