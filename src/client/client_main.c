/*
 * client_main.c — MyVH-Client entry point
 *
 * Usage:
 *   MyVH-Client.exe --host <server_ip> [--port 3240]
 *                   [--list | --attach <busid>]
 *                   [--config path\to\client.ini]
 *
 * Without --list or --attach: prints available devices and exits.
 * With --attach <busid>: attaches the device and enters the URB
 *   forwarding loop until the device is detached or Ctrl-C.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winsock2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <process.h>

#include "usbip_client.h"
#include "vhci_interface.h"
#include "../common/myvh_log.h"
#include "../common/myvh_socket.h"
#include "../common/usbip_protocol.h"

/* ── Global stop flag ─────────────────────────────────────────────────────── */
static volatile int g_stop = 0;

static void on_sigint(int sig) { (void)sig; g_stop = 1; }

/* ── URB forwarding thread args ───────────────────────────────────────────── */
typedef struct {
    SOCKET         server_sock;   /* import phase socket */
    vhci_handle_t *vhci;
    uint32_t       port_id;
    uint32_t       devid;
    volatile int  *stop_flag;
} urb_fwd_args_t;

/* ── URB forwarding loop ──────────────────────────────────────────────────── */
/* Runs in its own thread: reads URBs from driver, sends to server,
 * receives responses, returns completions to driver. */
static unsigned __stdcall urb_forward_thread(void *arg)
{
    urb_fwd_args_t *a = (urb_fwd_args_t *)arg;

    /* Allocate URB working buffers (64 KB each) */
    const size_t BUF_SZ = 68 * 1024;
    uint8_t *urb_buf  = (uint8_t *)malloc(BUF_SZ);
    uint8_t *data_buf = (uint8_t *)malloc(BUF_SZ);
    if (!urb_buf || !data_buf) goto cleanup;

    uint32_t seqnum = 1;

    while (!*a->stop_flag && !g_stop) {
        /* Get next URB from driver */
        VHCI_URB *urb = (VHCI_URB *)urb_buf;
        int r = vhci_get_urb(a->vhci, urb, (uint32_t)BUF_SZ);
        if (r != 0) break;  /* device unplugged or error */

        /* Forward to server */
        const uint8_t *out_data = (urb->direction == USBIP_DIR_OUT)
            ? urb->buffer : NULL;
        uint32_t out_len = (urb->direction == USBIP_DIR_OUT)
            ? urb->buffer_len : 0;

        if (usbip_client_submit(a->server_sock, seqnum,
                                a->devid, urb->ep, urb->direction,
                                urb->setup, out_data, out_len) != 0)
            break;

        /* Receive response */
        int32_t  status    = 0;
        uint32_t act_len   = 0;
        uint8_t *in_buf    = (urb->direction == USBIP_DIR_IN) ? data_buf : NULL;
        uint32_t in_bufsz  = (urb->direction == USBIP_DIR_IN)
            ? (uint32_t)(BUF_SZ) : 0;

        if (usbip_client_recv_submit(a->server_sock, seqnum,
                                     &status, in_buf, in_bufsz,
                                     &act_len) != 0)
            break;

        /* Build result and return to driver */
        size_t result_sz = offsetof(VHCI_URB_RESULT, buffer) + act_len;
        VHCI_URB_RESULT *res = (VHCI_URB_RESULT *)malloc(result_sz + 1);
        if (!res) break;
        res->urb_id     = urb->urb_id;
        res->status     = status;
        res->actual_len = act_len;
        if (act_len > 0 && in_buf)
            memcpy(res->buffer, in_buf, act_len);

        vhci_complete_urb(a->vhci, res, (uint32_t)result_sz);
        free(res);
        seqnum++;
    }

cleanup:
    free(urb_buf);
    free(data_buf);
    LOG_INFO("client", "URB forwarding thread exited");
    return 0;
}

