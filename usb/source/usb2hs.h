/*
 * usb2hs.h
 *
 * KaiVideo: the Switch 2 console's usb:hs service, for one USB mass-storage drive (Bulk-Only Transport), READ ONLY.
 * ISC license, see LICENSE_ISC.md.
 *
 * Switch 2's usb:hs is not Switch 1's (libnx's usbHs* calls don't match it). Its protocol is the one that USB Tool for
 * Switch 2 (github.com/ignotusbucius/usbtool-ns2) documents and was tested with on retail consoles; this file is an
 * independent implementation of that protocol, using only the forms that tool sends:
 *   - one usb:hs session per process, made a domain; root cmd 0 opens the client with a mass-storage filter
 *     (class 08, subclass 06, protocol 50); client cmd 0 gives the state event, cmd 1 the available interface's
 *     profile, cmd 2 acquires it; interface cmd 4 opens an endpoint; endpoint cmd 0 binds its buffer once, cmd 1
 *     gives its completion event, cmd 2 submits URBs, cmd 3 cancels.
 *   - URBs of at most 4 KiB, each inside one page; a 16 KiB data phase as one batch of four 4 KiB URBs.
 *   - the client session stays open while the process runs (closing it makes the console enumerate the drive again);
 *     an interface released is never acquired again (a new one comes when the drive is plugged in again); at most
 *     32 interfaces per process, attempts at least a second apart.
 * Only SCSI commands that read are ever sent (usb2Command refuses every other opcode), and no data is ever sent to
 * the drive but the 31-byte Command Block Wrapper: nothing on the drive can be changed through this file.
 */

#pragma once

#ifndef __USB2HS_H__
#define __USB2HS_H__

#include <switch.h>

/// Interfaces acquired at most per process.
#define USB2_MAX_ATTACHES       32

/// Once per process: opens usb:hs. False (and never tried again) if it can't be used.
bool usb2Open(void);

/// Closes everything (the interface, then the session). Only at exit.
void usb2Close(void);

/// True when an attach should be tried now: a drive was assigned to the session (its state event fired) since the
/// last attempt, nothing is attached, the last attempt was at least a second ago and the attach limit isn't reached.
bool usb2AttachDue(void);

/// Attaches the available mass-storage interface: acquires it, opens its bulk endpoints and binds their buffers.
/// False if there is none or it can't be used.
bool usb2Attach(void);

/// Releases the attached interface (the session stays open).
void usb2Detach(void);

bool usb2Attached(void);

/// The attached interface's id and its device's vendor and product IDs.
void usb2Identity(s32 *id, u16 *vid, u16 *pid);

typedef enum {
    Usb2Command_Passed = 0,     ///< The drive did the command.
    Usb2Command_Failed = 1,     ///< The drive refused it (CHECK CONDITION): REQUEST SENSE says why.
    Usb2Command_Dead   = 2,     ///< No answer, a transfer error or a phase error: no command can be sent any more.
    Usb2Command_Refused = 3,    ///< Not sent: not one of the reading commands, or bad arguments.
} Usb2CommandResult;

/// One Bulk-Only Transport command to LUN 'lun': its Command Block Wrapper, its data phase into 'data' (at most
/// 'length' bytes, device to host only) and its Command Status Wrapper. *got is the number of bytes received.
/// Allowed opcodes: TEST UNIT READY, REQUEST SENSE, INQUIRY, READ CAPACITY (10) and (16), READ (10) and (16).
Usb2CommandResult usb2Command(u8 lun, u32 tag, const u8 *cdb, u8 cdb_length, void *data, u32 length, u32 *got);

/// KaiMods: WRITE (10) to LUN 'lun', 'length' bytes (at most 16 KiB) from 'data'.
Usb2CommandResult usb2CommandWrite(u8 lun, u32 tag, const u8 *cdb, u8 cdb_length, const void *data, u32 length);
/// True once a transfer failed: the attached interface can't be used any more and must be detached.
bool usb2Dead(void);

/// The most bytes one READ should ask for: one 16 KiB data phase.
#define USB2_MAX_READ_BYTES     0x4000

#endif  /* __USB2HS_H__ */
