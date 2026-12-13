// SPDX-License-Identifier: MIT
// KaiMods: from asuasu/ounce-mtp (MIT), console/source/mtp.c, changed for
// several storages (SD card, kaiHEN mods, External Storage), for files.c's
// protected paths, and for KaiMods' screen and log. See third_party/ounce-mtp/.
// A minimal MTP responder.
// References: "Media Transfer Protocol v1.1" (USB-IF) and PTP (ISO 15740).
#include <dirent.h>
#include <errno.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
#include <stdarg.h>
#include <switch.h>

#include "files.h"
#include "log.h"
#include "mtp.h"
#include "mtp_objects.h"
#include "mtp_usb.h"
#include "xferlog.h"

#define logPrintf mtpLog

// Container types
#define CT_COMMAND  1
#define CT_DATA     2
#define CT_RESPONSE 3
#define HDR 12

// Operations
#define OP_GetDeviceInfo            0x1001
#define OP_OpenSession              0x1002
#define OP_CloseSession             0x1003
#define OP_GetStorageIDs            0x1004
#define OP_GetStorageInfo           0x1005
#define OP_GetNumObjects            0x1006
#define OP_GetObjectHandles         0x1007
#define OP_GetObjectInfo            0x1008
#define OP_GetObject                0x1009
#define OP_DeleteObject             0x100B
#define OP_SendObjectInfo           0x100C
#define OP_SendObject               0x100D
#define OP_GetDevicePropDesc        0x1014
#define OP_GetDevicePropValue       0x1015
#define OP_MoveObject               0x1019
#define OP_GetPartialObject         0x101B
#define OP_GetObjectPropsSupported  0x9801
#define OP_GetObjectPropDesc        0x9802
#define OP_GetObjectPropValue       0x9803
#define OP_SetObjectPropValue       0x9804
#define OP_GetObjectPropList        0x9805
#define OP_SendObjectPropList       0x9808
#define OP_GetPartialObject64       0x95C1

// Responses
#define RC_OK                       0x2001
#define RC_GeneralError             0x2002
#define RC_SessionNotOpen           0x2003
#define RC_InvalidTransactionID     0x2004
#define RC_OperationNotSupported    0x2005
#define RC_IncompleteTransfer       0x2007
#define RC_InvalidStorageID         0x2008
#define RC_InvalidObjectHandle      0x2009
#define RC_DevicePropNotSupported   0x200A
#define RC_StoreFull                0x200C
#define RC_AccessDenied             0x200F
#define RC_NoValidObjectInfo        0x2015
#define RC_InvalidParentObject      0x201A
#define RC_InvalidParameter         0x201D
#define RC_InvalidObjectPropCode    0xA801
#define RC_InvalidDataset           0xA806
#define RC_SpecByGroupUnsupported   0xA807
#define RC_SpecByDepthUnsupported   0xA808

// Formats
#define FMT_Undefined   0x3000
#define FMT_Association 0x3001

// Data types
#define DT_UINT16  0x0004
#define DT_UINT32  0x0006
#define DT_UINT64  0x0008
#define DT_UINT128 0x000A
#define DT_STR     0xFFFF

// Object properties
#define PR_StorageID        0xDC01
#define PR_ObjectFormat     0xDC02
#define PR_ProtectionStatus 0xDC03
#define PR_ObjectSize       0xDC04
#define PR_ObjectFileName   0xDC07
#define PR_DateCreated      0xDC08
#define PR_DateModified     0xDC09
#define PR_ParentObject     0xDC0B
#define PR_PersistentUID    0xDC41
#define PR_Name             0xDC44

#define DPR_FriendlyName    0xD402

#define DEVICE_NAME "Nintendo Switch 2"
// Storage i's ID: 0x00010001, 0x00020001, ...
#define STORAGE_ID(i) ((((u32)(i) + 1) << 16) | 1u)

static const u16 k_ops[] = {
    OP_GetDeviceInfo, OP_OpenSession, OP_CloseSession, OP_GetStorageIDs,
    OP_GetStorageInfo, OP_GetNumObjects, OP_GetObjectHandles, OP_GetObjectInfo,
    OP_GetObject, OP_DeleteObject, OP_SendObjectInfo, OP_SendObject,
    OP_GetDevicePropDesc, OP_GetDevicePropValue, OP_MoveObject,
    OP_GetPartialObject, OP_GetObjectPropsSupported, OP_GetObjectPropDesc,
    OP_GetObjectPropValue, OP_SetObjectPropValue, OP_GetObjectPropList,
    OP_SendObjectPropList, OP_GetPartialObject64,
};
static const u16 k_props[] = {
    PR_StorageID, PR_ObjectFormat, PR_ProtectionStatus, PR_ObjectSize,
    PR_ObjectFileName, PR_DateCreated, PR_DateModified, PR_ParentObject,
    PR_PersistentUID, PR_Name,
};

typedef struct {
    u32 len;
    u16 type;
    u16 code;
    u32 tid;
    u32 p[5];
} NX_PACKED Container;

static u8* g_cmd;     // command container (0x1000)
static u8* g_rsp;     // response container (0x1000)
static u8* g_buf[2];  // MTP_XFER each
static bool g_session;

// SendObjectInfo leaves the object that SendObject then fills.
static u32 g_sendHandle;
static u64 g_sendSize;   // UINT64_MAX when the host did not say

// KaiMods: the storages, and what's happening (for the screen).
static struct {
    char name[64];
    char path[OBJ_PATH_MAX];
    bool readOnly;
} g_st[MTP_STORAGES_MAX];
static int g_stCount;
static Mutex g_actLock;
static MtpActivity g_act;

void mtpLog(const char* fmt, ...) {
    char line[400];
    va_list args;
    va_start(args, fmt);
    vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    char* s = line;
    while (*s == '\r' || *s == '\n') s++;
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == ' ')) s[--n] = 0;
    if (*s) logLine("mtp: %s", s);
}

static void logFsDiag(const char* what, const char* path, const char* path2) {
    logPrintf("%s %s%s%s failed (errno %d)", what, path, path2 ? " -> " : "", path2 ? path2 : "", errno);
}

static void changed(void) {
    mutexLock(&g_actLock);
    g_act.changes++;
    mutexUnlock(&g_actLock);
}

// The file being sent or received (NULL: done).
static void activityFile(const char* path) {
    mutexLock(&g_actLock);
    snprintf(g_act.file, sizeof(g_act.file), "%s", path ? pathName(path) : "");
    snprintf(g_act.path, sizeof(g_act.path), "%s", path ? path : "");
    if (!path) {
        g_act.verb[0] = 0;
        g_act.done = g_act.total = 0;
    }
    mutexUnlock(&g_actLock);
}

void mtpActivity(MtpActivity* out) {
    mutexLock(&g_actLock);
    *out = g_act;
    mutexUnlock(&g_actLock);
}

//---------------------------------------------------------------------------
// Dataset writer / reader
//---------------------------------------------------------------------------
typedef struct { u8* p; u32 n, cap; bool overflow; } W;

static void wput(W* w, const void* v, u32 n) {
    if (w->n + n > w->cap) { w->overflow = true; return; }
    memcpy(w->p + w->n, v, n);
    w->n += n;
}
static void w8(W* w, u8 v)   { wput(w, &v, 1); }
static void w16(W* w, u16 v) { wput(w, &v, 2); }
static void w32(W* w, u32 v) { wput(w, &v, 4); }
static void w64(W* w, u64 v) { wput(w, &v, 8); }

