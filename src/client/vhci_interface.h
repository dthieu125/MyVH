/**
 * vhci_interface.h — Userspace ↔ vhci.sys IOCTL interface
 *
 * The client executable communicates with the KMDF VHCI driver via
 * DeviceIoControl.  This header defines the shared IOCTL codes and
 * data structures used on both sides of the kernel boundary.
 *
 * IOCTL buffer conventions (all structures are packed):
 *   VHCI_IOCTL_PORT_ALLOC   — IN: nothing  OUT: VHCI_PORT_INFO
 *   VHCI_IOCTL_PORT_FREE    — IN: port_id  OUT: nothing
 *   VHCI_IOCTL_DEVICE_PLUG  — IN: VHCI_DEVICE_DESC  OUT: nothing
 *   VHCI_IOCTL_DEVICE_UNPLUG— IN: port_id  OUT: nothing
 *   VHCI_IOCTL_GET_URB      — IN: nothing  OUT: VHCI_URB (variable length)
 *   VHCI_IOCTL_COMPLETE_URB — IN: VHCI_URB_RESULT    OUT: nothing
 */
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>   /* CTL_CODE, FILE_DEVICE_UNKNOWN, METHOD_*, FILE_ANY_ACCESS */
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Device name ─────────────────────────────────────────────────────────── */
#define VHCI_DEVICE_NAME_USER  "\\\\.\\MyVHCI"

/* ── IOCTL codes ──────────────────────────────────────────────────────────── */
#define VHCI_IOCTL_PORT_ALLOC     CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define VHCI_IOCTL_PORT_FREE      CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define VHCI_IOCTL_DEVICE_PLUG    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define VHCI_IOCTL_DEVICE_UNPLUG  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define VHCI_IOCTL_GET_URB        CTL_CODE(FILE_DEVICE_UNKNOWN, 0x804, METHOD_OUT_DIRECT, FILE_ANY_ACCESS)
#define VHCI_IOCTL_COMPLETE_URB   CTL_CODE(FILE_DEVICE_UNKNOWN, 0x805, METHOD_IN_DIRECT,  FILE_ANY_ACCESS)

/* ── Shared structures (must match driver-side definitions) ──────────────── */
#pragma pack(push, 1)

typedef struct {
    uint32_t port_id;   /* assigned by driver */
} VHCI_PORT_INFO;

typedef struct {
    uint32_t port_id;

    uint16_t idVendor;
    uint16_t idProduct;
    uint16_t bcdDevice;

    uint8_t  bDeviceClass;
    uint8_t  bDeviceSubClass;
    uint8_t  bDeviceProtocol;
    uint8_t  bNumConfigurations;
    uint8_t  speed;             /* USB_SPEED_* */
    uint8_t  num_interfaces;

    struct {
        uint8_t bInterfaceClass;
        uint8_t bInterfaceSubClass;
        uint8_t bInterfaceProtocol;
        uint8_t reserved;
    } interfaces[32];
} VHCI_DEVICE_DESC;

typedef struct {
    uint32_t urb_id;      /* driver-assigned unique ID for this URB */
    uint32_t port_id;

    uint8_t  ep;
    uint8_t  direction;   /* 0=OUT, 1=IN */
    uint8_t  type;        /* 0=control 1=bulk 2=interrupt 3=iso */
    uint8_t  reserved;

    uint8_t  setup[8];    /* control setup packet */
    uint32_t buffer_len;
    uint8_t  buffer[1];   /* variable-length data (OUT only) */
} VHCI_URB;

typedef struct {
    uint32_t urb_id;
    int32_t  status;       /* 0=OK, negative Linux errno */
    uint32_t actual_len;
    uint8_t  buffer[1];    /* IN data (actual_len bytes) */
} VHCI_URB_RESULT;

#pragma pack(pop)

/* ── Handle wrapper ──────────────────────────────────────────────────────── */
typedef struct {
    HANDLE h;
} vhci_handle_t;

/**
 * Open the VHCI driver device.
 * Returns 0 on success or -1 if the driver is not installed.
 */
int  vhci_open(vhci_handle_t *out);

/** Close the VHCI driver handle. */
void vhci_close(vhci_handle_t *vhci);

/**
 * Allocate a virtual USB port in the driver.
 * Returns the port_id (>0) or -1 on failure.
 */
int vhci_port_alloc(vhci_handle_t *vhci);

/** Release a virtual port. */
int vhci_port_free(vhci_handle_t *vhci, uint32_t port_id);

/**
 * Plug a virtual USB device into the allocated port.
 * The OS will enumerate it and load drivers.
 */
int vhci_device_plug(vhci_handle_t *vhci, const VHCI_DEVICE_DESC *desc);

/** Unplug the virtual USB device from a port. */
int vhci_device_unplug(vhci_handle_t *vhci, uint32_t port_id);

/**
 * Block until the driver has a URB ready for forwarding.
 * 'buf' must be large enough (suggest 64 KB + sizeof(VHCI_URB)).
 * Returns 0 on success, -1 on error, 1 if device was unplugged.
 */
int vhci_get_urb(vhci_handle_t *vhci, VHCI_URB *buf, uint32_t buf_size);

/**
 * Return a completed URB result to the driver so it can complete
 * the IRP and wake the requesting driver/app.
 */
int vhci_complete_urb(vhci_handle_t *vhci,
                      const VHCI_URB_RESULT *result, uint32_t result_size);

#ifdef __cplusplus
}
#endif
