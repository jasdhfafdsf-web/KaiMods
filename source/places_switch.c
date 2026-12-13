// USB drives (usb/: libusbhsfs's file systems over Switch 2's usb:hs, as KaiVideo USB reads them, with writes added
// for FAT32 and exFAT) and the PC connection (mtp*.c: ounce-mtp's MTP device on a thread of its own). See places.h.
#include "places.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>
#include <usbhsfs.h>
#include <usbhsfs_s2.h>

#include "cores.h"
#include "files.h"
#include "log.h"
#include "mtp.h"
#include "mtp_usb.h"

// ---------------------------------------------------------------- USB drives

static UsbDrive g_drives[USB_DRIVES_MAX];
static int g_drive_count;
static u32 g_generation;
static bool g_usb_on;

static void usbLog(const char *line)
{
    logLine("usb: %s", line);
}

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && s[n - 1] == ' ')
        s[--n] = '\0';
    size_t start = strspn(s, " ");
    if (start)
        memmove(s, s + start, n - start + 1);
}

static void refreshDrives(void)
{
    UsbHsFsDevice devices[USB_DRIVES_MAX];
    u32 count = usbHsFsListMountedDevices(devices, USB_DRIVES_MAX);
    g_drive_count = 0;
    for (u32 i = 0; i < count && i < USB_DRIVES_MAX; i++) {
        const UsbHsFsDevice *d = &devices[i];
        UsbDrive *out = &g_drives[g_drive_count++];
        char maker[sizeof(d->manufacturer)], product[sizeof(d->product_name)];
        snprintf(maker, sizeof(maker), "%s", d->manufacturer);
        snprintf(product, sizeof(product), "%s", d->product_name);
        trim(maker);
        trim(product);
        if (maker[0] && product[0])
            snprintf(out->name, sizeof(out->name), "%s %s", maker, product);
        else
            snprintf(out->name, sizeof(out->name), "%s", maker[0] ? maker : product[0] ? product : "USB drive");
        snprintf(out->root, sizeof(out->root), "%s/", d->name);  // "ums0:/"
        snprintf(out->fs, sizeof(out->fs), "%s", LIBUSBHSFS_FS_TYPE_STR(d->fs_type));
        out->writable = !d->write_protect && d->fs_type >= UsbHsFsDeviceFileSystemType_FAT12 &&
                        d->fs_type <= UsbHsFsDeviceFileSystemType_exFAT;
        logLine("usb: %s (%s, %s) at %s", out->name, out->fs, out->writable ? "can write" : "read only", out->root);
    }
}

void usbStart(void)
{
    if (g_usb_on)
        return;
    usbHsFsS2SetLogFunction(usbLog);
    // NTFS and ext4 are mounted read only whatever these say (usb/source).
    usbHsFsSetFileSystemMountFlags(UsbHsFsMountFlags_ShowHiddenFiles | UsbHsFsMountFlags_IgnoreHibernation);
    filesSetLimitHook(usbMaxFile);
    g_generation = usbHsFsS2GetGeneration();
    Result rc = usbHsFsInitialize(0);
    g_usb_on = R_SUCCEEDED(rc);
    if (!g_usb_on)
        logLine("usb: USB drives can't be used (0x%X)", rc);
}

void usbStop(void)
{
    if (g_usb_on)
        usbHsFsExit();
    g_usb_on = false;
    g_drive_count = 0;
}

bool usbPoll(void)
{
    if (!g_usb_on)
        return false;
    u32 generation = usbHsFsS2GetGeneration();
    if (generation == g_generation)
        return false;
    g_generation = generation;
    refreshDrives();
    return true;
}

int usbDrives(UsbDrive *out, int max)
{
    int n = g_drive_count < max ? g_drive_count : max;
    memcpy(out, g_drives, sizeof(UsbDrive) * (size_t)n);
    return n;
}

void usbNote(char *out, size_t size)
{
    const char *note;
    switch (g_usb_on ? (int)usbHsFsS2GetStatus() : UsbHsFsS2Status_Unavailable) {
    case UsbHsFsS2Status_Unavailable: note = "The console's USB service can't be used right now."; break;
    case UsbHsFsS2Status_Starting: note = "Reading the drive..."; break;
    case UsbHsFsS2Status_NoVolume: note = "The drive isn't FAT32, exFAT, NTFS or ext4."; break;
    case UsbHsFsS2Status_Failed: note = "The drive didn't answer. Unplug it and plug it in again."; break;
    case UsbHsFsS2Status_Mounted: note = "Ready."; break;
    default: note = "Connect External Storage to your Switch 2 (FAT32, exFAT, NTFS, ext4)"; break;
    }
    snprintf(out, size, "%s", note);
}

bool usbDriveOf(const char *path, UsbDrive *out)
{
    for (int i = 0; i < g_drive_count; i++) {
        size_t n = strlen(g_drives[i].root) - 1;  // "ums0:"
        if (!strncmp(path, g_drives[i].root, n) && (path[n] == '/' || path[n] == '\0')) {
            if (out)
                *out = g_drives[i];
            return true;
        }
    }
    return false;
}

