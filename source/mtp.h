// SPDX-License-Identifier: MIT
// KaiMods: from asuasu/ounce-mtp (MIT), console/source/mtp.h, changed for
// several storages and for KaiMods' screen and log. See third_party/ounce-mtp/.
//
// MTP responder: parses commands from the host and answers them.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define MTP_CHUNK (1u << 20)  // Largest dataset (object info, handle lists, ...).
#define MTP_XFER (4u << 20)   // USB transfer size for file data (ounce-mtp: 8 MiB; 4 keeps KaiMods' memory down).
#define MTP_STORAGES_MAX 8

typedef struct {
    const char *name;  // What the PC shows ("SD card").
    const char *path;  // Its top folder ("sdmc:/").
    bool readOnly;
} MtpStorage;

bool mtpInit(const MtpStorage *storages, int count);
void mtpExit(void);
/// Forget the session after the host went away.
void mtpReset(void);
/// Buffer for the next command container (page-aligned, 0x1000 bytes).
uint8_t *mtpCommandBuffer(void);
/// Handle one container received on bulk OUT. Returns false on a transport
/// error, after which USB should be reset.
bool mtpHandle(const uint8_t *data, uint32_t len);

// What the PC is doing, for the screen.
typedef struct {
    char verb[16];   // "Receiving", "Sending", "" when idle.
    char file[128];
    char path[512];        // KaiMods: the whole path of that file.
    uint64_t done, total;  // total: UINT64_MAX when not known.
    uint32_t changes;      // Goes up whenever the PC adds, deletes, moves or renames something.
} MtpActivity;
void mtpActivity(MtpActivity *out);

// A line for KaiMods' log (a leading "\r" or "\n" and a trailing "\n" are dropped).
void mtpLog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
