// What the PC did over the cable (MTP), as a short log: files received and
// sent, deleted, moved, renamed, folders made, and what failed. mtp.c adds to
// it from its thread; the app reads it each frame: files that arrived (each
// one, however fast or close together), and the lines of the overlay shown
// while files move. Platform-free, so the PC tests check it.
#pragma once

#include <stdbool.h>

#define XFER_LOG_MAX 64     // Kept: the newest this many.
#define XFER_PATH_MAX 384
#define XFER_GRACE 1.0      // Seconds the overlay stays after the data stops (not blinking between files).
#define XFER_STALL 3.0      // Seconds without a byte moving before a transfer counts as stopped.

typedef enum {
    XFER_RECEIVED,  // A file came from the PC (whole, under its name).
    XFER_SENT,      // A file went to the PC.
    XFER_DELETED,
    XFER_MOVED,     // path: where it is now; from: where it was.
    XFER_RENAMED,   // The same.
    XFER_FOLDER,    // A folder made.
    XFER_FAILED,    // A file that didn't come whole (nothing is left of it).
} XferKind;

typedef struct {
    unsigned seq;  // 1, 2, 3... in the order they happened.
    XferKind kind;
    char path[XFER_PATH_MAX];
    char from[XFER_PATH_MAX];
    long long bytes;  // Received or sent, else 0.
} XferEvent;

// Thread-safe. from may be NULL.
void xferLogAdd(XferKind kind, const char *path, const char *from, long long bytes);
// The newest event's number (0: none yet).
unsigned xferLogLast(void);
// Events after number `after`, oldest first, at most max (when more than
// XFER_LOG_MAX came since, the oldest of them are gone). Returns how many.
int xferLogSince(unsigned after, XferEvent *out, int max);
// The newest max events, newest first. Returns how many.
int xferLogRecent(XferEvent *out, int max);
void xferLogClear(void);
// "Received", "Sent", "Deleted"...
const char *xferVerb(XferKind kind);

// Whether the overlay shows: while a file's data moves (its bytes going up,
// or another file starting), and XFER_GRACE seconds after it stops; a
// transfer whose bytes don't move for XFER_STALL seconds counts as stopped.
typedef struct {
    bool active, moved;
    char file[128];
    long long done;
    double last_move;
} XferWatch;
// verb: what the PC is doing now ("Receiving", "Sending"; "" when nothing),
// file and done: the file and its bytes so far; now: seconds.
bool xferWatch(XferWatch *w, const char *verb, const char *file, long long done, double now);
