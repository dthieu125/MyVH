/*
 * vhci.c — MyVHCI KMDF kernel driver skeleton
 *
 * This driver implements a Virtual USB Host Controller using the
 * UDE (USB Device Emulation) class extension (Udecx).
 *
 * Architecture:
 *   1. DriverEntry sets up KMDF callbacks.
 *   2. EvtDeviceAdd creates the FDO and a UDE controller.
 *   3. Userspace opens \\.\MyVHCI and sends IOCTLs to:
 *      - Allocate virtual ports
 *      - Plug/unplug virtual USB devices
 *      - Exchange URBs (kernel queues pending IRP; userspace fetches + completes)
 *
 * Build requirements:
 *   - Visual Studio 2022 + WDK for Windows 11
 *   - KMDF v1.33+
 *   - Link: wdm.lib, wdmsec.lib, WdfDriverStubUm.lib (for unit test)
 *   - Production: submit to Hardware Dev Center for WHQL attestation signing
 *
 * NOTE: This is a SKELETON.  The IOCTL dispatch stubs and the UDE
 * controller/device plumbing are provided; the full interrupt/endpoint
 * handling is left for Phase 4 implementation.
 */

#include <ntddk.h>
#include <wdf.h>
#include <udecx.h>        /* UDE class extension */
#include <usbdlib.h>
#include <usb.h>

#include "inc\vhci_shared.h"

/* ── Forward declarations ─────────────────────────────────────────────────── */
DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD        EvtDeviceAdd;
EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL EvtIoDeviceControl;
EVT_WDF_DEVICE_CONTEXT_CLEANUP   EvtDeviceContextCleanup;

/* UDE callbacks */
EVT_UDECX_WDF_DEVICE_QUERY_USB_CAPABILITY  EvtQueryUsbCapability;

/* ── Device extension ─────────────────────────────────────────────────────── */
typedef struct _DEVICE_CONTEXT {
    UDECXUSBDEVICE  virtual_devices[VHCI_MAX_PORTS];
    BOOLEAN         port_used[VHCI_MAX_PORTS];
    WDFQUEUE        ioctl_queue;
    FAST_MUTEX      lock;
} DEVICE_CONTEXT, *PDEVICE_CONTEXT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEVICE_CONTEXT, GetDeviceContext)

/* ── DriverEntry ─────────────────────────────────────────────────────────── */
NTSTATUS
DriverEntry(
    _In_ PDRIVER_OBJECT  DriverObject,
    _In_ PUNICODE_STRING RegistryPath
)
{
    WDF_DRIVER_CONFIG config;
    WDF_DRIVER_CONFIG_INIT(&config, EvtDeviceAdd);

    NTSTATUS status = WdfDriverCreate(
        DriverObject,
        RegistryPath,
        WDF_NO_OBJECT_ATTRIBUTES,
        &config,
        WDF_NO_HANDLE);

    if (!NT_SUCCESS(status)) {
        KdPrint(("MyVHCI: WdfDriverCreate failed 0x%08X\n", status));
    }
    return status;
}

/* ── EvtDeviceAdd ─────────────────────────────────────────────────────────── */
NTSTATUS
EvtDeviceAdd(
    _In_    WDFDRIVER       Driver,
    _Inout_ PWDFDEVICE_INIT DeviceInit
)
{
    UNREFERENCED_PARAMETER(Driver);

    /* Mark this as a software-only (non-PnP) device */
    WdfDeviceInitSetDeviceType(DeviceInit, FILE_DEVICE_BUS_EXTENDER);
    WdfDeviceInitSetIoType(DeviceInit, WdfDeviceIoBuffered);

    /* Set context size */
    WDF_OBJECT_ATTRIBUTES dev_attrs;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&dev_attrs, DEVICE_CONTEXT);
    dev_attrs.EvtCleanupCallback = EvtDeviceContextCleanup;

    WDFDEVICE device;
    NTSTATUS status = WdfDeviceCreate(&DeviceInit, &dev_attrs, &device);
    if (!NT_SUCCESS(status)) {
        KdPrint(("MyVHCI: WdfDeviceCreate failed 0x%08X\n", status));
        return status;
    }

    PDEVICE_CONTEXT ctx = GetDeviceContext(device);
    ExInitializeFastMutex(&ctx->lock);

    /* Create symbolic link for userspace access */
    UNICODE_STRING dos_name;
    RtlInitUnicodeString(&dos_name, VHCI_DEVICE_DOS_NAME);
    WdfDeviceCreateSymbolicLink(device, &dos_name);

    /* Initialize UDE controller */
    UDECX_WDF_DEVICE_CONFIG ude_config;
    UDECX_WDF_DEVICE_CONFIG_INIT(&ude_config, EvtQueryUsbCapability);

    status = UdecxWdfDeviceAddUsbDeviceEmulation(device, &ude_config);
    if (!NT_SUCCESS(status)) {
        KdPrint(("MyVHCI: UdecxWdfDeviceAddUsbDeviceEmulation failed 0x%08X\n",
                 status));
        return status;
    }

    /* Create default IOCTL queue (sequential — simplifies locking) */
    WDF_IO_QUEUE_CONFIG queue_config;
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queue_config,
                                           WdfIoQueueDispatchSequential);
    queue_config.EvtIoDeviceControl = EvtIoDeviceControl;

    status = WdfIoQueueCreate(device, &queue_config,
                              WDF_NO_OBJECT_ATTRIBUTES, &ctx->ioctl_queue);
    if (!NT_SUCCESS(status)) {
        KdPrint(("MyVHCI: WdfIoQueueCreate failed 0x%08X\n", status));
        return status;
    }

    KdPrint(("MyVHCI: Device created successfully\n"));
    return STATUS_SUCCESS;
}

