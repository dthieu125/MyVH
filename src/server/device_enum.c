/*
 * device_enum.c — USB device enumeration via SetupAPI + WinUSB
 *
 * Strategy:
 *  1. Iterate the WinUSB device interface class GUID to find devices
 *     already bound to WinUSB.sys.
 *  2. For each device, query registry/SetupAPI for VID/PID, instance path,
 *     speed, and interface descriptors.
 *  3. Build a synthetic busid from the device instance path's numeric suffix.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <winusb.h>
#include <usbiodef.h>   /* GUID_DEVINTERFACE_USB_DEVICE */
/* USB_DEVICE_SPEED (UsbLowSpeed/UsbFullSpeed/etc.) comes from usbspec.h via winusb.h */
#include <cfgmgr32.h>
#include <devpkey.h>

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "device_enum.h"
#include "../common/myvh_log.h"

#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "winusb.lib")
#pragma comment(lib, "cfgmgr32.lib")

/* ── WinUSB device interface GUID ─────────────────────────────────────────── */
/* {A5DCBF10-6530-11D2-901F-00C04FB951ED} — USB device interface class */
static const GUID GUID_DEVINTERFACE_USB_WINUSB =
    { 0xA5DCBF10, 0x6530, 0x11D2,
      { 0x90, 0x1F, 0x00, 0xC0, 0x4F, 0xB9, 0x51, 0xED } };

/* ── Internal helpers ─────────────────────────────────────────────────────── */

/* Parse "VID_XXXX&PID_XXXX" from device instance path */
static bool parse_vid_pid(const char *path, uint16_t *vid, uint16_t *pid)
{
    const char *v = strstr(path, "VID_");
    const char *p = strstr(path, "PID_");
    if (!v || !p) return false;
    *vid = (uint16_t)strtoul(v + 4, NULL, 16);
    *pid = (uint16_t)strtoul(p + 4, NULL, 16);
    return true;
}

/* Build a synthetic "busN-portM" busid from the instance path's
 * hub/port numbers embedded in the hardware ID (best-effort). */
static void make_busid(const char *instance_path, int index, char *out, size_t sz)
{
    /* Extract last numeric component e.g. "5&1A2B3C4D&0&1" → port 1 */
    const char *last_amp = strrchr(instance_path, '&');
    int port = 0;
    if (last_amp) port = atoi(last_amp + 1);
    snprintf(out, sz, "1-%d", port > 0 ? port : (index + 1));
}

/* Query a registry string value from SP_DEVINFO_DATA */
static bool query_reg_string(HDEVINFO set, SP_DEVINFO_DATA *did,
                             DWORD prop, char *buf, DWORD bufsz)
{
    DWORD type = 0, actual = 0;
    return SetupDiGetDeviceRegistryPropertyA(set, did, prop,
               &type, (PBYTE)buf, bufsz, &actual) != FALSE;
}

/* Open the device via WinUSB and read descriptors */
static bool read_usb_descriptors(const char *iface_path,
                                 myvh_usb_device_info_t *dev)
{
    HANDLE h = CreateFileA(iface_path,
                           GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        LOG_DBG("enum", "CreateFile(%s) failed: %lu", iface_path, GetLastError());
        return false;
    }

    WINUSB_INTERFACE_HANDLE wh = NULL;
    if (!WinUsb_Initialize(h, &wh)) {
        LOG_DBG("enum", "WinUsb_Initialize failed: %lu", GetLastError());
        CloseHandle(h);
        return false;
    }

    /* ── Device descriptor ── */
    USB_DEVICE_DESCRIPTOR dd = {0};
    ULONG transferred = 0;
    WinUsb_GetDescriptor(wh, USB_DEVICE_DESCRIPTOR_TYPE, 0, 0,
                         (PUCHAR)&dd, sizeof(dd), &transferred);
    if (transferred >= sizeof(dd)) {
        dev->idVendor        = dd.idVendor;
        dev->idProduct       = dd.idProduct;
        dev->bcdDevice       = dd.bcdDevice;
        dev->bDeviceClass    = dd.bDeviceClass;
        dev->bDeviceSubClass = dd.bDeviceSubClass;
        dev->bDeviceProtocol = dd.bDeviceProtocol;
        dev->bNumConfigurations = dd.bNumConfigurations;
    }

    /* ── Configuration descriptor (for interface count) ── */
    USB_CONFIGURATION_DESCRIPTOR cd = {0};
    WinUsb_GetDescriptor(wh, USB_CONFIGURATION_DESCRIPTOR_TYPE, 0, 0,
                         (PUCHAR)&cd, sizeof(cd), &transferred);
    if (transferred >= sizeof(cd)) {
        dev->bConfigurationValue = cd.bConfigurationValue;
    }

    /* ── Per-interface class from WinUSB pipe info ── */
    UCHAR num_alt = 0;
    WinUsb_QueryDeviceInformation(wh, DEVICE_SPEED, &transferred,
                                  (PVOID)&num_alt);
    /* Speed is returned as a USB_DEVICE_SPEED byte */
    USB_DEVICE_SPEED spd = (USB_DEVICE_SPEED)num_alt;
    switch (spd) {
        case UsbLowSpeed:    dev->speed = USB_SPEED_LOW;   break;
        case UsbFullSpeed:   dev->speed = USB_SPEED_FULL;  break;
        case UsbHighSpeed:   dev->speed = USB_SPEED_HIGH;  break;
        default:             dev->speed = USB_SPEED_FULL;  break;
    }

    /* ── Enumerate interfaces ── */
    UCHAR iface_idx = 0;
    WINUSB_INTERFACE_HANDLE ih = wh;
    dev->num_interfaces = 0;
    do {
        USB_INTERFACE_DESCRIPTOR id = {0};
        if (!WinUsb_QueryInterfaceSettings(ih, 0, &id)) break;
        if (dev->num_interfaces < MYVH_MAX_INTERFACES) {
            dev->interfaces[dev->num_interfaces].bInterfaceClass    = id.bInterfaceClass;
            dev->interfaces[dev->num_interfaces].bInterfaceSubClass = id.bInterfaceSubClass;
            dev->interfaces[dev->num_interfaces].bInterfaceProtocol = id.bInterfaceProtocol;
            dev->num_interfaces++;
        }
        iface_idx++;
        ih = NULL;
        if (!WinUsb_GetAssociatedInterface(wh, iface_idx, &ih)) break;
    } while (ih);

    WinUsb_Free(wh);
    CloseHandle(h);
    return true;
}

