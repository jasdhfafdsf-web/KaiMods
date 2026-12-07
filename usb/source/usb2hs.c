/*
 * usb2hs.c
 *
 * KaiVideo: the Switch 2 console's usb:hs service, for one USB mass-storage drive (Bulk-Only Transport), READ ONLY.
 * ISC license, see LICENSE_ISC.md. What the protocol is, and where it's documented, is in usb2hs.h.
 *
 * Memory: each endpoint has a 0x5000-byte data buffer (heap, page aligned), bound to it once: its first 0x4000 bytes
 * take a data phase, its last page the 31-byte Command Block Wrapper (OUT) or the 13-byte Command Status Wrapper
 * (IN). Each endpoint also has a separate page shared with the console as transfer memory, where it writes one
 * 0x18-byte report per finished URB: +0 a nonzero id, +4 the result (0 = done), +8 the URB's buffer address, +0x10
 * the bytes moved. A report is taken by zeroing its first word.
 */

#include "usb2hs.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "usbhsfs_log.h"

#define USBHS_NAME              "usb:hs"

#define ROOT_OPEN_CLIENT        0
#define CLIENT_STATE_EVENT      0
#define CLIENT_QUERY_INTERFACE  1
#define CLIENT_ACQUIRE          2
#define IFACE_OPEN_ENDPOINT     4
#define EP_BIND_BUFFER          0
#define EP_COMPLETION_EVENT     1
#define EP_SUBMIT               2
#define EP_CANCEL               3

#define PAGE                    0x1000
#define MAX_URBS                4                       // URBs an endpoint may have at once (OpenEndpoint's maxUrb).
#define REPORT_SLOT             0x18
#define PROFILE_SIZE            0x128
#define DATA_BYTES              0x4000                  // A data phase, at +0.
#define STATUS_OFFSET           DATA_BYTES              // The CBW (OUT) or CSW (IN) page.
#define BUFFER_SIZE             (DATA_BYTES + PAGE)

#define CBW_LENGTH              31
#define CSW_LENGTH              13
#define CBW_SIGNATURE           0x43425355u             // "USBC"
#define CSW_SIGNATURE           0x53425355u             // "USBS"

#define NS(s)                   ((u64)(s) * 1000000000ull)
#define STATE_WAIT_NS           NS(2)
#define CBW_WAIT_NS             NS(5)
#define DATA_WAIT_NS            NS(20)                  // A drive asleep takes seconds to spin up.
#define CANCEL_WAIT_NS          NS(2)
#define ATTACH_GAP_NS           NS(1)
#define FALLBACK_GAP_NS         NS(3)                   // Looking for a drive without the state event.
#define SUBMIT_TRIES            8                       // A submit refused is asked again: 2, 4, 8... 128 ms later
#define SUBMIT_RETRY_NS         2000000ull              // (half a second in all).
#define MAX_FALLBACK_QUERIES    600                     // That's 30 minutes of looking, every 3 seconds.

// The interface filter of root cmd 0. A field counts only when its 'present' byte is 1.
typedef struct {
    u8 present;
    u8 pad;
    u16 value;
} FilterU16;

typedef struct {
    u8 present;
    u8 value;
} FilterU8;

typedef struct {
    FilterU16 id_vendor, id_product, bcd_device_min, bcd_device_max;
    FilterU8 device_class, device_subclass, device_protocol;
    FilterU8 interface_class, interface_subclass, interface_protocol;
    u8 tail[4];
} InterfaceFilter;

typedef struct {
    InterfaceFilter filter;
    u64 arg;
} OpenClientIn;

typedef struct {
    u8 address;
    u8 pad[3];
    u32 max_urbs;
} OpenEndpointIn;

typedef struct {
    u32 data_size;
    u32 report_size;
    u64 data_address;
} BindIn;

typedef struct {
    u32 offset;
    u32 unknown;
} SubmitIn;

_Static_assert(sizeof(InterfaceFilter) == 0x20, "usb:hs interface filter");
_Static_assert(offsetof(InterfaceFilter, interface_class) == 0x16, "usb:hs interface filter layout");
_Static_assert(sizeof(OpenClientIn) == 0x28, "usb:hs OpenClientSession input");
_Static_assert(sizeof(OpenEndpointIn) == 8, "usb:hs OpenEndpoint input");
_Static_assert(sizeof(BindIn) == 0x10, "usb:hs BindBuffer input");
_Static_assert(sizeof(SubmitIn) == 8, "usb:hs submit input");
_Static_assert(MAX_URBS * REPORT_SLOT <= PAGE, "the report ring fits its page");

