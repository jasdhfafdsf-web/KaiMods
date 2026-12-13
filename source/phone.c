// The phone page's web server (phone.h): HTTP/1.1, one request a connection.
// /                  the short address (for a PC): a box for the code on the console
// /go?code=<digits>  the right code: on to /k/<key>/ (a wrong one: the box again)
// /k/<key>/          the page (romfs:/phone.html)
// /k/<key>/state     what the page shows that changes: the mod page to open on the phone
// /k/<key>/album     the Album's pictures and videos, newest first (JSON)
// /k/<key>/a/<n>/<p> one of them (?dl=1: as a download)
// /k/<key>/upload    POST ?name=<file>: the body is the file, saved to Downloads
#include "phone.h"

#include "log.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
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

#ifdef __SWITCH__
#include <switch.h>
#endif

#ifdef MSG_NOSIGNAL
#define SEND_FLAGS MSG_NOSIGNAL
#else
#define SEND_FLAGS 0
#endif

#define CONN_MAX 6                // At once (a browser asks for about six pictures at a time).
#define HEAD_MAX 8192
#define BUFFER_SIZE 0x40000       // 256 KiB a read or write.
#define IO_TIMEOUT_S 30
#define STACK_SIZE 0x20000
#define ALBUM_LIST_MAX 400        // The newest this many.
#define PART_SUFFIX ".kmpart"     // As Files' copies: a file still coming in.

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile bool g_stop;
static bool g_running;
static int g_listen = -1;
static int g_port;
static volatile bool g_relisten;  // phoneRelisten: a new listening socket at the next turn.
static int g_listens;             // How many were opened since the start (tests).
static bool g_visited;            // A phone came (logged once a run).
static pthread_t g_thread;
static int g_conn[CONN_MAX];  // Each connection's socket (to wake it at stop), -1 for none.
static int g_clients;
static char *g_page;
static size_t g_page_size;
static char g_key[PHONE_KEY_LEN + 1];
static char g_use_key[PHONE_KEY_LEN + 1];  // phoneUseKey: for the next start.
static char g_code[PHONE_CODE_LEN + 1];
static PhonePlaces g_places;
static char g_link[PHONE_PATH_MAX], g_link_title[256];
static PhoneStatus g_status;

// ---- pure parts