static void wstr(W* w, const char* s) {
    if (!s || !*s) { w8(w, 0); return; }
    u16 tmp[256];
    ssize_t n = utf8_to_utf16(tmp, (const u8*)s, 254);
    if (n < 0) n = 0;
    tmp[n++] = 0;
    w8(w, (u8)n);
    wput(w, tmp, n * 2);
}

static void warr16(W* w, const u16* v, u32 n) {
    w32(w, n);
    for (u32 i = 0; i < n; i++) w16(w, v[i]);
}

// Read a PTP string at *off. Returns false when it runs past `len`.
static bool rstr(const u8* p, u32 len, u32* off, char* out, size_t outSize) {
    if (*off >= len) return false;
    u32 n = p[(*off)++];
    if (*off + n * 2 > len) return false;
    u16 tmp[256];
    memcpy(tmp, p + *off, n * 2);
    *off += n * 2;
    if (n == 0) { out[0] = 0; return true; }
    tmp[n - 1] = 0;
    ssize_t m = utf16_to_utf8((u8*)out, tmp, outSize - 1);
    if (m < 0) return false;
    out[m] = 0;
    return true;
}

static void dateStr(time_t t, char* out, size_t size) {
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(out, size, "%Y%m%dT%H%M%S", &tm);
}

//---------------------------------------------------------------------------
// Progress
//---------------------------------------------------------------------------
// KaiMods: progress goes to the top bar.
static void progressStart(void) {}

static void progress(const char* verb, u64 done, u64 total, bool force) {
    (void)force;
    mutexLock(&g_actLock);
    snprintf(g_act.verb, sizeof(g_act.verb), "%s",
             !strcmp(verb, "recv") ? "Receiving" : !strcmp(verb, "send") ? "Sending" : "");
    g_act.done = done;
    g_act.total = total;
    mutexUnlock(&g_actLock);
}

//---------------------------------------------------------------------------
// Transport
//---------------------------------------------------------------------------
static bool respond(const Container* cmd, u16 code, int np, u32 a, u32 b, u32 c) {
    Container* r = (Container*)g_rsp;
    memset(r, 0, sizeof(*r));
    r->len = HDR + np * 4;
    r->type = CT_RESPONSE;
    r->code = code;
    r->tid = cmd->tid;
    r->p[0] = a; r->p[1] = b; r->p[2] = c;
    if (code != RC_OK) logPrintf("  -> error 0x%04x\n", code);
    return R_SUCCEEDED(usbMtpWrite(r, r->len));
}

static void fillHeader(u8* buf, const Container* cmd, u64 total) {
    Container* h = (Container*)buf;
    h->len = total > 0xFFFFFFFFull ? 0xFFFFFFFFu : (u32)total;
    h->type = CT_DATA;
    h->code = cmd->code;
    h->tid = cmd->tid;
}

// Data phase for a dataset built in g_buf[0] (header space reserved).
static bool sendDataset(const Container* cmd, W* w) {
    if (w->overflow) return false;
    fillHeader(w->p - HDR, cmd, w->n + HDR);
    u32 total = w->n + HDR;
    return R_SUCCEEDED(usbMtpWriteLast(w->p - HDR, total, total % usbMtpPacketSize() == 0));
}

static W datasetWriter(void) {
    return (W){ g_buf[0] + HDR, 0, MTP_CHUNK - HDR, false };
}

// Receive a small data phase (a dataset) into g_buf[0]; *payload points at
// the bytes after the container header.
static bool recvDataset(const u8** payload, u32* len) {
    u32 pkt = usbMtpPacketSize();
    u32 got = 0;
    Result rc0 = usbMtpRead(g_buf[0], pkt, &got);
    if (R_FAILED(rc0) || got < HDR) {
        logPrintf("  dataset: first read failed: rc 0x%x, %u bytes\n", rc0, got);
        return false;
    }
    Container* h = (Container*)g_buf[0];
    if (h->type != CT_DATA || h->len < HDR || h->len > MTP_CHUNK - 0x1000) {
        logPrintf("  dataset: unexpected container type %u code 0x%04x length %u (%u bytes)\n",
                  h->type, h->code, h->len, got);
        return false;
    }
    // Keep the data contiguous: the first packet goes right before the page
    // where the rest of the data lands.
    u8* base = g_buf[0] + 0x1000 - got;
    memmove(base, g_buf[0], got);
    u32 total = ((Container*)base)->len;
    if (got < total) {
        // base + got is g_buf[0] + 0x1000: page-aligned, as usb:ds requires.
        u32 more = 0;
        Result rc1 = got == pkt ? usbMtpRead(base + got, total - got, &more) : 0;
        if (got != pkt || R_FAILED(rc1) || got + more < total) {
            logPrintf("  dataset: short: %u of %u bytes (rc 0x%x)\n", got + more, total, rc1);
            return false;
        }
    }
    // The host follows a phase that fills its last packet with a zero-length
    // packet; it waits for us to take it before it reads our response.
    if (total % pkt == 0) usbMtpReadZlp(2000000000ull);
    *payload = base + HDR;
    *len = total - HDR;
    return true;
}

typedef bool (*Sink)(void* ctx, const u8* data, u32 len);

// Receive the data phase of SendObject in MTP_XFER pieces, overlapping USB
// with `sink` (the SD card write). `expected` is the object size from
// SendObjectInfo/SendObjectPropList, UINT64_MAX when the host did not say
// (SendObjectInfo for 4 GiB or more). A known size sets the length; the
// container length is not trusted past 4 GiB (libmtp wraps it to 32 bits,
// Windows sends an unrelated small number). With an unknown size the phase
// ends on the first short packet.
static bool recvStream(Sink sink, void* ctx, u64* outBytes, const char* verb, u64 expected, bool largeObject) {
    u32 pkt = usbMtpPacketSize();
    u32 got = 0;
    Result rc0 = usbMtpRead(g_buf[1], pkt, &got);
    if (R_FAILED(rc0) || got < HDR) {
        logPrintf("  data phase: first read failed: rc 0x%x, %u bytes\n", rc0, got);
        return false;
    }
    // Copy what we need from the header: g_buf[1] is reused for file data.
    const Container* h = (const Container*)g_buf[1];
    if (h->type != CT_DATA) {
        logPrintf("  data phase: expected data, got container type %u code 0x%04x length %u (%u bytes)\n",
                  h->type, h->code, h->len, got);
        return false;
    }
    const u32 containerLen = h->len;
    u64 len64 = containerLen;
    bool known = containerLen != 0xFFFFFFFFu && !largeObject;
    // A size from SendObjectInfo/SendObjectPropList decides the length, as
    // in Android's MTP server: hosts do not agree on the container length
    // past 4 GiB (libmtp wraps it to 32 bits, Windows sends a small
    // unrelated number, the spec says 0xFFFFFFFF).
    if (expected != UINT64_MAX) {
        len64 = expected + HDR;
        known = true;
        if (containerLen != (u32)len64 && containerLen != 0xFFFFFFFFu)
            logPrintf("  container length %u ignored: using the announced size\n", containerLen);
    }
    if (known && len64 < got) {
        logPrintf("  data phase: container length %u but the first packet has %u bytes (expected %llu)\n",
                  containerLen, got, (unsigned long long)expected);
        return false;
    }
    const u64 total = known ? len64 - HDR : UINT64_MAX;
    u64 remaining = known ? len64 - got : UINT64_MAX;
    u64 bytes = got - HDR;
    progressStart();
    if (got - HDR && sink && !sink(ctx, g_buf[1] + HDR, got - HDR)) sink = NULL;

    // With a known length, the length alone ends the phase (hosts may split
    // their writes so that short packets appear mid-stream). With an unknown
    // length (> 4 GiB) a short packet ends it, except that libmtp sends the
    // 12-byte header on its own first.
    bool done = known ? remaining == 0 : (got < pkt && got != HDR);
    int cur = 0;
    u32 urb = 0, want = 0;
    if (!done) {
        want = (u32)(remaining < MTP_XFER ? remaining : MTP_XFER);
        if (R_FAILED(usbMtpReadPost(g_buf[cur], want, &urb))) return false;
    }
    while (!done) {
        u32 n = 0;
        Result rc = usbMtpReadWait(urb, &n);
        if (R_FAILED(rc)) {
            logPrintf("  USB read failed: rc 0x%x after %llu bytes\n", rc, (unsigned long long)bytes);
            return false;
        }
        if (known) {
            remaining -= n;
            done = remaining == 0;
            if (n == 0 && !done) {   // zero-length packet before the end: host gave up
                logPrintf("  data phase ended early: %llu bytes left\n", (unsigned long long)remaining);
                return false;
            }
        } else {
            done = n < want;
        }
        const u8* data = g_buf[cur];
        if (!done) {
            cur ^= 1;
            want = (u32)(remaining < MTP_XFER ? remaining : MTP_XFER);
            if (R_FAILED(usbMtpReadPost(g_buf[cur], want, &urb))) return false;
        }
        if (n && sink && !sink(ctx, data, n)) sink = NULL; // keep draining
        bytes += n;
        progress(verb, bytes, total, false);
    }
    // Over a known length the host follows a phase that fills its last
    // packet with a zero-length packet.
    if (known && len64 % pkt == 0) usbMtpReadZlp(2000000000ull);
    if (!known) logPrintf("  unknown-length phase: %llu bytes (first transfer %u bytes)\n",
                          (unsigned long long)bytes, got);
    progress(verb, bytes, bytes, true);
    logPrintf("\n");
    *outBytes = bytes;
    return true;
}