typedef struct {
    const char *name;
    u8 address;
    Service s;
    u8 *data;               // BUFFER_SIZE bytes, bound to the endpoint.
    u8 *report;             // One page, shared as transfer memory.
    TransferMemory tm;
    bool tm_made;
    bool bound;
    bool outstanding;       // A submit was accepted and its reports haven't all come.
    Handle event;
    u32 xfer_id;
} Endpoint;

typedef struct {
    u32 id;
    u32 result;
    u64 address;
    u64 size;
} Report;

typedef enum {
    Transfer_Done,
    Transfer_NotAccepted,   // The console refused the submit: nothing was sent.
    Transfer_Failed,        // Sent, but it didn't finish well: the interface can't be used any more.
} TransferResult;

static Mutex g_lock;
static bool g_open_tried, g_open;
static bool g_attached, g_dead;
static bool g_latched;              // A buffer bind failed: no interface is attached again in this process.
static bool g_state_pending;        // An attach is to be tried: the state event fired (or the session just opened).
static bool g_multi_off;            // 16 KiB batches were refused: single 4 KiB URBs only.
static Service g_root, g_client, g_iface;
static Handle g_state_event = INVALID_HANDLE;
static Endpoint g_out = {.name = "OUT", .event = INVALID_HANDLE};
static Endpoint g_in = {.name = "IN", .event = INVALID_HANDLE};
static u8 g_profile[PROFILE_SIZE] __attribute__((aligned(16)));
static u32 g_attaches;
static u32 g_queries;               // QueryAvailableInterface calls so far.
static bool g_have_released;
static s32 g_released_id;
static u64 g_last_attempt;          // armGetSystemTick() of the last attach attempt, 0 for none.
static s32 g_id;
static u16 g_vid, g_pid;

static u16 rd16(const u8 *p) { u16 v; memcpy(&v, p, sizeof(v)); return v; }
static u32 rd32(const u8 *p) { u32 v; memcpy(&v, p, sizeof(v)); return v; }
static u64 rd64(const u8 *p) { u64 v; memcpy(&v, p, sizeof(v)); return v; }
static void wr32(u8 *p, u32 v) { memcpy(p, &v, sizeof(v)); }

// The one handle in the reply of the IPC call just made (copy or move), read before any other IPC on this thread.
static Handle replyHandle(void)
{
    HipcResponse r = hipcParseResponse(armGetTls());
    if (r.num_copy_handles + r.num_move_handles != 1) return INVALID_HANDLE;
    return r.num_copy_handles ? r.copy_handles[0] : r.move_handles[0];
}

static void closeObject(Service *s)
{
    if (serviceIsActive(s)) serviceClose(s);
    memset(s, 0, sizeof(*s));
}

static void closeEvent(Handle *h)
{
    if (*h != INVALID_HANDLE) svcCloseHandle(*h);
    *h = INVALID_HANDLE;
}

bool usb2Open(void)
{
    bool ok = false;
    mutexLock(&g_lock);
    if (g_open || g_open_tried)
    {
        ok = g_open;
        goto end;
    }
    g_open_tried = true;
    USBHSFS_LOG_MSG("usb:hs: opening.");

    Result rc = smGetService(&g_root, USBHS_NAME);
    if (R_FAILED(rc))
    {
        USBHSFS_LOG_MSG("usb:hs can't be opened (0x%X): USB drives can't be used.", rc);
        goto end;
    }
    rc = serviceConvertToDomain(&g_root);
    if (R_FAILED(rc) || !g_root.object_id)
    {
        USBHSFS_LOG_MSG("usb:hs: no domain (0x%X).", rc);
        closeObject(&g_root);
        goto end;
    }

    OpenClientIn in = {0};
    in.filter.interface_class = (FilterU8){1, 0x08};       // Mass storage,
    in.filter.interface_subclass = (FilterU8){1, 0x06};    // SCSI transparent command set,
    in.filter.interface_protocol = (FilterU8){1, 0x50};    // Bulk-Only Transport.
    rc = serviceDispatchIn(&g_root, ROOT_OPEN_CLIENT, in, .in_num_handles = 1, .in_handles = {CUR_PROCESS_HANDLE},
                           .out_num_objects = 1, .out_objects = &g_client);
    if (R_FAILED(rc))
    {
        USBHSFS_LOG_MSG("usb:hs: the client session can't be opened (0x%X).", rc);
        closeObject(&g_root);
        goto end;
    }

    rc = serviceDispatch(&g_client, CLIENT_STATE_EVENT);
    if (R_SUCCEEDED(rc)) g_state_event = replyHandle();
    if (g_state_event == INVALID_HANDLE)
    {
        USBHSFS_LOG_MSG("usb:hs: no state event (0x%X).", rc);
        closeObject(&g_client);
        closeObject(&g_root);
        goto end;
    }

    // A drive already plugged in is assigned to the new session at once, and that signals the event. It's cleared
    // only when it fired: with no drive, it stays armed for the next plug. Either way an attach is tried now.
    if (R_SUCCEEDED(svcWaitSynchronizationSingle(g_state_event, STATE_WAIT_NS))) svcResetSignal(g_state_event);
    g_state_pending = true;
    g_open = ok = true;
    USBHSFS_LOG_MSG("usb:hs opened.");

end:
    mutexUnlock(&g_lock);
    return ok;
}

