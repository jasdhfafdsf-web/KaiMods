#include "ftpd.h"

#include "log.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifdef MSG_NOSIGNAL
#define SEND_FLAGS MSG_NOSIGNAL  // The PC: a client gone is an error, not a signal.
#else
#define SEND_FLAGS 0
#endif

#define SESSIONS_MAX 8
#define PATH_MAX_FTP 768
#define LINE_MAX_FTP 1024
#define BUFFER_SIZE 0x40000    // 256 KiB a read or write.
#define DATA_TIMEOUT_S 60
#define CONTROL_IDLE_S 900     // A connection that says nothing this long is closed.
#define ACCEPT_WAIT_MS 15000   // A passive data connection the client doesn't open.
#define STACK_SIZE 0x20000

typedef struct {
    int ctrl;
    int pasv;                  // Listening for a passive data connection, or -1.
    bool active;               // PORT / EPRT: the client listens at active_addr.
    struct sockaddr_in active_addr;
    struct sockaddr_in local;  // This end of the control connection: passive data listens on its address.
    char cwd[PATH_MAX_FTP];
    char rename_from[PATH_MAX_FTP];
    long long rest;            // REST: where the next transfer starts.
    char in[LINE_MAX_FTP];     // Bytes of the control connection not used yet.
    size_t in_used;
    int slot;
} Session;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static FtpdMounts g_mounts;
static volatile bool g_stop;
static bool g_running;
static int g_listen = -1;
static int g_port;
static volatile bool g_relisten;  // ftpdRelisten: a new listening socket at the next turn.
static pthread_t g_thread;
static int g_ctrl[SESSIONS_MAX];       // Each connection's control socket (to wake it at stop), -1 for none.
static bool g_slot_used[SESSIONS_MAX];
static int g_clients;

// --- Paths ---

bool ftpdNormalize(const char *cwd, const char *path, char *out, size_t size)
{
    char joined[PATH_MAX_FTP * 2];
    int n = path && path[0] == '/' ? snprintf(joined, sizeof(joined), "%s", path)
                                    : snprintf(joined, sizeof(joined), "%s/%s", cwd, path ? path : "");
    if (n < 0 || (size_t)n >= sizeof(joined) || size < 2)
        return false;
    // Each part in turn: "." stays, ".." goes back one (never above "/"), empty parts are dropped.
    size_t used = 0;
    out[0] = '\0';
    for (char *part = joined; part && *part;) {
        char *slash = strchr(part, '/');
        if (slash)
            *slash = '\0';
        if (!strcmp(part, "..")) {
            char *last = strrchr(out, '/');
            used = last ? (size_t)(last - out) : 0;
            out[used] = '\0';
        } else if (part[0] && strcmp(part, ".") != 0) {
            size_t len = strlen(part);
            if (used + 1 + len + 1 > size)
                return false;
            out[used++] = '/';
            memcpy(out + used, part, len);
            used += len;
            out[used] = '\0';
        }
        part = slash ? slash + 1 : NULL;
    }
    if (!used) {
        out[0] = '/';
        out[1] = '\0';
    }
    return true;
}

bool ftpdResolve(const FtpdMount *mounts, size_t count, const char *ftp_path, char *out, size_t size, bool *writable,
                 bool *top)
{
    *top = !strcmp(ftp_path, "/");
    *writable = false;
    if (*top || ftp_path[0] != '/')
        return false;
    const char *name = ftp_path + 1, *rest = strchr(name, '/');
    size_t name_len = rest ? (size_t)(rest - name) : strlen(name);
    for (size_t i = 0; i < count; i++) {
        if (strlen(mounts[i].name) != name_len || strncmp(mounts[i].name, name, name_len) != 0)
            continue;
        const char *local = mounts[i].local;
        size_t local_len = strlen(local);
        const char *tail = rest ? rest + 1 : "";
        int n = !tail[0]                                     ? snprintf(out, size, "%s", local)
                : local_len && local[local_len - 1] == '/' ? snprintf(out, size, "%s%s", local, tail)
                                                            : snprintf(out, size, "%s/%s", local, tail);
        if (n < 0 || (size_t)n >= size)
            return false;
        *writable = mounts[i].writable;
        return true;
    }
    return false;
}