static int hexValue(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

bool phoneUrlDecode(const char *in, char *out, size_t size)
{
    size_t n = 0;
    for (const char *c = in; *c; c++) {
        int v = (unsigned char)*c;
        if (*c == '%') {
            int hi = hexValue(c[1]), lo = hi < 0 ? -1 : hexValue(c[2]);
            if (hi < 0 || lo < 0 || (hi == 0 && lo == 0))
                return false;  // Broken, or a NUL (which would cut the name short).
            v = hi * 16 + lo;
            c += 2;
        }
        if (n + 1 >= size)
            return false;
        out[n++] = (char)v;
    }
    out[n] = '\0';
    return n > 0 || !in[0];
}

void phoneSafeName(const char *in, char *out, size_t size)
{
    // Only the last part of a path ("a/b\c.zip" is "c.zip").
    const char *base = in;
    for (const char *c = in; *c; c++)
        if (*c == '/' || *c == '\\')
            base = c + 1;
    size_t n = 0, limit = size - 1 < 120 ? size - 1 : 120;
    for (const char *c = base; *c && n < limit; c++) {
        unsigned char ch = (unsigned char)*c;
        if (ch < 0x20 || ch == 0x7F || strchr(":*?\"<>|", ch))
            ch = '_';
        if (n == 0 && (ch == '.' || ch == ' '))
            continue;  // Not hidden, no leading space.
        out[n++] = (char)ch;
    }
    // A cut in the middle of a UTF-8 character: the character goes (a whole one stays).
    size_t lead = n;
    while (lead && ((unsigned char)out[lead - 1] & 0xC0) == 0x80)
        lead--;
    if (lead) {
        unsigned char first = (unsigned char)out[lead - 1];
        size_t want = first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : first >= 0xC0 ? 2 : 1;
        if (n - (lead - 1) < want)
            n = lead - 1;
    }
    while (n && (out[n - 1] == ' ' || out[n - 1] == '.'))
        n--;  // Nor trailing ones (FAT drops them).
    out[n] = '\0';
    if (!n)
        snprintf(out, size, "file");
}

static bool hasExt(const char *name, const char *ext)
{
    size_t n = strlen(name), e = strlen(ext);
    return n > e && !strcasecmp(name + n - e, ext);
}

static bool isVideo(const char *name)
{
    return hasExt(name, ".mp4");
}

static bool isPicture(const char *name)
{
    return hasExt(name, ".jpg") || hasExt(name, ".jpeg") || hasExt(name, ".png");
}

bool phoneAlbumPath(const char *rel)
{
    if (!rel[0] || rel[0] == '/' || strchr(rel, '\\') || strchr(rel, ':'))
        return false;
    for (const char *part = rel; part; part = strchr(part, '/') ? strchr(part, '/') + 1 : NULL)
        if (!strncmp(part, "..", 2) && (part[2] == '/' || !part[2]))
            return false;
    return isPicture(rel) || isVideo(rel);
}

bool phoneCodeParse(const char *query, char *out, size_t size)
{
    if (!out || size < PHONE_CODE_LEN + 1)
        return false;
    memset(out, 0, size);
    const char *v = NULL;
    for (const char *q = query ? query : ""; *q; q++)
        if ((q == query || q[-1] == '&') && !strncmp(q, "code=", 5)) {
            v = q + 5;
            break;
        }
    if (!v)
        return false;
    size_t len = strcspn(v, "&");
    if (len > 60)
        return false;
    char raw[64], text[64];
    memcpy(raw, v, len);
    raw[len] = '\0';
    if (!phoneUrlDecode(raw, text, sizeof(text)))
        return false;
    size_t n = 0;
    for (const char *c = text; *c; c++) {
        if (*c >= '0' && *c <= '9') {
            if (n == PHONE_CODE_LEN)
                return false;  // Too many digits.
            out[n++] = *c;
        } else if (*c != ' ' && *c != '+' && *c != '-') {
            return false;
        }
    }
    return n == PHONE_CODE_LEN;
}

// ---- waiting on a socket
// The console's sockets go through a few sessions to its network service (3),
// shared by FTP, downloads and every connection here, and a call that waits
// inside the service holds one. A browser opens connections it may not use for
// a while: if each waited inside recv(), FTP and downloads would stall. So the
// sockets here don't block: each wait asks (poll, no timeout) and sleeps
// between asks.

static bool waitReady(int fd, short events, int timeout_ms)
{
    int waited = 0, step = 1;
    while (!g_stop) {
        struct pollfd p = {.fd = fd, .events = events};
        int r = poll(&p, 1, 0);
        if (r > 0)
            return true;  // Ready, or closed or failed: the next call says which.
        if (r < 0 && errno != EINTR)
            return false;
        if (waited >= timeout_ms)
            return false;
        usleep(step * 1000);
        waited += step;
        if (step < 50)
            step *= 2;  // Quick while a file streams, calm while it idles.
    }
    return false;
}

static bool wouldBlock(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK;
}

static void setNonBlocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

// Some bytes, waiting up to IO_TIMEOUT_S for them. 0: the other side closed; -1: failed or too slow.
static ssize_t recvSome(int fd, void *buf, size_t size)
{
    for (;;) {
        ssize_t n = recv(fd, buf, size, 0);
        if (n >= 0)
            return n;
        if (errno == EINTR)
            continue;
        if (!wouldBlock() || !waitReady(fd, POLLIN, IO_TIMEOUT_S * 1000))
            return -1;
    }
}

// ---- sending

static bool sendAll(int fd, const void *data, size_t size)
{
    const char *p = data;
    while (size) {
        ssize_t n = send(fd, p, size, SEND_FLAGS);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && wouldBlock()) {
            if (!waitReady(fd, POLLOUT, IO_TIMEOUT_S * 1000))
                return false;
            continue;
        }
        if (n <= 0)
            return false;
        p += n;
        size -= (size_t)n;
    }
    return true;
}

static const char *reason(int code)
{
    switch (code) {
    case 200: return "OK";
    case 302: return "Found";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 411: return "Length Required";
    case 431: return "Request Header Fields Too Large";
    default: return "Internal Server Error";
    }
}

// Headers, then body (len bytes; body NULL: the caller sends them).
static bool respond(int fd, int code, const char *type, const void *body, long long len, const char *extra)
{
    char head[1024];
    int n = snprintf(head, sizeof(head),
                     "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lld\r\nConnection: close\r\n"
                     "Referrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\n%s\r\n",
                     code, reason(code), type, len, extra ? extra : "Cache-Control: no-store\r\n");
    if (n < 0 || (size_t)n >= sizeof(head))
        return false;
    return sendAll(fd, head, (size_t)n) && (!body || !len || sendAll(fd, body, (size_t)len));
}

static void respondText(int fd, int code, const char *text)
{
    respond(fd, code, "text/plain; charset=utf-8", text, (long long)strlen(text), NULL);
}

// A growing text (JSON answers).
typedef struct {
    char *p;
    size_t n, cap;
    bool failed;
} Buf;

__attribute__((format(printf, 2, 3))) static void bufPrintf(Buf *b, const char *fmt, ...)
{
    if (b->failed)
        return;
    for (;;) {
        va_list args;
        va_start(args, fmt);
        int n = vsnprintf(b->p ? b->p + b->n : NULL, b->p ? b->cap - b->n : 0, fmt, args);
        va_end(args);
        if (n < 0) {
            b->failed = true;
            return;
        }
        if (b->p && b->n + (size_t)n < b->cap) {
            b->n += (size_t)n;
            return;
        }
        size_t cap = (b->cap ? b->cap * 2 : 4096) + (size_t)n;
        char *p = realloc(b->p, cap);
        if (!p) {
            b->failed = true;
            return;
        }
        b->p = p;
        b->cap = cap;
    }
}

// A JSON string's inside (quotes and backslashes escaped, control characters as \uXXXX).
static void bufJson(Buf *b, const char *s)
{
    for (const unsigned char *c = (const unsigned char *)s; *c; c++) {
        if (*c == '"' || *c == '\\')
            bufPrintf(b, "\\%c", *c);
        else if (*c < 0x20)
            bufPrintf(b, "\\u%04x", *c);
        else
            bufPrintf(b, "%c", *c);
    }
}