// Non-blocking: notes that the state event fired (a drive was assigned to the session, or ours was released).
static void pollStateEvent(void)
{
    if (g_state_event == INVALID_HANDLE) return;
    if (R_FAILED(svcWaitSynchronizationSingle(g_state_event, 0))) return;
    svcResetSignal(g_state_event);
    g_state_pending = true;
}

static bool gapPassed(void)
{
    return !g_last_attempt || armTicksToNs(armGetSystemTick() - g_last_attempt) >= ATTACH_GAP_NS;
}

bool usb2AttachDue(void)
{
    mutexLock(&g_lock);
    pollStateEvent();
    bool can = g_open && !g_attached && !g_latched && g_attaches < USB2_MAX_ATTACHES && gapPassed();
    // Without the state event too, now and then: in case a drive plugged in doesn't signal it. Asking which
    // interface is available changes nothing; the count keeps it from going on all day.
    bool fallback = g_queries < MAX_FALLBACK_QUERIES && g_last_attempt &&
                    armTicksToNs(armGetSystemTick() - g_last_attempt) >= FALLBACK_GAP_NS;
    bool due = can && (g_state_pending || fallback);
    if (due) g_state_pending = false;
    mutexUnlock(&g_lock);
    return due;
}

// --- Endpoints ---

// True when [p, p + size) is ordinary heap memory of this process, readable and writable, in one block and lent to
// nothing: the only memory given to the console's USB service.
static bool plainHeap(const void *p, size_t size)
{
    MemoryInfo info = {0};
    u32 page_info = 0;
    u64 at = (u64)(uintptr_t)p;
    if (R_FAILED(svcQueryMemory(&info, &page_info, at))) return false;
    return info.type == MemType_Heap && info.attr == 0 && (info.perm & Perm_Rw) == Perm_Rw && at >= info.addr &&
           at + size <= info.addr + info.size && at % PAGE == 0;
}

static bool setUpEndpoint(Endpoint *e)
{
    e->data = aligned_alloc(PAGE, BUFFER_SIZE);
    e->report = aligned_alloc(PAGE, PAGE);
    if (!e->data || !e->report)
    {
        USBHSFS_LOG_MSG("usb:hs %s: out of memory.", e->name);
        return false;
    }
    memset(e->data, 0, BUFFER_SIZE);
    memset(e->report, 0, PAGE);
    if (!plainHeap(e->data, BUFFER_SIZE) || !plainHeap(e->report, PAGE) ||
        ((uintptr_t)e->report < (uintptr_t)e->data + BUFFER_SIZE && (uintptr_t)e->data < (uintptr_t)e->report + PAGE))
    {
        USBHSFS_LOG_MSG("usb:hs %s: the buffers aren't plain heap pages: not given to usb:hs.", e->name);
        g_latched = true;
        return false;
    }
    armDCacheFlush(e->data, BUFFER_SIZE);

    Result rc = tmemCreateFromMemory(&e->tm, e->report, PAGE, Perm_Rw);
    if (R_FAILED(rc))
    {
        USBHSFS_LOG_MSG("usb:hs %s: transfer memory (0x%X).", e->name, rc);
        g_latched = true;
        return false;
    }
    e->tm_made = true;

    const BindIn in = {.data_size = BUFFER_SIZE, .report_size = PAGE, .data_address = (u64)(uintptr_t)e->data};
    rc = serviceDispatchIn(&e->s, EP_BIND_BUFFER, in, .in_num_handles = 1, .in_handles = {e->tm.handle});
    if (R_FAILED(rc))
    {
        USBHSFS_LOG_MSG("usb:hs %s: the buffer can't be bound (0x%X).", e->name, rc);
        g_latched = true;   // Never another bind in this process.
        return false;
    }
    e->bound = true;

    rc = serviceDispatch(&e->s, EP_COMPLETION_EVENT);
    if (R_SUCCEEDED(rc)) e->event = replyHandle();
    if (e->event == INVALID_HANDLE)
    {
        USBHSFS_LOG_MSG("usb:hs %s: no completion event (0x%X).", e->name, rc);
        return false;
    }
    return true;
}