// Send `size` bytes of `f` from `offset` as a data phase, reading the next
// chunk from SD while the current one goes over USB.
static bool sendFile(const Container* cmd, FILE* f, u64 offset, u64 size, bool* ioError) {
    u32 pkt = usbMtpPacketSize();
    u64 total = size + HDR;
    bool needZlp = total % pkt == 0;
    *ioError = false;
    if (fseeko(f, offset, SEEK_SET) != 0) *ioError = true;

    int cur = 0;
    fillHeader(g_buf[cur], cmd, total);
    u64 left = size;
    u32 first = (u32)(left < MTP_XFER - HDR ? left : MTP_XFER - HDR);
    if (!*ioError && fread(g_buf[cur] + HDR, 1, first, f) != first) *ioError = true;
    u32 n = first + HDR;
    left -= first;
    u64 sent = 0;
    progressStart();

    for (;;) {
        if (left == 0) {
            if (R_FAILED(usbMtpWriteLast(g_buf[cur], n, needZlp))) return false;
            break;
        }
        u32 urb;
        if (R_FAILED(usbMtpWritePost(g_buf[cur], n, &urb))) return false;
        int nxt = cur ^ 1;
        u32 m = (u32)(left < MTP_XFER ? left : MTP_XFER);
        if (*ioError) memset(g_buf[nxt], 0, m);
        else if (fread(g_buf[nxt], 1, m, f) != m) { *ioError = true; memset(g_buf[nxt], 0, m); }
        u32 got = 0;
        if (R_FAILED(usbMtpWriteWait(urb, &got)) || got != n) return false;
        sent += n;
        progress("send", sent, total, false);
        left -= m;
        cur = nxt;
        n = m;
    }
    progress("send", total, total, true);
    logPrintf("\n");
    return true;
}

//---------------------------------------------------------------------------
// Helpers
//---------------------------------------------------------------------------
// A storage ID's index, -1 if it names none.
static int storageIndex(u32 id) {
    if ((id & 0xFFFFu) != 1u) return -1;
    int i = (int)(id >> 16) - 1;
    return i >= 0 && i < g_stCount ? i : -1;
}

static bool storageOk(u32 id) { return id == 0xFFFFFFFFu || id == 0 || storageIndex(id) >= 0; }

// A parent parameter: 0xFFFFFFFF (or 0) is the top of the storage named, or
// OBJ_ROOT (every storage's top) when none is.
static u32 parentParam(u32 storage, u32 p) {
    if (p != 0xFFFFFFFFu && p != 0) return p;
    int i = storageIndex(storage);
    return i >= 0 ? objStorageRoot(i) : OBJ_ROOT;
}

static u32 storageOfObj(const Obj* o) { return STORAGE_ID(o->storage); }

// Every storage's top level (or everything in them).
static int listTops(bool recursive, uint32_t** out) {
    uint32_t* all = NULL;
    int total = 0;
    for (int i = 0; i < g_stCount; i++) {
        uint32_t* hs = NULL;
        int n = objList(objStorageRoot(i), recursive, &hs);
        if (n > 0) {
            uint32_t* grown = realloc(all, (size_t)(total + n) * sizeof(uint32_t));
            if (grown) {
                memcpy(grown + total, hs, (size_t)n * sizeof(uint32_t));
                all = grown;
                total += n;
            }
        }
        free(hs);
    }
    *out = all;
    return total;
}

// The Switch 2's SD filesystem accepts names with non-ASCII characters when
// creating them, but then leaves them out of directory listings and refuses
// to rename to them, so nothing could list or delete such a file afterwards.
static bool asciiOnly(const char* name) {
    for (const unsigned char* p = (const unsigned char*)name; *p; p++)
        if (*p >= 0x80) return false;
    return true;
}

static bool validName(const char* name) {
    if (!name[0] || !strcmp(name, ".") || !strcmp(name, "..") || strchr(name, '/') ||
        strchr(name, '\\') || strchr(name, ':'))
        return false;
    if (!asciiOnly(name)) {
        logPrintf("refused '%s': the SD card cannot list non-ASCII names\n", name);
        return false;
    }
    return true;
}

// KaiMods: deletes go through files.c, which keeps the console's own files,
// kaiHEN's and KaiMods' records safe (-2: refused for that), and works on USB
// drives too.
static int rmTree(const char* path) {
    // KaiMods itself, from the PC: allowed, so a new copy can take its place
    // (KaiMods runs from memory and doesn't hold its file open).
    if (filesSelfReplaceable(path)) {
        if (unlink(path) == 0) {
            logPrintf("  KaiMods' own file deleted from the PC: a new copy can take its place\n");
            return 0;
        }
        logFsDiag("delete", path, NULL);
        return -1;
    }
    char error[200];
    if (filesDelete(path, error, sizeof(error))) return 0;
    logPrintf("  delete of %s not done: %s\n", path, error);
    return filesProtected(path) ? -2 : -1;
}

static void storageSpace(int storage, u64* total, u64* free) {
    struct statvfs st;
    *total = *free = 0;
    if (storage >= 0 && storage < g_stCount && statvfs(g_st[storage].path, &st) == 0) {
        *total = (u64)st.f_blocks * st.f_frsize;
        *free = (u64)st.f_bavail * st.f_frsize;
    }
}