// --- The control connection ---

static bool sendAll(int fd, const void *data, size_t size)
{
    const char *p = data;
    while (size) {
        ssize_t n = send(fd, p, size, SEND_FLAGS);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        p += n;
        size -= (size_t)n;
    }
    return true;
}

__attribute__((format(printf, 2, 3))) static bool reply(Session *s, const char *fmt, ...)
{
    char line[LINE_MAX_FTP + 64];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(line, sizeof(line) - 2, fmt, args);
    va_end(args);
    if (n < 0)
        return false;
    if ((size_t)n > sizeof(line) - 3)
        n = (int)sizeof(line) - 3;
    line[n++] = '\r';
    line[n++] = '\n';
    return sendAll(s->ctrl, line, (size_t)n);
}

// The next command line, without its line break. False when the connection closes (or stops).
static bool readLine(Session *s, char *out, size_t size)
{
    for (;;) {
        char *end = memchr(s->in, '\n', s->in_used);
        if (end) {
            size_t len = (size_t)(end - s->in);
            size_t take = len < size - 1 ? len : size - 1;
            memcpy(out, s->in, take);
            out[take] = '\0';
            out[strcspn(out, "\r")] = '\0';
            memmove(s->in, end + 1, s->in_used - len - 1);
            s->in_used -= len + 1;
            return true;
        }
        if (s->in_used == sizeof(s->in))
            s->in_used = 0;  // A line too long: dropped.
        ssize_t n = recv(s->ctrl, s->in + s->in_used, sizeof(s->in) - s->in_used, 0);
        if (n < 0 && errno == EINTR && !g_stop)
            continue;
        if (n <= 0 || g_stop)
            return false;
        s->in_used += (size_t)n;
    }
}

static void setTimeout(int fd, int seconds)
{
    struct timeval tv = {.tv_sec = seconds, .tv_usec = 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

// --- Data connections ---

static void closePasv(Session *s)
{
    if (s->pasv >= 0)
        close(s->pasv);
    s->pasv = -1;
}

// Listens for a passive data connection on the control connection's own address. Its port, or -1.
static int listenPasv(Session *s)
{
    closePasv(s);
    s->active = false;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    struct sockaddr_in addr = s->local;
    addr.sin_port = 0;
    socklen_t len = sizeof(addr);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(fd, 1) < 0 ||
        getsockname(fd, (struct sockaddr *)&addr, &len) < 0) {
        close(fd);
        return -1;
    }
    s->pasv = fd;
    return ntohs(addr.sin_port);
}

// The data connection for a transfer: the passive one accepted, or the active one made. -1 if none.
static int openData(Session *s)
{
    int fd = -1;
    if (s->pasv >= 0) {
        struct pollfd p = {.fd = s->pasv, .events = POLLIN};
        if (poll(&p, 1, ACCEPT_WAIT_MS) > 0)
            fd = accept(s->pasv, NULL, NULL);
        closePasv(s);
    } else if (s->active) {
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd >= 0 && connect(fd, (struct sockaddr *)&s->active_addr, sizeof(s->active_addr)) < 0) {
            close(fd);
            fd = -1;
        }
        s->active = false;
    }
    if (fd >= 0)
        setTimeout(fd, DATA_TIMEOUT_S);
    return fd;
}

// --- Listings ---

static void mountsNow(FtpdMount *mounts, size_t *count)
{
    *count = g_mounts ? g_mounts(mounts, FTPD_MOUNTS_MAX) : 0;
    if (*count > FTPD_MOUNTS_MAX)
        *count = FTPD_MOUNTS_MAX;
}

static void formatTime(time_t t, bool mlsd, char *out, size_t size)
{
    struct tm tm;
    gmtime_r(&t, &tm);
    if (mlsd) {
        strftime(out, size, "%Y%m%d%H%M%S", &tm);
        return;
    }
    time_t now = time(NULL);
    // ls: the time for the last half year, the year before that.
    if (now - t < 180LL * 24 * 3600 && t <= now + 3600)
        strftime(out, size, "%b %d %H:%M", &tm);
    else
        strftime(out, size, "%b %d  %Y", &tm);
}