// Takes every report in the ring (zeroing its first word, so the console can use the slot again). Returns how many
// there were; at most 'max' are copied to 'out'.
static int takeReports(Endpoint *e, Report *out, int max)
{
    volatile u8 *ring = e->report;
    int found = 0;
    for (int i = 0; i < MAX_URBS; i++)
    {
        volatile u32 *first = (volatile u32 *)(ring + i * REPORT_SLOT);
        if (*first == 0) continue;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);    // The console writes the first word last.
        u8 raw[REPORT_SLOT];
        for (int k = 0; k < REPORT_SLOT; k++) raw[k] = ring[i * REPORT_SLOT + k];
        if (found < max) out[found] = (Report){rd32(raw), rd32(raw + 4), rd64(raw + 8), rd64(raw + 0x10)};
        found++;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        *first = 0;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
    }
    return found;
}

// Submits 'count' URBs of sizes[i] bytes, one after the other from +offset of the endpoint's buffer, and waits for
// all their reports. Done only when every URB finished with result 0.
static TransferResult transfer(Endpoint *e, u32 offset, const u32 *sizes, int count, u64 wait_ns, Report *reports)
{
    if (!e->bound || e->event == INVALID_HANDLE || e->outstanding || count < 1 || count > MAX_URBS) return Transfer_Failed;
    u32 total = 0;
    for (int i = 0; i < count; i++) total += sizes[i];
    if (offset + total > BUFFER_SIZE) return Transfer_Failed;

    Report stale[MAX_URBS];
    if (takeReports(e, stale, MAX_URBS) != 0)
    {
        USBHSFS_LOG_MSG("usb:hs %s: a report came that wasn't asked for.", e->name);
        return Transfer_Failed;
    }
    svcResetSignal(e->event);
    armDCacheFlush(e->data + offset, total);

    // The console can refuse a submit for a moment (0x925 was seen mid-film on a retail console): nothing was sent
    // then, so it's asked again, a little later each time, before the transfer counts as not accepted.
    const SubmitIn in = {.offset = offset, .unknown = 0};
    u32 xfer_id = 0;
    Result rc = 0;
    for (int attempt = 0; attempt < SUBMIT_TRIES; attempt++)
    {
        if (attempt) svcSleepThread((s64)SUBMIT_RETRY_NS << (attempt - 1));
        rc = serviceDispatchInOut(&e->s, EP_SUBMIT, in, xfer_id, .buffer_attrs = {SfBufferAttr_In | SfBufferAttr_HipcPointer},
                                  .buffers = {{sizes, (size_t)count * sizeof(u32)}});
        if (R_SUCCEEDED(rc)) break;
    }
    if (R_FAILED(rc))
    {
        USBHSFS_LOG_MSG("usb:hs %s: %d URB(s) not accepted (0x%X), %d tries.", e->name, count, rc, SUBMIT_TRIES);
        return Transfer_NotAccepted;
    }
    e->outstanding = true;
    e->xfer_id = xfer_id;

    int have = 0;
    while (have < count)
    {
        rc = svcWaitSynchronizationSingle(e->event, wait_ns);
        if (R_FAILED(rc))
        {
            USBHSFS_LOG_MSG("usb:hs %s: no answer from the drive (0x%X, %d of %d URBs).", e->name, rc, have, count);
            return Transfer_Failed;     // Left outstanding: detaching cancels it.
        }
        svcResetSignal(e->event);
        int k = takeReports(e, reports + have, count - have);
        if (have + k > count)
        {
            USBHSFS_LOG_MSG("usb:hs %s: more reports than URBs.", e->name);
            return Transfer_Failed;
        }
        have += k;
    }
    e->outstanding = false;
    armDCacheFlush(e->data + offset, total);    // The drive's data went to memory: no stale cache lines over it.

    for (int i = 0; i < count; i++)
    {
        if (reports[i].result != 0)
        {
            USBHSFS_LOG_MSG("usb:hs %s: URB failed (result 0x%X).", e->name, reports[i].result);
            return Transfer_Failed;
        }
    }
    if (count == 1)
    {
        if (reports[0].id != xfer_id || reports[0].size > sizes[0])
        {
            USBHSFS_LOG_MSG("usb:hs %s: bad report (id %u for %u, %llu bytes).", e->name, reports[0].id, xfer_id,
                            (unsigned long long)reports[0].size);
            return Transfer_Failed;
        }
        return Transfer_Done;
    }
    // A batch: each URB of the batch exactly once, by its buffer address, each one whole.
    const u64 base = (u64)(uintptr_t)(e->data + offset);
    u32 seen = 0;
    for (int i = 0; i < count; i++)
    {
        u64 at = reports[i].address;
        u64 index = (at - base) / PAGE;
        if (at < base || (at - base) % PAGE || index >= (u64)count || (seen & (1u << index)) || reports[i].size != sizes[index])
        {
            USBHSFS_LOG_MSG("usb:hs %s: bad batch report (address 0x%llx, %llu bytes).", e->name, (unsigned long long)at,
                            (unsigned long long)reports[i].size);
            return Transfer_Failed;
        }
        seen |= 1u << index;
    }
    return Transfer_Done;
}

