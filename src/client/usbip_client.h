/**
 * usbip_client.h — USB/IP client logic
 *
 * Connects to a MyVH-Server (or any USB/IP server) and:
 *  1. Fetches the device list (OP_REQ_DEVLIST)
 *  2. Imports a specific device by busid (OP_REQ_IMPORT)
 *  3. Forwards URBs from vhci.sys ↔ server
 */
#pragma once

#include <winsock2.h>
#include <stdint.h>
#include <stdbool.h>

#include "../common/usbip_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ── Remote device information ────────────────────────────────────────────── */
typedef struct {
    char    busid[USBIP_BUSID_SIZE];
    char    path[USBIP_PATH_SIZE];

    uint16_t idVendor;
    uint16_t idProduct;
    uint16_t bcdDevice;

    uint8_t  bDeviceClass;
    uint8_t  bDeviceSubClass;
    uint8_t  bDeviceProtocol;
    uint8_t  speed;
    uint8_t  num_interfaces;
} usbip_remote_device_t;

/* ── Device list from server ──────────────────────────────────────────────── */
typedef struct {
    usbip_remote_device_t *devices;
    int                    count;
} usbip_remote_list_t;

/**
 * Connect to a USB/IP server and fetch its device list.
 *
 * @param host     Server hostname or IP
 * @param port     Server port (usually USBIP_DEFAULT_TCP_PORT)
 * @param out      Receives the device list (caller must call usbip_remote_list_free)
 * @return 0 on success, -1 on error
 */
int usbip_client_list(const char        *host,
                      uint16_t           port,
                      usbip_remote_list_t *out);

/** Free a list returned by usbip_client_list(). */
void usbip_remote_list_free(usbip_remote_list_t *list);

/**
 * Connect to a USB/IP server and import (attach) a device.
 *
 * Returns a connected socket in the URB phase, ready for forwarding.
 * The caller must run the URB forwarding loop and close the socket.
 *
 * @param host         Server hostname or IP
 * @param port         Server port
 * @param busid        Bus ID of the device to import
 * @param dev_out      On success, receives the device descriptor
 * @return Connected socket (valid value) or INVALID_SOCKET on error
 */
SOCKET usbip_client_attach(const char          *host,
                            uint16_t             port,
                            const char          *busid,
                            usbip_remote_device_t *dev_out);

/**
 * Send a USBIP_CMD_SUBMIT over an attached socket.
 * Returns 0 on success, -1 on error.
 */
int usbip_client_submit(SOCKET sock,
                        uint32_t seqnum,
                        uint32_t devid,
                        uint8_t  ep,
                        uint8_t  direction,
                        const uint8_t *setup,      /* 8 bytes, control only */
                        const uint8_t *out_data,   /* OUT data, may be NULL */
                        uint32_t       out_len);

/**
 * Receive a USBIP_RET_SUBMIT response.
 * 'buf' must be large enough for in_data (at most max_in_len bytes).
 * Returns 0 on success.
 */
int usbip_client_recv_submit(SOCKET   sock,
                              uint32_t expected_seqnum,
                              int32_t *status_out,
                              uint8_t *buf,
                              uint32_t max_in_len,
                              uint32_t *actual_len_out);

/**
 * Send a USBIP_CMD_UNLINK to cancel a pending request.
 */
int usbip_client_unlink(SOCKET sock, uint32_t seqnum,
                        uint32_t cancel_seqnum, uint32_t devid);

#ifdef __cplusplus
}
#endif