// One listing line: "ls -l" (LIST), facts (MLSD), or the name (NLST).
static int listLine(char *out, size_t size, int kind, const char *name, bool dir, long long bytes, time_t mtime,
                    bool writable)
{
    char when[32];
    if (kind == 2)
        return snprintf(out, size, "%s\r\n", name);
    if (kind == 1) {
        formatTime(mtime, true, when, sizeof(when));
        return snprintf(out, size, "type=%s;size=%lld;modify=%s;perm=%s; %s\r\n", dir ? "dir" : "file", dir ? 0 : bytes,
                        when, dir ? (writable ? "elcmdf" : "el") : (writable ? "rwadf" : "r"), name);
    }
    formatTime(mtime, false, when, sizeof(when));
    const char *mode = dir ? (writable ? "drwxrwxrwx" : "dr-xr-xr-x") : (writable ? "-rw-rw-rw-" : "-r--r--r--");
    return snprintf(out, size, "%s 1 switch switch %13lld %s %s\r\n", mode, dir ? 0 : bytes, when, name);
}

// Sends a folder's listing (kind: 0 LIST, 1 MLSD, 2 NLST) over the data connection. A reply code for the end.
static int sendListing(int data, const char *ftp_path, int kind)
{
    FtpdMount mounts[FTPD_MOUNTS_MAX];
    size_t count;
    mountsNow(mounts, &count);
    char *buf = malloc(BUFFER_SIZE);
    if (!buf)
        return 451;
    size_t used = 0;
    char line[PATH_MAX_FTP + 160];
    bool ok = true;
#define FLUSH_IF(need)                                                    \
    do {                                                                  \
        if (used + (need) > BUFFER_SIZE) {                                \
            ok = ok && sendAll(data, buf, used);                          \
            used = 0;                                                     \
        }                                                                 \
    } while (0)
    char local[PATH_MAX_FTP];
    bool writable, top;
    if (!ftpdResolve(mounts, count, ftp_path, local, sizeof(local), &writable, &top)) {
        for (size_t i = 0; top && i < count; i++) {  // "/": the mounts, as folders.
            int n = listLine(line, sizeof(line), kind, mounts[i].name, true, 0, time(NULL), mounts[i].writable);
            FLUSH_IF((size_t)n);
            memcpy(buf + used, line, (size_t)n);
            used += (size_t)n;
        }
        ok = ok && sendAll(data, buf, used);
        free(buf);
        return top ? (ok ? 226 : 426) : 550;
    }
    struct stat st;
    DIR *dir = opendir(local);
    if (!dir) {  // A file: its own line (as "ls -l file").
        free(buf);
        if (stat(local, &st) != 0 || S_ISDIR(st.st_mode))
            return 550;
        const char *name = strrchr(ftp_path, '/') ? strrchr(ftp_path, '/') + 1 : ftp_path;
        int n = listLine(line, sizeof(line), kind, name, false, (long long)st.st_size, st.st_mtime, writable);
        return n > 0 && sendAll(data, line, (size_t)n) ? 226 : 426;
    }
    struct dirent *e;
    char full[PATH_MAX_FTP * 2];
    size_t local_len = strlen(local);
    while (ok && (e = readdir(dir)) != NULL && !g_stop) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        snprintf(full, sizeof(full), "%s%s%s", local, local_len && local[local_len - 1] == '/' ? "" : "/", e->d_name);
        bool is_dir = e->d_type == DT_DIR;
        long long bytes = 0;
        time_t mtime = 0;
        if (stat(full, &st) == 0) {
            is_dir = S_ISDIR(st.st_mode);
            bytes = (long long)st.st_size;
            mtime = st.st_mtime;
        }
        int n = listLine(line, sizeof(line), kind, e->d_name, is_dir, bytes, mtime, writable);
        if (n <= 0 || (size_t)n >= sizeof(line))
            continue;
        FLUSH_IF((size_t)n);
        memcpy(buf + used, line, (size_t)n);
        used += (size_t)n;
    }
#undef FLUSH_IF
    closedir(dir);
    ok = ok && sendAll(data, buf, used);
    free(buf);
    return ok ? 226 : 426;
}

// --- Commands ---

