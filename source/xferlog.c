#include "xferlog.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static XferEvent g_events[XFER_LOG_MAX];  // A ring: event n is at (n - 1) % XFER_LOG_MAX.
static unsigned g_last;

void xferLogAdd(XferKind kind, const char *path, const char *from, long long bytes)
{
    pthread_mutex_lock(&g_lock);
    unsigned seq = ++g_last;
    if (!seq)
        seq = g_last = 1;  // After 4 billion: counted again (never 0).
    XferEvent *e = &g_events[(seq - 1) % XFER_LOG_MAX];
    memset(e, 0, sizeof(*e));
    e->seq = seq;
    e->kind = kind;
    snprintf(e->path, sizeof(e->path), "%s", path ? path : "");
    snprintf(e->from, sizeof(e->from), "%s", from ? from : "");
    e->bytes = bytes;
    pthread_mutex_unlock(&g_lock);
}

unsigned xferLogLast(void)
{
    pthread_mutex_lock(&g_lock);
    unsigned n = g_last;
    pthread_mutex_unlock(&g_lock);
    return n;
}

int xferLogSince(unsigned after, XferEvent *out, int max)
{
    int n = 0;
    pthread_mutex_lock(&g_lock);
    if (after > g_last)
        after = 0;  // Cleared (or counted again) since: all of them.
    unsigned first = after + 1;
    if (g_last >= XFER_LOG_MAX && first < g_last - XFER_LOG_MAX + 1)
        first = g_last - XFER_LOG_MAX + 1;  // The older ones are gone.
    for (unsigned s = first; s <= g_last && s && n < max; s++) {
        const XferEvent *e = &g_events[(s - 1) % XFER_LOG_MAX];
        if (e->seq == s)
            out[n++] = *e;
    }
    pthread_mutex_unlock(&g_lock);
    return n;
}

int xferLogRecent(XferEvent *out, int max)
{
    int n = 0;
    pthread_mutex_lock(&g_lock);
    for (unsigned s = g_last; s >= 1 && n < max && n < XFER_LOG_MAX; s--) {
        const XferEvent *e = &g_events[(s - 1) % XFER_LOG_MAX];
        if (e->seq != s)
            break;
        out[n++] = *e;
    }
    pthread_mutex_unlock(&g_lock);
    return n;
}

void xferLogClear(void)
{
    pthread_mutex_lock(&g_lock);
    memset(g_events, 0, sizeof(g_events));
    g_last = 0;
    pthread_mutex_unlock(&g_lock);
}

const char *xferVerb(XferKind kind)
{
    switch (kind) {
    case XFER_RECEIVED: return "Received";
    case XFER_SENT: return "Sent";
    case XFER_DELETED: return "Deleted";
    case XFER_MOVED: return "Moved";
    case XFER_RENAMED: return "Renamed";
    case XFER_FOLDER: return "New folder";
    case XFER_FAILED: return "Failed";
    default: return "";
    }
}

bool xferWatch(XferWatch *w, const char *verb, const char *file, long long done, double now)
{
    bool active = verb && verb[0];
    if (active) {
        file = file ? file : "";
        if (!w->active || done != w->done || strncmp(file, w->file, sizeof(w->file) - 1) != 0) {
            w->last_move = now;  // Bytes moved, or a file started.
            w->moved = true;
        }
        w->done = done;
        snprintf(w->file, sizeof(w->file), "%s", file);
    }
    w->active = active;
    return w->moved && now - w->last_move < (active ? XFER_STALL : XFER_GRACE);
}
