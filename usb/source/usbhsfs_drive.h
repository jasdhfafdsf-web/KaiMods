/*
 * usbhsfs_drive.h
 *
 * Switch 2 port for KaiVideo, after libusbhsfs's file of the same name
 * (Copyright (c) 2020-2025, DarkMatterCore; XorTroll; Rhys Koedijk). ISC license, see LICENSE_ISC.md.
 *
 * A drive is the one Bulk-Only Transport interface usb2hs.h has attached. Its LUN 0 is started with SCSI commands
 * (usbhsfs_scsi.c) and its file systems are mounted by usbhsfs_mount.c, as in libusbhsfs.
 */

#pragma once

#ifndef __USBHSFS_DRIVE_H__
#define __USBHSFS_DRIVE_H__

#include "usbhsfs_drive_datatypes.h"

/// None of these functions are thread safe - make sure to (un)lock mutexes elsewhere.

/// A drive context for the interface usb2hs.h has attached (usb2Attached() true), with LUN 0 started and its file
/// systems mounted. NULL if the drive can't be started; *started is then set when LUN 0 answered but had no volume
/// that could be mounted (to tell "no supported volume" from "no answer").
UsbHsFsDriveContext *usbHsFsDriveInitializeContext(s32 usb_if_id, u16 vid, u16 pid, bool *started);

/// Unmounts the drive's file systems and frees its context. The usb2hs.h interface isn't released here.
void usbHsFsDriveDestroyContext(UsbHsFsDriveContext **drive_ctx);

/// Checks if the provided drive context is valid. A drive whose transfers stopped stays valid until it's destroyed,
/// so its file systems can still be unmounted; its reads fail.
static inline bool usbHsFsDriveIsValidContext(UsbHsFsDriveContext *drive_ctx)
{
    return (drive_ctx != NULL);
}

/// Checks if the provided LUN context is valid.
static inline bool usbHsFsDriveIsValidLogicalUnitContext(UsbHsFsDriveLogicalUnitContext *lun_ctx)
{
    return (lun_ctx && usbHsFsDriveIsValidContext(lun_ctx->drive_ctx) && lun_ctx->lun < UMS_MAX_LUN && lun_ctx->block_count && lun_ctx->block_length && lun_ctx->capacity);
}

/// Checks if the provided LUN filesystem context is valid.
static inline bool usbHsFsDriveIsValidLogicalUnitFileSystemContext(UsbHsFsDriveLogicalUnitFileSystemContext *lun_fs_ctx)
{
    return (lun_fs_ctx && usbHsFsDriveIsValidLogicalUnitContext(lun_fs_ctx->lun_ctx) && lun_fs_ctx->fs_type > UsbHsFsDriveLogicalUnitFileSystemType_Unsupported && \
            lun_fs_ctx->fs_type < UsbHsFsDriveLogicalUnitFileSystemType_Count && lun_fs_ctx->fs_ctx && lun_fs_ctx->name && lun_fs_ctx->cwd && lun_fs_ctx->device);
}

#endif  /* __USBHSFS_DRIVE_H__ */
