/*
 * usbhsfs_scsi.c
 *
 * Switch 2 port for KaiVideo, in place of libusbhsfs's file of the same name
 * (Copyright (c) 2020-2025, DarkMatterCore; XorTroll; Rhys Koedijk). ISC license, see LICENSE_ISC.md.
 *
 * SCSI over usb2hs.h's Bulk-Only Transport, READ ONLY: a LUN is started with INQUIRY, TEST UNIT READY (waiting for
 * a hard drive to spin up) and READ CAPACITY, and read with READ (10), or READ (16) past 2 TiB. Writing always
 * fails. No command is sent that the transport can't recover from on its own: there are no control transfers on
 * Switch 2's usb:hs here, so a stalled endpoint can't be cleared, and commands a drive might not know (MODE SENSE,
 * vital product data, PREVENT ALLOW MEDIUM REMOVAL, START STOP UNIT) aren't sent.
 */

#include "usbhsfs_scsi.h"
#include "usbhsfs_drive.h"
#include "usb2hs.h"

#define SENSE_LENGTH            18
#define INQUIRY_LENGTH          36
#define READY_TRIES             40          // TEST UNIT READY, 500 ms apart: 20 s for a drive to spin up.
#define READY_WAIT_NS           500000000ull

#define SENSE_NOT_READY         0x02
#define SENSE_UNIT_ATTENTION    0x06
#define ASC_NOT_READY           0x04
#define ASC_NO_MEDIUM           0x3A

