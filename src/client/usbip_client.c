/*
 * usbip_client.c — USB/IP client protocol implementation
 */
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "usbip_client.h"
#include "../common/usbip_protocol.h"
#include "../common/myvh_log.h"
#include "../common/myvh_socket.h"

/* ── Internal: connect to server ─────────────────────────────────────────── */
static SOCKET connect_to_server(const char *host, uint16_t port)
{
    char port_str[8];
    snprintf(port_str, sizeof(port_str), "%u", port);

    struct addrinfo hints = {0};
    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    struct addrinfo *res = NULL;
    if (getaddrinfo(host, port_str, &hints, &res) != 0 || !res) {
        LOG_ERR("client", "getaddrinfo(%s) failed: %d", host, WSAGetLastError());
        return INVALID_SOCKET;
    }

    SOCKET s = INVALID_SOCKET;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        if (connect(s, ai->ai_addr, (int)ai->ai_addrlen) == 0) break;
        closesocket(s);
        s = INVALID_SOCKET;
    }
    freeaddrinfo(res);

    if (s == INVALID_SOCKET) {
        LOG_ERR("client", "Cannot connect to %s:%u", host, port);
        return INVALID_SOCKET;
    }

    myvh_set_tcp_nodelay(s);
    return s;
}

/* ── usbip_client_list ────────────────────────────────────────────────────── */
int usbip_client_list(const char          *host,
                      uint16_t             port,
                      usbip_remote_list_t *out)
{
    if (!host || !out) return -1;
    memset(out, 0, sizeof(*out));

    SOCKET s = connect_to_server(host, port);
    if (s == INVALID_SOCKET) return -1;

    /* Send OP_REQ_DEVLIST */
    usbip_op_req_devlist_t req = {0};
    req.version = usbip_hton16(USBIP_PROTOCOL_VERSION);
    req.code    = usbip_hton16(USBIP_OP_REQ_DEVLIST);
    if (myvh_send_all(s, &req, sizeof(req)) != 0) goto fail;

    /* Receive header */
    usbip_op_rep_devlist_hdr_t hdr = {0};
    if (myvh_recv_all(s, &hdr, sizeof(hdr)) != 0) goto fail;
    if (usbip_ntoh32(hdr.status) != 0) {
        LOG_ERR("client", "Server returned devlist error: %u", usbip_ntoh32(hdr.status));
        goto fail;
    }

    uint32_t count = usbip_ntoh32(hdr.num_exported);
    LOG_INFO("client", "Server %s:%u has %u device(s)", host, port, count);

    if (count == 0) {
        closesocket(s);
        return 0;
    }

    out->devices = (usbip_remote_device_t *)
        calloc(count, sizeof(usbip_remote_device_t));
    if (!out->devices) goto fail;

    for (uint32_t i = 0; i < count; i++) {
        usbip_usb_device_t d = {0};
        if (myvh_recv_all(s, &d, sizeof(d)) != 0) goto fail;
        usbip_usb_device_ntoh(&d);

        usbip_remote_device_t *r = &out->devices[i];
        strncpy(r->busid, d.busid, sizeof(r->busid) - 1);
        strncpy(r->path,  d.path,  sizeof(r->path)  - 1);
        r->idVendor      = d.idVendor;
        r->idProduct     = d.idProduct;
        r->bcdDevice     = d.bcdDevice;
        r->bDeviceClass  = d.bDeviceClass;
        r->bDeviceSubClass = d.bDeviceSubClass;
        r->bDeviceProtocol = d.bDeviceProtocol;
        r->speed         = (uint8_t)d.speed;
        r->num_interfaces = d.bNumInterfaces;

        LOG_INFO("client", "  [%s] %04X:%04X  class=%02X speed=%u",
                 r->busid, r->idVendor, r->idProduct, r->bDeviceClass, r->speed);

        /* Read and discard per-interface descriptors */
        for (uint8_t j = 0; j < d.bNumInterfaces; j++) {
            usbip_usb_interface_t iface = {0};
            if (myvh_recv_all(s, &iface, sizeof(iface)) != 0) goto fail;
        }
    }

    out->count = (int)count;
    closesocket(s);
    return 0;

fail:
    closesocket(s);
    usbip_remote_list_free(out);
    return -1;
}

void usbip_remote_list_free(usbip_remote_list_t *list)
{
    if (!list) return;
    free(list->devices);
    list->devices = NULL;
    list->count   = 0;
}