// A path for a URL: letters, digits, '-', '_', '.', '~' and '/' as they are, the rest %XX.
static void bufUrl(Buf *b, const char *s)
{
    for (const unsigned char *c = (const unsigned char *)s; *c; c++) {
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("-_.~/", *c))
            bufPrintf(b, "%c", *c);
        else
            bufPrintf(b, "%%%02X", *c);
    }
}

static void respondJson(int fd, Buf *b)
{
    if (b->failed || !b->p)
        respondText(fd, 500, "Out of memory");
    else
        respond(fd, 200, "application/json; charset=utf-8", b->p, (long long)b->n, NULL);
    free(b->p);
}

// ---- the Album

typedef struct {
    int root;
    char rel[160];
    int name_at;  // Where in rel the file's name starts (its date first: newest sorts last). Not a
                  // pointer: sorting moves the items.
} AlbumItem;

typedef struct {
    AlbumItem *items;
    int count, cap;
} AlbumList;

static void albumWalk(AlbumList *list, int root, const char *dir, const char *rel, int depth)
{
    DIR *d = opendir(dir);
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && !g_stop) {
        if (e->d_name[0] == '.')
            continue;
        char path[PHONE_PATH_MAX], sub[160];
        size_t dl = strlen(dir);
        if (snprintf(path, sizeof(path), dl && dir[dl - 1] == '/' ? "%s%s" : "%s/%s", dir, e->d_name) >=
                (int)sizeof(path) ||
            snprintf(sub, sizeof(sub), rel[0] ? "%s/%s" : "%s%s", rel, e->d_name) >= (int)sizeof(sub))
            continue;
        bool dir_entry;
#ifdef DT_DIR
        if (e->d_type == DT_DIR || e->d_type == DT_REG) {
            dir_entry = e->d_type == DT_DIR;  // No stat for each of thousands of screenshots.
        } else
#endif
        {
            struct stat st;
            if (stat(path, &st) != 0)
                continue;
            dir_entry = S_ISDIR(st.st_mode);
        }
        if (dir_entry) {
            if (depth < 4)
                albumWalk(list, root, path, sub, depth + 1);
        } else if (phoneAlbumPath(sub)) {
            if (list->count == list->cap) {
                int cap = list->cap ? list->cap * 2 : 256;
                AlbumItem *items = realloc(list->items, (size_t)cap * sizeof(AlbumItem));
                if (!items)
                    break;
                list->items = items;
                list->cap = cap;
            }
            AlbumItem *it = &list->items[list->count++];
            it->root = root;
            snprintf(it->rel, sizeof(it->rel), "%s", sub);
        }
    }
    closedir(d);
}

static int newestFirst(const void *a, const void *b)
{
    const AlbumItem *x = a, *y = b;
    return strcmp(y->rel + y->name_at, x->rel + x->name_at);
}

static void sendAlbum(int fd)
{
    PhonePlaces places;
    pthread_mutex_lock(&g_lock);
    places = g_places;
    pthread_mutex_unlock(&g_lock);
    AlbumList list = {0};
    for (int r = 0; r < places.album_count && r < PHONE_ALBUMS_MAX; r++)
        albumWalk(&list, r, places.albums[r], "", 0);
    for (int i = 0; i < list.count; i++) {
        const char *slash = strrchr(list.items[i].rel, '/');
        list.items[i].name_at = slash ? (int)(slash + 1 - list.items[i].rel) : 0;
    }
    qsort(list.items, (size_t)list.count, sizeof(AlbumItem), newestFirst);
    Buf b = {0};
    bufPrintf(&b, "{\"total\":%d,\"items\":[", list.count);
    for (int i = 0; i < list.count && i < ALBUM_LIST_MAX; i++) {
        const AlbumItem *it = &list.items[i];
        // The Album's names start with the time taken: 20261206143015...
        char when[32] = "";
        const char *n = it->rel + it->name_at;
        bool dated = strlen(n) >= 12;
        for (int k = 0; k < 12 && dated; k++)
            dated = n[k] >= '0' && n[k] <= '9';
        if (dated)
            snprintf(when, sizeof(when), "%.4s-%.2s-%.2s %.2s:%.2s", n, n + 4, n + 6, n + 8, n + 10);
        bufPrintf(&b, "%s{\"u\":\"a/%d/", i ? "," : "", it->root);
        bufUrl(&b, it->rel);
        bufPrintf(&b, "\",\"n\":\"");
        bufJson(&b, n);
        bufPrintf(&b, "\",\"w\":\"%s\",\"v\":%d}", when, isVideo(n) ? 1 : 0);
    }
    bufPrintf(&b, "]}");
    free(list.items);
    respondJson(fd, &b);
}