static void cancelOutstanding(Endpoint *e)
{
    if (!e->outstanding || !serviceIsActive(&e->s)) return;
    Result rc = serviceDispatchIn(&e->s, EP_CANCEL, e->xfer_id);
    if (R_FAILED(rc) || e->event == INVALID_HANDLE) return;
    if (R_FAILED(svcWaitSynchronizationSingle(e->event, CANCEL_WAIT_NS))) return;
    svcResetSignal(e->event);
    Report reports[MAX_URBS];
    if (takeReports(e, reports, MAX_URBS) > 0) e->outstanding = false;
}

// After the endpoint's object is closed. Its buffers are freed only when no transfer can still write to them.
static void releaseEndpointMemory(Endpoint *e)
{
    if (e->tm_made) tmemClose(&e->tm);
    e->tm_made = false;
    if (e->outstanding)
    {
        USBHSFS_LOG_MSG("usb:hs %s: buffers kept (a transfer wasn't confirmed finished).", e->name);
    }
    else
    {
        free(e->data);
        free(e->report);
    }
    e->data = e->report = NULL;
}

static void teardownInterface(void)
{
    cancelOutstanding(&g_out);
    cancelOutstanding(&g_in);
    closeObject(&g_out.s);
    closeObject(&g_in.s);
    releaseEndpointMemory(&g_out);
    releaseEndpointMemory(&g_in);
    closeObject(&g_iface);
    closeEvent(&g_out.event);
    closeEvent(&g_in.event);
    g_out = (Endpoint){.name = "OUT", .event = INVALID_HANDLE};
    g_in = (Endpoint){.name = "IN", .event = INVALID_HANDLE};
}

// --- Attaching ---

