/*
 * usbhsfs_manager.c
 *
 * Switch 2 port for KaiVideo, in place of libusbhsfs's file of the same name
 * (Copyright (c) 2020-2025, DarkMatterCore; XorTroll; Rhys Koedijk). ISC license, see LICENSE_ISC.md.
 *
 * One background thread does all of it: it opens usb:hs, attaches a drive when one is plugged in, starts it and
 * mounts its volumes, asks it every second whether it's still there (Switch 2 doesn't say when a drive is pulled),
 * and unmounts and releases it when it stops answering. Only that thread changes or frees the drive, so it can use
 * the drive without the manager's lock; the lock guards g_drive, which the file systems and the app read.
 */

#include "usbhsfs_drive.h"
#include "usbhsfs_manager.h"
#include "usbhsfs_mount.h"
#include "usbhsfs_scsi.h"
#include "usbhsfs_s2.h"
#include "usb2hs.h"
#include "fatfs/ff.h"
#ifdef GPL_BUILD
#include "ntfs-3g/ntfs.h"
#include "lwext4/ext.h"
#endif

#define THREAD_STACK_SIZE   0x40000     // Mounting NTFS goes deep.
#define THREAD_PRIORITY     0x3B
#define TICK_NS             500000000ull
#define TICKS_PER_CHECK     2           // TEST UNIT READY once a second.

// Read only, always; a hibernated Windows volume can be read safely that way. No journal replay (it writes).
#define MOUNT_FLAGS_FORCED  (UsbHsFsMountFlags_ReadOnly | UsbHsFsMountFlags_IgnoreHibernation)
#define MOUNT_FLAGS_REFUSED (UsbHsFsMountFlags_ReplayJournal | UsbHsFsMountFlags_UpdateAccessTimes | UsbHsFsMountFlags_IgnoreFileReadOnlyAttribute)

static Mutex g_managerMutex;
static bool g_initialized;
static Thread g_thread;
static UEvent g_exitEvent;
static UEvent g_statusChangeEvent;
static UsbHsFsDriveContext *g_drive;            // The mounted drive, or NULL. Under g_managerMutex.
static UsbHsFsPopulateCb g_populateCb;
static void *g_populateCbUserData;
static volatile u32 g_status = UsbHsFsS2Status_Off;
static volatile u32 g_generation;

static void fillDeviceElement(UsbHsFsDriveContext *drive_ctx, UsbHsFsDriveLogicalUnitContext *lun_ctx,
                              UsbHsFsDriveLogicalUnitFileSystemContext *lun_fs_ctx, UsbHsFsDevice *device)
{
    memset(device, 0, sizeof(UsbHsFsDevice));
    device->usb_if_id = drive_ctx->usb_if_id;
    device->lun = lun_ctx->lun;
    device->fs_idx = lun_fs_ctx->fs_idx;
    device->write_protect = true;
    device->vid = drive_ctx->vid;
    device->pid = drive_ctx->pid;
    snprintf(device->manufacturer, sizeof(device->manufacturer), "%s", lun_ctx->vendor_id);
    snprintf(device->product_name, sizeof(device->product_name), "%s", lun_ctx->product_id);
    snprintf(device->serial_number, sizeof(device->serial_number), "%s", lun_ctx->serial_number);
    device->capacity = lun_ctx->capacity;
    snprintf(device->name, sizeof(device->name), "%s:", lun_fs_ctx->name);
    switch (lun_fs_ctx->fs_type)
    {
        case UsbHsFsDriveLogicalUnitFileSystemType_FAT:
            device->fs_type = (UsbHsFsDeviceFileSystemType)(((FATFS *)lun_fs_ctx->fs_ctx)->fs_type);
            break;
#ifdef GPL_BUILD
        case UsbHsFsDriveLogicalUnitFileSystemType_NTFS:
            device->fs_type = UsbHsFsDeviceFileSystemType_NTFS;
            break;
        case UsbHsFsDriveLogicalUnitFileSystemType_EXT:
            device->fs_type = ((ext_vd *)lun_fs_ctx->fs_ctx)->version;
            break;
#endif
        default:
            break;
    }
    device->flags = lun_fs_ctx->flags;
}

// The mounted volumes of the drive. Under g_managerMutex.
static u32 listDevices(UsbHsFsDevice *out, u32 max_count)
{
    u32 n = 0;
    UsbHsFsDriveContext *drive = g_drive;
    if (!drive || !out) return 0;
    for (u8 j = 0; j < drive->lun_count && n < max_count; j++)
    {
        UsbHsFsDriveLogicalUnitContext *lun_ctx = drive->lun_ctx[j];
        if (!lun_ctx) continue;
        for (u32 k = 0; k < lun_ctx->lun_fs_count && n < max_count; k++)
        {
            UsbHsFsDriveLogicalUnitFileSystemContext *lun_fs_ctx = lun_ctx->lun_fs_ctx[k];
            if (lun_fs_ctx) fillDeviceElement(drive, lun_ctx, lun_fs_ctx, &out[n++]);
        }
    }
    return n;
}

