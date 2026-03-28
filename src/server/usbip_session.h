/*
 * usbip_session.h — USB/IP protocol session handler (server side)
 *
 * One session = one accepted TCP connection.
 * The session goes through two phases:
 *   1. Command phase: OP_REQ_DEVLIST or OP_REQ_IMPORT
 *   2. URB phase (after successful import): USBIP_CMD_SUBMIT / UNLINK loop
 */
#pragma once

#include <winsock2.h>
#include "device_enum.h"
#include "server_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Handle a single USB/IP client connection.
 *
 * Runs entirely on the calling thread (blocking) until the client
 * disconnects or an error occurs.
 *
 * @param sock       Connected client socket (owned by this function; closed on return)
 * @param peer_addr  Human-readable "IP:port" string for logging
 * @param cfg        Server configuration
 * @param dev_list   Snapshot of available USB devices
 */
void usbip_session_handle(SOCKET                    sock,
                          const char               *peer_addr,
                          const server_config_t    *cfg,
                          const myvh_device_list_t *dev_list);

#ifdef __cplusplus
}
#endif