bool usb2Attach(void)
{
    bool ok = false;
    mutexLock(&g_lock);
    if (!g_open || g_attached || g_latched || g_attaches >= USB2_MAX_ATTACHES) goto end;
    g_last_attempt = armGetSystemTick() | 1;
    g_queries++;

    memset(g_profile, 0, sizeof(g_profile));
    Result rc = serviceDispatch(&g_client, CLIENT_QUERY_INTERFACE,
                                .buffer_attrs = {SfBufferAttr_Out | SfBufferAttr_HipcPointer | SfBufferAttr_FixedSize},
                                .buffers = {{g_profile, sizeof(g_profile)}});
    if (R_FAILED(rc))
    {
        static Result said = 0;
        if (rc != said) USBHSFS_LOG_MSG("usb:hs: no USB drive offered (0x%X).", rc);  // Said once for each answer.
        said = rc;
        goto end;
    }

    // The profile: +0 the interface id, +0x18 the device descriptor, +0x2a the interface descriptor, +0x36 thirty
    // endpoints of {u8 present, the 7-byte endpoint descriptor}.
    const u8 *p = g_profile;
    s32 id = (s32)rd32(p);
    u16 vid = rd16(p + 0x18 + 8), pid = rd16(p + 0x18 + 10);
    const u8 *iface = p + 0x2a;
    static s32 offered = -1;  // Said once for each interface offered.
    if (offered != id)
        USBHSFS_LOG_MSG("usb:hs: drive offered: interface %d, %04x:%04x, class %02x/%02x/%02x, %u endpoint(s), speed %u.", id,
                        vid, pid, iface[5], iface[6], iface[7], iface[4], p[0x33]);
    offered = id;
    if (iface[1] != 4 || iface[5] != 0x08 || iface[6] != 0x06 || iface[7] != 0x50)
    {
        USBHSFS_LOG_MSG("usb:hs: interface %d is not a Bulk-Only mass storage interface (%02x/%02x/%02x).", id, iface[5],
                        iface[6], iface[7]);
        goto end;
    }
    u8 in_address = 0, out_address = 0;
    for (int i = 0; i < 30; i++)
    {
        const u8 *entry = p + 0x36 + i * 8;
        const u8 *desc = entry + 1;
        if (!entry[0] || desc[1] != 5 || (desc[3] & 3) != 2) continue;     // Present bulk endpoints only.
        if ((desc[2] & 0x80) && !in_address) in_address = desc[2];
        if (!(desc[2] & 0x80) && !out_address) out_address = desc[2];
    }
    if (!in_address || !out_address)
    {
        USBHSFS_LOG_MSG("usb:hs: interface %d has no bulk IN and OUT endpoints.", id);
        goto end;
    }
    if (g_have_released && id == g_released_id)
    {
        static s32 said = -1;  // Once for each, not every time it's looked for.
        if (said != id)
            USBHSFS_LOG_MSG("usb:hs: the drive that stopped (interface %d) is still plugged in: unplug it and plug it in again.", id);
        said = id;
        goto end;
    }

    rc = serviceDispatchIn(&g_client, CLIENT_ACQUIRE, id, .out_num_objects = 1, .out_objects = &g_iface);
    if (R_FAILED(rc))
    {
        USBHSFS_LOG_MSG("usb:hs: interface %d can't be acquired (0x%X).", id, rc);
        memset(&g_iface, 0, sizeof(g_iface));
        goto end;
    }
    g_attaches++;
    g_attached = true;
    g_dead = false;
    g_multi_off = false;
    g_id = id;
    g_vid = vid;
    g_pid = pid;

    g_out.address = out_address;
    g_in.address = in_address;
    bool set = true;
    Endpoint *order[2] = {&g_out, &g_in};
    for (int i = 0; i < 2 && set; i++)
    {
        const OpenEndpointIn ep_in = {.address = order[i]->address, .max_urbs = MAX_URBS};
        rc = serviceDispatchIn(&g_iface, IFACE_OPEN_ENDPOINT, ep_in, .out_num_objects = 1, .out_objects = &order[i]->s);
        if (R_FAILED(rc))
        {
            USBHSFS_LOG_MSG("usb:hs: endpoint 0x%02x can't be opened (0x%X).", order[i]->address, rc);
            memset(&order[i]->s, 0, sizeof(order[i]->s));
            set = false;
        }
    }
    if (set) set = setUpEndpoint(&g_out) && setUpEndpoint(&g_in);
    if (!set)
    {
        teardownInterface();
        g_attached = false;
        g_have_released = true;
        g_released_id = id;
        goto end;
    }
    USBHSFS_LOG_MSG("usb:hs: drive attached (interface %d, %04x:%04x, endpoints 0x%02x/0x%02x, %u of %u).", id, vid, pid,
                    out_address, in_address, g_attaches, USB2_MAX_ATTACHES);
    ok = true;

end:
    mutexUnlock(&g_lock);
    return ok;
}

void usb2Detach(void)
{
    mutexLock(&g_lock);
    if (g_attached)
    {
        teardownInterface();
        g_attached = false;
        g_dead = false;
        g_have_released = true;
        g_released_id = g_id;
        USBHSFS_LOG_MSG("usb:hs: drive released (interface %d).", g_id);
    }
    mutexUnlock(&g_lock);
}

void usb2Close(void)
{
    usb2Detach();
    mutexLock(&g_lock);
    if (g_open)
    {
        closeEvent(&g_state_event);
        closeObject(&g_client);
        closeObject(&g_root);
        g_open = false;
    }
    mutexUnlock(&g_lock);
}

bool usb2Attached(void)
{
    mutexLock(&g_lock);
    bool attached = g_attached;
    mutexUnlock(&g_lock);
    return attached;
}

bool usb2Dead(void)
{
    mutexLock(&g_lock);
    bool dead = g_attached && g_dead;
    mutexUnlock(&g_lock);
    return dead;
}

void usb2Identity(s32 *id, u16 *vid, u16 *pid)
{
    mutexLock(&g_lock);
    *id = g_id;
    *vid = g_vid;
    *pid = g_pid;
    mutexUnlock(&g_lock);
}

// --- Commands ---

