/*
 * usbip_session.c — USB/IP server session implementation
 *
 * Handles the full USB/IP protocol exchange for one client:
 *   OP_REQ_DEVLIST  →  OP_REP_DEVLIST
 *   OP_REQ_IMPORT   →  OP_REP_IMPORT
 *   USBIP_CMD_SUBMIT / USBIP_CMD_UNLINK loop
 */
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "usbip_session.h"
#include "winusb_ops.h"
#include "../common/usbip_protocol.h"
#include "../common/myvh_log.h"
#include "../common/myvh_socket.h"

/* ── Max transfer buffer size (64 KB is safe for USB 2.0 bulk) ─────────────  */
#define MAX_TRANSFER_BUF  (64 * 1024)

/* ── Internal: send OP_REP_DEVLIST ────────────────────────────────────────── */
static int send_devlist(SOCKET sock,
                        const myvh_device_list_t *dl,
                        const server_config_t    *cfg)
{
    /* Header */
    usbip_op_rep_devlist_hdr_t hdr = {0};
    hdr.version      = usbip_hton16(USBIP_PROTOCOL_VERSION);
    hdr.code         = usbip_hton16(USBIP_OP_REP_DEVLIST);
    hdr.status       = 0;

    /* Count devices that pass the filter */
    int allowed = 0;
    for (int i = 0; i < dl->count; i++)
        if (server_config_device_allowed(cfg, dl->devices[i].idVendor,
                                              dl->devices[i].idProduct))
            allowed++;
    hdr.num_exported = usbip_hton32((uint32_t)allowed);

    if (myvh_send_all(sock, &hdr, sizeof(hdr)) != 0) return -1;

    /* Device descriptors */
    for (int i = 0; i < dl->count; i++) {
        const myvh_usb_device_info_t *info = &dl->devices[i];
        if (!server_config_device_allowed(cfg, info->idVendor, info->idProduct))
            continue;

        usbip_usb_device_t d = {0};
        /* path: "MyVH/\busid" – informational */
        snprintf(d.path, sizeof(d.path), "MyVH\\%s", info->busid);
        strncpy(d.busid, info->busid, sizeof(d.busid) - 1);

        d.busnum    = usbip_hton32(1);
        d.devnum    = usbip_hton32((uint32_t)(i + 1));
        d.speed     = usbip_hton32(info->speed);
        d.idVendor  = usbip_hton16(info->idVendor);
        d.idProduct = usbip_hton16(info->idProduct);
        d.bcdDevice = usbip_hton16(info->bcdDevice);

        d.bDeviceClass        = info->bDeviceClass;
        d.bDeviceSubClass     = info->bDeviceSubClass;
        d.bDeviceProtocol     = info->bDeviceProtocol;
        d.bConfigurationValue = info->bConfigurationValue;
        d.bNumConfigurations  = info->bNumConfigurations;
        d.bNumInterfaces      = info->num_interfaces;

        if (myvh_send_all(sock, &d, sizeof(d)) != 0) return -1;

        /* Per-interface descriptors */
        for (int j = 0; j < info->num_interfaces; j++) {
            usbip_usb_interface_t iface = {0};
            iface.bInterfaceClass    = info->interfaces[j].bInterfaceClass;
            iface.bInterfaceSubClass = info->interfaces[j].bInterfaceSubClass;
            iface.bInterfaceProtocol = info->interfaces[j].bInterfaceProtocol;
            if (myvh_send_all(sock, &iface, sizeof(iface)) != 0) return -1;
        }
    }
    return 0;
}

/* ── Internal: send import error response ─────────────────────────────────── */
static int send_import_error(SOCKET sock, uint32_t status_linux)
{
    usbip_op_rep_import_hdr_t rep = {0};
    rep.version = usbip_hton16(USBIP_PROTOCOL_VERSION);
    rep.code    = usbip_hton16(USBIP_OP_REP_IMPORT);
    rep.status  = usbip_hton32(status_linux);
    return myvh_send_all(sock, &rep, sizeof(rep));
}

