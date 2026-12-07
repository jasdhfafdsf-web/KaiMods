// What the Files tab reaches beyond the SD card: External Storage (USB drives), and the PC connection
// (the console as an MTP device, like a phone). places_switch.c on the console;
// the PC tests and previews stand in for it (tests/preview_platform.c).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "util.h"

// ---------------------------------------------------------------- USB drives

#define USB_DRIVES_MAX 4

typedef struct {
    char name[128];  // "SanDisk Ultra"
    char root[16];   // "ums0:/"
    char fs[16];     // "exFAT"
    bool writable;   // FAT32 and exFAT; NTFS and ext4 are read only.
} UsbDrive;

// Starts watching for USB drives (a thread of its own on the console).
void usbStart(void);
void usbStop(void);
// True when the drives changed since the last call (call it every frame).
bool usbPoll(void);
int usbDrives(UsbDrive *out, int max);
// Why no drive is ready, in a sentence ("Plug in a USB drive...").
void usbNote(char *out, size_t size);
// The drive path is on, or NULL.
bool usbDriveOf(const char *path, UsbDrive *out);
// The largest file the drive holds (FAT32: 4 GiB - 1), 0 for no limit or not a USB drive.
long long usbMaxFile(const char *path);

// ---------------------------------------------------------------- the PC connection (always on)

#define PC_STORAGES_MAX 6

typedef struct {
    char name[64];             // What the PC shows ("SD card").
    char path[KM_PATH_MAX];    // Its top folder.
    bool read_only;
} PcStorage;

typedef struct {
    bool running;      // Waiting for a PC, or connected.
    bool connected;    // A PC has the console open.
    char speed[24];    // "USB 3"...
    char verb[16];     // "Receiving", "Sending", "" when idle.
    char file[128];
    char path[512];    // The file's whole path.
    long long done, total;  // total < 0 when not known.
    unsigned changes;  // Goes up when the PC changed files.
    char error[160];   // Why it couldn't start.
} PcStatus;

// Shows these folders to a PC over USB until pcStop. False (error set) if USB can't be used.
bool pcStart(const PcStorage *storages, int count, char *error, size_t error_size);
void pcStop(void);
void pcStatus(PcStatus *out);