// An argument as a local path: its FTP path made absolute (ftp), what it is (local), whether it may be written.
// False (having replied) if it's no file or folder of a mount.
static bool target(Session *s, const char *arg, char *ftp, char *local, bool *writable, bool *top)
{
    FtpdMount mounts[FTPD_MOUNTS_MAX];
    size_t count;
    mountsNow(mounts, &count);
    if (!ftpdNormalize(s->cwd, arg, ftp, PATH_MAX_FTP)) {
        reply(s, "553 Path too long.");
        return false;
    }
    if (!ftpdResolve(mounts, count, ftp, local, PATH_MAX_FTP, writable, top)) {
        if (!*top)
            reply(s, "550 No such file or folder.");
        return *top;  // "/" itself: the caller says what it is.
    }
    return true;
}

static void retrieve(Session *s, const char *arg)
{
    char ftp[PATH_MAX_FTP], local[PATH_MAX_FTP];
    bool writable, top;
    if (!target(s, arg, ftp, local, &writable, &top))
        return;
    struct stat st;
    FILE *f = top ? NULL : fopen(local, "rb");
    if (!f || fstat(fileno(f), &st) != 0 || S_ISDIR(st.st_mode)) {
        if (f)
            fclose(f);
        reply(s, "550 Not a file that can be read.");
        return;
    }
    long long start = s->rest;
    s->rest = 0;
    if (start > 0 && fseeko(f, (off_t)start, SEEK_SET) != 0) {
        fclose(f);
        reply(s, "554 Can't start there.");
        return;
    }
    reply(s, "150 Sending %s (%lld bytes).", ftp, (long long)st.st_size - (start > 0 ? start : 0));
    int data = openData(s);
    if (data < 0) {
        fclose(f);
        reply(s, "425 No data connection.");
        return;
    }
    char *buf = malloc(BUFFER_SIZE);
    bool ok = buf != NULL;
    size_t n;
    while (ok && !g_stop && (n = fread(buf, 1, BUFFER_SIZE, f)) > 0)
        ok = sendAll(data, buf, n);
    ok = ok && !ferror(f) && !g_stop;
    free(buf);
    fclose(f);
    close(data);
    reply(s, ok ? "226 Done." : "426 The transfer stopped.");
}

static pthread_mutex_t g_stored_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned g_stored;
static char g_stored_path[PATH_MAX_FTP];

unsigned ftpdStored(char *path, size_t size)
{
    pthread_mutex_lock(&g_stored_lock);
    unsigned n = g_stored;
    if (path && size)
        snprintf(path, size, "%s", g_stored_path);
    pthread_mutex_unlock(&g_stored_lock);
    return n;
}