static void sendAlbumFile(int fd, const char *rest, bool download)
{
    // rest: "<root>/<path>", the path still %-encoded.
    char *end;
    long root = strtol(rest, &end, 10);
    char rel[PHONE_PATH_MAX];
    if (end == rest || *end != '/' || !phoneUrlDecode(end + 1, rel, sizeof(rel)) || !phoneAlbumPath(rel)) {
        respondText(fd, 404, "Not found");
        return;
    }
    char path[PHONE_PATH_MAX * 2];
    pthread_mutex_lock(&g_lock);
    bool ok = root >= 0 && root < g_places.album_count;
    if (ok) {
        const char *base = g_places.albums[root];
        size_t bl = strlen(base);
        snprintf(path, sizeof(path), bl && base[bl - 1] == '/' ? "%s%s" : "%s/%s", base, rel);
    }
    pthread_mutex_unlock(&g_lock);
    struct stat st;
    FILE *f = ok && stat(path, &st) == 0 && S_ISREG(st.st_mode) ? fopen(path, "rb") : NULL;
    if (!f) {
        respondText(fd, 404, "Not found");
        return;
    }
    const char *name = strrchr(rel, '/') ? strrchr(rel, '/') + 1 : rel;
    const char *type = isVideo(name) ? "video/mp4" : hasExt(name, ".png") ? "image/png" : "image/jpeg";
    // The name to save it under: the Album's are letters and digits; anything else becomes '_'.
    char safe[128];
    size_t k = 0;
    for (const char *c = name; *c && k + 1 < sizeof(safe); c++)
        safe[k++] = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '.' ||
                            *c == '-' || *c == '_'
                        ? *c
                        : '_';
    safe[k] = '\0';
    char extra[400];
    snprintf(extra, sizeof(extra), "Cache-Control: private, max-age=86400\r\nContent-Disposition: %s; filename=\"%s\"\r\n",
             download ? "attachment" : "inline", safe);
    char *buf = malloc(BUFFER_SIZE);
    if (buf && respond(fd, 200, type, NULL, (long long)st.st_size, extra)) {
        size_t n;
        while (!g_stop && (n = fread(buf, 1, BUFFER_SIZE, f)) > 0)
            if (!sendAll(fd, buf, n))
                break;
    }
    free(buf);
    fclose(f);
}

// ---- receiving a file

static void setReceiving(const char *name, long long done, long long total)
{
    pthread_mutex_lock(&g_lock);
    snprintf(g_status.verb, sizeof(g_status.verb), "%s", name ? "Receiving" : "");
    snprintf(g_status.file, sizeof(g_status.file), "%s", name ? name : "");
    g_status.done = done;
    g_status.total = total;
    pthread_mutex_unlock(&g_lock);
}

