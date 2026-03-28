/**
 * device_enum.h — Enumerate USB devices on Windows using SetupAPI
 *
 * Provides a snapshot of all currently attached USB devices that:
 *  - Have WinUSB or a compatible generic driver installed, OR
 *  - Match a caller-supplied VID/PID filter.
 *
 * Each enumerated device is described by myvh_usb_device_info_t which
 * carries the information needed to build USB/IP OP_REP_DEVLIST responses
 * and to open the device for URB forwarding.
 */
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Device speed constants (mirrors Linux usbip values) ─────────────────── */
#define USB_SPEED_UNKNOWN  0
#define USB_SPEED_LOW      1
#define USB_SPEED_FULL     2
#define USB_SPEED_HIGH     3
#define USB_SPEED_SUPER    5

#define MYVH_MAX_INTERFACES  32

/* ── Per-device information ───────────────────────────────────────────────── */
typedef struct {
    /* USB/IP busid – synthetic "N-M" string derived from hub port path */
    char    busid[32];
    /* Windows device instance path, e.g.
     * "USB\VID_05C6&PID_9008\5&1A2B3C4D&0&1" */
    char    instance_path[512];
    /* Windows device interface path used with CreateFile() / WinUSB */
    char    interface_path[512];

    uint16_t idVendor;
    uint16_t idProduct;
    uint16_t bcdDevice;

    uint8_t  bDeviceClass;
    uint8_t  bDeviceSubClass;
    uint8_t  bDeviceProtocol;
    uint8_t  bNumConfigurations;
    uint8_t  bConfigurationValue;
    uint8_t  speed;     /* USB_SPEED_* */

    uint8_t  num_interfaces;
    struct {
        uint8_t bInterfaceClass;
        uint8_t bInterfaceSubClass;
        uint8_t bInterfaceProtocol;
    } interfaces[MYVH_MAX_INTERFACES];

    /* Friendly name (e.g. "Qualcomm HS-USB Device") */
    char    friendly_name[256];
} myvh_usb_device_info_t;

/* ── Device list ──────────────────────────────────────────────────────────── */
typedef struct {
    myvh_usb_device_info_t *devices;
    int                     count;
} myvh_device_list_t;

/**
 * Enumerate USB devices accessible via WinUSB.
 *
 * Only devices whose driver is WinUSB (or that expose the WinUSB
 * device interface GUID) are included.  The caller receives a list
 * that must be freed with myvh_device_list_free().
 *
 * @param out  Receives pointer to the allocated list.
 * @return 0 on success, -1 on error.
 */
int myvh_device_list_enumerate(myvh_device_list_t *out);

/** Free a device list previously returned by myvh_device_list_enumerate(). */
void myvh_device_list_free(myvh_device_list_t *list);

/**
 * Look up a device in the list by busid string.
 * Returns pointer into list->devices (valid as long as list lives), or NULL.
 */
const myvh_usb_device_info_t *
myvh_device_list_find_busid(const myvh_device_list_t *list, const char *busid);

/**
 * Refresh a single entry's interface_path (the path can change after
 * the driver is re-bound).  Returns 0 on success.
 */
int myvh_device_refresh_path(myvh_usb_device_info_t *dev);

#ifdef __cplusplus
}
#endif
