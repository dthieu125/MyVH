/**
 * usbip_protocol.h
 *
 * USB/IP protocol definitions (version 1.1.1 / 0x0111).
 * Reference: https://docs.kernel.org/usb/usbip_protocol.html
 *
 * All multi-byte fields on the wire are BIG-ENDIAN (network byte order).
 * Use the usbip_htonX / usbip_ntohX helpers defined below for conversion.
 */
#pragma once

#include <stdint.h>
#include <stddef.h>

#ifdef _WIN32
#   include <winsock2.h>   /* htons / htonl / ntohs / ntohl */
#else
#   include <arpa/inet.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ── Constants ─────────────────────────────────────────────────────────────── */

#define USBIP_DEFAULT_TCP_PORT   3240
#define USBIP_PROTOCOL_VERSION   0x0111   /* 1.1.1 */

/* Export / import opcodes (high 16-bit = 0x8000 for request) */
#define USBIP_OP_REQUEST         0x8000
#define USBIP_OP_DEVLIST         0x0005
#define USBIP_OP_IMPORT          0x0003

#define USBIP_OP_REQ_DEVLIST     (USBIP_OP_REQUEST | USBIP_OP_DEVLIST)
#define USBIP_OP_REP_DEVLIST     USBIP_OP_DEVLIST
#define USBIP_OP_REQ_IMPORT      (USBIP_OP_REQUEST | USBIP_OP_IMPORT)
#define USBIP_OP_REP_IMPORT      USBIP_OP_IMPORT

/* URB command codes */
#define USBIP_CMD_SUBMIT         0x00000001
#define USBIP_CMD_UNLINK         0x00000002
#define USBIP_RET_SUBMIT         0x00000003
#define USBIP_RET_UNLINK         0x00000004

/* Direction */
#define USBIP_DIR_OUT            0
#define USBIP_DIR_IN             1

/* Status codes (Linux errno-compatible negatives sent as int32) */
#define USBIP_STATUS_OK          0
#define USBIP_STATUS_ENODEV      (-19)
#define USBIP_STATUS_ENOENT      (-2)
#define USBIP_STATUS_ECONNRESET  (-104)
#define USBIP_STATUS_EPIPE       (-32)
#define USBIP_STATUS_EACCES      (-13)

/* USB device speed codes */
#define USB_SPEED_LOW            1
#define USB_SPEED_FULL           2
#define USB_SPEED_HIGH           3
#define USB_SPEED_SUPER          5

/* Max bus-id string length (including NUL) */
#define USBIP_BUSID_SIZE         32
/* Max device path length (including NUL) */
#define USBIP_PATH_SIZE          256

/* ── Wire structure packing ────────────────────────────────────────────────── */
#pragma pack(push, 1)

/* ── OP_REQ_DEVLIST ─────────────────────────────────────────────────────────
 *  Client → Server  (8 bytes total)
 */
typedef struct {
    uint16_t version;   /* USBIP_PROTOCOL_VERSION (big-endian) */
    uint16_t code;      /* USBIP_OP_REQ_DEVLIST  (big-endian) */
    uint32_t status;    /* 0 */
} usbip_op_req_devlist_t;

/* ── USB interface descriptor (embedded in device list) ───────────────────── */
typedef struct {
    uint8_t  bInterfaceClass;
    uint8_t  bInterfaceSubClass;
    uint8_t  bInterfaceProtocol;
    uint8_t  padding;
} usbip_usb_interface_t;

/* ── USB device descriptor (embedded in device list) ─────────────────────── */
typedef struct {
    char     path[USBIP_PATH_SIZE];    /* e.g. "/sys/devices/..." – informational */
    char     busid[USBIP_BUSID_SIZE];  /* e.g. "1-2" */

    uint32_t busnum;
    uint32_t devnum;
    uint32_t speed;

    uint16_t idVendor;
    uint16_t idProduct;
    uint16_t bcdDevice;

    uint8_t  bDeviceClass;
    uint8_t  bDeviceSubClass;
    uint8_t  bDeviceProtocol;
    uint8_t  bConfigurationValue;
    uint8_t  bNumConfigurations;
    uint8_t  bNumInterfaces;
    /* followed by bNumInterfaces × usbip_usb_interface_t */
} usbip_usb_device_t;