// Only commands that read. The CDB length must be its opcode group's.
static bool commandAllowed(const u8 *cdb, u8 length)
{
    switch (cdb[0])
    {
        case 0x00:  // TEST UNIT READY
        case 0x03:  // REQUEST SENSE
        case 0x12:  // INQUIRY
            return length == 6;
        case 0x25:  // READ CAPACITY (10)
        case 0x28:  // READ (10)
        case 0x35:  // SYNCHRONIZE CACHE (10) (KaiMods: no data phase)
            return length == 10;
        case 0x88:  // READ (16)
            return length == 16;
        case 0x9E:  // SERVICE ACTION IN (16): READ CAPACITY (16) only.
            return length == 16 && (cdb[1] & 0x1F) == 0x10;
        default:
            return false;
    }
}

static Usb2CommandResult dead(const char *why, u8 opcode)
{
    if (!g_dead) USBHSFS_LOG_MSG("usb:hs: drive stopped answering (%s, command 0x%02X).", why, opcode);
    g_dead = true;
    return Usb2Command_Dead;
}

// KaiMods: WRITE (10), the only command with data to the drive, sent the way USB Tool for Switch 2's usbfs2rw sends
// it on retail consoles: the CBW, then the data on the bulk OUT endpoint (16 KiB as one batch of four 4 KiB URBs, or
// 4 KiB URBs when batches are refused), then the CSW.
Usb2CommandResult usb2CommandWrite(u8 lun, u32 tag, const u8 *cdb, u8 cdb_length, const void *data, u32 length)
{
    if (!cdb || cdb_length != 10 || cdb[0] != 0x2A || !data || !length || length > DATA_BYTES)
    {
        USBHSFS_LOG_MSG("usb:hs: write refused (bad arguments).");
        return Usb2Command_Refused;
    }

    Usb2CommandResult result = Usb2Command_Dead;
    mutexLock(&g_lock);
    if (!g_attached || g_dead) goto end;

    u8 *cbw = g_out.data + STATUS_OFFSET;
    memset(cbw, 0, CBW_LENGTH);
    wr32(cbw, CBW_SIGNATURE);
    wr32(cbw + 4, tag);
    wr32(cbw + 8, length);
    cbw[12] = 0x00;     // Data to the device.
    cbw[13] = lun & 0x0F;
    cbw[14] = cdb_length;
    memcpy(cbw + 15, cdb, cdb_length);
    Report reports[MAX_URBS];
    const u32 cbw_size = CBW_LENGTH;
    if (transfer(&g_out, STATUS_OFFSET, &cbw_size, 1, CBW_WAIT_NS, reports) != Transfer_Done || reports[0].size != CBW_LENGTH)
    {
        result = dead("write command", cdb[0]);
        goto end;
    }

    // The data phase, from +0 of the OUT buffer.
    memcpy(g_out.data, data, length);
    bool sent = false;
    if (length == DATA_BYTES && !g_multi_off)
    {
        const u32 sizes[MAX_URBS] = {PAGE, PAGE, PAGE, PAGE};
        TransferResult t = transfer(&g_out, 0, sizes, MAX_URBS, DATA_WAIT_NS, reports);
        if (t == Transfer_NotAccepted)
        {
            USBHSFS_LOG_MSG("usb:hs: 16 KiB batches refused: 4 KiB transfers from now on.");
            g_multi_off = true;
        }
        else if (t != Transfer_Done)
        {
            result = dead("write data", cdb[0]);
            goto end;
        }
        else
        {
            sent = true;
        }
    }
    for (u32 done = 0; !sent && done < length;)
    {
        const u32 chunk = length - done < PAGE ? length - done : PAGE;
        if (transfer(&g_out, done, &chunk, 1, DATA_WAIT_NS, reports) != Transfer_Done || reports[0].size != chunk)
        {
            result = dead("write data", cdb[0]);
            goto end;
        }
        done += chunk;
    }

    u8 csw[CSW_LENGTH];
    const u32 csw_size = CSW_LENGTH;
    if (transfer(&g_in, STATUS_OFFSET, &csw_size, 1, DATA_WAIT_NS, reports) != Transfer_Done || reports[0].size != CSW_LENGTH)
    {
        result = dead("write status", cdb[0]);
        goto end;
    }
    memcpy(csw, g_in.data + STATUS_OFFSET, CSW_LENGTH);
    if (rd32(csw) != CSW_SIGNATURE || rd32(csw + 4) != tag)
    {
        result = dead("bad status", cdb[0]);
        goto end;
    }
    switch (csw[12])
    {
        case 0: result = rd32(csw + 8) ? Usb2Command_Failed : Usb2Command_Passed; break;   // Residue: not all written.
        case 1: result = Usb2Command_Failed; break;
        default: result = dead("phase error", cdb[0]); break;
    }

end:
    mutexUnlock(&g_lock);
    return result;
}