static bool propValue(W* w, u32 handle, const Obj* o, const struct stat* st, u16 prop) {
    char date[32];
    switch (prop) {
    case PR_StorageID:        w32(w, storageOfObj(o)); return true;
    case PR_ObjectFormat:     w16(w, o->isDir ? FMT_Association : FMT_Undefined); return true;
    case PR_ProtectionStatus: w16(w, 0); return true;
    case PR_ObjectSize:       w64(w, o->isDir ? 0 : (u64)st->st_size); return true;
    case PR_ObjectFileName:
    case PR_Name:             wstr(w, o->name); return true;
    case PR_DateCreated:
    case PR_DateModified:     dateStr(st->st_mtime, date, sizeof(date)); wstr(w, date); return true;
    case PR_ParentObject:     w32(w, objShownParent(o)); return true;
    case PR_PersistentUID:    w64(w, handle); w64(w, 0); return true;
    default:                  return false;
    }
}

static u16 propType(u16 prop) {
    switch (prop) {
    case PR_StorageID: case PR_ParentObject: return DT_UINT32;
    case PR_ObjectFormat: case PR_ProtectionStatus: return DT_UINT16;
    case PR_ObjectSize: return DT_UINT64;
    case PR_PersistentUID: return DT_UINT128;
    case PR_ObjectFileName: case PR_Name: case PR_DateCreated: case PR_DateModified: return DT_STR;
    default: return 0;
    }
}

//---------------------------------------------------------------------------
// Operations
//---------------------------------------------------------------------------
static bool opGetDeviceInfo(const Container* c) {
    W w = datasetWriter();
    w16(&w, 100);                         // standard version
    w32(&w, 6);                           // vendor extension: Microsoft
    w16(&w, 100);
    wstr(&w, "microsoft.com: 1.0; android.com: 1.0;");
    w16(&w, 0);                           // functional mode
    warr16(&w, k_ops, sizeof(k_ops) / 2);
    static const u16 events[] = { 0x4002, 0x4003 };
    warr16(&w, events, 2);
    static const u16 devProps[] = { DPR_FriendlyName };
    warr16(&w, devProps, 1);
    warr16(&w, NULL, 0);                  // capture formats
    static const u16 formats[] = { FMT_Undefined, FMT_Association };
    warr16(&w, formats, 2);
    wstr(&w, "Nintendo");
    wstr(&w, DEVICE_NAME);
    wstr(&w, "KaiMods " KAIMODS_VERSION);
    wstr(&w, "kaimods");
    return sendDataset(c, &w) && respond(c, RC_OK, 0, 0, 0, 0);
}

static bool opGetStorageIDs(const Container* c) {
    W w = datasetWriter();
    w32(&w, (u32)g_stCount);
    for (int i = 0; i < g_stCount; i++) w32(&w, STORAGE_ID(i));
    return sendDataset(c, &w) && respond(c, RC_OK, 0, 0, 0, 0);
}

static bool opGetStorageInfo(const Container* c) {
    int i = storageIndex(c->p[0]);
    if (i < 0) return respond(c, RC_InvalidStorageID, 0, 0, 0, 0);
    u64 total, free;
    storageSpace(i, &total, &free);
    W w = datasetWriter();
    w16(&w, 0x0004);   // removable RAM
    w16(&w, 0x0002);   // generic hierarchical
    w16(&w, g_st[i].readOnly ? 0x0001 : 0x0000);   // read only / read-write
    w64(&w, total);
    w64(&w, free);
    w32(&w, 0xFFFFFFFFu);
    wstr(&w, g_st[i].name);
    wstr(&w, "");
    return sendDataset(c, &w) && respond(c, RC_OK, 0, 0, 0, 0);
}

// GetObjectHandles / GetNumObjects share the listing.
static int listFor(const Container* c, uint32_t** out, u16* err) {
    if (!storageOk(c->p[0])) { *err = RC_InvalidStorageID; return -1; }
    u32 parent = c->p[2];
    bool recursive = parent == 0;            // 0 = every object in the storage
    parent = parentParam(c->p[0], parent);
    int n = parent == OBJ_ROOT ? listTops(recursive, out) : objList(parent, recursive, out);
    if (n < 0) { *err = RC_InvalidParentObject; return -1; }
    u32 fmt = c->p[1];
    if (fmt && fmt != 0xFFFFFFFFu) {         // filter by format
        int k = 0;
        for (int i = 0; i < n; i++) {
            const Obj* o = objGet((*out)[i]);
            u16 f = o && o->isDir ? FMT_Association : FMT_Undefined;
            if (f == fmt) (*out)[k++] = (*out)[i];
        }
        n = k;
    }
    return n;
}

static bool opGetObjectHandles(const Container* c) {
    uint32_t* hs = NULL;
    u16 err = 0;
    int n = listFor(c, &hs, &err);
    if (n < 0) return respond(c, err, 0, 0, 0, 0);
    W w = datasetWriter();
    w32(&w, n);
    for (int i = 0; i < n; i++) w32(&w, hs[i]);
    free(hs);
    if (w.overflow) return respond(c, RC_GeneralError, 0, 0, 0, 0);
    return sendDataset(c, &w) && respond(c, RC_OK, 0, 0, 0, 0);
}

static bool opGetNumObjects(const Container* c) {
    uint32_t* hs = NULL;
    u16 err = 0;
    int n = listFor(c, &hs, &err);
    free(hs);
    if (n < 0) return respond(c, err, 0, 0, 0, 0);
    return respond(c, RC_OK, 1, n, 0, 0);
}

static bool statObj(u32 handle, const Obj** o, struct stat* st, char* path) {
    *o = objGet(handle);
    if (!*o || !objPath(handle, path, OBJ_PATH_MAX)) return false;
    if (stat(path, st) == 0) return true;
    logFsDiag("stat", path, NULL);
    return false;
}

static bool opGetObjectInfo(const Container* c) {
    const Obj* o;
    struct stat st;
    char path[OBJ_PATH_MAX], date[32];
    if (!statObj(c->p[0], &o, &st, path)) return respond(c, RC_InvalidObjectHandle, 0, 0, 0, 0);
    W w = datasetWriter();
    w32(&w, storageOfObj(o));
    w16(&w, o->isDir ? FMT_Association : FMT_Undefined);
    w16(&w, 0);                                         // protection
    u64 size = o->isDir ? 0 : (u64)st.st_size;
    w32(&w, size > 0xFFFFFFFFull ? 0xFFFFFFFFu : (u32)size);
    w16(&w, 0); w32(&w, 0); w32(&w, 0); w32(&w, 0);     // thumb format/size/w/h
    w32(&w, 0); w32(&w, 0); w32(&w, 0);                 // image w/h/depth
    w32(&w, objShownParent(o));
    w16(&w, o->isDir ? 0x0001 : 0x0000);                // association: generic folder
    w32(&w, 0);
    w32(&w, 0);                                         // sequence number
    wstr(&w, o->name);
    dateStr(st.st_mtime, date, sizeof(date));
    wstr(&w, date);
    wstr(&w, date);
    wstr(&w, "");
    return sendDataset(c, &w) && respond(c, RC_OK, 0, 0, 0, 0);
}

static bool getObjectRange(const Container* c, u32 handle, u64 offset, u64 max, bool partial) {
    const Obj* o;
    struct stat st;
    char path[OBJ_PATH_MAX];
    if (!statObj(handle, &o, &st, path) || o->isDir) return respond(c, RC_InvalidObjectHandle, 0, 0, 0, 0);
    u64 size = (u64)st.st_size;
    u64 n = offset >= size ? 0 : size - offset;
    if (partial && n > max) n = max;
    FILE* f = fopen(path, "rb");
    if (!f) return respond(c, RC_AccessDenied, 0, 0, 0, 0);
    setvbuf(f, NULL, _IONBF, 0);
    if (!partial || n > (8u << 20)) logPrintf("GET %s (%.1f MiB)\n", path + 5, n / 1048576.0);
    bool ioError;
    activityFile(path);
    bool ok = sendFile(c, f, offset, n, &ioError);
    activityFile(NULL);
    fclose(f);
    if (!ok) return false;
    if (ioError) return respond(c, RC_IncompleteTransfer, 0, 0, 0, 0);
    // KaiMods: in the transfer log once the PC has all of it (pieces: with the last one).
    if (!partial || offset + n >= size) xferLogAdd(XFER_SENT, path, NULL, (long long)size);
    return partial ? respond(c, RC_OK, 1, (u32)n, 0, 0) : respond(c, RC_OK, 0, 0, 0, 0);
}