/* ── Internal: URB loop after successful import ───────────────────────────── */
static void urb_loop(SOCKET sock, myvh_winusb_dev_t *dev,
                     uint32_t devid)
{
    (void)devid;  /* reserved for future multi-device addressing */
    uint8_t *buf = (uint8_t *)malloc(MAX_TRANSFER_BUF);
    if (!buf) return;

    for (;;) {
        /* Read common 20-byte header */
        usbip_header_basic_t hdr = {0};
        if (myvh_recv_all(sock, &hdr, sizeof(hdr)) != 0) break;
        usbip_header_basic_ntoh(&hdr);

        if (hdr.command == USBIP_CMD_SUBMIT) {
            /* Read 28-byte submit payload */
            usbip_cmd_submit_t sub = {0};
            if (myvh_recv_all(sock, &sub, sizeof(sub)) != 0) break;
            sub.transfer_buffer_length = (int32_t)ntohl((uint32_t)sub.transfer_buffer_length);
            sub.number_of_packets      = (int32_t)ntohl((uint32_t)sub.number_of_packets);
            sub.interval               = (int32_t)ntohl((uint32_t)sub.interval);
            sub.transfer_flags         = ntohl(sub.transfer_flags);

            int buf_len = sub.transfer_buffer_length;
            if (buf_len < 0) buf_len = 0;
            if (buf_len > MAX_TRANSFER_BUF) buf_len = MAX_TRANSFER_BUF;

            /* Read OUT data */
            if (hdr.direction == USBIP_DIR_OUT && buf_len > 0) {
                if (myvh_recv_all(sock, buf, (size_t)buf_len) != 0) break;
            }

            /* Determine transfer type */
            uint8_t type = MYVH_XFER_BULK;
            if (hdr.ep == 0) type = MYVH_XFER_CONTROL;

            myvh_transfer_t xfer = {0};
            xfer.ep          = (uint8_t)hdr.ep;
            xfer.type        = type;
            xfer.direction   = (uint8_t)hdr.direction;
            xfer.buffer      = buf;
            xfer.buffer_len  = (uint32_t)buf_len;
            memcpy(xfer.setup, sub.setup, 8);

            /* IN: set buffer_len to max readable size */
            if (hdr.direction == USBIP_DIR_IN)
                xfer.buffer_len = (uint32_t)(buf_len > 0 ? buf_len : MAX_TRANSFER_BUF);

            myvh_winusb_transfer(dev, &xfer, 5000 /* 5 s timeout */);

            /* Build RET_SUBMIT */
            usbip_header_basic_t ret_hdr = {0};
            ret_hdr.command   = usbip_hton32(USBIP_RET_SUBMIT);
            ret_hdr.seqnum    = usbip_hton32(hdr.seqnum);
            ret_hdr.devid     = 0;
            ret_hdr.direction = 0;
            ret_hdr.ep        = 0;
            if (myvh_send_all(sock, &ret_hdr, sizeof(ret_hdr)) != 0) break;

            usbip_ret_submit_t ret_sub = {0};
            ret_sub.status          = usbip_hton32s(xfer.status);
            ret_sub.actual_length   = usbip_hton32s((int32_t)xfer.actual_len);
            ret_sub.number_of_packets = usbip_hton32s(-1);
            if (myvh_send_all(sock, &ret_sub, sizeof(ret_sub)) != 0) break;

            /* IN data */
            if (hdr.direction == USBIP_DIR_IN && xfer.actual_len > 0)
                if (myvh_send_all(sock, buf, xfer.actual_len) != 0) break;

        } else if (hdr.command == USBIP_CMD_UNLINK) {
            usbip_cmd_unlink_t unlink = {0};
            if (myvh_recv_all(sock, &unlink, sizeof(unlink)) != 0) break;

            /* Abort all pipes (best-effort) */
            for (uint8_t ep = 0; ep <= 0x8F; ep++)
                myvh_winusb_abort(dev, ep);

            usbip_header_basic_t ret_hdr = {0};
            ret_hdr.command = usbip_hton32(USBIP_RET_UNLINK);
            ret_hdr.seqnum  = usbip_hton32(hdr.seqnum);
            myvh_send_all(sock, &ret_hdr, sizeof(ret_hdr));

            usbip_ret_unlink_t ret_ul = {0};
            ret_ul.status = usbip_hton32s(USBIP_STATUS_ECONNRESET);
            myvh_send_all(sock, &ret_ul, sizeof(ret_ul));
            break; /* client detached */

        } else {
            LOG_WARN("session", "Unknown URB command 0x%08X", hdr.command);
            break;
        }
    }

    free(buf);
}