/* ── EvtDeviceContextCleanup ──────────────────────────────────────────────── */
VOID
EvtDeviceContextCleanup(
    _In_ WDFOBJECT Object
)
{
    PDEVICE_CONTEXT ctx = GetDeviceContext((WDFDEVICE)Object);
    /* Unplug any remaining virtual devices */
    for (int i = 0; i < VHCI_MAX_PORTS; i++) {
        if (ctx->port_used[i] && ctx->virtual_devices[i]) {
            UdecxUsbDevicePlugOut(ctx->virtual_devices[i]);
            WdfObjectDelete(ctx->virtual_devices[i]);
            ctx->virtual_devices[i] = NULL;
            ctx->port_used[i]       = FALSE;
        }
    }
}

/* ── EvtQueryUsbCapability ────────────────────────────────────────────────── */
NTSTATUS
EvtQueryUsbCapability(
    _In_  WDFDEVICE  UdeWdfDevice,
    _In_  PGUID      CapabilityType,
    _In_  ULONG      OutputBufferLength,
    _Out_writes_to_opt_(OutputBufferLength, *ResultLength)
          PVOID      OutputBuffer,
    _Out_ PULONG     ResultLength
)
{
    UNREFERENCED_PARAMETER(UdeWdfDevice);
    UNREFERENCED_PARAMETER(OutputBufferLength);
    UNREFERENCED_PARAMETER(OutputBuffer);
    *ResultLength = 0;

    /* Report USB 2.0 High-Speed capability support */
    if (RtlCompareMemory(CapabilityType,
                         &GUID_USB_CAPABILITY_DEVICE_CONNECTION_HIGH_SPEED_COMPATIBLE,
                         sizeof(GUID)) == sizeof(GUID)) {
        return STATUS_SUCCESS;
    }
    return STATUS_NOT_SUPPORTED;
}

/* ── EvtIoDeviceControl ───────────────────────────────────────────────────── */
/*
 * Dispatches IOCTL requests from MyVH-Client.exe.
 * Stubs are marked TODO for Phase 4 full implementation.
 */
VOID
EvtIoDeviceControl(
    _In_ WDFQUEUE   Queue,
    _In_ WDFREQUEST Request,
    _In_ size_t     OutputBufferLength,
    _In_ size_t     InputBufferLength,
    _In_ ULONG      IoControlCode
)
{
    UNREFERENCED_PARAMETER(OutputBufferLength);
    UNREFERENCED_PARAMETER(InputBufferLength);

    WDFDEVICE       device = WdfIoQueueGetDevice(Queue);
    PDEVICE_CONTEXT ctx    = GetDeviceContext(device);
    NTSTATUS        status = STATUS_SUCCESS;
    ULONG_PTR       info   = 0;

    switch (IoControlCode) {

    /* ── Allocate a port ── */
    case IOCTL_VHCI_PORT_ALLOC: {
        /* TODO Phase 4: find free slot, return port_id */
        ULONG *out = NULL;
        WdfRequestRetrieveOutputBuffer(Request, sizeof(ULONG),
                                       (PVOID *)&out, NULL);
        ExAcquireFastMutex(&ctx->lock);
        int slot = -1;
        for (int i = 0; i < VHCI_MAX_PORTS; i++) {
            if (!ctx->port_used[i]) { slot = i; break; }
        }
        if (slot >= 0) {
            ctx->port_used[slot] = TRUE;
            if (out) *out = (ULONG)slot;
            info = sizeof(ULONG);
        } else {
            status = STATUS_INSUFFICIENT_RESOURCES;
        }
        ExReleaseFastMutex(&ctx->lock);
        break;
    }

    /* ── Free a port ── */
    case IOCTL_VHCI_PORT_FREE: {
        ULONG *in = NULL;
        WdfRequestRetrieveInputBuffer(Request, sizeof(ULONG),
                                      (PVOID *)&in, NULL);
        if (in && *in < VHCI_MAX_PORTS) {
            ExAcquireFastMutex(&ctx->lock);
            ctx->port_used[*in] = FALSE;
            ExReleaseFastMutex(&ctx->lock);
        }
        break;
    }

    /* ── Plug device ── */
    case IOCTL_VHCI_DEVICE_PLUG: {
        /* TODO Phase 4: create UDECXUSBDEVICE with descriptors,
         * call UdecxUsbDevicePlugIn */
        KdPrint(("MyVHCI: DEVICE_PLUG (TODO Phase 4)\n"));
        status = STATUS_NOT_IMPLEMENTED;
        break;
    }

    /* ── Unplug device ── */
    case IOCTL_VHCI_DEVICE_UNPLUG: {
        /* TODO Phase 4: call UdecxUsbDevicePlugOut + WdfObjectDelete */
        KdPrint(("MyVHCI: DEVICE_UNPLUG (TODO Phase 4)\n"));
        status = STATUS_NOT_IMPLEMENTED;
        break;
    }

    /* ── Get URB (blocking) ── */
    case IOCTL_VHCI_GET_URB: {
        /* TODO Phase 4: park request in a waiting queue until UDE delivers URB */
        KdPrint(("MyVHCI: GET_URB (TODO Phase 4)\n"));
        status = STATUS_NOT_IMPLEMENTED;
        break;
    }

    /* ── Complete URB ── */
    case IOCTL_VHCI_COMPLETE_URB: {
        /* TODO Phase 4: retrieve matching pending IRP, fill MDL, complete it */
        KdPrint(("MyVHCI: COMPLETE_URB (TODO Phase 4)\n"));
        status = STATUS_NOT_IMPLEMENTED;
        break;
    }

    default:
        status = STATUS_INVALID_DEVICE_REQUEST;
        break;
    }

    WdfRequestCompleteWithInformation(Request, status, info);
}
