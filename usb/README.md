# USB drives (KaiVideo USB)

KaiVideo USB reads videos from a USB drive plugged into the Switch 2, **read only**. The drive's volumes appear at
the top of **Files** and of **Choose the folder with your videos**, named after the drive
("USB · WD Elements · NTFS"). They can be browsed and played like the SD card, and a library folder can be on one.

## What's supported

- **File systems:** FAT32 (and FAT12/16), exFAT, NTFS, and ext2/3/4. NTFS volumes Windows left hibernated or
  not cleanly removed are read too: nothing is ever written to the drive.
- **Partitions:** a whole-disk volume, MBR (with logical partitions), and GPT. Every volume found is mounted, as
  `ums0:`, `ums1:`...
- **Size:** drives over 2 TB (READ (16) is used past 2 TiB).
- **Drives:** USB mass-storage drives that use Bulk-Only Transport (almost all: hard drives, SSDs in enclosures,
  flash drives, card readers). One drive at a time.
- **Plugging in and out:** a drive can be plugged in while KaiVideo USB runs; pulling it out unmounts it within a
  few seconds (a video playing from it stops).

## What to know

- **Power.** A portable 2.5" hard drive may need more power than the console's USB-C port gives in handheld mode.
  It's most reliable on the dock's USB ports, or through a powered USB hub.
- **Read only.** Downloads from a media server go to KaiVideo USB's folder on the SD card when the library is on a
  USB drive. Nothing (watched marks, resume points, thumbnails) is written to the drive.
- **A drive that stopped answering** has to be unplugged and plugged in again (the console then gives it a new
  connection). The same goes after 32 connections in one run.
- **Speed.** Data comes 16 KiB at a time, the transfer size the console's USB service was tried with on retail
  consoles (USB Tool measured copies at about 18 MB/s with it). A 4K Blu-ray remux needs about 10 MB/s; how fast
  a given drive is here hasn't been measured.
- **The log.** What the USB side did is in KaiVideo USB's log (`config/kaivideo.log` in its folder): lines that
  start with `usb:`. If a drive doesn't show up, that's where it says why.

## How it works

Switch 2's `usb:hs` service is not Switch 1's, so libusbhsfs's own USB code (libnx's `usbHs*` calls) can't be used.

- `source/usb2hs.c` talks to Switch 2's `usb:hs` directly: a domain session with a mass-storage filter, the
  interface's profile, its bulk endpoints with buffers bound once, URBs of at most 4 KiB (a 16 KiB data phase as
  one batch of four), and the completion reports the console writes. It's an independent implementation of the
  protocol that [USB Tool for Switch 2](https://github.com/ignotusbucius/usbtool-ns2) documents and tested on retail
  consoles. It only ever sends Command Block Wrappers for reading commands (TEST UNIT READY, REQUEST SENSE, INQUIRY,
  READ CAPACITY, READ (10) and (16)): no data is ever sent to the drive.
- `source/usbhsfs_scsi.c`, `usbhsfs_drive.c` and `usbhsfs_manager.c` take the place of libusbhsfs's: SCSI over
  that transport (LUN 0, waiting for a hard drive to spin up), and one background thread that attaches a drive
  when one is plugged in, mounts it, checks every second that it's still there, and unmounts it when it's gone.
  Writing always fails.
- Everything else is [libusbhsfs](https://github.com/DarkMatterCore/libusbhsfs) (commit `3b897ed`, December 2025)
  as it is: its partition parsing and its FatFs, NTFS-3G and lwext4 file systems (`usbhsfs_mount.c`, `fatfs/`,
  `ntfs-3g/`, `lwext4/`). `usbhsfs_drive_datatypes.h` has a drive context of its own, and `usbhsfs_log.h` sends
  messages to the app's log.

## Licenses

libusbhsfs is under the ISC license (`LICENSE_ISC.md`), and its NTFS and ext parts under the GPL 2 or later
(`LICENSE_GPLv2+.md`), as are the NTFS-3G and lwext4 libraries they use. The files written for KaiVideo USB here
(`usb2hs.c/.h`, `usbhsfs_scsi.c`, `usbhsfs_drive.c/.h`, `usbhsfs_manager.c`, `usbhsfs_log.c/.h`,
`include/usbhsfs_s2.h`) are under the ISC license. Because the GPL parts are linked in, KaiVideo USB as a whole is
distributed under the GPL 2 or later; KaiVideo's own code stays under its MIT license.