/* ── Public entry point ────────────────────────────────────────────────────── */

void usbip_session_handle(SOCKET                    sock,
                          const char               *peer_addr,
                          const server_config_t    *cfg,
                          const myvh_device_list_t *dev_list)
{
    myvh_set_tcp_nodelay(sock);
    myvh_set_keepalive(sock, 30, 10, 3);

    /* Read opcode header: version(2) + code(2) + status(4) = 8 bytes */
    struct { uint16_t version; uint16_t code; uint32_t status; } op_hdr = {0};
    if (myvh_recv_all(sock, &op_hdr, sizeof(op_hdr)) != 0) goto done;

    uint16_t code = ntohs(op_hdr.code);

    /* ── OP_REQ_DEVLIST ── */
    if (code == USBIP_OP_REQ_DEVLIST) {
        LOG_INFO("session", "[%s] OP_REQ_DEVLIST", peer_addr);
        send_devlist(sock, dev_list, cfg);
        goto done;
    }

    /* ── OP_REQ_IMPORT ── */
    if (code == USBIP_OP_REQ_IMPORT) {
        char busid[USBIP_BUSID_SIZE] = {0};
        if (myvh_recv_all(sock, busid, sizeof(busid)) != 0) goto done;

        LOG_INFO("session", "[%s] OP_REQ_IMPORT busid=%s", peer_addr, busid);

        const myvh_usb_device_info_t *info =
            myvh_device_list_find_busid(dev_list, busid);

        if (!info) {
            LOG_WARN("session", "Device busid=%s not found", busid);
            send_import_error(sock, (uint32_t)(-USBIP_STATUS_ENODEV));
            goto done;
        }
        if (!server_config_device_allowed(cfg, info->idVendor, info->idProduct)) {
            LOG_WARN("session", "Device %04X:%04X rejected by policy",
                     info->idVendor, info->idProduct);
            send_import_error(sock, (uint32_t)(-USBIP_STATUS_EACCES));
            goto done;
        }

        /* Open with WinUSB */
        myvh_winusb_dev_t *dev = myvh_winusb_open(info->interface_path);
        if (!dev) {
            send_import_error(sock, (uint32_t)(-USBIP_STATUS_ENODEV));
            goto done;
        }

        /* Send success response */
        usbip_op_rep_import_hdr_t rep_hdr = {0};
        rep_hdr.version = usbip_hton16(USBIP_PROTOCOL_VERSION);
        rep_hdr.code    = usbip_hton16(USBIP_OP_REP_IMPORT);
        rep_hdr.status  = 0;
        myvh_send_all(sock, &rep_hdr, sizeof(rep_hdr));

        /* Send device descriptor */
        usbip_usb_device_t d = {0};
        snprintf(d.path, sizeof(d.path), "MyVH\\%s", info->busid);
        strncpy(d.busid, info->busid, sizeof(d.busid) - 1);
        d.busnum    = usbip_hton32(1);
        d.devnum    = usbip_hton32(1);
        d.speed     = usbip_hton32(info->speed);
        d.idVendor  = usbip_hton16(info->idVendor);
        d.idProduct = usbip_hton16(info->idProduct);
        d.bcdDevice = usbip_hton16(info->bcdDevice);
        d.bDeviceClass    = info->bDeviceClass;
        d.bDeviceSubClass = info->bDeviceSubClass;
        d.bDeviceProtocol = info->bDeviceProtocol;
        myvh_send_all(sock, &d, sizeof(d));

        /* Enter URB forwarding loop */
        uint32_t devid = (1 << 16) | 1;
        urb_loop(sock, dev, devid);

        myvh_winusb_close(dev);
        goto done;
    }

    LOG_WARN("session", "[%s] Unknown opcode 0x%04X", peer_addr, code);

done:
    closesocket(sock);
    LOG_INFO("session", "[%s] Session closed", peer_addr);
}