/* ── OP_REP_DEVLIST header ───────────────────────────────────────────────────
 *  Server → Client
 */
typedef struct {
    uint16_t version;       /* USBIP_PROTOCOL_VERSION */
    uint16_t code;          /* USBIP_OP_REP_DEVLIST  */
    uint32_t status;        /* 0 = OK */
    uint32_t num_exported;  /* number of devices that follow */
} usbip_op_rep_devlist_hdr_t;

/* ── OP_REQ_IMPORT ──────────────────────────────────────────────────────────
 *  Client → Server  (8 + USBIP_BUSID_SIZE bytes)
 */
typedef struct {
    uint16_t version;
    uint16_t code;          /* USBIP_OP_REQ_IMPORT */
    uint32_t status;        /* 0 */
    char     busid[USBIP_BUSID_SIZE];
} usbip_op_req_import_t;

/* ── OP_REP_IMPORT ──────────────────────────────────────────────────────────
 *  Server → Client  (8 bytes header + device info on success)
 */
typedef struct {
    uint16_t version;
    uint16_t code;          /* USBIP_OP_REP_IMPORT */
    uint32_t status;        /* 0 = OK, else error */
    /* On success, followed by usbip_usb_device_t (without interfaces) */
} usbip_op_rep_import_hdr_t;

/* ── Common URB header (all commands share this 20-byte header) ─────────────
 *  Used after the import phase on dedicated TCP connection.
 */
typedef struct {
    uint32_t command;   /* USBIP_CMD_* / USBIP_RET_* */
    uint32_t seqnum;    /* per-connection monotonic counter */
    uint32_t devid;     /* (busnum<<16)|devnum  (client sends), 0 (server sends) */
    uint32_t direction; /* USBIP_DIR_OUT or USBIP_DIR_IN  (client only) */
    uint32_t ep;        /* endpoint number */
} usbip_header_basic_t;

/* ── USBIP_CMD_SUBMIT payload (follows basic header) ───────────────────────
 *  Total header = sizeof(usbip_header_basic_t) + sizeof(usbip_cmd_submit_t)
 *               = 20 + 28 = 48 bytes
 *  Then: transfer_buffer (OUT: transfer_buffer_length bytes, IN: 0)
 *  Then: iso_packet_descriptor × number_of_packets (if ISO)
 */
typedef struct {
    uint32_t transfer_flags;
    int32_t  transfer_buffer_length;
    int32_t  start_frame;          /* 0 for non-ISO */
    int32_t  number_of_packets;    /* 0xFFFFFFFF for non-ISO */
    int32_t  interval;
    uint8_t  setup[8];             /* USB control setup packet */
} usbip_cmd_submit_t;

/* ── USBIP_RET_SUBMIT payload ───────────────────────────────────────────────
 *  Total header = 20 + 28 = 48 bytes
 *  Then: transfer_buffer (IN: actual_length bytes, OUT: 0)
 *  Then: iso_packet_descriptor × number_of_packets (if ISO)
 */
typedef struct {
    int32_t  status;
    int32_t  actual_length;
    int32_t  start_frame;
    int32_t  number_of_packets;
    int32_t  error_count;
    uint8_t  padding[8];
} usbip_ret_submit_t;

/* ── USBIP_CMD_UNLINK payload ───────────────────────────────────────────────
 *  Total header = 20 + 28 = 48 bytes
 */
typedef struct {
    uint32_t seqnum;       /* seqnum of the submit to cancel */
    uint8_t  padding[24];
} usbip_cmd_unlink_t;

/* ── USBIP_RET_UNLINK payload ───────────────────────────────────────────────
 *  Total header = 20 + 28 = 48 bytes
 */