static bool makeDirs(const char *dir)
{
    char path[PHONE_PATH_MAX];
    snprintf(path, sizeof(path), "%s", dir);
    for (char *c = path + 1; *c; c++) {
        if (*c != '/')
            continue;
        if (c[-1] == ':')
            continue;  // "sdmc:/" itself.
        *c = '\0';
        mkdir(path, 0777);
        *c = '/';
    }
    mkdir(path, 0777);
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static void respondUpload(int fd, bool ok, const char *name_or_error)
{
    Buf b = {0};
    bufPrintf(&b, "{\"ok\":%s,\"%s\":\"", ok ? "true" : "false", ok ? "name" : "error");
    bufJson(&b, name_or_error);
    bufPrintf(&b, "\"}");
    respondJson(fd, &b);
}

// The body (length bytes; the first `have` of them in `already`) into Downloads.
static void receiveUpload(int fd, const char *query, long long length, const char *already, size_t have)
{
    char raw[512] = "", decoded[512], name[128];
    for (const char *q = query; q && *q;) {
        const char *amp = strchr(q, '&');
        size_t len = amp ? (size_t)(amp - q) : strlen(q);
        if (len > 5 && !strncmp(q, "name=", 5) && len - 5 < sizeof(raw)) {
            memcpy(raw, q + 5, len - 5);
            raw[len - 5] = '\0';
        }
        q = amp ? amp + 1 : NULL;
    }
    if (!raw[0] || !phoneUrlDecode(raw, decoded, sizeof(decoded))) {
        respondUpload(fd, false, "The file's name is missing.");
        return;
    }
    phoneSafeName(decoded, name, sizeof(name));
    char dir[PHONE_PATH_MAX];
    pthread_mutex_lock(&g_lock);
    snprintf(dir, sizeof(dir), "%s", g_places.downloads);
    pthread_mutex_unlock(&g_lock);
    if (!dir[0] || !makeDirs(dir)) {
        respondUpload(fd, false, "The Downloads folder couldn't be made on the SD card.");
        return;
    }
    // Its name, or "name (2).zip" and so on if that's taken.
    char final[PHONE_PATH_MAX + 160], part[PHONE_PATH_MAX + 180];
    const char *dot = strrchr(name, '.');
    int stem = dot && dot != name ? (int)(dot - name) : (int)strlen(name);
    size_t dl = strlen(dir);
    const char *sep = dl && dir[dl - 1] == '/' ? "" : "/";
    struct stat st;
    int copy = 1;
    for (; copy < 100; copy++) {
        if (copy == 1)
            snprintf(final, sizeof(final), "%s%s%s", dir, sep, name);
        else
            snprintf(final, sizeof(final), "%s%s%.*s (%d)%s", dir, sep, stem, name, copy, name + stem);
        snprintf(part, sizeof(part), "%s%s", final, PART_SUFFIX);
        if (stat(final, &st) != 0 && stat(part, &st) != 0)
            break;
    }
    if (copy == 100) {
        respondUpload(fd, false, "Too many files with that name in Downloads.");
        return;
    }
    FILE *f = fopen(part, "wb");
    char *buf = f ? malloc(BUFFER_SIZE) : NULL;
    if (!buf) {
        if (f) {
            fclose(f);
            remove(part);
        }
        respondUpload(fd, false, "The file couldn't be made on the SD card.");
        return;
    }
    const char *shown = strrchr(final, '/') ? strrchr(final, '/') + 1 : final;
    long long done = 0;
    bool ok = true;
    if (have) {
        size_t take = (long long)have > length ? (size_t)length : have;
        ok = fwrite(already, 1, take, f) == take;
        done = (long long)take;
    }
    setReceiving(shown, done, length);
    while (ok && done < length && !g_stop) {
        size_t want = length - done < BUFFER_SIZE ? (size_t)(length - done) : BUFFER_SIZE;
        ssize_t n = recvSome(fd, buf, want);
        if (n <= 0) {
            ok = false;  // The phone stopped (or timed out).
            break;
        }
        ok = fwrite(buf, 1, (size_t)n, f) == (size_t)n;
        done += n;
        setReceiving(shown, done, length);
    }
    free(buf);
    bool written = fclose(f) == 0;
    bool whole = ok && written && done == length && !g_stop;
    if (whole && rename(part, final) != 0)
        whole = false;
    setReceiving(NULL, 0, 0);
    if (!whole) {
        remove(part);
        respondUpload(fd, false, ok ? "It couldn't be written whole. Is the SD card full?" : "It stopped on the way.");
        return;
    }
    pthread_mutex_lock(&g_lock);
    g_status.stored++;
    snprintf(g_status.stored_path, sizeof(g_status.stored_path), "%s", final);
    pthread_mutex_unlock(&g_lock);
    respondUpload(fd, true, shown);
}

// ---- a request

// The key at s, then '/', '?' or the end. Compared in full whatever matches.
static bool keyAt(const char *s, const char **rest)
{
    char key[PHONE_KEY_LEN + 1];
    pthread_mutex_lock(&g_lock);
    memcpy(key, g_key, sizeof(key));
    pthread_mutex_unlock(&g_lock);
    if (!key[0] || strlen(s) < PHONE_KEY_LEN)
        return false;
    unsigned diff = 0;
    for (int i = 0; i < PHONE_KEY_LEN; i++)
        diff |= (unsigned)(s[i] ^ key[i]);
    char after = s[PHONE_KEY_LEN];
    *rest = s + PHONE_KEY_LEN;
    return !diff && (after == '/' || after == '?' || !after);
}

static long long headerNumber(const char *head, const char *name)
{
    size_t len = strlen(name);
    for (const char *line = strstr(head, "\r\n"); line; line = strstr(line + 2, "\r\n")) {
        const char *h = line + 2;
        if (!strncasecmp(h, name, len) && h[len] == ':') {
            const char *v = h + len + 1;
            while (*v == ' ' || *v == '\t')
                v++;
            if (*v < '0' || *v > '9')
                return -1;
            return strtoll(v, NULL, 10);
        }
    }
    return -1;
}

// The short address's page: a box for the code shown on the console (note: a
// line over it, or NULL).
static void sendCodePage(int fd, int code, const char *note)
{
    Buf b = {0};
    bufPrintf(&b,
              "<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"utf-8\">"
              "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
              "<meta name=\"referrer\" content=\"no-referrer\"><meta name=\"color-scheme\" content=\"dark light\">"
              "<title>KaiMods</title><style>"
              ":root{--bg:#171717;--card:#242424;--card2:#323232;--text:#e2e2e2;--text2:#a6a6a6;--accent:#cecece;"
              "--ink:#161616;--warn:#e0a040}"
              "@media (prefers-color-scheme: light){:root{--bg:#f2f2f2;--card:#fff;--card2:#e6e6e6;--text:#161616;"
              "--text2:#5c5c5c;--accent:#2a2a2a;--ink:#fff;--warn:#a05a00}}"
              "body{margin:0;background:var(--bg);color:var(--text);font:16px/1.45 system-ui,\"Segoe UI\",Roboto,"
              "sans-serif}main{max-width:520px;margin:0 auto;padding:40px 16px}"
              ".logo{width:40px;height:40px;border-radius:10px;background:var(--accent);color:var(--ink);display:grid;"
              "place-items:center;font-weight:700;font-size:20px}"
              ".card{background:var(--card);border-radius:16px;padding:20px;margin:16px 0}p{color:var(--text2)}"
              "input{font:600 28px/1 ui-monospace,monospace;letter-spacing:.2em;width:9ch;padding:10px 14px;"
              "border-radius:12px;border:0;background:var(--card2);color:var(--text)}"
              "button{font:600 16px/1 inherit;border:0;border-radius:22px;padding:14px 22px;background:var(--accent);"
              "color:var(--ink);cursor:pointer;margin-left:8px}.note{color:var(--warn);font-weight:600}"
              "</style></head><body><main><div class=\"logo\">K</div><div class=\"card\"><h2>KaiMods</h2>"
              "<p>Type the code your Switch shows in KaiMods (Files, Your phone).</p>");
    if (note)
        bufPrintf(&b, "<p class=\"note\">%s</p>", note);
    bufPrintf(&b, "<form action=\"/go\" method=\"get\" autocomplete=\"off\"><input name=\"code\" "
                  "inputmode=\"numeric\" maxlength=\"9\" placeholder=\"000000\" autofocus required>"
                  "<button>Open</button></form></div></main></body></html>");
    if (b.failed || !b.p)
        respondText(fd, 500, "Out of memory");
    else
        respond(fd, code, "text/html; charset=utf-8", b.p, (long long)b.n, NULL);
    free(b.p);
}

// /go?code=...: the right code (compared in full) goes on to the keyed
// address; a wrong one counts, and after PHONE_CODE_TRIES none is taken.
static void checkCode(int fd, const char *query)
{
    char typed[PHONE_CODE_LEN + 1];
    bool formed = phoneCodeParse(query, typed, sizeof(typed));
    char key[PHONE_KEY_LEN + 1];
    pthread_mutex_lock(&g_lock);
    bool locked = g_status.code_misses >= PHONE_CODE_TRIES;
    unsigned diff = !formed || !g_code[0] || !g_key[0];
    for (int i = 0; i < PHONE_CODE_LEN; i++)
        diff |= (unsigned)(typed[i] ^ g_code[i]);
    bool right = !locked && !diff;
    if (!right && !locked)
        g_status.code_misses++;
    locked = g_status.code_misses >= PHONE_CODE_TRIES;
    memcpy(key, g_key, sizeof(key));
    pthread_mutex_unlock(&g_lock);
    if (right) {
        char location[96];
        snprintf(location, sizeof(location), "Location: /k/%s/\r\n", key);
        respond(fd, 302, "text/plain", "", 0, location);
        return;
    }
    sendCodePage(fd, 403,
                 locked ? "Too many wrong codes. On your Switch, press Y for a new code, then type that one."
                        : "That isn't the code on your Switch. Try again.");
}

static void handle(int fd)
{
    char head[HEAD_MAX + 1];
    size_t used = 0;
    char *end = NULL;
    while (!end) {
        if (used == HEAD_MAX) {
            respondText(fd, 431, "Too long");
            return;
        }
        ssize_t n = recvSome(fd, head + used, HEAD_MAX - used);
        if (n <= 0 || g_stop)
            return;
        used += (size_t)n;
        head[used] = '\0';
        end = strstr(head, "\r\n\r\n");
    }
    size_t head_len = (size_t)(end + 4 - head);
    end[2] = '\0';  // The headers end with their last "\r\n".
    // "METHOD /target HTTP/1.1"
    char method[8], target[1200];
    const char *sp = strchr(head, ' ');
    const char *sp2 = sp ? strchr(sp + 1, ' ') : NULL;
    if (!sp || !sp2 || sp - head >= (long)sizeof(method) || sp2 - sp - 1 >= (long)sizeof(target)) {
        respondText(fd, 400, "Bad request");
        return;
    }
    memcpy(method, head, (size_t)(sp - head));
    method[sp - head] = '\0';
    memcpy(target, sp + 1, (size_t)(sp2 - sp - 1));
    target[sp2 - sp - 1] = '\0';
    const char *rest;
    if (strncmp(target, "/k/", 3) != 0) {  // The short address, for a PC.
        bool get = !strcmp(method, "GET");
        if (get && (!strcmp(target, "/") || !strncmp(target, "/?", 2)))
            sendCodePage(fd, 200, NULL);
        else if (get && !strncmp(target, "/go?", 4))
            checkCode(fd, target + 4);
        else
            respondText(fd, 404, "Not found. Open the address your Switch shows (Files, Your phone).");
        return;
    }
    if (!keyAt(target + 3, &rest)) {
        respondText(fd, 404, "This address is old: scan the code on your Switch again (Files, Your phone).");
        return;
    }
    pthread_mutex_lock(&g_lock);
    g_status.asked++;
    pthread_mutex_unlock(&g_lock);
    if (!*rest || *rest == '?') {  // Without the last '/': the page's own links need it.
        char location[96];
        snprintf(location, sizeof(location), "Location: /k/%.*s/\r\n", PHONE_KEY_LEN, target + 3);
        respond(fd, 302, "text/plain", "", 0, location);
        return;
    }
    char path[1200];
    snprintf(path, sizeof(path), "%s", rest + 1);
    char *query = strchr(path, '?');
    if (query)
        *query++ = '\0';
    bool get = !strcmp(method, "GET");
    if (get && !path[0]) {
        pthread_mutex_lock(&g_lock);
        char *page = g_page ? malloc(g_page_size) : NULL;
        size_t size = g_page_size;
        if (page)
            memcpy(page, g_page, size);
        pthread_mutex_unlock(&g_lock);
        if (page)
            respond(fd, 200, "text/html; charset=utf-8", page, (long long)size, NULL);
        else
            respondText(fd, 500, "The page is missing");
        free(page);
    } else if (get && !strcmp(path, "state")) {
        Buf b = {0};
        pthread_mutex_lock(&g_lock);
        bufPrintf(&b, "{\"link\":\"");
        bufJson(&b, g_link);
        bufPrintf(&b, "\",\"title\":\"");
        bufJson(&b, g_link_title);
        bufPrintf(&b, "\",\"albums\":%d}", g_places.album_count);
        pthread_mutex_unlock(&g_lock);
        respondJson(fd, &b);
    } else if (get && !strcmp(path, "album")) {
        sendAlbum(fd);
    } else if (get && !strncmp(path, "a/", 2)) {
        sendAlbumFile(fd, path + 2, query && strstr(query, "dl=1"));
    } else if (!strcmp(path, "upload")) {
        if (strcmp(method, "POST") != 0) {
            respondText(fd, 405, "POST a file here");
            return;
        }
        long long length = headerNumber(head, "Content-Length");
        if (length < 0) {
            respondText(fd, 411, "Content-Length is needed");
            return;
        }
        receiveUpload(fd, query, length, head + head_len, used - head_len);
    } else {
        respondText(fd, 404, "Not found");
    }
}

// ---- connections

typedef struct {
    int fd, slot;
} Conn;

static void *connMain(void *arg)
{
    Conn *c = arg;
    setNonBlocking(c->fd);  // Linux doesn't pass it on from the listening socket.
    handle(c->fd);
    shutdown(c->fd, SHUT_WR);
    pthread_mutex_lock(&g_lock);
    g_conn[c->slot] = -1;
    g_clients--;
    pthread_mutex_unlock(&g_lock);
    close(c->fd);
    free(c);
    return NULL;
}

static void startConn(int fd)
{
    pthread_mutex_lock(&g_lock);
    int slot = -1;
    for (int i = 0; i < CONN_MAX && slot < 0; i++)
        if (g_conn[i] < 0)
            slot = i;
    if (slot >= 0) {
        g_conn[slot] = fd;
        g_clients++;
    }
    pthread_mutex_unlock(&g_lock);
    Conn *c = slot >= 0 ? malloc(sizeof(Conn)) : NULL;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, STACK_SIZE);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t thread;
    bool started = false;
    if (c) {
        c->fd = fd;
        c->slot = slot;
        started = pthread_create(&thread, &attr, connMain, c) == 0;
    }
    pthread_attr_destroy(&attr);
    if (!started) {
        close(fd);
        free(c);
        if (slot >= 0) {
            pthread_mutex_lock(&g_lock);
            g_conn[slot] = -1;
            g_clients--;
            pthread_mutex_unlock(&g_lock);
        }
    }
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
    setNonBlocking(fd);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(fd, 16) < 0) {
        close(fd);
        return -1;
    }
    pthread_mutex_lock(&g_lock);
    g_listens++;
    pthread_mutex_unlock(&g_lock);
    return fd;
}

