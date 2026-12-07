/*
 * usbhsfs_s2.h
 *
 * KaiVideo's Switch 2 port of libusbhsfs: what it adds to usbhsfs.h. ISC license, see LICENSE_ISC.md.
 *
 * usbhsfs.h works as in libusbhsfs, with these differences: one drive at a time (the first USB mass-storage drive,
 * Bulk-Only Transport, LUN 0); every volume is mounted READ ONLY whatever the mount flags say; usbHsFsInitialize
 * returns at once and the drive is looked for on the library's own thread; usbHsFsUnmountDevice isn't offered.
 */

#pragma once

#ifndef __USBHSFS_S2_H__
#define __USBHSFS_S2_H__

#include "usbhsfs.h"

#ifdef __cplusplus
extern "C" {
#endif

/// Where the USB side is.
typedef enum {
    UsbHsFsS2Status_Off         = 0,    ///< usbHsFsInitialize hasn't been called, or usbHsFsExit was.
    UsbHsFsS2Status_Unavailable = 1,    ///< usb:hs can't be used by this program.
    UsbHsFsS2Status_NoDrive     = 2,    ///< Waiting for a drive to be plugged in.
    UsbHsFsS2Status_Starting    = 3,    ///< A drive was found: it's being started and its volumes mounted.
    UsbHsFsS2Status_Mounted     = 4,    ///< Its volumes are mounted (usbHsFsListMountedDevices lists them).
    UsbHsFsS2Status_NoVolume    = 5,    ///< The drive answered, but none of its volumes is FAT, exFAT, NTFS or EXT.
    UsbHsFsS2Status_Failed      = 6,    ///< The drive didn't answer, or stopped: unplug it and plug it in again.
} UsbHsFsS2Status;

UsbHsFsS2Status usbHsFsS2GetStatus(void);

/// Changes each time the status or the mounted volumes change. Cheap: for polling every frame.
u32 usbHsFsS2GetGeneration(void);

/// Where the library's messages go (one line each, without a line break); NULL for nowhere. Called from any thread.
void usbHsFsS2SetLogFunction(void (*log)(const char *line));

/// The last message the library said ("" for none yet): on screen, why a drive isn't there.
void usbHsFsS2GetLastMessage(char *out, size_t size);

#ifdef __cplusplus
}
#endif

#endif  /* __USBHSFS_S2_H__ */