typedef struct {
    int32_t  status;       /* USBIP_STATUS_ECONNRESET on success */
    uint8_t  padding[24];
} usbip_ret_unlink_t;

/* ── ISO packet descriptor ───────────────────────────────────────────────── */
typedef struct {
    uint32_t offset;
    uint32_t length;
    uint32_t actual_length;
    uint32_t status;
} usbip_iso_packet_descriptor_t;

#pragma pack(pop)

/* ── Compile-time size assertions ─────────────────────────────────────────── */
static_assert(sizeof(usbip_header_basic_t)  == 20,  "usbip_header_basic_t must be 20 bytes");
static_assert(sizeof(usbip_cmd_submit_t)    == 28,  "usbip_cmd_submit_t must be 28 bytes");
static_assert(sizeof(usbip_ret_submit_t)    == 28,  "usbip_ret_submit_t must be 28 bytes");
static_assert(sizeof(usbip_cmd_unlink_t)    == 28,  "usbip_cmd_unlink_t must be 28 bytes");
static_assert(sizeof(usbip_ret_unlink_t)    == 28,  "usbip_ret_unlink_t must be 28 bytes");
static_assert(sizeof(usbip_usb_device_t)    == 312, "usbip_usb_device_t must be 312 bytes");

/* ── Byte-order helpers ────────────────────────────────────────────────────── */
/* Always use these helpers when building / parsing wire packets. */

static inline uint16_t usbip_hton16(uint16_t v) { return htons(v); }
static inline uint32_t usbip_hton32(uint32_t v) { return htonl(v); }
static inline int32_t  usbip_hton32s(int32_t v) { return (int32_t)htonl((uint32_t)v); }
static inline uint16_t usbip_ntoh16(uint16_t v) { return ntohs(v); }
static inline uint32_t usbip_ntoh32(uint32_t v) { return ntohl(v); }
static inline int32_t  usbip_ntoh32s(int32_t v) { return (int32_t)ntohl((uint32_t)v); }

/* Convert an entire usbip_header_basic_t from host to network byte order. */
static inline void usbip_header_basic_hton(usbip_header_basic_t *h)
{
    h->command   = usbip_hton32(h->command);
    h->seqnum    = usbip_hton32(h->seqnum);
    h->devid     = usbip_hton32(h->devid);
    h->direction = usbip_hton32(h->direction);
    h->ep        = usbip_hton32(h->ep);
}

/* Convert an entire usbip_header_basic_t from network to host byte order. */
static inline void usbip_header_basic_ntoh(usbip_header_basic_t *h)
{
    h->command   = usbip_ntoh32(h->command);
    h->seqnum    = usbip_ntoh32(h->seqnum);
    h->devid     = usbip_ntoh32(h->devid);
    h->direction = usbip_ntoh32(h->direction);
    h->ep        = usbip_ntoh32(h->ep);
}

/* Convert usbip_usb_device_t fields from host to network byte order.
 * String fields (path, busid) require no conversion. */
static inline void usbip_usb_device_hton(usbip_usb_device_t *d)
{
    d->busnum    = usbip_hton32(d->busnum);
    d->devnum    = usbip_hton32(d->devnum);
    d->speed     = usbip_hton32(d->speed);
    d->idVendor  = usbip_hton16(d->idVendor);
    d->idProduct = usbip_hton16(d->idProduct);
    d->bcdDevice = usbip_hton16(d->bcdDevice);
}

static inline void usbip_usb_device_ntoh(usbip_usb_device_t *d)
{
    d->busnum    = usbip_ntoh32(d->busnum);
    d->devnum    = usbip_ntoh32(d->devnum);
    d->speed     = usbip_ntoh32(d->speed);
    d->idVendor  = usbip_ntoh16(d->idVendor);
    d->idProduct = usbip_ntoh16(d->idProduct);
    d->bcdDevice = usbip_ntoh16(d->bcdDevice);
}

#ifdef __cplusplus
} /* extern "C" */
#endif
