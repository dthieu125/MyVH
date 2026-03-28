/**
 * winusb_ops.h — WinUSB I/O operations for USB/IP URB forwarding
 *
 * Opens a USB device via WinUSB and provides functions to:
 *  - Submit control / bulk / interrupt transfers
 *  - Cancel in-flight requests
 *  - Map Windows error codes to Linux errno values for USB/IP responses
 */
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winusb.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Device handle ────────────────────────────────────────────────────────── */
typedef struct myvh_winusb_dev myvh_winusb_dev_t;

/**
 * Open a USB device for WinUSB I/O.
 *
 * @param interface_path  Device interface path (from device_enum)
 * @return Opaque device handle, or NULL on failure.
 */
myvh_winusb_dev_t *myvh_winusb_open(const char *interface_path);

/** Close a previously opened device handle. */
void myvh_winusb_close(myvh_winusb_dev_t *dev);

/* ── Transfer request ─────────────────────────────────────────────────────── */

#define MYVH_XFER_CONTROL    0
#define MYVH_XFER_BULK       1
#define MYVH_XFER_INTERRUPT  2
#define MYVH_XFER_ISO        3   /* not implemented in Phase 3 */

typedef struct {
    uint8_t  ep;           /* endpoint address (0 for control) */
    uint8_t  type;         /* MYVH_XFER_* */
    uint8_t  direction;    /* 0=OUT, 1=IN */

    uint8_t  setup[8];     /* USB setup packet (control only) */

    uint8_t *buffer;       /* I/O buffer (caller-allocated) */
    uint32_t buffer_len;   /* buffer size for OUT / max size for IN */

    /* Filled on return */
    uint32_t actual_len;   /* bytes actually transferred */
    int32_t  status;       /* 0=OK, negative Linux errno on error */
} myvh_transfer_t;

/**
 * Perform a synchronous USB transfer.
 *
 * This function blocks until the transfer completes or times out.
 *
 * @param dev      Device handle
 * @param xfer     Transfer descriptor (in+out)
 * @param timeout_ms  Timeout in milliseconds (0 = no timeout)
 * @return 0 on success, -1 on error (xfer->status is set)
 */
int myvh_winusb_transfer(myvh_winusb_dev_t *dev,
                          myvh_transfer_t   *xfer,
                          DWORD              timeout_ms);

/**
 * Cancel all pending transfers on the given endpoint.
 */
int myvh_winusb_abort(myvh_winusb_dev_t *dev, uint8_t ep);

/**
 * Map a Windows error code to a negative Linux errno suitable for
 * a USBIP_RET_SUBMIT status field.
 */
int32_t myvh_win_error_to_linux(DWORD win_error);

#ifdef __cplusplus
}
#endif