static bool opDeleteObject(const Container* c) {
    u32 h = c->p[0];
    if (h == 0xFFFFFFFFu) return respond(c, RC_AccessDenied, 0, 0, 0, 0);
    char path[OBJ_PATH_MAX];
    const Obj* o = objGet(h);
    if (!o || !objPath(h, path, sizeof(path))) return respond(c, RC_InvalidObjectHandle, 0, 0, 0, 0);
    if (o->isStorage || g_st[o->storage].readOnly) return respond(c, RC_AccessDenied, 0, 0, 0, 0);
    logPrintf("DELETE %s\n", path);
    int rc = rmTree(path);
    if (rc == -2) return respond(c, RC_AccessDenied, 0, 0, 0, 0);
    objForget(h);
    changed();
    xferLogAdd(rc == 0 ? XFER_DELETED : XFER_FAILED, path, NULL, 0);
    return respond(c, rc == 0 ? RC_OK : RC_GeneralError, 0, 0, 0, 0);
}

// Create the object announced by SendObjectInfo or SendObjectPropList: a
// folder right away, a file that the following SendObject fills. `size` is
// UINT64_MAX when the host did not say (4 GiB or more in SendObjectInfo).
// KaiMods: a file announced (SendObjectInfo) whose data never came (the PC
// cancelled, or the cable went) leaves no empty file under its real name.
// Only one announced with a size: an empty file is a file.
static void dropUnsent(void) {
    u32 h = g_sendHandle;
    g_sendHandle = 0;
    char path[OBJ_PATH_MAX];
    struct stat st;
    if (!h || g_sendSize == 0 || !objGet(h) || !objPath(h, path, sizeof(path))) return;
    if (stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 0) {
        logPrintf("  %s was announced but never sent: removed\n", path + 5);
        unlink(path);
        objForget(h);
        changed();
    }
}

static bool beginSend(const Container* c, u32 parent, u16 format, u64 size, const char* name) {
    dropUnsent();  // One announced before this and never sent.
    if (!validName(name) || objIsHidden(parent, name)) return respond(c, RC_InvalidParameter, 0, 0, 0, 0);
    char ppath[OBJ_PATH_MAX], path[OBJ_PATH_MAX];
    if (!objPath(parent, ppath, sizeof(ppath)) || !objJoin(path, sizeof(path), ppath, name))
        return respond(c, RC_InvalidParameter, 0, 0, 0, 0);
    bool isDir = format == FMT_Association;
    const Obj* po = objGet(parent);
    if (!po || g_st[po->storage].readOnly || (filesProtected(path) && !filesSelfReplaceable(path))) {
        logPrintf("refused '%s': KaiMods keeps that place safe\n", path);
        return respond(c, RC_AccessDenied, 0, 0, 0, 0);
    }

    if (isDir) {
        logPrintf("MKDIR %s\n", path + 5);
        if (mkdir(path, 0777) != 0 && errno != EEXIST) {
            logFsDiag("mkdir", path, NULL);
            return respond(c, RC_AccessDenied, 0, 0, 0, 0);
        }
        g_sendHandle = 0;
        xferLogAdd(XFER_FOLDER, path, NULL, 0);
    } else {
        u64 total, free;
        storageSpace(po->storage, &total, &free);
        if (size != UINT64_MAX && size > free) return respond(c, RC_StoreFull, 0, 0, 0, 0);
        FILE* f = fopen(path, "wb");
        if (!f) return respond(c, RC_AccessDenied, 0, 0, 0, 0);
        fclose(f);
    }
    u32 h = objIntern(parent, name, isDir);
    if (!h) return respond(c, RC_GeneralError, 0, 0, 0, 0);
    if (!isDir) {
        g_sendHandle = h;
        g_sendSize = size;
    }
    changed();
    return respond(c, RC_OK, 3, STORAGE_ID(po->storage), po->isStorage ? 0xFFFFFFFFu : parent, h);
}

// Storage and parent parameters shared by both operations: 0 when they are
// valid, else the response code.
static u16 sendTarget(const Container* c, u32* parent) {
    if (!storageOk(c->p[0])) return RC_InvalidStorageID;
    *parent = parentParam(c->p[0], c->p[1]);
    if (*parent == OBJ_ROOT) *parent = objStorageRoot(0);   // No storage named: the first.
    const Obj* po = objGet(*parent);
    if (!po || !po->isDir) return RC_InvalidParentObject;
    return 0;
}

static bool opSendObjectInfo(const Container* c) {
    const u8* d;
    u32 len;
    if (!recvDataset(&d, &len)) return false;
    u32 parent;
    u16 err = sendTarget(c, &parent);
    if (err) return respond(c, err, 0, 0, 0, 0);
    if (len < 53) return respond(c, RC_InvalidParameter, 0, 0, 0, 0);
    u16 format;
    u32 size32;
    memcpy(&format, d + 4, 2);
    memcpy(&size32, d + 8, 4);
    u32 off = 52;
    char name[768];
    if (!rstr(d, len, &off, name, sizeof(name))) return respond(c, RC_InvalidParameter, 0, 0, 0, 0);
    return beginSend(c, parent, format, size32 == 0xFFFFFFFFu ? UINT64_MAX : size32, name);
}

// Skip one property value of `type`; false when it runs past `len`.
static bool skipValue(const u8* d, u32 len, u32* off, u16 type) {
    static const u8 sizes[] = { 0, 1, 1, 2, 2, 4, 4, 8, 8, 16, 16 };
    if (type == DT_STR) {
        if (*off >= len) return false;
        *off += 1 + d[*off] * 2;
        return *off <= len;
    }
    if (type >= 1 && type <= 10) {
        *off += sizes[type];
        return *off <= len;
    }
    if (type >= 0x4001 && type <= 0x400A) {     // arrays: count, then elements
        u32 n;
        if (*off + 4 > len) return false;
        memcpy(&n, d + *off, 4);
        *off += 4;
        u64 bytes = (u64)n * sizes[type - 0x4000];
        if (bytes > len - *off) return false;
        *off += (u32)bytes;
        return true;
    }
    return false;
}

// SendObjectPropList: like SendObjectInfo, but the size comes as 64 bits in
// the parameters (Windows uses it). Only the file name is used from the list.
static bool opSendObjectPropList(const Container* c) {
    const u8* d;
    u32 len;
    if (!recvDataset(&d, &len)) return false;
    u32 parent;
    u16 err = sendTarget(c, &parent);
    if (err) return respond(c, err, 0, 0, 0, 0);
    u16 format = (u16)c->p[2];
    u64 size = ((u64)c->p[3] << 32) | c->p[4];
    char name[768];
    bool haveName = false;
    u32 count, off = 4;
    if (len < 4) return respond(c, RC_InvalidDataset, 0, 0, 0, 0);
    memcpy(&count, d, 4);
    for (u32 i = 0; i < count; i++) {
        u16 pc, dt;
        if (off + 8 > len) return respond(c, RC_InvalidDataset, 0, 0, 0, 0);
        memcpy(&pc, d + off + 4, 2);
        memcpy(&dt, d + off + 6, 2);
        off += 8;
        bool ok = (pc == PR_ObjectFileName && dt == DT_STR)
                      ? (haveName = rstr(d, len, &off, name, sizeof(name)))
                      : skipValue(d, len, &off, dt);
        if (!ok) return respond(c, RC_InvalidDataset, 0, 0, 0, 0);
    }
    if (!haveName) return respond(c, RC_InvalidDataset, 0, 0, 0, 0);
    logPrintf("SendObjectPropList: format 0x%04x, size %llu, %u properties, %u bytes\n", format,
              (unsigned long long)size, count, len);
    return beginSend(c, parent, format, size, name);
}