// The listening socket: 1 a phone is connecting, 0 none within timeout_ms,
// -1 the socket stopped working.
static int listenWait(int fd, int timeout_ms)
{
    for (int waited = 0; !g_stop && waited < timeout_ms; waited += 20) {
        struct pollfd p = {.fd = fd, .events = POLLIN};
        int r = poll(&p, 1, 0);
        if (r < 0 && errno != EINTR)
            return -1;
        if (r > 0)
            return p.revents & POLLIN ? 1 : -1;
        usleep(20000);
    }
    return 0;
}

static void pause1s(void)
{
    for (int i = 0; i < 20 && !g_stop; i++)
        usleep(50000);
}

// Takes each phone's connection until stopped. When the console sleeps or its
// Wi-Fi drops, the listening socket can die and nothing would answer any more:
// then (or when asked, phoneRelisten) a new one on the same port. The key and
// the code stay, so the phone's address keeps working.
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
                logLine("phone: listening again on port %d (%s)", g_port, why);
            why = NULL;
        }
        pthread_mutex_lock(&g_lock);
        bool full = g_clients >= CONN_MAX;
        pthread_mutex_unlock(&g_lock);
        if (full) {
            usleep(20000);  // The next waits in the queue until one is done.
            continue;
        }
        int ready = listenWait(g_listen, 500);
        if (g_stop || ready == 0)
            continue;
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        int fd = ready > 0 ? accept(g_listen, (struct sockaddr *)&from, &from_len) : -1;  // Doesn't wait.
        if (fd >= 0) {
            if (!g_visited) {
                g_visited = true;
                char ip[INET_ADDRSTRLEN] = "?";
                inet_ntop(AF_INET, &from.sin_addr, ip, sizeof(ip));
                logLine("phone: first visit this run, from %s", ip);
            }
            startConn(fd);
        } else if (ready < 0 || (!wouldBlock() && errno != EINTR && errno != ECONNABORTED)) {
            why = "its socket stopped working";
            g_relisten = true;
            pause1s();
        }
    }
    return NULL;
}