/* ── main ─────────────────────────────────────────────────────────────────── */
int main(int argc, char *argv[])
{
    const char *host   = NULL;
    uint16_t    port   = USBIP_DEFAULT_TCP_PORT;
    const char *busid  = NULL;
    bool        do_list = false;

    /* Parse arguments */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--host")   == 0 && i+1 < argc) host  = argv[++i];
        else if (strcmp(argv[i], "--port")   == 0 && i+1 < argc) port  = (uint16_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--attach") == 0 && i+1 < argc) busid = argv[++i];
        else if (strcmp(argv[i], "--list")   == 0)               do_list = true;
    }

    if (!host) {
        fprintf(stderr,
            "MyVH-Client v1.0.0\n"
            "Usage: MyVH-Client.exe --host <server> [--port 3240]\n"
            "                       [--list | --attach <busid>]\n");
        return 1;
    }

    myvh_socket_init();
    signal(SIGINT, on_sigint);

    /* ── List mode ── */
    if (do_list || !busid) {
        usbip_remote_list_t list = {0};
        if (usbip_client_list(host, port, &list) != 0) {
            fprintf(stderr, "Failed to get device list from %s:%u\n", host, port);
            return 1;
        }
        printf("Devices on %s:%u\n", host, port);
        printf("%-8s  %-9s  %s\n", "BusID", "VID:PID", "Class");
        for (int i = 0; i < list.count; i++) {
            usbip_remote_device_t *d = &list.devices[i];
            printf("%-8s  %04X:%04X  %02X/%02X/%02X\n",
                   d->busid, d->idVendor, d->idProduct,
                   d->bDeviceClass, d->bDeviceSubClass, d->bDeviceProtocol);
        }
        usbip_remote_list_free(&list);
        if (!busid) { myvh_socket_cleanup(); return 0; }
    }

    /* ── Attach mode ── */
    /* Open VHCI driver */
    vhci_handle_t vhci = { .h = INVALID_HANDLE_VALUE };
    if (vhci_open(&vhci) != 0) {
        fprintf(stderr, "VHCI driver not available.  "
                "Install the driver and try again.\n");
        myvh_socket_cleanup();
        return 1;
    }

    /* Attach device on server */
    usbip_remote_device_t remote_dev = {0};
    SOCKET server_sock = usbip_client_attach(host, port, busid, &remote_dev);
    if (server_sock == INVALID_SOCKET) {
        vhci_close(&vhci);
        myvh_socket_cleanup();
        return 1;
    }

    /* Allocate virtual port */
    int port_id = vhci_port_alloc(&vhci);
    if (port_id < 0) {
        LOG_ERR("client", "Failed to allocate virtual USB port");
        closesocket(server_sock);
        vhci_close(&vhci);
        myvh_socket_cleanup();
        return 1;
    }

    /* Plug virtual device */
    VHCI_DEVICE_DESC desc = {0};
    desc.port_id         = (uint32_t)port_id;
    desc.idVendor        = remote_dev.idVendor;
    desc.idProduct       = remote_dev.idProduct;
    desc.bcdDevice       = remote_dev.bcdDevice;
    desc.bDeviceClass    = remote_dev.bDeviceClass;
    desc.bDeviceSubClass = remote_dev.bDeviceSubClass;
    desc.bDeviceProtocol = remote_dev.bDeviceProtocol;
    desc.speed           = remote_dev.speed;
    desc.num_interfaces  = remote_dev.num_interfaces;

    if (vhci_device_plug(&vhci, &desc) != 0) {
        LOG_ERR("client", "Failed to plug virtual device into driver");
        vhci_port_free(&vhci, (uint32_t)port_id);
        closesocket(server_sock);
        vhci_close(&vhci);
        myvh_socket_cleanup();
        return 1;
    }
    LOG_INFO("client", "Device %04X:%04X plugged on virtual port %d",
             remote_dev.idVendor, remote_dev.idProduct, port_id);

    /* Start URB forwarding thread */
    volatile int fwd_stop = 0;
    urb_fwd_args_t args = {
        .server_sock = server_sock,
        .vhci        = &vhci,
        .port_id     = (uint32_t)port_id,
        .devid       = (1 << 16) | 1,
        .stop_flag   = &fwd_stop
    };
    HANDLE fwd_thread = (HANDLE)_beginthreadex(NULL, 0,
                                               urb_forward_thread,
                                               &args, 0, NULL);

    LOG_INFO("client", "Forwarding URBs.  Press Ctrl-C to detach.");
    while (!g_stop) Sleep(500);

    /* Graceful detach */
    fwd_stop = 1;
    vhci_device_unplug(&vhci, (uint32_t)port_id);
    vhci_port_free(&vhci, (uint32_t)port_id);
    closesocket(server_sock);

    if (fwd_thread) {
        WaitForSingleObject(fwd_thread, 3000);
        CloseHandle(fwd_thread);
    }

    vhci_close(&vhci);
    myvh_socket_cleanup();
    LOG_INFO("client", "Detached");
    return 0;
}