// SendObject's data goes to the FS service directly (not stdio), into a file
// created at its final size when that is known. Measured over USB 3: fwrite
// in 1 MiB pieces wrote 64 MiB/s, this writes about 120 MiB/s.
// When the size is unknown (4 GiB or more), the file is grown ahead of the
// data in GROW_STEP pieces instead of by every write, and trimmed at the end.
#define GROW_STEP (1ull << 30)

typedef struct {
    FsFile file;
    FILE* fp;     // KaiMods: a USB drive's file (stdio), else NULL
    int storage;
    s64 off;      // bytes written
    s64 size;     // current file size (>= off)
    Result rc;
} FileSink;

// Make the file at least `end` bytes long, reserving up to GROW_STEP more
// (never more than the free space). On failure the write that follows
// extends the file itself (append mode) and reports a full card.
static void sinkReserve(FileSink* s, s64 end) {
    if (end <= s->size) return;
    u64 total, free;
    storageSpace(s->storage, &total, &free);
    s64 want = end + (s64)GROW_STEP;
    if ((u64)(want - s->size) > free) want = s->size + (s64)free;
    if (want < end) return;
    if (R_SUCCEEDED(fsFileSetSize(&s->file, want))) s->size = want;
}

static bool fileSink(void* ctx, const u8* data, u32 len) {
    FileSink* s = ctx;
    if (s->fp) {
        if (fwrite(data, 1, len, s->fp) != len) {
            s->rc = MAKERESULT(Module_Libnx, LibnxError_IoError);
            return false;
        }
        s->off += len;
        return true;
    }
    sinkReserve(s, s->off + len);
    Result rc = fsFileWrite(&s->file, s->off, data, len, FsWriteOption_None);
    if (R_FAILED(rc)) { s->rc = rc; return false; }
    s->off += len;
    if (s->off > s->size) s->size = s->off;
    return true;
}

// Create `path` for writing; `size` may be UINT64_MAX (4 GiB or more).
static bool sinkOpen(FileSink* s, const char* path, u64 size, int storage) {
    memset(s, 0, sizeof(*s));
    s->storage = storage;
    if (strncmp(path, "sdmc:", 5) != 0) {   // KaiMods: a USB drive, through its devoptab.
        s->fp = fopen(path, "wb");
        if (!s->fp) { logPrintf("  open failed: %s\n", path); return false; }
        setvbuf(s->fp, NULL, _IOFBF, 1 << 20);
        return true;
    }
    FsFileSystem* fs = fsdevGetDeviceFileSystem("sdmc");
    const char* fp = strncmp(path, "sdmc:", 5) == 0 ? path + 5 : path;
    char p[FS_MAX_PATH] = {0};
    if (!fs || strlen(fp) >= sizeof(p)) return false;
    memcpy(p, fp, strlen(fp) + 1);
    s->size = size != UINT64_MAX ? (s64)size : 0;
    fsFsDeleteFile(fs, p);
    Result rc = fsFsCreateFile(fs, p, s->size, 0);
    if (R_SUCCEEDED(rc)) rc = fsFsOpenFile(fs, p, FsOpenMode_Write | FsOpenMode_Append, &s->file);
    if (R_FAILED(rc)) { logPrintf("  open failed: rc 0x%x\n", rc); return false; }
    return true;
}

// Close; trims the file to what was written.
static void sinkClose(FileSink* s) {
    if (s->fp) {
        if (fclose(s->fp) != 0 && !s->rc) s->rc = MAKERESULT(Module_Libnx, LibnxError_IoError);
        s->fp = NULL;
        return;
    }
    Result rc = 0;
    if (s->size != s->off) rc = fsFileSetSize(&s->file, s->off);
    if (R_SUCCEEDED(rc)) rc = fsFileFlush(&s->file);
    if (R_FAILED(rc) && !s->rc) s->rc = rc;
    fsFileClose(&s->file);
}

static bool opSendObject(const Container* c) {
    u32 h = g_sendHandle;
    g_sendHandle = 0;
    char path[OBJ_PATH_MAX], part[OBJ_PATH_MAX + 16];
    FileSink s;
    // KaiMods: written as "<name>.kmpart" and renamed once it's all there, so a
    // transfer cut short never leaves a half file under the real name.
    const Obj* ho = h ? objGet(h) : NULL;
    bool open = ho && objPath(h, path, sizeof(path)) &&
                snprintf(part, sizeof(part), "%s" FILES_PART, path) < (int)sizeof(part) &&
                sinkOpen(&s, part, g_sendSize, ho->storage);
    if (open) activityFile(path);
    if (open) {
        if (g_sendSize != UINT64_MAX) logPrintf("PUT %s (%.1f MiB)\n", path + 5, g_sendSize / 1048576.0);
        else logPrintf("PUT %s\n", path + 5);
    }
    u64 bytes = 0;
    u64 t0 = armTicksToNs(armGetSystemTick());
    bool ok = recvStream(open ? fileSink : NULL, &s, &bytes, "recv", g_sendSize, g_sendSize == UINT64_MAX);
    if (open) sinkClose(&s);
    // KaiMods: the activity ends once the file has its name and is counted
    // (changed), so the app sees it arrive whole.
    u64 ns = armTicksToNs(armGetSystemTick()) - t0;
    if (!ok) {
        activityFile(NULL);
        if (open) { unlink(part); unlink(path); objForget(h); xferLogAdd(XFER_FAILED, path, NULL, (long long)bytes); }
        return false;
    }
    if (!open) return respond(c, RC_NoValidObjectInfo, 0, 0, 0, 0);
    if (bytes > (8u << 20))
        logPrintf("  %.1f MiB in %.2fs = %.1f MiB/s\n", bytes / 1048576.0, ns / 1e9,
                  bytes / 1048576.0 / (ns / 1e9));
    if (R_FAILED(s.rc)) {
        activityFile(NULL);
        logPrintf("  write failed: rc 0x%x (module %d, desc %d)\n", s.rc, R_MODULE(s.rc), R_DESCRIPTION(s.rc));
        unlink(part);
        unlink(path);
        objForget(h);
        xferLogAdd(XFER_FAILED, path, NULL, (long long)bytes);
        // FS "not enough free space" is 2-30..2-45 on Horizon; report it as a full store.
        bool full = R_MODULE(s.rc) == 2 && R_DESCRIPTION(s.rc) >= 30 && R_DESCRIPTION(s.rc) <= 45;
        return respond(c, full ? RC_StoreFull : RC_GeneralError, 0, 0, 0, 0);
    }
    unlink(path);
    if (rename(part, path) != 0) {
        activityFile(NULL);
        logFsDiag("rename", part, path);
        unlink(part);
        objForget(h);
        xferLogAdd(XFER_FAILED, path, NULL, (long long)bytes);
        return respond(c, RC_GeneralError, 0, 0, 0, 0);
    }
    changed();
    // In the log before the activity ends: the app takes the file from the log,
    // so none is missed however fast or close together they come.
    xferLogAdd(XFER_RECEIVED, path, NULL, (long long)bytes);
    activityFile(NULL);
    return respond(c, RC_OK, 0, 0, 0, 0);
}