void phoneRelisten(void)
{
    if (g_running)
        g_relisten = true;
}

int phoneListens(void)
{
    pthread_mutex_lock(&g_lock);
    int n = g_listens;
    pthread_mutex_unlock(&g_lock);
    return n;
}

static void randomBytes(uint8_t *bytes, size_t size)
{
    bool got = false;
#ifdef __SWITCH__
    randomGet(bytes, size);
    got = true;
#else
    FILE *f = fopen("/dev/urandom", "rb");
    if (f) {
        got = fread(bytes, 1, size, f) == size;
        fclose(f);
    }
#endif
    if (!got) {
        struct timeval tv;
        gettimeofday(&tv, NULL);
        srand((unsigned)(tv.tv_sec ^ tv.tv_usec ^ (long)getpid()));
        for (size_t i = 0; i < size; i++)
            bytes[i] = (uint8_t)(rand() >> 7);
    }
}

static void newKey(char *out)
{
    uint8_t bytes[PHONE_KEY_LEN / 2];
    randomBytes(bytes, sizeof(bytes));
    for (size_t i = 0; i < sizeof(bytes); i++)
        snprintf(out + i * 2, 3, "%02x", bytes[i]);
}

// PHONE_CODE_LEN random digits (a million codes; PHONE_CODE_TRIES guesses).
static void newCode(char *out)
{
    uint8_t bytes[8];
    randomBytes(bytes, sizeof(bytes));
    uint64_t v = 0;
    for (size_t i = 0; i < sizeof(bytes); i++)
        v = v << 8 | bytes[i];
    snprintf(out, PHONE_CODE_LEN + 1, "%06u", (unsigned)(v % 1000000u));
}