/* ── usbip_client_attach ──────────────────────────────────────────────────── */
SOCKET usbip_client_attach(const char            *host,
                            uint16_t               port,
                            const char            *busid,
                            usbip_remote_device_t *dev_out)
{
    SOCKET s = connect_to_server(host, port);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;

    /* Send OP_REQ_IMPORT */
    usbip_op_req_import_t req = {0};
    req.version = usbip_hton16(USBIP_PROTOCOL_VERSION);
    req.code    = usbip_hton16(USBIP_OP_REQ_IMPORT);
    strncpy(req.busid, busid, sizeof(req.busid) - 1);
    if (myvh_send_all(s, &req, sizeof(req)) != 0) goto fail;

    /* Receive header */
    usbip_op_rep_import_hdr_t rep = {0};
    if (myvh_recv_all(s, &rep, sizeof(rep)) != 0) goto fail;
    uint32_t status = usbip_ntoh32(rep.status);
    if (status != 0) {
        LOG_ERR("client", "Import rejected: status=%u", status);
        goto fail;
    }

    /* Receive device descriptor */
    usbip_usb_device_t d = {0};
    if (myvh_recv_all(s, &d, sizeof(d)) != 0) goto fail;
    usbip_usb_device_ntoh(&d);

    if (dev_out) {
        strncpy(dev_out->busid, d.busid, sizeof(dev_out->busid) - 1);
        dev_out->idVendor   = d.idVendor;
        dev_out->idProduct  = d.idProduct;
        dev_out->bcdDevice  = d.bcdDevice;
        dev_out->speed      = (uint8_t)d.speed;
        dev_out->bDeviceClass    = d.bDeviceClass;
        dev_out->bDeviceSubClass = d.bDeviceSubClass;
        dev_out->bDeviceProtocol = d.bDeviceProtocol;
    }
    LOG_INFO("client", "Attached %s (VID=%04X PID=%04X) from %s:%u",
             d.busid, d.idVendor, d.idProduct, host, port);
    return s;

fail:
    closesocket(s);
    return INVALID_SOCKET;
}

/* ── URB submission ───────────────────────────────────────────────────────── */
int usbip_client_submit(SOCKET sock,
                        uint32_t seqnum,
                        uint32_t devid,
                        uint8_t  ep,
                        uint8_t  direction,
                        const uint8_t *setup,
                        const uint8_t *out_data,
                        uint32_t       out_len)
{
    usbip_header_basic_t hdr = {0};
    hdr.command   = usbip_hton32(USBIP_CMD_SUBMIT);
    hdr.seqnum    = usbip_hton32(seqnum);
    hdr.devid     = usbip_hton32(devid);
    hdr.direction = usbip_hton32(direction);
    hdr.ep        = usbip_hton32(ep);
    if (myvh_send_all(sock, &hdr, sizeof(hdr)) != 0) return -1;

    usbip_cmd_submit_t sub = {0};
    sub.transfer_flags         = 0;
    sub.transfer_buffer_length = usbip_hton32s((int32_t)out_len);
    sub.start_frame            = 0;
    sub.number_of_packets      = usbip_hton32s(-1);
    sub.interval               = 0;
    if (setup) memcpy(sub.setup, setup, 8);
    if (myvh_send_all(sock, &sub, sizeof(sub)) != 0) return -1;

    if (direction == USBIP_DIR_OUT && out_data && out_len > 0)
        if (myvh_send_all(sock, out_data, out_len) != 0) return -1;

    return 0;
}

int usbip_client_recv_submit(SOCKET   sock,
                              uint32_t expected_seqnum,
                              int32_t *status_out,
                              uint8_t *buf,
                              uint32_t max_in_len,
                              uint32_t *actual_len_out)
{
    usbip_header_basic_t hdr = {0};
    if (myvh_recv_all(sock, &hdr, sizeof(hdr)) != 0) return -1;
    usbip_header_basic_ntoh(&hdr);

    if (hdr.command != USBIP_RET_SUBMIT) {
        LOG_ERR("client", "Expected RET_SUBMIT, got 0x%08X", hdr.command);
        return -1;
    }
    if (hdr.seqnum != expected_seqnum) {
        LOG_ERR("client", "seqnum mismatch: expected %u got %u",
                expected_seqnum, hdr.seqnum);
        return -1;
    }

    usbip_ret_submit_t ret = {0};
    if (myvh_recv_all(sock, &ret, sizeof(ret)) != 0) return -1;

    int32_t  status  = usbip_ntoh32s(ret.status);
    uint32_t act_len = (uint32_t)usbip_ntoh32s(ret.actual_length);

    if (status_out)      *status_out      = status;
    if (actual_len_out)  *actual_len_out  = act_len;

    if (act_len > 0 && buf) {
        uint32_t to_read = act_len < max_in_len ? act_len : max_in_len;
        if (myvh_recv_all(sock, buf, to_read) != 0) return -1;
        /* Drain excess bytes if buffer was too small */
        if (act_len > max_in_len) {
            uint8_t drain[256];
            uint32_t left = act_len - max_in_len;
            while (left > 0) {
                uint32_t chunk = left < sizeof(drain) ? left : sizeof(drain);
                if (myvh_recv_all(sock, drain, chunk) != 0) return -1;
                left -= chunk;
            }
        }
    }
    return 0;
}

int usbip_client_unlink(SOCKET sock, uint32_t seqnum,
                        uint32_t cancel_seqnum, uint32_t devid)
{
    usbip_header_basic_t hdr = {0};
    hdr.command = usbip_hton32(USBIP_CMD_UNLINK);
    hdr.seqnum  = usbip_hton32(seqnum);
    hdr.devid   = usbip_hton32(devid);
    if (myvh_send_all(sock, &hdr, sizeof(hdr)) != 0) return -1;

    usbip_cmd_unlink_t ul = {0};
    ul.seqnum = usbip_hton32(cancel_seqnum);
    return myvh_send_all(sock, &ul, sizeof(ul));
}
