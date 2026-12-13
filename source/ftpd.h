// KaiVideo USB's FTP server: always on while the app runs, no password. What it serves is a few top folders
// ("mounts") the app gives: "/sd" (the SD card, read and write) and "/usb" (a USB drive's volume, read only; more
// volumes are "/usb2", "/usb3"...). Plain POSIX sockets and files, so it runs on the PC too (tests/ftp).
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define FTPD_PORT 5000
#define FTPD_MOUNT_NAME_MAX 16
#define FTPD_LOCAL_MAX 128
#define FTPD_MOUNTS_MAX 8

typedef struct {
    char name[FTPD_MOUNT_NAME_MAX];  // "sd": the folder "/sd".
    char local[FTPD_LOCAL_MAX];      // What it is: "sdmc:/", "ums0:/", or a folder on the PC.
    bool writable;
} FtpdMount;

// Gives the mounts now, at most max. Called from the server's threads: it must be safe there.
typedef size_t (*FtpdMounts)(FtpdMount *out, size_t max);

// Starts listening on port (on every address), on a thread of its own. False if it can't.
bool ftpdStart(int port, FtpdMounts mounts);
// Stops it, and every connection.
void ftpdStop(void);
// The network came back or changed (sleep, Wi-Fi): listen on a new socket, the
// old one may be dead.
void ftpdRelisten(void);
bool ftpdRunning(void);
// Connections open now.
int ftpdClients(void);
// How many files were sent to it and written whole so far; path: the local path of the last one.
unsigned ftpdStored(char *path, size_t size);

// Pure, for the tests: an FTP path (absolute, or relative to cwd) made absolute and plain ("/sd/a/b"): no ".",
// "..", or repeated '/'. False if it's too long.
bool ftpdNormalize(const char *cwd, const char *path, char *out, size_t size);
// The local path of an absolute, plain FTP path: its mount's, and whether it may be written. False for "/" itself
// or no such mount (then *top is true for "/").
bool ftpdResolve(const FtpdMount *mounts, size_t count, const char *ftp_path, char *out, size_t size, bool *writable,
                 bool *top);