/* ── Public API ───────────────────────────────────────────────────────────── */

int myvh_device_list_enumerate(myvh_device_list_t *out)
{
    if (!out) return -1;
    memset(out, 0, sizeof(*out));

    HDEVINFO set = SetupDiGetClassDevsA(
        &GUID_DEVINTERFACE_USB_WINUSB, NULL, NULL,
        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);

    if (set == INVALID_HANDLE_VALUE) {
        LOG_ERR("enum", "SetupDiGetClassDevs failed: %lu", GetLastError());
        return -1;
    }

    /* First pass: count */
    int count = 0;
    SP_DEVICE_INTERFACE_DATA iface_data = { .cbSize = sizeof(iface_data) };
    while (SetupDiEnumDeviceInterfaces(set, NULL, &GUID_DEVINTERFACE_USB_WINUSB,
                                       count, &iface_data))
        count++;

    if (count == 0) {
        SetupDiDestroyDeviceInfoList(set);
        return 0;
    }

    out->devices = (myvh_usb_device_info_t *)
        calloc(count, sizeof(myvh_usb_device_info_t));
    if (!out->devices) {
        SetupDiDestroyDeviceInfoList(set);
        return -1;
    }

    /* Second pass: fill */
    int filled = 0;
    for (int i = 0; i < count; i++) {
        iface_data.cbSize = sizeof(iface_data);
        if (!SetupDiEnumDeviceInterfaces(set, NULL, &GUID_DEVINTERFACE_USB_WINUSB,
                                         i, &iface_data))
            break;

        /* Get detail (interface path) */
        DWORD detail_sz = 0;
        SetupDiGetDeviceInterfaceDetailA(set, &iface_data, NULL, 0, &detail_sz, NULL);
        if (!detail_sz) continue;

        SP_DEVICE_INTERFACE_DETAIL_DATA_A *detail =
            (SP_DEVICE_INTERFACE_DETAIL_DATA_A *)malloc(detail_sz);
        if (!detail) continue;
        detail->cbSize = sizeof(*detail);

        SP_DEVINFO_DATA dev_info = { .cbSize = sizeof(dev_info) };
        if (!SetupDiGetDeviceInterfaceDetailA(set, &iface_data, detail,
                                              detail_sz, NULL, &dev_info)) {
            free(detail);
            continue;
        }

        myvh_usb_device_info_t *d = &out->devices[filled];

        /* Instance path */
        char inst[512] = {0};
        CM_Get_Device_IDA(dev_info.DevInst, inst, sizeof(inst), 0);
        strncpy(d->instance_path, inst, sizeof(d->instance_path) - 1);

        /* Interface path */
        strncpy(d->interface_path, detail->DevicePath,
                sizeof(d->interface_path) - 1);
        free(detail);

        /* Friendly name */
        query_reg_string(set, &dev_info, SPDRP_FRIENDLYNAME,
                         d->friendly_name, sizeof(d->friendly_name));
        if (!d->friendly_name[0])
            query_reg_string(set, &dev_info, SPDRP_DEVICEDESC,
                             d->friendly_name, sizeof(d->friendly_name));

        /* VID / PID from instance path */
        parse_vid_pid(inst, &d->idVendor, &d->idProduct);

        /* Busid (synthetic) */
        make_busid(inst, filled, d->busid, sizeof(d->busid));

        /* USB descriptors (may fail if device busy/not accessible) */
        read_usb_descriptors(d->interface_path, d);

        LOG_DBG("enum", "Found device: %s  VID=%04X PID=%04X  busid=%s",
                d->friendly_name, d->idVendor, d->idProduct, d->busid);

        filled++;
    }

    out->count = filled;
    SetupDiDestroyDeviceInfoList(set);
    LOG_INFO("enum", "Enumerated %d USB device(s)", filled);
    return 0;
}

void myvh_device_list_free(myvh_device_list_t *list)
{
    if (!list) return;
    free(list->devices);
    list->devices = NULL;
    list->count   = 0;
}

const myvh_usb_device_info_t *
myvh_device_list_find_busid(const myvh_device_list_t *list, const char *busid)
{
    if (!list || !busid) return NULL;
    for (int i = 0; i < list->count; i++)
        if (strcmp(list->devices[i].busid, busid) == 0)
            return &list->devices[i];
    return NULL;
}

int myvh_device_refresh_path(myvh_usb_device_info_t *dev)
{
    if (!dev) return -1;
    /* Re-enumerate and update interface_path for this instance */
    myvh_device_list_t fresh = {0};
    if (myvh_device_list_enumerate(&fresh) != 0) return -1;
    int ret = -1;
    for (int i = 0; i < fresh.count; i++) {
        if (strcmp(fresh.devices[i].instance_path, dev->instance_path) == 0) {
            strncpy(dev->interface_path, fresh.devices[i].interface_path,
                    sizeof(dev->interface_path) - 1);
            ret = 0;
            break;
        }
    }
    myvh_device_list_free(&fresh);
    return ret;
}