static u32 countDevices(void)
{
    u32 n = 0;
    UsbHsFsDriveContext *drive = g_drive;
    if (!drive) return 0;
    for (u8 j = 0; j < drive->lun_count; j++)
        if (drive->lun_ctx[j]) n += drive->lun_ctx[j]->lun_fs_count;
    return n;
}

// Tells the app: the status event, the generation, and the populate callback. Not under g_managerMutex.
static void announce(UsbHsFsS2Status status)
{
    g_status = status;
    __atomic_add_fetch(&g_generation, 1, __ATOMIC_SEQ_CST);
    ueventSignal(&g_statusChangeEvent);

    UsbHsFsPopulateCb cb = NULL;
    void *user = NULL;
    UsbHsFsDevice devices[16];
    u32 count = 0;
    mutexLock(&g_managerMutex);
    cb = g_populateCb;
    user = g_populateCbUserData;
    if (cb) count = listDevices(devices, 16);
    mutexUnlock(&g_managerMutex);
    if (cb) cb(count ? devices : NULL, count, user);
}

static void tryAttach(void)
{
    if (!usb2Attach()) return;
    announce(UsbHsFsS2Status_Starting);
    s32 id = 0;
    u16 vid = 0, pid = 0;
    usb2Identity(&id, &vid, &pid);
    bool started = false;
    UsbHsFsDriveContext *drive = usbHsFsDriveInitializeContext(id, vid, pid, &started);
    if (!drive)
    {
        usb2Detach();
        announce(started ? UsbHsFsS2Status_NoVolume : UsbHsFsS2Status_Failed);
        return;
    }
    mutexLock(&g_managerMutex);
    g_drive = drive;
    mutexUnlock(&g_managerMutex);
    USBHSFS_LOG_MSG("Drive mounted: %u volume(s).", countDevices());
    announce(UsbHsFsS2Status_Mounted);
}

// Unmounts and frees the drive, then releases its interface. Only on the background thread.
static void removeDrive(UsbHsFsS2Status status)
{
    mutexLock(&g_managerMutex);
    UsbHsFsDriveContext *drive = g_drive;
    g_drive = NULL;     // From now on the file systems refuse every call on it (ENODEV).
    mutexUnlock(&g_managerMutex);
    if (drive)
    {
        rmutexLock(&drive->rmtx);
        drive->alive = false;   // A call still running on it fails at once.
        rmutexUnlock(&drive->rmtx);
        usbHsFsDriveDestroyContext(&drive);
    }
    usb2Detach();
    announce(status);
}

static void threadMain(void *arg)
{
    (void)arg;
    if (!usb2Open())
    {
        announce(UsbHsFsS2Status_Unavailable);
        waitSingle(waiterForUEvent(&g_exitEvent), UINT64_MAX);
        return;
    }
    // A drive plugged in already is tried first, so "no drive" isn't said before it's been looked for.
    if (usb2AttachDue()) tryAttach();
    if (!g_drive && g_status != UsbHsFsS2Status_NoVolume && g_status != UsbHsFsS2Status_Failed)
        announce(UsbHsFsS2Status_NoDrive);
    u32 ticks = 0;
    while (R_FAILED(waitSingle(waiterForUEvent(&g_exitEvent), TICK_NS)))
    {
        mutexLock(&g_managerMutex);
        UsbHsFsDriveContext *drive = g_drive;
        mutexUnlock(&g_managerMutex);

        if (!drive)
        {
            if (usb2AttachDue()) tryAttach();
            continue;
        }
        bool alive;
        rmutexLock(&drive->rmtx);
        alive = drive->alive && (++ticks % TICKS_PER_CHECK != 0 || usbHsFsScsiTestUnitReady(drive));
        rmutexUnlock(&drive->rmtx);
        if (!alive)
        {
            USBHSFS_LOG_MSG("The drive stopped answering (pulled out?): unmounting it.");
            removeDrive(UsbHsFsS2Status_NoDrive);
        }
    }
    if (g_drive) removeDrive(UsbHsFsS2Status_Off);
    usb2Close();
}

Result usbHsFsInitialize(u8 event_idx)
{
    (void)event_idx;
    Result rc = 0;
    mutexLock(&g_managerMutex);
    if (g_initialized) goto end;

    ueventCreate(&g_exitEvent, true);
    ueventCreate(&g_statusChangeEvent, true);
    usbHsFsMountSetFileSystemMountFlags((usbHsFsMountGetFileSystemMountFlags() & ~MOUNT_FLAGS_REFUSED) | MOUNT_FLAGS_FORCED);

#ifdef GPL_BUILD
    ntfs_log_set_handler(ntfs_log_handler_null);
    ntfs_log_set_levels(0);
    ntfs_log_set_flags(0);
    ext4_dmask_set(0);
#endif

    u64 core_mask = 0;
    memset(&g_thread, 0, sizeof(g_thread));
    rc = threadCreate(&g_thread, threadMain, NULL, NULL, THREAD_STACK_SIZE, THREAD_PRIORITY, -2);
    if (R_FAILED(rc))
    {
        USBHSFS_LOG_MSG("threadCreate failed (0x%X).", rc);
        goto end;
    }
    if (R_SUCCEEDED(svcGetInfo(&core_mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)))
        svcSetThreadCoreMask(g_thread.handle, -1, core_mask);
    rc = threadStart(&g_thread);
    if (R_FAILED(rc))
    {
        USBHSFS_LOG_MSG("threadStart failed (0x%X).", rc);
        threadClose(&g_thread);
        goto end;
    }
    g_initialized = true;

end:
    mutexUnlock(&g_managerMutex);
    return rc;
}