Usb2CommandResult usb2Command(u8 lun, u32 tag, const u8 *cdb, u8 cdb_length, void *data, u32 length, u32 *got)
{
    *got = 0;
    if (!cdb || cdb_length < 6 || cdb_length > 16 || (length && !data) || length > 0x100000 || !commandAllowed(cdb, cdb_length))
    {
        USBHSFS_LOG_MSG("usb:hs: command 0x%02X refused (only reading commands are sent).", cdb ? cdb[0] : 0);
        return Usb2Command_Refused;
    }

    Usb2CommandResult result = Usb2Command_Dead;
    mutexLock(&g_lock);
    if (!g_attached || g_dead) goto end;

    // The Command Block Wrapper.
    u8 *cbw = g_out.data + STATUS_OFFSET;
    memset(cbw, 0, CBW_LENGTH);
    wr32(cbw, CBW_SIGNATURE);
    wr32(cbw + 4, tag);
    wr32(cbw + 8, length);
    cbw[12] = length ? 0x80 : 0x00;     // Data from the device, or none.
    cbw[13] = lun & 0x0F;
    cbw[14] = cdb_length;
    memcpy(cbw + 15, cdb, cdb_length);
    Report reports[MAX_URBS];
    const u32 cbw_size = CBW_LENGTH;
    if (transfer(&g_out, STATUS_OFFSET, &cbw_size, 1, CBW_WAIT_NS, reports) != Transfer_Done || reports[0].size != CBW_LENGTH)
    {
        result = dead("command", cdb[0]);
        goto end;
    }

    // The data phase: 16 KiB at a time as one batch, the rest in single URBs of at most 4 KiB.
    u8 csw[CSW_LENGTH];
    bool status_early = false;
    u32 done = 0;
    while (done < length)
    {
        u32 left = length - done;
        if (left >= DATA_BYTES && !g_multi_off)
        {
            const u32 sizes[MAX_URBS] = {PAGE, PAGE, PAGE, PAGE};
            TransferResult t = transfer(&g_in, 0, sizes, MAX_URBS, DATA_WAIT_NS, reports);
            if (t == Transfer_NotAccepted)
            {
                USBHSFS_LOG_MSG("usb:hs: 16 KiB batches refused: 4 KiB transfers from now on.");
                g_multi_off = true;     // Nothing was sent: this data is read in single URBs below.
                continue;
            }
            if (t != Transfer_Done)
            {
                result = dead("data", cdb[0]);
                goto end;
            }
            memcpy((u8 *)data + done, g_in.data, DATA_BYTES);
            done += DATA_BYTES;
            continue;
        }
        const u32 chunk = left < PAGE ? left : PAGE;
        if (transfer(&g_in, 0, &chunk, 1, DATA_WAIT_NS, reports) != Transfer_Done)
        {
            result = dead("data", cdb[0]);
            goto end;
        }
        u32 n = (u32)reports[0].size;
        if (n == CSW_LENGTH && chunk != CSW_LENGTH && rd32(g_in.data) == CSW_SIGNATURE && rd32(g_in.data + 4) == tag)
        {
            memcpy(csw, g_in.data, CSW_LENGTH);     // The drive ended the data phase early and sent its status.
            status_early = true;
            break;
        }
        memcpy((u8 *)data + done, g_in.data, n);
        done += n;
        if (n < chunk) break;   // A short packet: the data phase is over.
    }
    *got = done;

    // The Command Status Wrapper.
    if (!status_early)
    {
        const u32 csw_size = CSW_LENGTH;
        if (transfer(&g_in, STATUS_OFFSET, &csw_size, 1, DATA_WAIT_NS, reports) != Transfer_Done || reports[0].size != CSW_LENGTH)
        {
            result = dead("status", cdb[0]);
            goto end;
        }
        memcpy(csw, g_in.data + STATUS_OFFSET, CSW_LENGTH);
    }
    if (rd32(csw) != CSW_SIGNATURE || rd32(csw + 4) != tag)
    {
        result = dead("bad status", cdb[0]);
        goto end;
    }
    switch (csw[12])
    {
        case 0: result = Usb2Command_Passed; break;
        case 1: result = Usb2Command_Failed; break;
        default: result = dead("phase error", cdb[0]); break;
    }

end:
    mutexUnlock(&g_lock);
    return result;
}