static void store(Session *s, const char *arg, bool append)
{
    char ftp[PATH_MAX_FTP], local[PATH_MAX_FTP];
    bool writable, top;
    if (!target(s, arg, ftp, local, &writable, &top))
        return;
    if (top || !writable) {
        reply(s, "550 Read only here: files can be written to /sd only.");
        s->rest = 0;
        return;
    }
    long long start = s->rest;
    s->rest = 0;
    FILE *f;
    if (append) {
        f = fopen(local, "ab");
    } else if (start > 0) {  // A resumed upload: written from there on, what's before kept.
        f = fopen(local, "r+b");
        if (f && fseeko(f, (off_t)start, SEEK_SET) != 0) {
            fclose(f);
            f = NULL;
        }
    } else {
        f = fopen(local, "wb");
    }
    if (!f) {
        reply(s, "553 Can't write that file.");
        return;
    }
    reply(s, "150 Receiving %s.", ftp);
    int data = openData(s);
    if (data < 0) {
        fclose(f);
        reply(s, "425 No data connection.");
        return;
    }
    char *buf = malloc(BUFFER_SIZE);
    bool ok = buf != NULL;
    while (ok && !g_stop) {
        ssize_t n = recv(data, buf, BUFFER_SIZE, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            ok = false;
        if (n <= 0)
            break;
        ok = fwrite(buf, 1, (size_t)n, f) == (size_t)n;
    }
    free(buf);
    ok = fclose(f) == 0 && ok && !g_stop;
    close(data);
    if (ok) {
        pthread_mutex_lock(&g_stored_lock);
        snprintf(g_stored_path, sizeof(g_stored_path), "%s", local);
        g_stored++;
        pthread_mutex_unlock(&g_stored_lock);
    }
    reply(s, ok ? "226 Done." : "451 The file couldn't be written whole.");
}

static void list(Session *s, const char *arg, int kind)
{
    while (arg[0] == '-') {  // "LIST -la": the options are left out.
        const char *space = strchr(arg, ' ');
        arg = space ? space + 1 : "";
    }
    char ftp[PATH_MAX_FTP];
    if (!ftpdNormalize(s->cwd, arg, ftp, sizeof(ftp))) {
        reply(s, "553 Path too long.");
        return;
    }
    reply(s, "150 Listing %s.", ftp);
    int data = openData(s);
    if (data < 0) {
        reply(s, "425 No data connection.");
        return;
    }
    int code = sendListing(data, ftp, kind);
    close(data);
    reply(s, code == 226 ? "226 Done." : code == 550 ? "550 No such folder." : "426 The listing stopped.");
}

static void facts(Session *s, const char *arg)
{
    char ftp[PATH_MAX_FTP], local[PATH_MAX_FTP], line[PATH_MAX_FTP + 160];
    bool writable, top;
    if (!target(s, arg, ftp, local, &writable, &top))
        return;
    struct stat st;
    if (!top && stat(local, &st) != 0) {
        reply(s, "550 No such file or folder.");
        return;
    }
    listLine(line, sizeof(line), 1, ftp, top || S_ISDIR(st.st_mode), top ? 0 : (long long)st.st_size,
             top ? time(NULL) : st.st_mtime, writable);
    line[strcspn(line, "\r\n")] = '\0';
    reply(s, "250-Listing %s\r\n %s\r\n250 End", ftp, line);
}

static void changeDir(Session *s, const char *arg)
{
    char ftp[PATH_MAX_FTP], local[PATH_MAX_FTP];
    bool writable, top;
    if (!target(s, arg, ftp, local, &writable, &top))
        return;
    DIR *dir = top ? NULL : opendir(local);
    if (!top && !dir) {
        reply(s, "550 No such folder.");
        return;
    }
    if (dir)
        closedir(dir);
    snprintf(s->cwd, sizeof(s->cwd), "%s", ftp);
    reply(s, "250 In %s.", ftp);
}

// DELE, RMD, MKD: a change in a writable mount.
static void change(Session *s, const char *verb, const char *arg)
{
    char ftp[PATH_MAX_FTP], local[PATH_MAX_FTP];
    bool writable, top;
    if (!target(s, arg, ftp, local, &writable, &top))
        return;
    if (top || !writable) {
        reply(s, "550 Read only here: only /sd can be changed.");
        return;
    }
    bool ok = !strcmp(verb, "DELE") ? unlink(local) == 0 : !strcmp(verb, "RMD") ? rmdir(local) == 0 : mkdir(local, 0777) == 0;
    if (!ok)
        reply(s, "550 That didn't work (%d).", errno);
    else if (!strcmp(verb, "MKD"))
        reply(s, "257 \"%s\" made.", ftp);
    else
        reply(s, "250 Done.");
}

static void renameTo(Session *s, const char *arg)
{
    char ftp[PATH_MAX_FTP], to[PATH_MAX_FTP], from[PATH_MAX_FTP];
    bool writable, top, from_writable, from_top;
    if (!s->rename_from[0]) {
        reply(s, "503 RNFR first.");
        return;
    }
    char from_ftp[PATH_MAX_FTP];
    snprintf(from_ftp, sizeof(from_ftp), "%s", s->rename_from);
    s->rename_from[0] = '\0';
    if (!target(s, from_ftp, ftp, from, &from_writable, &from_top) || !target(s, arg, ftp, to, &writable, &top))
        return;
    if (top || from_top || !writable || !from_writable) {
        reply(s, "550 Read only here: only /sd can be changed.");
        return;
    }
    if (rename(from, to) != 0)
        reply(s, "553 Can't rename that (%d).", errno);
    else
        reply(s, "250 Renamed.");
}

static void sizeOrTime(Session *s, const char *arg, bool size)
{
    char ftp[PATH_MAX_FTP], local[PATH_MAX_FTP], when[32];
    bool writable, top;
    struct stat st;
    if (!target(s, arg, ftp, local, &writable, &top))
        return;
    if (top || stat(local, &st) != 0 || S_ISDIR(st.st_mode)) {
        reply(s, "550 Not a file.");
        return;
    }
    if (size) {
        reply(s, "213 %lld", (long long)st.st_size);
        return;
    }
    formatTime(st.st_mtime, true, when, sizeof(when));
    reply(s, "213 %s", when);
}

// PORT h1,h2,h3,h4,p1,p2 or EPRT |1|address|port|: the client listens there.
static bool activeAddress(Session *s, const char *arg, bool extended)
{
    struct sockaddr_in a = {.sin_family = AF_INET};
    if (extended) {
        char delim = arg[0], address[64];
        unsigned proto, port;
        char fmt[32];
        snprintf(fmt, sizeof(fmt), "%c%%u%c%%63[^%c]%c%%u%c", delim, delim, delim, delim, delim);
        if (!delim || sscanf(arg, fmt, &proto, address, &port) != 3 || proto != 1 || port == 0 || port > 65535 ||
            inet_pton(AF_INET, address, &a.sin_addr) != 1)
            return false;
        a.sin_port = htons((uint16_t)port);
    } else {
        unsigned h[4], p[2];
        if (sscanf(arg, "%u,%u,%u,%u,%u,%u", &h[0], &h[1], &h[2], &h[3], &p[0], &p[1]) != 6 || h[0] > 255 ||
            h[1] > 255 || h[2] > 255 || h[3] > 255 || p[0] > 255 || p[1] > 255)
            return false;
        a.sin_addr.s_addr = htonl((h[0] << 24) | (h[1] << 16) | (h[2] << 8) | h[3]);
        a.sin_port = htons((uint16_t)(p[0] << 8 | p[1]));
    }
    closePasv(s);
    s->active_addr = a;
    s->active = true;
    return true;
}

static bool command(Session *s, char *line)
{
    char *arg = strchr(line, ' ');
    if (arg)
        *arg++ = '\0';
    else
        arg = line + strlen(line);
    for (char *c = line; *c; c++)
        if (*c >= 'a' && *c <= 'z')
            *c = (char)(*c - 'a' + 'A');
    const char *verb = line;
    if (!strcmp(verb, "USER") || !strcmp(verb, "PASS"))
        reply(s, "230 Welcome: no password needed.");
    else if (!strcmp(verb, "SYST"))
        reply(s, "215 UNIX Type: L8");
    else if (!strcmp(verb, "FEAT"))
        reply(s, "211-Features:\r\n EPSV\r\n MDTM\r\n MLST type*;size*;modify*;perm*;\r\n PASV\r\n REST STREAM\r\n"
                 " SIZE\r\n UTF8\r\n211 End");
    else if (!strcmp(verb, "OPTS"))
        reply(s, "200 OK.");
    else if (!strcmp(verb, "PWD") || !strcmp(verb, "XPWD"))
        reply(s, "257 \"%s\" is the folder.", s->cwd);
    else if (!strcmp(verb, "CWD") || !strcmp(verb, "XCWD"))
        changeDir(s, arg);
    else if (!strcmp(verb, "CDUP") || !strcmp(verb, "XCUP"))
        changeDir(s, "..");
    else if (!strcmp(verb, "TYPE") || !strcmp(verb, "MODE") || !strcmp(verb, "STRU"))
        reply(s, "200 OK.");  // Files go as they are, whatever the type.
    else if (!strcmp(verb, "NOOP"))
        reply(s, "200 OK.");
    else if (!strcmp(verb, "PASV")) {
        int port = listenPasv(s);
        uint32_t ip = ntohl(s->local.sin_addr.s_addr);
        if (port < 0)
            reply(s, "425 Can't listen for data.");
        else
            reply(s, "227 Entering Passive Mode (%u,%u,%u,%u,%d,%d).", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255,
                  ip & 255, port >> 8, port & 255);
    } else if (!strcmp(verb, "EPSV")) {
        int port = !strcasecmp(arg, "ALL") ? -2 : listenPasv(s);
        if (port == -2)
            reply(s, "200 OK.");
        else if (port < 0)
            reply(s, "425 Can't listen for data.");
        else
            reply(s, "229 Entering Extended Passive Mode (|||%d|).", port);
    } else if (!strcmp(verb, "PORT") || !strcmp(verb, "EPRT")) {
        if (activeAddress(s, arg, verb[0] == 'E'))
            reply(s, "200 OK.");
        else
            reply(s, "%s", verb[0] == 'E' ? "522 IPv4 only (1)." : "501 Bad address.");
    } else if (!strcmp(verb, "REST")) {
        char *end;
        long long at = strtoll(arg, &end, 10);
        if (end == arg || at < 0)
            reply(s, "501 Bad position.");
        else {
            s->rest = at;
            reply(s, "350 From %lld.", at);
        }
    } else if (!strcmp(verb, "RETR"))
        retrieve(s, arg);
    else if (!strcmp(verb, "STOR"))
        store(s, arg, false);
    else if (!strcmp(verb, "APPE"))
        store(s, arg, true);
    else if (!strcmp(verb, "LIST"))
        list(s, arg, 0);
    else if (!strcmp(verb, "MLSD"))
        list(s, arg, 1);
    else if (!strcmp(verb, "NLST"))
        list(s, arg, 2);
    else if (!strcmp(verb, "MLST"))
        facts(s, arg);
    else if (!strcmp(verb, "SIZE"))
        sizeOrTime(s, arg, true);
    else if (!strcmp(verb, "MDTM"))
        sizeOrTime(s, arg, false);
    else if (!strcmp(verb, "DELE") || !strcmp(verb, "RMD") || !strcmp(verb, "XRMD") || !strcmp(verb, "MKD") ||
             !strcmp(verb, "XMKD"))
        change(s, verb[0] == 'X' ? verb + 1 : verb, arg);
    else if (!strcmp(verb, "RNFR")) {
        if (!ftpdNormalize(s->cwd, arg, s->rename_from, sizeof(s->rename_from))) {
            s->rename_from[0] = '\0';
            reply(s, "553 Path too long.");
        } else
            reply(s, "350 Now RNTO.");
    } else if (!strcmp(verb, "RNTO"))
        renameTo(s, arg);
    else if (!strcmp(verb, "ALLO"))
        reply(s, "202 Not needed.");
    else if (!strcmp(verb, "ABOR"))
        reply(s, "226 Nothing running.");
    else if (!strcmp(verb, "STAT"))
        reply(s, "211 KaiVideo USB's FTP server.");
    else if (!strcmp(verb, "HELP"))
        reply(s, "214 /sd is the SD card, /usb the USB drive (read only).");
    else if (!strcmp(verb, "QUIT")) {
        reply(s, "221 Bye.");
        return false;
    } else
        reply(s, "502 Not offered here.");
    return true;
}

// --- Threads ---

static void *sessionMain(void *arg)
{
    Session *s = arg;
    setTimeout(s->ctrl, CONTROL_IDLE_S);
    char line[LINE_MAX_FTP];
    if (reply(s, "220 KaiVideo USB: /sd is the SD card, /usb the USB drive. No password needed."))
        while (!g_stop && readLine(s, line, sizeof(line)) && command(s, line)) {
        }
    closePasv(s);
    pthread_mutex_lock(&g_lock);
    g_ctrl[s->slot] = -1;
    g_slot_used[s->slot] = false;
    g_clients--;
    pthread_mutex_unlock(&g_lock);
    close(s->ctrl);
    free(s);
    return NULL;
}

static void startSession(int fd)
{
    pthread_mutex_lock(&g_lock);
    int slot = -1;
    for (int i = 0; i < SESSIONS_MAX && slot < 0; i++)
        if (!g_slot_used[i])
            slot = i;
    if (slot >= 0) {
        g_slot_used[slot] = true;
        g_ctrl[slot] = fd;
        g_clients++;
    }
    pthread_mutex_unlock(&g_lock);
    Session *s = slot >= 0 ? calloc(1, sizeof(Session)) : NULL;
    if (!s) {
        static const char busy[] = "421 Too many connections: try again soon.\r\n";
        sendAll(fd, busy, sizeof(busy) - 1);
        close(fd);
        if (slot >= 0) {
            pthread_mutex_lock(&g_lock);
            g_slot_used[slot] = false;
            g_ctrl[slot] = -1;
            g_clients--;
            pthread_mutex_unlock(&g_lock);
        }
        return;
    }
    s->ctrl = fd;
    s->pasv = -1;
    s->slot = slot;
    snprintf(s->cwd, sizeof(s->cwd), "/");
    socklen_t len = sizeof(s->local);
    getsockname(fd, (struct sockaddr *)&s->local, &len);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, STACK_SIZE);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t thread;
    if (pthread_create(&thread, &attr, sessionMain, s) != 0) {
        close(fd);
        free(s);
        pthread_mutex_lock(&g_lock);
        g_slot_used[slot] = false;
        g_ctrl[slot] = -1;
        g_clients--;
        pthread_mutex_unlock(&g_lock);
    }
    pthread_attr_destroy(&attr);
}

