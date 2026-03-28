/*
 * vhci_interface.c — Userspace side of the VHCI driver IOCTL interface
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>

#include "vhci_interface.h"
#include "../common/myvh_log.h"

/* ── Open / Close ─────────────────────────────────────────────────────────── */

int vhci_open(vhci_handle_t *out)
{
    if (!out) return -1;
    out->h = CreateFileA(VHCI_DEVICE_NAME_USER,
                         GENERIC_READ | GENERIC_WRITE,
                         0, NULL,
                         OPEN_EXISTING,
                         FILE_FLAG_OVERLAPPED,
                         NULL);
    if (out->h == INVALID_HANDLE_VALUE) {
        LOG_ERR("vhci", "Cannot open " VHCI_DEVICE_NAME_USER
                " (error %lu) — is the driver installed?", GetLastError());
        return -1;
    }
    LOG_INFO("vhci", "Opened VHCI driver handle");
    return 0;
}

void vhci_close(vhci_handle_t *vhci)
{
    if (!vhci || vhci->h == INVALID_HANDLE_VALUE) return;
    CloseHandle(vhci->h);
    vhci->h = INVALID_HANDLE_VALUE;
}

/* ── Generic IOCTL helper ─────────────────────────────────────────────────── */
static int do_ioctl(HANDLE h, DWORD code,
                    void *in, DWORD in_sz,
                    void *out, DWORD out_sz,
                    DWORD *returned)
{
    DWORD bytes = 0;
    if (!DeviceIoControl(h, code, in, in_sz, out, out_sz, &bytes, NULL)) {
        LOG_ERR("vhci", "DeviceIoControl(0x%08lX) failed: %lu", code, GetLastError());
        return -1;
    }
    if (returned) *returned = bytes;
    return 0;
}

/* ── Port management ──────────────────────────────────────────────────────── */

int vhci_port_alloc(vhci_handle_t *vhci)
{
    VHCI_PORT_INFO info = {0};
    DWORD returned = 0;
    if (do_ioctl(vhci->h, VHCI_IOCTL_PORT_ALLOC,
                 NULL, 0, &info, sizeof(info), &returned) != 0)
        return -1;
    LOG_DBG("vhci", "Allocated port %u", info.port_id);
    return (int)info.port_id;
}

int vhci_port_free(vhci_handle_t *vhci, uint32_t port_id)
{
    return do_ioctl(vhci->h, VHCI_IOCTL_PORT_FREE,
                    &port_id, sizeof(port_id),
                    NULL, 0, NULL);
}

int vhci_device_plug(vhci_handle_t *vhci, const VHCI_DEVICE_DESC *desc)
{
    return do_ioctl(vhci->h, VHCI_IOCTL_DEVICE_PLUG,
                    (void *)desc, sizeof(*desc),
                    NULL, 0, NULL);
}

int vhci_device_unplug(vhci_handle_t *vhci, uint32_t port_id)
{
    return do_ioctl(vhci->h, VHCI_IOCTL_DEVICE_UNPLUG,
                    &port_id, sizeof(port_id),
                    NULL, 0, NULL);
}

int vhci_get_urb(vhci_handle_t *vhci, VHCI_URB *buf, uint32_t buf_size)
{
    DWORD returned = 0;
    if (do_ioctl(vhci->h, VHCI_IOCTL_GET_URB,
                 NULL, 0, buf, buf_size, &returned) != 0)
        return -1;
    if (returned == 0)
        return 1; /* device unplugged / no URB */
    return 0;
}

int vhci_complete_urb(vhci_handle_t *vhci,
                      const VHCI_URB_RESULT *result, uint32_t result_size)
{
    return do_ioctl(vhci->h, VHCI_IOCTL_COMPLETE_URB,
                    (void *)result, result_size,
                    NULL, 0, NULL);
}