static void wr16be(u8 *p, u16 v) { p[0] = v >> 8; p[1] = v; }
static void wr32be(u8 *p, u32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void wr64be(u8 *p, u64 v) { wr32be(p, (u32)(v >> 32)); wr32be(p + 4, (u32)v); }
static u32 rd32be(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }
static u64 rd64be(const u8 *p) { return ((u64)rd32be(p) << 32) | rd32be(p + 4); }

static Usb2CommandResult command(UsbHsFsDriveContext *drive_ctx, u8 lun, const u8 *cdb, u8 cdb_length, void *data,
                                 u32 length, u32 *got)
{
    u32 ignored;
    if (!drive_ctx->alive) return Usb2Command_Dead;
    Usb2CommandResult r = usb2Command(lun, drive_ctx->tag++, cdb, cdb_length, data, length, got ? got : &ignored);
    if (r == Usb2Command_Dead) drive_ctx->alive = false;
    return r;
}

// REQUEST SENSE: the sense key and additional sense code of the last command that failed. False if it can't be read.
static bool requestSense(UsbHsFsDriveContext *drive_ctx, u8 lun, u8 *key, u8 *asc)
{
    u8 cdb[6] = {0x03, 0, 0, 0, SENSE_LENGTH, 0};
    u8 sense[SENSE_LENGTH] = {0};
    u32 got = 0;
    if (command(drive_ctx, lun, cdb, sizeof(cdb), sense, sizeof(sense), &got) != Usb2Command_Passed || got < 14) return false;
    *key = sense[2] & 0x0F;
    *asc = sense[12];
    USBHSFS_LOG_MSG("Sense: key 0x%X, ASC 0x%02X, ASCQ 0x%02X (LUN %u).", *key, *asc, sense[13], lun);
    return true;
}

static void copyTrimmed(char *out, size_t size, const u8 *in, size_t length)
{
    size_t start = 0, end = length;
    while (start < end && (in[start] == ' ' || in[start] == 0)) start++;
    while (end > start && (in[end - 1] == ' ' || in[end - 1] == 0)) end--;
    size_t n = 0;
    for (size_t i = start; i < end && n + 1 < size; i++) out[n++] = (in[i] >= 0x20 && in[i] < 0x7F) ? (char)in[i] : '?';
    out[n] = '\0';
}

bool usbHsFsScsiStartDriveLogicalUnit(UsbHsFsDriveLogicalUnitContext *lun_ctx)
{
    UsbHsFsDriveContext *drive_ctx = lun_ctx ? lun_ctx->drive_ctx : NULL;
    if (!drive_ctx || lun_ctx->lun >= UMS_MAX_LUN) return false;
    u8 lun = lun_ctx->lun;
    u8 key = 0, asc = 0;

    // INQUIRY: a direct-access block device, and its names.
    u8 inquiry[INQUIRY_LENGTH] = {0};
    u8 inquiry_cdb[6] = {0x12, 0, 0, 0, INQUIRY_LENGTH, 0};
    u32 got = 0;
    Usb2CommandResult r = Usb2Command_Failed;
    for (int attempt = 0; attempt < 3 && r == Usb2Command_Failed; attempt++)
    {
        r = command(drive_ctx, lun, inquiry_cdb, sizeof(inquiry_cdb), inquiry, sizeof(inquiry), &got);
        if (r == Usb2Command_Failed) requestSense(drive_ctx, lun, &key, &asc);
    }
    if (r != Usb2Command_Passed || got < 32)
    {
        USBHSFS_LOG_MSG("INQUIRY failed (%d, %u bytes).", r, got);
        return false;
    }
    u8 qualifier = inquiry[0] >> 5, type = inquiry[0] & 0x1F;
    if (qualifier != 0 || (type != 0x00 && type != 0x0E))   // Direct access, or reduced block commands.
    {
        USBHSFS_LOG_MSG("Not a block device (peripheral 0x%02X).", inquiry[0]);
        return false;
    }
    lun_ctx->removable = (inquiry[1] & 0x80) != 0;
    copyTrimmed(lun_ctx->vendor_id, sizeof(lun_ctx->vendor_id), inquiry + 8, 8);
    copyTrimmed(lun_ctx->product_id, sizeof(lun_ctx->product_id), inquiry + 16, 16);
    lun_ctx->serial_number[0] = '\0';
    USBHSFS_LOG_MSG("Drive: \"%s\" \"%s\"%s.", lun_ctx->vendor_id, lun_ctx->product_id, lun_ctx->removable ? " (removable)" : "");

    // TEST UNIT READY until the drive is ready: a hard drive spins up first, and the first command after it was
    // plugged in usually reports a unit attention.
    u8 ready_cdb[6] = {0x00, 0, 0, 0, 0, 0};
    bool ready = false;
    for (int attempt = 0; attempt < READY_TRIES && !ready; attempt++)
    {
        r = command(drive_ctx, lun, ready_cdb, sizeof(ready_cdb), NULL, 0, NULL);
        if (r == Usb2Command_Passed)
        {
            ready = true;
            break;
        }
        if (r != Usb2Command_Failed) break;
        if (requestSense(drive_ctx, lun, &key, &asc))
        {
            if (key == SENSE_NOT_READY && asc == ASC_NO_MEDIUM)
            {
                USBHSFS_LOG_MSG("No medium in the drive.");
                return false;
            }
            if (key == SENSE_UNIT_ATTENTION) continue;      // Asked again at once.
        }
        svcSleepThread(READY_WAIT_NS);
    }
    if (!ready)
    {
        USBHSFS_LOG_MSG("The drive didn't become ready.");
        return false;
    }

    // READ CAPACITY (10), and (16) for a drive of 2 TiB or more.
    u8 capacity10[8] = {0};
    u8 capacity10_cdb[10] = {0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    r = command(drive_ctx, lun, capacity10_cdb, sizeof(capacity10_cdb), capacity10, sizeof(capacity10), &got);
    if (r == Usb2Command_Failed)
    {
        requestSense(drive_ctx, lun, &key, &asc);   // A unit attention once more: ask again.
        r = command(drive_ctx, lun, capacity10_cdb, sizeof(capacity10_cdb), capacity10, sizeof(capacity10), &got);
    }
    if (r != Usb2Command_Passed || got < 8)
    {
        USBHSFS_LOG_MSG("READ CAPACITY (10) failed (%d).", r);
        return false;
    }
    u64 last_block = rd32be(capacity10);
    u32 block_length = rd32be(capacity10 + 4);
    lun_ctx->long_lba = false;
    if (last_block == 0xFFFFFFFFu)
    {
        u8 capacity16[32] = {0};
        u8 capacity16_cdb[16] = {0x9E, 0x10};
        wr32be(capacity16_cdb + 10, sizeof(capacity16));
        r = command(drive_ctx, lun, capacity16_cdb, sizeof(capacity16_cdb), capacity16, sizeof(capacity16), &got);
        if (r != Usb2Command_Passed || got < 12)
        {
            USBHSFS_LOG_MSG("READ CAPACITY (16) failed (%d).", r);
            return false;
        }
        last_block = rd64be(capacity16);
        block_length = rd32be(capacity16 + 8);
        lun_ctx->long_lba = true;
    }
    if (block_length < BLKDEV_MIN_BLOCK_SIZE || block_length > BLKDEV_MAX_BLOCK_SIZE || !IS_POWER_OF_TWO(block_length) ||
        last_block == UINT64_MAX)
    {
        USBHSFS_LOG_MSG("Unusable capacity: last block %llu, %u-byte blocks.", (unsigned long long)last_block, block_length);
        return false;
    }

    lun_ctx->block_count = last_block + 1;
    lun_ctx->block_length = block_length;
    lun_ctx->capacity = lun_ctx->block_count * block_length;
    // KaiMods writes FAT and exFAT (WRITE (10): drives up to 2 TiB); NTFS and EXT stay read only (usbhsfs_mount.c).
    lun_ctx->write_protect = lun_ctx->long_lba;
    lun_ctx->eject_supported = false;
    lun_ctx->fua_supported = false;
    USBHSFS_LOG_MSG("Capacity: %llu blocks of %u bytes (%.1f GB).", (unsigned long long)lun_ctx->block_count, block_length,
                    lun_ctx->capacity / 1e9);
    return true;
}

void usbHsFsScsiStopDriveLogicalUnit(UsbHsFsDriveLogicalUnitContext *lun_ctx)
{
    (void)lun_ctx;  // Nothing to tell a drive that's only been read.
}

bool usbHsFsScsiReadLogicalUnitBlocks(UsbHsFsDriveLogicalUnitContext *lun_ctx, void *buf, u64 block_addr, u32 block_count)
{
    UsbHsFsDriveContext *drive_ctx = lun_ctx ? lun_ctx->drive_ctx : NULL;
    if (!drive_ctx || !buf || !block_count || !lun_ctx->block_length) return false;
    if (block_addr >= lun_ctx->block_count || block_count > lun_ctx->block_count - block_addr) return false;

    u32 block_length = lun_ctx->block_length;
    u32 per_command = USB2_MAX_READ_BYTES / block_length;  // 32 blocks of 512 bytes, 4 of 4096.
    u8 *out = buf;
    while (block_count)
    {
        u32 n = block_count < per_command ? block_count : per_command;
        u32 length = n * block_length;
        u8 cdb[16] = {0};
        u8 cdb_length;
        if (!lun_ctx->long_lba && block_addr + n <= 0x100000000ull)
        {
            cdb[0] = 0x28;      // READ (10)
            wr32be(cdb + 2, (u32)block_addr);
            wr16be(cdb + 7, (u16)n);
            cdb_length = 10;
        }
        else
        {
            cdb[0] = 0x88;      // READ (16)
            wr64be(cdb + 2, block_addr);
            wr32be(cdb + 10, n);
            cdb_length = 16;
        }
        u32 got = 0;
        Usb2CommandResult r = command(drive_ctx, lun_ctx->lun, cdb, cdb_length, out, length, &got);
        if (r == Usb2Command_Failed)
        {
            u8 key = 0, asc = 0;
            requestSense(drive_ctx, lun_ctx->lun, &key, &asc);  // A unit attention clears; a read error doesn't.
            r = command(drive_ctx, lun_ctx->lun, cdb, cdb_length, out, length, &got);
        }
        if (r != Usb2Command_Passed || got != length)
        {
            USBHSFS_LOG_MSG("Read of %u block(s) at %llu failed (%d, %u of %u bytes).", n, (unsigned long long)block_addr, r,
                            got, length);
            return false;
        }
        out += length;
        block_addr += n;
        block_count -= n;
    }
    return true;
}

bool usbHsFsScsiWriteLogicalUnitBlocks(UsbHsFsDriveLogicalUnitContext *lun_ctx, const void *buf, u64 block_addr, u32 block_count)
{
    UsbHsFsDriveContext *drive_ctx = lun_ctx ? lun_ctx->drive_ctx : NULL;
    if (!drive_ctx || !buf || !block_count || !lun_ctx->block_length || lun_ctx->write_protect) return false;
    if (block_addr >= lun_ctx->block_count || block_count > lun_ctx->block_count - block_addr) return false;
    if (block_addr + block_count > 0x100000000ull) return false;    // WRITE (10) only.

    u32 block_length = lun_ctx->block_length;
    u32 per_command = USB2_MAX_READ_BYTES / block_length;
    const u8 *in = buf;
    while (block_count)
    {
        u32 n = block_count < per_command ? block_count : per_command;
        u32 length = n * block_length;
        u8 cdb[10] = {0x2A, 0};
        wr32be(cdb + 2, (u32)block_addr);
        wr16be(cdb + 7, (u16)n);
        if (!drive_ctx->alive) return false;
        Usb2CommandResult r = usb2CommandWrite(lun_ctx->lun, drive_ctx->tag++, cdb, sizeof(cdb), in, length);
        if (r == Usb2Command_Failed)
        {
            u8 key = 0, asc = 0;
            requestSense(drive_ctx, lun_ctx->lun, &key, &asc);  // A unit attention clears: try once more.
            r = usb2CommandWrite(lun_ctx->lun, drive_ctx->tag++, cdb, sizeof(cdb), in, length);
        }
        if (r == Usb2Command_Dead) drive_ctx->alive = false;
        if (r != Usb2Command_Passed)
        {
            USBHSFS_LOG_MSG("Write of %u block(s) at %llu failed (%d).", n, (unsigned long long)block_addr, r);
            return false;
        }
        in += length;
        block_addr += n;
        block_count -= n;
    }
    return true;
}

bool usbHsFsScsiSyncLogicalUnit(UsbHsFsDriveLogicalUnitContext *lun_ctx)
{
    UsbHsFsDriveContext *drive_ctx = lun_ctx ? lun_ctx->drive_ctx : NULL;
    if (!drive_ctx || lun_ctx->write_protect) return false;
    u8 cdb[10] = {0x35, 0};
    Usb2CommandResult r = command(drive_ctx, lun_ctx->lun, cdb, sizeof(cdb), NULL, 0, NULL);
    if (r == Usb2Command_Failed)
    {
        u8 key = 0, asc = 0;
        requestSense(drive_ctx, lun_ctx->lun, &key, &asc);
        return key == 0x05;     // ILLEGAL REQUEST: the drive has no cache to flush.
    }
    return r == Usb2Command_Passed;
}

bool usbHsFsScsiTestUnitReady(UsbHsFsDriveContext *drive_ctx)
{
    if (!drive_ctx || !drive_ctx->alive) return false;
    u8 cdb[6] = {0x00, 0, 0, 0, 0, 0};
    Usb2CommandResult r = command(drive_ctx, 0, cdb, sizeof(cdb), NULL, 0, NULL);
    if (r == Usb2Command_Failed)
    {
        u8 key = 0, asc = 0;
        requestSense(drive_ctx, 0, &key, &asc);     // Not ready (asleep) is still there; only no answer is gone.
    }
    return drive_ctx->alive;
}