static bool opMoveObject(const Container* c) {
    u32 h = c->p[0];
    u32 parent = parentParam(c->p[1], c->p[2]);
    const Obj* o = objGet(h);
    if (!o) return respond(c, RC_InvalidObjectHandle, 0, 0, 0, 0);
    if (parent == OBJ_ROOT) parent = objStorageRoot(o->storage);
    const Obj* po = objGet(parent);
    if (!po || !po->isDir) return respond(c, RC_InvalidParentObject, 0, 0, 0, 0);
    if (o->isStorage || g_st[o->storage].readOnly || g_st[po->storage].readOnly)
        return respond(c, RC_AccessDenied, 0, 0, 0, 0);
    char from[OBJ_PATH_MAX], ppath[OBJ_PATH_MAX], to[OBJ_PATH_MAX];
    if (!objPath(h, from, sizeof(from)) || !objPath(parent, ppath, sizeof(ppath)) ||
        !objJoin(to, sizeof(to), ppath, o->name))
        return respond(c, RC_InvalidParameter, 0, 0, 0, 0);
    // KaiMods: protected places stay put; another drive is a copy (the PC does that).
    if (filesProtected(from) || filesProtected(to) || strncmp(from, to, 5) != 0)
        return respond(c, RC_AccessDenied, 0, 0, 0, 0);
    // Moving a folder into itself would detach it from the tree.
    for (u32 p = parent; p != OBJ_ROOT; ) {
        if (p == h) return respond(c, RC_InvalidParentObject, 0, 0, 0, 0);
        const Obj* po = objGet(p);
        if (!po) break;
        p = po->parent;
    }
    logPrintf("MOVE %s -> %s\n", from + 5, to + 5);
    if (rename(from, to) != 0) {
        logFsDiag("rename", from, to);
        return respond(c, RC_AccessDenied, 0, 0, 0, 0);
    }
    objMove(h, parent);
    changed();
    xferLogAdd(XFER_MOVED, to, from, 0);
    return respond(c, RC_OK, 0, 0, 0, 0);
}

static bool opGetObjectPropsSupported(const Container* c) {
    W w = datasetWriter();
    warr16(&w, k_props, sizeof(k_props) / 2);
    return sendDataset(c, &w) && respond(c, RC_OK, 0, 0, 0, 0);
}

static bool opGetObjectPropDesc(const Container* c) {
    u16 prop = (u16)c->p[0];
    u16 type = propType(prop);
    if (!type) return respond(c, RC_InvalidObjectPropCode, 0, 0, 0, 0);
    W w = datasetWriter();
    w16(&w, prop);
    w16(&w, type);
    w8(&w, prop == PR_ObjectFileName ? 1 : 0);   // get/set
    switch (type) {                              // default value
    case DT_UINT16:  w16(&w, 0); break;
    case DT_UINT32:  w32(&w, 0); break;
    case DT_UINT64:  w64(&w, 0); break;
    case DT_UINT128: w64(&w, 0); w64(&w, 0); break;
    default:         w8(&w, 0); break;
    }
    w32(&w, 0);    // group code
    w8(&w, 0);     // form: none
    return sendDataset(c, &w) && respond(c, RC_OK, 0, 0, 0, 0);
}

static bool opGetObjectPropValue(const Container* c) {
    const Obj* o;
    struct stat st;
    char path[OBJ_PATH_MAX];
    if (!statObj(c->p[0], &o, &st, path)) return respond(c, RC_InvalidObjectHandle, 0, 0, 0, 0);
    W w = datasetWriter();
    if (!propValue(&w, c->p[0], o, &st, (u16)c->p[1])) return respond(c, RC_InvalidObjectPropCode, 0, 0, 0, 0);
    return sendDataset(c, &w) && respond(c, RC_OK, 0, 0, 0, 0);
}

static bool opSetObjectPropValue(const Container* c) {
    const u8* d;
    u32 len;
    if (!recvDataset(&d, &len)) return false;
    u32 h = c->p[0];
    const Obj* o = objGet(h);
    if (!o) return respond(c, RC_InvalidObjectHandle, 0, 0, 0, 0);
    if (c->p[1] != PR_ObjectFileName || o->isStorage || g_st[o->storage].readOnly)
        return respond(c, RC_AccessDenied, 0, 0, 0, 0);
    u32 off = 0;
    char name[768];
    if (!rstr(d, len, &off, name, sizeof(name)) || !validName(name) || objIsHidden(o->parent, name))
        return respond(c, RC_InvalidParameter, 0, 0, 0, 0);
    char from[OBJ_PATH_MAX], ppath[OBJ_PATH_MAX], to[OBJ_PATH_MAX];
    if (!objPath(h, from, sizeof(from)) || !objPath(o->parent, ppath, sizeof(ppath)) ||
        !objJoin(to, sizeof(to), ppath, name))
        return respond(c, RC_InvalidParameter, 0, 0, 0, 0);
    if (filesProtected(from) || filesProtected(to)) return respond(c, RC_AccessDenied, 0, 0, 0, 0);
    logPrintf("RENAME %s -> %s\n", from, name);
    if (rename(from, to) != 0) {
        logFsDiag("rename", from, to);
        return respond(c, RC_AccessDenied, 0, 0, 0, 0);
    }
    objRename(h, name);
    changed();
    xferLogAdd(XFER_RENAMED, to, from, 0);
    return respond(c, RC_OK, 0, 0, 0, 0);
}

// GetObjectPropList: properties of one object (depth 0) or of a folder's
// children (depth 1) in one data phase. Windows lists folders with it.
// Deeper listings (the whole card) are refused; hosts then fall back to
// GetObjectHandles.
static bool opGetObjectPropList(const Container* c) {
    u32 handle = c->p[0], fmt = c->p[1], prop = c->p[2], depth = c->p[4];
    if (prop == 0) return respond(c, RC_SpecByGroupUnsupported, 0, 0, 0, 0);
    if (prop != 0xFFFFFFFFu && !propType((u16)prop)) return respond(c, RC_InvalidObjectPropCode, 0, 0, 0, 0);

    uint32_t* hs = NULL;
    int n;
    if (depth == 0) {
        if (handle == 0 || handle == 0xFFFFFFFFu) return respond(c, RC_SpecByDepthUnsupported, 0, 0, 0, 0);
        if (!objGet(handle)) return respond(c, RC_InvalidObjectHandle, 0, 0, 0, 0);
        hs = malloc(sizeof(*hs));
        if (!hs) return respond(c, RC_GeneralError, 0, 0, 0, 0);
        hs[0] = handle;
        n = 1;
    } else if (depth == 1) {
        u32 parent = (handle == 0 || handle == 0xFFFFFFFFu) ? OBJ_ROOT : handle;
        const Obj* po = parent == OBJ_ROOT ? NULL : objGet(parent);
        if (parent != OBJ_ROOT && !po) return respond(c, RC_InvalidObjectHandle, 0, 0, 0, 0);
        n = parent == OBJ_ROOT ? listTops(false, &hs) : (po && !po->isDir) ? 0 : objList(parent, false, &hs);
        if (n < 0) return respond(c, RC_InvalidObjectHandle, 0, 0, 0, 0);
    } else {
        return respond(c, RC_SpecByDepthUnsupported, 0, 0, 0, 0);
    }

    // File data buffers are free here; a folder of ~10,000 entries fits.
    W w = { g_buf[0] + HDR, 0, MTP_XFER - HDR, false };
    w32(&w, 0);                                   // element count, filled in below
    u32 count = 0;
    for (int i = 0; i < n && !w.overflow; i++) {
        const Obj* o;
        struct stat st;
        char path[OBJ_PATH_MAX];
        if (!statObj(hs[i], &o, &st, path)) continue;   // vanished since the listing
        if (fmt && fmt != 0xFFFFFFFFu && fmt != (o->isDir ? FMT_Association : FMT_Undefined)) continue;
        for (u32 k = 0; k < sizeof(k_props) / 2; k++) {
            u16 pc = k_props[k];
            if (prop != 0xFFFFFFFFu && prop != pc) continue;
            w32(&w, hs[i]);
            w16(&w, pc);
            w16(&w, propType(pc));
            propValue(&w, hs[i], o, &st, pc);
            count++;
        }
    }
    free(hs);
    if (w.overflow) {
        logPrintf("folder too large for GetObjectPropList\n");
        return respond(c, RC_GeneralError, 0, 0, 0, 0);
    }
    memcpy(w.p, &count, 4);
    return sendDataset(c, &w) && respond(c, RC_OK, 0, 0, 0, 0);
}

