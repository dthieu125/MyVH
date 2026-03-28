/*
 * winusb_ops.c — WinUSB I/O implementation
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winusb.h>
#include <usbioctl.h>

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "winusb_ops.h"
#include "../common/myvh_log.h"

#pragma comment(lib, "winusb.lib")

/* ── Device handle internals ──────────────────────────────────────────────── */
struct myvh_winusb_dev {
    HANDLE                   file_handle;
    WINUSB_INTERFACE_HANDLE  winusb_handle;
    /* Associated interface handles for multi-interface devices */
    WINUSB_INTERFACE_HANDLE  extra_interfaces[8];
    int                      num_extra;
};

/* ── Open / Close ─────────────────────────────────────────────────────────── */

myvh_winusb_dev_t *myvh_winusb_open(const char *interface_path)
{
    if (!interface_path) return NULL;

    HANDLE fh = CreateFileA(interface_path,
                            GENERIC_READ | GENERIC_WRITE,
                            FILE_SHARE_READ | FILE_SHARE_WRITE,
                            NULL,
                            OPEN_EXISTING,
                            FILE_FLAG_OVERLAPPED,
                            NULL);
    if (fh == INVALID_HANDLE_VALUE) {
        LOG_ERR("winusb", "CreateFile(%s) failed: %lu",
                interface_path, GetLastError());
        return NULL;
    }

    WINUSB_INTERFACE_HANDLE wh = NULL;
    if (!WinUsb_Initialize(fh, &wh)) {
        LOG_ERR("winusb", "WinUsb_Initialize failed: %lu", GetLastError());
        CloseHandle(fh);
        return NULL;
    }

    myvh_winusb_dev_t *dev = (myvh_winusb_dev_t *)calloc(1, sizeof(*dev));
    if (!dev) {
        WinUsb_Free(wh);
        CloseHandle(fh);
        return NULL;
    }
    dev->file_handle   = fh;
    dev->winusb_handle = wh;

    /* Associate extra interfaces (for composite devices) */
    for (int i = 0; i < 8; i++) {
        WINUSB_INTERFACE_HANDLE ih = NULL;
        if (!WinUsb_GetAssociatedInterface(wh, (UCHAR)i, &ih)) break;
        dev->extra_interfaces[dev->num_extra++] = ih;
    }

    LOG_DBG("winusb", "Opened device: %s (%d extra iface(s))",
            interface_path, dev->num_extra);
    return dev;
}

void myvh_winusb_close(myvh_winusb_dev_t *dev)
{
    if (!dev) return;
    for (int i = 0; i < dev->num_extra; i++)
        WinUsb_Free(dev->extra_interfaces[i]);
    WinUsb_Free(dev->winusb_handle);
    CloseHandle(dev->file_handle);
    free(dev);
}

/* ── Error mapping ────────────────────────────────────────────────────────── */

int32_t myvh_win_error_to_linux(DWORD win_error)
{
    switch (win_error) {
        case NO_ERROR:                    return 0;
        case ERROR_FILE_NOT_FOUND:        return -2;   /* ENOENT */
        case ERROR_ACCESS_DENIED:         return -13;  /* EACCES */
        case ERROR_DEVICE_NOT_CONNECTED:  return -19;  /* ENODEV */
        case ERROR_NOT_SUPPORTED:         return -95;  /* EOPNOTSUPP */
        case ERROR_OPERATION_ABORTED:     return -104; /* ECONNRESET */
        case ERROR_SEM_TIMEOUT:           return -110; /* ETIMEDOUT */
        case ERROR_BROKEN_PIPE:           return -32;  /* EPIPE */
        case ERROR_NO_SYSTEM_RESOURCES:   return -12;  /* ENOMEM */
        case ERROR_INSUFFICIENT_BUFFER:   return -7;   /* E2BIG */
        default:                          return -5;   /* EIO */
    }
}

/* ── Find the WinUSB interface handle for a given endpoint ───────────────── */

static WINUSB_INTERFACE_HANDLE find_iface_for_ep(myvh_winusb_dev_t *dev,
                                                  UCHAR ep)
{
    /* Endpoint 0 always uses the main handle */
    if (ep == 0) return dev->winusb_handle;

    /* Check each associated interface */
    /* Simple heuristic: iterate pipe policies on each interface */
    USB_PIPE_INFORMATION pi = {0};
    for (int i = -1; i < dev->num_extra; i++) {
        WINUSB_INTERFACE_HANDLE h = (i < 0)
            ? dev->winusb_handle
            : dev->extra_interfaces[i];
        UCHAR idx = 0;
        while (WinUsb_QueryPipe(h, 0, idx++, &pi)) {
            if (pi.PipeId == ep) return h;
        }
    }
    return dev->winusb_handle; /* fallback */
}

/* ── Transfer implementation ──────────────────────────────────────────────── */

int myvh_winusb_transfer(myvh_winusb_dev_t *dev,
                          myvh_transfer_t   *xfer,
                          DWORD              timeout_ms)
{
    if (!dev || !xfer) return -1;
    xfer->actual_len = 0;
    xfer->status     = 0;

    WINUSB_INTERFACE_HANDLE ih = find_iface_for_ep(dev, xfer->ep);

    /* Set pipe timeout */
    if (timeout_ms > 0) {
        WinUsb_SetPipePolicy(ih, xfer->ep, PIPE_TRANSFER_TIMEOUT,
                             sizeof(timeout_ms), &timeout_ms);
    }

    BOOL  ok         = FALSE;
    ULONG transferred = 0;

    if (xfer->type == MYVH_XFER_CONTROL) {
        /* Control transfer */
        WINUSB_SETUP_PACKET pkt = {0};
        memcpy(&pkt, xfer->setup, sizeof(pkt));

        ok = WinUsb_ControlTransfer(dev->winusb_handle,
                                    pkt,
                                    xfer->buffer,
                                    xfer->buffer_len,
                                    &transferred,
                                    NULL);
    } else if (xfer->direction == 1 /* IN */) {
        ok = WinUsb_ReadPipe(ih, xfer->ep,
                             xfer->buffer, xfer->buffer_len,
                             &transferred, NULL);
    } else {
        ok = WinUsb_WritePipe(ih, xfer->ep,
                              xfer->buffer, xfer->buffer_len,
                              &transferred, NULL);
    }

    if (!ok) {
        DWORD err = GetLastError();
        xfer->status = myvh_win_error_to_linux(err);
        LOG_DBG("winusb", "Transfer ep=0x%02x failed: Win32=%lu linux=%d",
                xfer->ep, err, xfer->status);
        return -1;
    }

    xfer->actual_len = transferred;
    return 0;
}

int myvh_winusb_abort(myvh_winusb_dev_t *dev, uint8_t ep)
{
    if (!dev) return -1;
    WINUSB_INTERFACE_HANDLE ih = find_iface_for_ep(dev, ep);
    if (!WinUsb_AbortPipe(ih, ep)) {
        LOG_DBG("winusb", "AbortPipe(0x%02x) failed: %lu", ep, GetLastError());
        return -1;
    }
    return 0;
}
