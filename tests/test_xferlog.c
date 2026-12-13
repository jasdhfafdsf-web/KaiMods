// The PC's transfer log (xferlog.h): events in order, none missed between two
// looks, the oldest dropped past XFER_LOG_MAX; and when the overlay shows.
#include <stdio.h>
#include <string.h>

#include "check.h"
#include "xferlog.h"

static void testLog(void)
{
    xferLogClear();
    XferEvent ev[XFER_LOG_MAX + 8];
    CHECK(xferLogLast() == 0 && xferLogSince(0, ev, 8) == 0 && xferLogRecent(ev, 8) == 0);
    xferLogAdd(XFER_FOLDER, "sdmc:/Mods", NULL, 0);
    xferLogAdd(XFER_RECEIVED, "sdmc:/Mods/a.zip", NULL, 1234);
    xferLogAdd(XFER_MOVED, "sdmc:/Mods/b/a.zip", "sdmc:/Mods/a.zip", 0);
    CHECK(xferLogLast() == 3);
    // Since the first look: the two after it, oldest first.
    int n = xferLogSince(1, ev, 8);
    CHECK(n == 2 && ev[0].seq == 2 && ev[0].kind == XFER_RECEIVED && ev[0].bytes == 1234);
    CHECK_STR(ev[0].path, "sdmc:/Mods/a.zip");
    CHECK(ev[1].kind == XFER_MOVED && !strcmp(ev[1].from, "sdmc:/Mods/a.zip") && !strcmp(ev[1].path, "sdmc:/Mods/b/a.zip"));
    CHECK(xferLogSince(3, ev, 8) == 0);
    CHECK(xferLogSince(0, ev, 2) == 2 && ev[0].seq == 1 && ev[1].seq == 2);  // At most max.
    // The newest first.
    n = xferLogRecent(ev, 2);
    CHECK(n == 2 && ev[0].seq == 3 && ev[1].seq == 2);
    // Many more than it keeps: the newest XFER_LOG_MAX, still in order.
    char path[64];
    for (int i = 0; i < XFER_LOG_MAX + 10; i++) {
        snprintf(path, sizeof(path), "sdmc:/f%d", i);
        xferLogAdd(i % 7 == 6 ? XFER_FAILED : XFER_RECEIVED, path, NULL, i);
    }
    CHECK(xferLogLast() == 3 + XFER_LOG_MAX + 10);
    n = xferLogSince(3, ev, XFER_LOG_MAX + 8);
    CHECK(n == XFER_LOG_MAX && ev[0].seq == 14 && ev[n - 1].seq == xferLogLast());
    for (int i = 1; i < n; i++)
        CHECK(ev[i].seq == ev[i - 1].seq + 1);
    CHECK_STR(ev[n - 1].path, "sdmc:/f73");
    n = xferLogRecent(ev, XFER_LOG_MAX + 8);
    CHECK(n == XFER_LOG_MAX && ev[0].seq == xferLogLast());
    // A long path is cut, never overrun.
    char longp[XFER_PATH_MAX * 2];
    memset(longp, 'x', sizeof(longp) - 1);
    longp[sizeof(longp) - 1] = '\0';
    xferLogAdd(XFER_DELETED, longp, longp, 0);
    CHECK(xferLogRecent(ev, 1) == 1 && strlen(ev[0].path) == XFER_PATH_MAX - 1 && strlen(ev[0].from) == XFER_PATH_MAX - 1);
    // Cleared: a reader that saw more than there is gets them all.
    xferLogClear();
    xferLogAdd(XFER_SENT, "sdmc:/x", NULL, 5);
    CHECK(xferLogSince(50, ev, 8) == 1 && ev[0].seq == 1 && ev[0].kind == XFER_SENT);
    CHECK_STR(xferVerb(XFER_RECEIVED), "Received");
    CHECK_STR(xferVerb(XFER_FAILED), "Failed");
    xferLogClear();
}

static void testWatch(void)
{
    XferWatch w;
    memset(&w, 0, sizeof(w));
    // Nothing moving: no overlay.
    CHECK(!xferWatch(&w, "", "", 0, 10.0));
    CHECK(!xferWatch(&w, NULL, NULL, 0, 11.0));
    // A file starts: shown, and stays while its bytes go up.
    CHECK(xferWatch(&w, "Receiving", "a.zip", 0, 12.0));
    CHECK(xferWatch(&w, "Receiving", "a.zip", 4096, 13.5));
    CHECK(xferWatch(&w, "Receiving", "a.zip", 9000, 16.0));
    // Done: it stays XFER_GRACE seconds (no blink before the next file), then goes.
    CHECK(xferWatch(&w, "", "", 0, 16.5));
    CHECK(!xferWatch(&w, "", "", 0, 16.0 + XFER_GRACE + 0.01));
    CHECK(!xferWatch(&w, "", "", 0, 30.0));
    // The next file a moment after the last: shown again at once.
    CHECK(xferWatch(&w, "Sending", "b.png", 0, 40.0));
    // Another file of the same copy: still shown.
    CHECK(xferWatch(&w, "Sending", "c.png", 0, 42.5));
    // Stuck (the PC paused, no byte for XFER_STALL seconds): no more data moving, so it goes.
    CHECK(xferWatch(&w, "Sending", "c.png", 0, 42.5 + XFER_STALL - 0.1));
    CHECK(!xferWatch(&w, "Sending", "c.png", 0, 42.5 + XFER_STALL + 0.1));
    // Bytes again: back.
    CHECK(xferWatch(&w, "Sending", "c.png", 100, 50.0));
    // The same name sent again from 0: a new file, shown.
    CHECK(!xferWatch(&w, "", "", 0, 60.0));
    CHECK(xferWatch(&w, "Sending", "c.png", 0, 61.0));
}

void testXferLog(void)
{
    testLog();
    testWatch();
}