static bool opGetDevicePropDesc(const Container* c) {
    if (c->p[0] != DPR_FriendlyName) return respond(c, RC_DevicePropNotSupported, 0, 0, 0, 0);
    W w = datasetWriter();
    w16(&w, DPR_FriendlyName);
    w16(&w, DT_STR);
    w8(&w, 0);
    wstr(&w, DEVICE_NAME);
    wstr(&w, DEVICE_NAME);
    w8(&w, 0);
    return sendDataset(c, &w) && respond(c, RC_OK, 0, 0, 0, 0);
}

static bool opGetDevicePropValue(const Container* c) {
    if (c->p[0] != DPR_FriendlyName) return respond(c, RC_DevicePropNotSupported, 0, 0, 0, 0);
    W w = datasetWriter();
    wstr(&w, DEVICE_NAME);
    return sendDataset(c, &w) && respond(c, RC_OK, 0, 0, 0, 0);
}

// Operations with a host->device data phase; an error before reading it
// must still drain it.
static bool hasDataOut(u16 op) {
    return op == OP_SendObjectInfo || op == OP_SendObject || op == OP_SetObjectPropValue ||
           op == 0x1016 /* SetDevicePropValue */ || op == OP_SendObjectPropList ||
           op == 0x9811 /* SetObjectReferences */;
}

static bool drainData(void) {
    u64 n;
    return recvStream(NULL, NULL, &n, "skip", UINT64_MAX, false);
}

bool mtpHandle(const u8* data, u32 len) {
    if (len < HDR) return true;                 // zero-length packet: ignore
    Container c = { 0 };
    memcpy(&c, data, len < sizeof(c) ? len : sizeof(c));
    if (c.type != CT_COMMAND) return true;      // stray data: ignore
    int np = (int)(c.len - HDR) / 4;
    for (int i = np; i < 5; i++) c.p[i] = 0;

    if (c.code != OP_GetDeviceInfo && c.code != OP_OpenSession && !g_session) {
        if (hasDataOut(c.code) && !drainData()) return false;
        return respond(&c, RC_SessionNotOpen, 0, 0, 0, 0);
    }

    switch (c.code) {
    case OP_GetDeviceInfo:   return opGetDeviceInfo(&c);
    case OP_OpenSession:
        // Re-opening is allowed: some hosts do it after a reconnect.
        logPrintf("session opened\n");
        dropUnsent();
        g_session = true;
        return respond(&c, RC_OK, 0, 0, 0, 0);
    case OP_CloseSession:
        logPrintf("session closed\n");
        dropUnsent();
        g_session = false;
        return respond(&c, RC_OK, 0, 0, 0, 0);
    case OP_GetStorageIDs:   return opGetStorageIDs(&c);
    case OP_GetStorageInfo:  return opGetStorageInfo(&c);
    case OP_GetNumObjects:   return opGetNumObjects(&c);
    case OP_GetObjectHandles: return opGetObjectHandles(&c);
    case OP_GetObjectInfo:   return opGetObjectInfo(&c);
    case OP_GetObject:       return getObjectRange(&c, c.p[0], 0, 0, false);
    case OP_GetPartialObject: return getObjectRange(&c, c.p[0], c.p[1], c.p[2], true);
    case OP_GetPartialObject64:
        return getObjectRange(&c, c.p[0], (u64)c.p[1] | ((u64)c.p[2] << 32), c.p[3], true);
    case OP_DeleteObject:    return opDeleteObject(&c);
    case OP_SendObjectInfo:  return opSendObjectInfo(&c);
    case OP_SendObject:      return opSendObject(&c);
    case OP_MoveObject:      return opMoveObject(&c);
    case OP_GetObjectPropsSupported: return opGetObjectPropsSupported(&c);
    case OP_GetObjectPropDesc:  return opGetObjectPropDesc(&c);
    case OP_GetObjectPropValue: return opGetObjectPropValue(&c);
    case OP_SetObjectPropValue: return opSetObjectPropValue(&c);
    case OP_GetObjectPropList:  return opGetObjectPropList(&c);
    case OP_SendObjectPropList: return opSendObjectPropList(&c);
    case OP_GetDevicePropDesc:  return opGetDevicePropDesc(&c);
    case OP_GetDevicePropValue: return opGetDevicePropValue(&c);
    default:
        logPrintf("unsupported op 0x%04x\n", c.code);
        if (hasDataOut(c.code) && !drainData()) return false;
        return respond(&c, RC_OperationNotSupported, 0, 0, 0, 0);
    }
}

bool mtpInit(const MtpStorage* storages, int count) {
    mutexInit(&g_actLock);
    memset(&g_act, 0, sizeof(g_act));
    g_cmd = aligned_alloc(0x1000, 0x1000);
    g_rsp = aligned_alloc(0x1000, 0x1000);
    g_buf[0] = aligned_alloc(0x1000, MTP_XFER);
    g_buf[1] = aligned_alloc(0x1000, MTP_XFER);
    objReset();
    g_stCount = 0;
    for (int i = 0; i < count && g_stCount < MTP_STORAGES_MAX; i++) {
        if (objAddStorage(storages[i].path) != g_stCount) break;
        snprintf(g_st[g_stCount].name, sizeof(g_st[g_stCount].name), "%s", storages[i].name);
        snprintf(g_st[g_stCount].path, sizeof(g_st[g_stCount].path), "%s", storages[i].path);
        g_st[g_stCount].readOnly = storages[i].readOnly;
        logPrintf("storage %d: %s (%s)%s\n", g_stCount, storages[i].name, storages[i].path,
                  storages[i].readOnly ? ", read only" : "");
        g_stCount++;
    }
    g_session = false;
    g_sendHandle = 0;
    return g_cmd && g_rsp && g_buf[0] && g_buf[1] && g_stCount > 0;
}

void mtpExit(void) {
    free(g_buf[1]); free(g_buf[0]); free(g_rsp); free(g_cmd);
    g_buf[1] = g_buf[0] = g_rsp = g_cmd = NULL;
    objReset();
    g_stCount = 0;
}

void mtpReset(void) {
    g_session = false;
    dropUnsent();        // KaiMods: a file announced but cut off before its data: no empty file left.
    activityFile(NULL);  // KaiMods: nothing shows as moving once the PC is gone.
}

uint8_t* mtpCommandBuffer(void) { return g_cmd; }