bool phoneStart(int port, const char *page, size_t page_size)
{
    if (g_running)
        return true;
    char *copy = malloc(page_size ? page_size : 1);
    if (!copy)
        return false;
    memcpy(copy, page, page_size);
    g_stop = false;
    g_relisten = false;
    g_visited = false;
    for (int i = 0; i < CONN_MAX; i++)
        g_conn[i] = -1;
    g_port = port;
    int fd = openListen(port);
    if (fd < 0) {
        free(copy);
        return false;
    }
    pthread_mutex_lock(&g_lock);
    free(g_page);
    g_page = copy;
    g_page_size = page_size;
    if (strlen(g_use_key) == PHONE_KEY_LEN)
        memcpy(g_key, g_use_key, sizeof(g_key));
    else
        newKey(g_key);
    newCode(g_code);
    memset(&g_status, 0, sizeof(g_status));
    pthread_mutex_unlock(&g_lock);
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

void phoneStop(void)
{
    if (!g_running)
        return;
    g_stop = true;
    pthread_join(g_thread, NULL);
    if (g_listen >= 0)
        close(g_listen);
    g_listen = -1;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < CONN_MAX; i++)
        if (g_conn[i] >= 0)
            shutdown(g_conn[i], SHUT_RDWR);  // Wakes its thread, which closes it.
    pthread_mutex_unlock(&g_lock);
    for (int waited = 0; waited < 300; waited++) {  // At most 3 seconds.
        pthread_mutex_lock(&g_lock);
        int n = g_clients;
        pthread_mutex_unlock(&g_lock);
        if (!n)
            break;
        usleep(10000);
    }
    pthread_mutex_lock(&g_lock);
    g_key[0] = '\0';
    g_code[0] = '\0';
    pthread_mutex_unlock(&g_lock);
    g_running = false;
}

bool phoneRunning(void)
{
    return g_running;
}

void phoneKey(char *out, size_t size)
{
    pthread_mutex_lock(&g_lock);
    snprintf(out, size, "%s", g_key);
    pthread_mutex_unlock(&g_lock);
}

void phoneCode(char *out, size_t size)
{
    pthread_mutex_lock(&g_lock);
    snprintf(out, size, "%s", g_code);
    pthread_mutex_unlock(&g_lock);
}

void phoneSetPlaces(const PhonePlaces *places)
{
    pthread_mutex_lock(&g_lock);
    g_places = *places;
    if (g_places.album_count > PHONE_ALBUMS_MAX)
        g_places.album_count = PHONE_ALBUMS_MAX;
    pthread_mutex_unlock(&g_lock);
}

void phoneSetLink(const char *url, const char *title)
{
    pthread_mutex_lock(&g_lock);
    snprintf(g_link, sizeof(g_link), "%s", url ? url : "");
    snprintf(g_link_title, sizeof(g_link_title), "%s", title ? title : "");
    pthread_mutex_unlock(&g_lock);
}

void phoneStatus(PhoneStatus *out)
{
    pthread_mutex_lock(&g_lock);
    *out = g_status;
    out->running = g_running;
    out->clients = g_clients;
    pthread_mutex_unlock(&g_lock);
}

void phoneUseKey(const char *key)
{
    size_t n = key ? strlen(key) : 0;
    bool ok = n == PHONE_KEY_LEN;
    for (size_t i = 0; ok && i < n; i++)
        ok = (key[i] >= '0' && key[i] <= '9') || (key[i] >= 'a' && key[i] <= 'f');
    pthread_mutex_lock(&g_lock);
    snprintf(g_use_key, sizeof(g_use_key), "%s", ok ? key : "");
    pthread_mutex_unlock(&g_lock);
}
