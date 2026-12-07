/*
 * usbhsfs_drive.c
 *
 * Switch 2 port for KaiVideo, in place of libusbhsfs's file of the same name
 * (Copyright (c) 2020-2025, DarkMatterCore; XorTroll; Rhys Koedijk). ISC license, see LICENSE_ISC.md.
 */

#include "usbhsfs_drive.h"
#include "usbhsfs_mount.h"
#include "usbhsfs_scsi.h"

static void destroyLogicalUnit(UsbHsFsDriveLogicalUnitContext **lun_ctx)
{
    UsbHsFsDriveLogicalUnitContext *lun = *lun_ctx;
    if (!lun) return;
    if (lun->lun_fs_ctx) usbHsFsMountDestroyLogicalUnitFileSystemContexts(lun);
    usbHsFsScsiStopDriveLogicalUnit(lun);
    free(lun);
    *lun_ctx = NULL;
}

UsbHsFsDriveContext *usbHsFsDriveInitializeContext(s32 usb_if_id, u16 vid, u16 pid, bool *started)
{
    *started = false;
    UsbHsFsDriveContext *drive_ctx = calloc(1, sizeof(UsbHsFsDriveContext));
    UsbHsFsDriveLogicalUnitContext *lun_ctx = calloc(1, sizeof(UsbHsFsDriveLogicalUnitContext));
    UsbHsFsDriveLogicalUnitContext **lun_array = calloc(1, sizeof(UsbHsFsDriveLogicalUnitContext *));
    if (!drive_ctx || !lun_ctx || !lun_array)
    {
        USBHSFS_LOG_MSG("Out of memory for the drive's context.");
        free(drive_ctx);
        free(lun_ctx);
        free(lun_array);
        return NULL;
    }

    rmutexInit(&drive_ctx->rmtx);
    drive_ctx->usb_if_id = usb_if_id;
    drive_ctx->uasp = false;
    drive_ctx->alive = true;
    drive_ctx->tag = 1;
    drive_ctx->vid = vid;
    drive_ctx->pid = pid;
    drive_ctx->max_lun = 1;

    lun_ctx->drive_ctx = drive_ctx;
    lun_ctx->usb_if_id = usb_if_id;
    lun_ctx->uasp = false;
    lun_ctx->lun = 0;

    bool ok = false;
    SCOPED_RLOCK(&drive_ctx->rmtx)
    {
        if (!usbHsFsScsiStartDriveLogicalUnit(lun_ctx)) break;
        *started = true;
        lun_array[0] = lun_ctx;
        drive_ctx->lun_ctx = lun_array;
        drive_ctx->lun_count = 1;
        // Every volume found on it (whole disk, MBR, EBR or GPT) that's FAT, exFAT, NTFS or EXT, as "umsN:".
        ok = usbHsFsMountInitializeLogicalUnitFileSystemContexts(lun_ctx) && lun_ctx->lun_fs_count > 0;
        if (!ok) USBHSFS_LOG_MSG("No volume on the drive could be mounted (FAT32, exFAT, NTFS and EXT are read).");
    }

    if (!ok)
    {
        if (drive_ctx->lun_ctx)
        {
            usbHsFsDriveDestroyContext(&drive_ctx);
        }
        else
        {
            free(lun_ctx);
            free(lun_array);
            free(drive_ctx);
        }
        return NULL;
    }
    return drive_ctx;
}

void usbHsFsDriveDestroyContext(UsbHsFsDriveContext **drive_ctx)
{
    UsbHsFsDriveContext *drive = drive_ctx ? *drive_ctx : NULL;
    if (!drive) return;

    SCOPED_RLOCK(&drive->rmtx)
    {
        if (drive->lun_ctx)
        {
            for (u8 i = 0; i < drive->lun_count; i++) destroyLogicalUnit(&drive->lun_ctx[i]);
            free(drive->lun_ctx);
            drive->lun_ctx = NULL;
        }
        drive->lun_count = 0;
        free(drive->manufacturer);
        free(drive->product_name);
        free(drive->serial_number);
        drive->manufacturer = drive->product_name = drive->serial_number = NULL;
    }

    free(drive);
    *drive_ctx = NULL;
}
