/*
 * vhci.h — Shared definitions between vhci.sys kernel driver
 *          and the userspace vhci_interface layer.
 *
 * Included by both driver\vhci\vhci.c  AND  src\client\vhci_interface.h
 * (via a direct include path set in each project's CMakeLists).
 */
#pragma once

/* Mirror of the IOCTL codes and structures in vhci_interface.h.
 * The driver includes this header; the client includes vhci_interface.h
 * which re-exports the same values.  They MUST stay in sync. */

#define VHCI_POOL_TAG   'HCVM'   /* "MVHC" reversed — used for ExAllocatePool */

/* Device symbolic link (kernel) */
#define VHCI_DEVICE_NAME_KERNEL  L"\\Device\\MyVHCI"
#define VHCI_DEVICE_DOS_NAME     L"\\DosDevices\\MyVHCI"

#define VHCI_MAX_PORTS  16   /* maximum number of simultaneous virtual devices */