long long usbMaxFile(const char *path)
{
    UsbDrive d;
    if (!usbDriveOf(path, &d) || strncmp(d.fs, "FAT", 3) != 0)
        return 0;
    return 0xFFFFFFFFLL;  // FAT12, FAT16, FAT32: 4 GiB - 1.
}

// ---------------------------------------------------------------- the PC connection (always on)

static struct {
    pthread_t thread;
    bool started;
    volatile bool stop;
    volatile bool connected;
    char speed[24];
} g_pc;

// Runs while a transfer waits for the PC: stopping cancels it.
static bool waitHook(void)
{
    return g_pc.stop;
}

static void *pcMain(void *arg)
{
    (void)arg;
    coresMoveWorker();
    bool posted = false;
    u32 urb = 0;
    u8 *cmd = mtpCommandBuffer();
    int last_state = -2;
    while (!g_pc.stop) {
        // A cable pulled out leaves usb:ds unable to enumerate on the next plug-in: register the device again.
        int state = usbMtpState();
        bool restart = false;
        if (state != last_state) {
            logLine("mtp: usb state %d -> %d", last_state, state);
            if (state == UsbState_Detached && last_state >= 0)
                restart = true;
            last_state = state;
        }
        if (restart) {
            posted = false;
            mtpReset();
            usbMtpExit();
            Result rc = usbMtpInit();
            if (R_FAILED(rc))
                logLine("mtp: USB setup failed again: 0x%x", rc);
            g_pc.connected = false;
            last_state = usbMtpState();
            continue;
        }
        bool configured = usbMtpConfigured();
        if (configured != g_pc.connected) {
            if (configured) {
                snprintf(g_pc.speed, sizeof(g_pc.speed), "%s", usbMtpSpeedName());
                logLine("mtp: PC connected (%s)", g_pc.speed);
            } else {
                logLine("mtp: PC disconnected");
                if (posted)
                    usbMtpReadCancel();
                posted = false;
                mtpReset();
            }
            g_pc.connected = configured;
        }
        if (!configured) {
            svcSleepThread(50000000ull);
            continue;
        }
        if (!posted) {
            // One packet: a command container always fits in one.
            if (R_FAILED(usbMtpReadPost(cmd, usbMtpPacketSize(), &urb))) {
                svcSleepThread(50000000ull);
                continue;
            }
            posted = true;
        }
        Result rrc = 0;
        u32 got = 0;
        if (!usbMtpReadPoll(urb, 50000000ull, &rrc, &got))
            continue;
        posted = false;
        if (R_FAILED(rrc))
            continue;
        if (!mtpHandle(cmd, got)) {
            logLine("mtp: a transfer failed, waiting for the PC");
            mtpReset();
        }
    }
    if (posted)
        usbMtpReadCancel();
    return NULL;
}

bool pcStart(const PcStorage *storages, int count, char *error, size_t error_size)
{
    if (g_pc.started)
        return true;
    MtpStorage list[PC_STORAGES_MAX];
    int n = 0;
    for (int i = 0; i < count && n < PC_STORAGES_MAX; i++)
        list[n++] = (MtpStorage){storages[i].name, storages[i].path, storages[i].read_only};
    if (!mtpInit(list, n)) {
        mtpExit();
        snprintf(error, error_size, "Not enough memory for it. Close other apps and try again.");
        return false;
    }
    usbMtpSetWaitHook(waitHook);
    Result rc = usbMtpInit();
    if (R_FAILED(rc)) {
        mtpExit();
        snprintf(error, error_size, "The console's USB port couldn't be set up (0x%X).", rc);
        logLine("mtp: USB setup failed: 0x%x", rc);
        return false;
    }
    g_pc.stop = false;
    g_pc.connected = false;
    g_pc.speed[0] = '\0';
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 256 * 1024);
    g_pc.started = pthread_create(&g_pc.thread, &attr, pcMain, NULL) == 0;
    pthread_attr_destroy(&attr);
    if (!g_pc.started) {
        usbMtpExit();
        mtpExit();
        snprintf(error, error_size, "Couldn't start it.");
        return false;
    }
    logLine("mtp: PC connection on (USB %04X:%04X)", MTP_USB_VID, MTP_USB_PID);
    return true;
}

void pcStop(void)
{
    if (!g_pc.started)
        return;
    g_pc.stop = true;
    pthread_join(g_pc.thread, NULL);
    g_pc.started = false;
    g_pc.connected = false;
    usbMtpExit();
    mtpExit();
    logLine("mtp: PC connection off");
}

void pcStatus(PcStatus *out)
{
    memset(out, 0, sizeof(*out));
    out->running = g_pc.started;
    if (!g_pc.started)
        return;
    out->connected = g_pc.connected;
    snprintf(out->speed, sizeof(out->speed), "%s", g_pc.speed);
    MtpActivity a;
    mtpActivity(&a);
    snprintf(out->verb, sizeof(out->verb), "%s", a.verb);
    snprintf(out->file, sizeof(out->file), "%s", a.file);
    snprintf(out->path, sizeof(out->path), "%s", a.path);
    out->done = (long long)a.done;
    out->total = a.total == UINT64_MAX ? -1 : (long long)a.total;
    out->changes = a.changes;
}