// A listening socket on the port (on every address the console has), or -1.
static int openListen(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(fd, SESSIONS_MAX) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void pause1s(void)
{
    for (int i = 0; i < 20 && !g_stop; i++)
        usleep(50000);
}

// Takes each connection until stopped. When the console sleeps or its Wi-Fi
// drops, the listening socket can die: then (or when asked, ftpdRelisten) a
// new one on the same port.
static void *listenMain(void *arg)
{
    (void)arg;
    const char *why = NULL;
    int logged = 0;
    while (!g_stop) {
        if (g_relisten || g_listen < 0) {
            if (g_relisten && !why)
                why = "the network changed";
            g_relisten = false;
            if (g_listen >= 0)
                close(g_listen);
            g_listen = openListen(g_port);
            if (g_listen < 0) {
                pause1s();  // No network yet: again in a second.
                continue;
            }
            if (why && logged++ < 5)
                logLine("ftp: listening again on port %d (%s)", g_port, why);
            why = NULL;
        }
        struct pollfd p = {.fd = g_listen, .events = POLLIN};
        int ready = poll(&p, 1, 500);
        if (g_stop || ready == 0 || (ready < 0 && errno == EINTR))
            continue;
        int fd = ready > 0 && (p.revents & POLLIN) ? accept(g_listen, NULL, NULL) : -1;
        if (fd >= 0) {
            startSession(fd);
        } else if (ready < 0 || !(p.revents & POLLIN) ||
                   (errno != EINTR && errno != ECONNABORTED && errno != EAGAIN && errno != EWOULDBLOCK)) {
            why = "its socket stopped working";
            g_relisten = true;
            pause1s();
        }
    }
    return NULL;
}

void ftpdRelisten(void)
{
    if (g_running)
        g_relisten = true;
}

bool ftpdStart(int port, FtpdMounts mounts)
{
    if (g_running)
        return true;
    g_mounts = mounts;
    g_stop = false;
    g_relisten = false;
    for (int i = 0; i < SESSIONS_MAX; i++)
        g_ctrl[i] = -1;
    g_port = port;
    int fd = openListen(port);
    if (fd < 0)
        return false;
    g_listen = fd;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, STACK_SIZE);
    bool ok = pthread_create(&g_thread, &attr, listenMain, NULL) == 0;
    pthread_attr_destroy(&attr);
    if (!ok) {
        close(fd);
        g_listen = -1;
        return false;
    }
    g_running = true;
    return true;
}

void ftpdStop(void)
{
    if (!g_running)
        return;
    g_stop = true;
    pthread_join(g_thread, NULL);
    if (g_listen >= 0)
        close(g_listen);
    g_listen = -1;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < SESSIONS_MAX; i++)
        if (g_ctrl[i] >= 0)
            shutdown(g_ctrl[i], SHUT_RDWR);  // Wakes its thread, which closes it.
    pthread_mutex_unlock(&g_lock);
    for (int waited = 0; waited < 300 && ftpdClients() > 0; waited++)  // At most 3 seconds.
        usleep(10000);
    g_running = false;
}

bool ftpdRunning(void)
{
    return g_running;
}

int ftpdClients(void)
{
    pthread_mutex_lock(&g_lock);
    int n = g_clients;
    pthread_mutex_unlock(&g_lock);
    return n;
}
