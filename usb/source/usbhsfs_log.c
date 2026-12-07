/*
 * usbhsfs_log.c
 *
 * KaiVideo's Switch 2 port of libusbhsfs: messages go to the app's log function, and the last one is kept for the
 * screen (usbHsFsS2GetLastMessage). ISC license, see LICENSE_ISC.md.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <switch.h>

#include "usbhsfs_log.h"
#include "usbhsfs_s2.h"

static void (*volatile g_log)(const char *line);
static Mutex g_last_lock;
static char g_last[256];

void usbHsFsS2SetLogFunction(void (*log)(const char *line))
{
    g_log = log;
}

void usbHsFsS2GetLastMessage(char *out, size_t size)
{
    mutexLock(&g_last_lock);
    snprintf(out, size, "%s", g_last);
    mutexUnlock(&g_last_lock);
}

// The file systems' own calls (each open, read, seek and stat: thousands a film) aren't said: written to the card
// as the film plays, they'd slow it. Their errors still show as the errors of what called them.
static bool everyCall(const char *func_name)
{
    static const char *const PREFIXES[] = {"ffdev_", "ntfsdev_", "extdev_", "ntfs_inode_"};
    for (size_t i = 0; i < sizeof(PREFIXES) / sizeof(PREFIXES[0]); i++)
        if (!strncmp(func_name, PREFIXES[i], strlen(PREFIXES[i])))
            return true;
    return false;
}

void usbHsFsLogMessage(const char *func_name, int line, const char *fmt, ...)
{
    if (everyCall(func_name)) return;
    char message[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);
    mutexLock(&g_last_lock);
    snprintf(g_last, sizeof(g_last), "%s", message);
    mutexUnlock(&g_last_lock);

    void (*log)(const char *) = g_log;
    if (!log) return;
    char text[384];
    snprintf(text, sizeof(text), "usb: %s:%d: %s", func_name, line, message);
    log(text);
}