void usbHsFsExit(void)
{
    mutexLock(&g_managerMutex);
    bool initialized = g_initialized;
    g_initialized = false;
    mutexUnlock(&g_managerMutex);
    if (!initialized) return;

    ueventSignal(&g_exitEvent);
    threadWaitForExit(&g_thread);   // The thread unmounts the drive and closes usb:hs on its way out.
    threadClose(&g_thread);

    mutexLock(&g_managerMutex);
    g_populateCb = NULL;
    g_populateCbUserData = NULL;
    mutexUnlock(&g_managerMutex);
    g_status = UsbHsFsS2Status_Off;
    __atomic_add_fetch(&g_generation, 1, __ATOMIC_SEQ_CST);
}

UEvent *usbHsFsGetStatusChangeUserEvent(void)
{
    mutexLock(&g_managerMutex);
    UEvent *event = g_initialized ? &g_statusChangeEvent : NULL;
    mutexUnlock(&g_managerMutex);
    return event;
}

u32 usbHsFsListMountedDevices(UsbHsFsDevice *out, u32 max_count)
{
    mutexLock(&g_managerMutex);
    u32 n = max_count ? listDevices(out, max_count) : 0;
    mutexUnlock(&g_managerMutex);
    return n;
}

void usbHsFsSetPopulateCallback(UsbHsFsPopulateCb populate_cb, void *user_data)
{
    mutexLock(&g_managerMutex);
    g_populateCb = populate_cb;
    g_populateCbUserData = user_data;
    mutexUnlock(&g_managerMutex);
}

u32 usbHsFsGetPhysicalDeviceCount(void)
{
    mutexLock(&g_managerMutex);
    u32 n = g_drive ? 1 : 0;
    mutexUnlock(&g_managerMutex);
    return n;
}

u32 usbHsFsGetMountedDeviceCount(void)
{
    mutexLock(&g_managerMutex);
    u32 n = countDevices();
    mutexUnlock(&g_managerMutex);
    return n;
}

bool usbHsFsUnmountDevice(const UsbHsFsDevice *device, bool signal_status_event)
{
    (void)device;
    (void)signal_status_event;
    USBHSFS_LOG_MSG("usbHsFsUnmountDevice isn't offered: the drive is unmounted when it's pulled out (it's read only).");
    return false;
}

u32 usbHsFsGetFileSystemMountFlags(void)
{
    mutexLock(&g_managerMutex);
    u32 flags = usbHsFsMountGetFileSystemMountFlags();
    mutexUnlock(&g_managerMutex);
    return flags;
}

void usbHsFsSetFileSystemMountFlags(u32 flags)
{
    mutexLock(&g_managerMutex);
    usbHsFsMountSetFileSystemMountFlags(((flags & UsbHsFsMountFlags_All) & ~MOUNT_FLAGS_REFUSED) | MOUNT_FLAGS_FORCED);
    mutexUnlock(&g_managerMutex);
}

bool usbHsFsGetDeviceByPath(const char *path, UsbHsFsDevice *out)
{
    const char *colon = path ? strchr(path, ':') : NULL;
    if (!colon || !out || strncmp(path, DEVOPTAB_MOUNT_NAME_PREFIX, DEVOPTAB_MOUNT_NAME_PREFIX_LENGTH) != 0 ||
        colon[1] != '/' || colon - path >= DEVOPTAB_MOUNT_NAME_LENGTH)
        return false;
    char name[DEVOPTAB_MOUNT_NAME_LENGTH + 1];
    snprintf(name, sizeof(name), "%.*s:", (int)(colon - path), path);
    bool found = false;
    mutexLock(&g_managerMutex);
    UsbHsFsDevice devices[16];
    u32 n = listDevices(devices, 16);
    for (u32 i = 0; i < n && !found; i++)
    {
        if (strcmp(devices[i].name, name) == 0)
        {
            *out = devices[i];
            found = true;
        }
    }
    mutexUnlock(&g_managerMutex);
    return found;
}

bool usbHsFsManagerIsDriveContextPointerValid(UsbHsFsDriveContext *drive_ctx)
{
    bool valid = false;
    mutexLock(&g_managerMutex);
    if (drive_ctx && drive_ctx == g_drive)
    {
        rmutexLock(&drive_ctx->rmtx);   // The caller unlocks it (DEVOPTAB_DEINIT_VARS).
        valid = true;
    }
    mutexUnlock(&g_managerMutex);
    return valid;
}

UsbHsFsS2Status usbHsFsS2GetStatus(void)
{
    return (UsbHsFsS2Status)g_status;
}

u32 usbHsFsS2GetGeneration(void)
{
    return __atomic_load_n(&g_generation, __ATOMIC_SEQ_CST);
}
