#include "util.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define COPY_CHUNK (512 * 1024)
#define WALK_DEPTH_MAX 32

static char g_root[KM_PATH_MAX] = "sdmc:/";

void kmSetSdRoot(const char *root)
{
    size_t n = strlen(root);
    snprintf(g_root, sizeof(g_root), "%s%s", root, n && root[n - 1] == '/' ? "" : "/");
}

const char *kmSdRoot(void)
{
    return g_root;
}

bool kmSdPath(char *out, size_t size, const char *relative)
{
    while (*relative == '/')
        relative++;
    int n = snprintf(out, size, "%s%s", g_root, relative);
    return n >= 0 && (size_t)n < size;
}

bool pathJoin(char *out, size_t size, const char *a, const char *b)
{
    size_t la = strlen(a);
    while (*b == '/')
        b++;
    bool slash = la && a[la - 1] == '/';
    int n = snprintf(out, size, "%s%s%s", a, slash || !la ? "" : "/", b);
    return n >= 0 && (size_t)n < size;
}

const char *pathName(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

bool pathIsSafeRelative(const char *rel)
{
    if (!rel || !rel[0] || rel[0] == '/' || strchr(rel, '\\') || strchr(rel, ':'))
        return false;
    const char *p = rel;
    while (*p) {
        const char *end = strchr(p, '/');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len == 0 || (len == 1 && p[0] == '.') || (len == 2 && p[0] == '.' && p[1] == '.'))
            return false;
        if (!end)
            break;
        p = end + 1;
        if (!*p)
            return false;  // Ends in '/': a folder, not a file.
    }
    return true;
}

bool fileExists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

bool dirExists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

long long fileSize(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
        return -1;
    return (long long)st.st_size;
}

bool mkdirs(const char *dir)
{
    char partial[KM_PATH_MAX];
    size_t n = strlen(dir);
    if (n == 0 || n >= sizeof(partial))
        return false;
    memcpy(partial, dir, n + 1);
    // Starts after a device ("sdmc:/") or the first '/'.
    char *colon = strstr(partial, ":/");
    size_t start = colon ? (size_t)(colon - partial) + 2 : (partial[0] == '/' ? 1 : 0);
    for (size_t i = start; i <= n; i++) {
        if (partial[i] == '/' || partial[i] == '\0') {
            char saved = partial[i];
            partial[i] = '\0';
            if (i > start && !dirExists(partial) && mkdir(partial, 0777) != 0 && errno != EEXIST)
                return false;
            partial[i] = saved;
        }
    }
    return dirExists(dir);
}

bool mkdirsFor(const char *path)
{
    char dir[KM_PATH_MAX];
    strCopy(dir, sizeof(dir), path);
    char *slash = strrchr(dir, '/');
    if (!slash)
        return true;
    if (slash > dir && slash[-1] == ':')  // "sdmc:/file": the root.
        return true;
    *slash = '\0';
    return mkdirs(dir);
}

static unsigned char g_buf_a[COPY_CHUNK];
static unsigned char g_buf_b[COPY_CHUNK];

bool filesEqual(const char *a, const char *b)
{
    long long sa = fileSize(a), sb = fileSize(b);
    if (sa < 0 || sa != sb)
        return false;
    FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
    bool same = fa && fb;
    while (same) {
        size_t ga = fread(g_buf_a, 1, COPY_CHUNK, fa);
        size_t gb = fread(g_buf_b, 1, COPY_CHUNK, fb);
        if (ga != gb || memcmp(g_buf_a, g_buf_b, ga) != 0)
            same = false;
        if (ga == 0 || ga < COPY_CHUNK)
            break;
    }
    if (same && ((fa && ferror(fa)) || (fb && ferror(fb))))
        same = false;
    if (fa)
        fclose(fa);
    if (fb)
        fclose(fb);
    return same;
}

bool fileCopyChecked(const char *from, const char *to, CopyProgress progress, void *user, char *error,
                     size_t error_size)
{
    FILE *in = fopen(from, "rb");
    if (!in) {
        snprintf(error, error_size, "can't open %s", pathName(from));
        return false;
    }
    if (!mkdirsFor(to)) {
        fclose(in);
        snprintf(error, error_size, "can't create the folder for %s", pathName(to));
        return false;
    }
    FILE *out = fopen(to, "wb");
    if (!out) {
        fclose(in);
        snprintf(error, error_size, "can't create %s", pathName(to));
        return false;
    }
    bool ok = true;
    long long done = 0;
    size_t got;
    while ((got = fread(g_buf_a, 1, COPY_CHUNK, in)) > 0) {
        if (fwrite(g_buf_a, 1, got, out) != got) {
            snprintf(error, error_size, "writing %s failed (is the SD card full?)", pathName(to));
            ok = false;
            break;
        }
        done += (long long)got;
        if (progress && !progress(done, user)) {
            snprintf(error, error_size, "cancelled");
            ok = false;
            break;
        }
    }
    if (ok && ferror(in)) {
        snprintf(error, error_size, "reading %s failed", pathName(from));
        ok = false;
    }
    fclose(in);
    if (fclose(out) != 0 && ok) {
        snprintf(error, error_size, "writing %s failed (is the SD card full?)", pathName(to));
        ok = false;
    }
    if (ok && !filesEqual(from, to)) {
        snprintf(error, error_size, "the copy of %s doesn't match", pathName(from));
        ok = false;
    }
    if (!ok)
        remove(to);
    return ok;
}

bool fileMove(const char *from, const char *to)
{
    if (!mkdirsFor(to))
        return false;
    remove(to);
    if (rename(from, to) == 0)
        return true;
    char error[160];
    if (!fileCopyChecked(from, to, NULL, NULL, error, sizeof(error)))
        return false;
    return remove(from) == 0;
}

bool removeTree(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d)
        return !dirExists(dir) || rmdir(dir) == 0;
    // The names first, then the deleting: the console's file system can skip
    // entries when a folder changes while it's being read.
    char **names = NULL;
    int count = 0, cap = 0;
    bool ok = true;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (count == cap) {
            int grown_cap = cap ? cap * 2 : 32;
            char **grown = realloc(names, sizeof(char *) * (size_t)grown_cap);
            if (!grown) {
                ok = false;
                break;
            }
            names = grown;
            cap = grown_cap;
        }
        names[count] = strdup(e->d_name);
        if (names[count])
            count++;
        else
            ok = false;
    }
    closedir(d);
    for (int i = 0; i < count; i++) {
        char child[KM_PATH_MAX];
        if (!pathJoin(child, sizeof(child), dir, names[i]))
            ok = false;
        else if (dirExists(child))
            ok &= removeTree(child);
        else
            ok &= remove(child) == 0;
        free(names[i]);
    }
    free(names);
    return rmdir(dir) == 0 && ok;
}

static bool dirIsEmpty(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d)
        return false;
    struct dirent *e;
    bool empty = true;
    while ((e = readdir(d))) {
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) {
            empty = false;
            break;
        }
    }
    closedir(d);
    return empty;
}

void pruneEmptyDirs(const char *dir, const char *stop)
{
    char cur[KM_PATH_MAX];
    strCopy(cur, sizeof(cur), dir);
    size_t stop_len = strlen(stop);
    while (stop_len && stop[stop_len - 1] == '/')
        stop_len--;
    for (int guard = 0; guard < 64; guard++) {
        size_t n = strlen(cur);
        while (n && cur[n - 1] == '/')
            cur[--n] = '\0';
        if (n <= stop_len || strncmp(cur, stop, stop_len) != 0 || cur[stop_len] != '/')
            return;
        if (!dirIsEmpty(cur) || rmdir(cur) != 0)
            return;
        char *slash = strrchr(cur, '/');
        if (!slash)
            return;
        *slash = '\0';
    }
}

char *fileRead(const char *path, size_t max, size_t *size)
{
    long long n = fileSize(path);
    if (n < 0 || (unsigned long long)n > max)
        return NULL;
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    char *data = malloc((size_t)n + 1);
    size_t got = data ? fread(data, 1, (size_t)n, f) : 0;
    bool bad = ferror(f) || got != (size_t)n;
    fclose(f);
    if (!data || bad) {
        free(data);
        return NULL;
    }
    data[got] = '\0';
    if (size)
        *size = got;
    return data;
}

bool fileWrite(const char *path, const void *data, size_t size)
{
    if (!mkdirsFor(path))
        return false;
    char temp[KM_PATH_MAX];
    if (snprintf(temp, sizeof(temp), "%s.tmp", path) >= (int)sizeof(temp))
        return false;
    FILE *f = fopen(temp, "wb");
    if (!f)
        return false;
    bool ok = fwrite(data, 1, size, f) == size;
    ok &= fclose(f) == 0;
    if (ok) {
        remove(path);
        ok = rename(temp, path) == 0;
    }
    if (!ok)
        remove(temp);
    return ok;
}

static bool walkDir(const char *root, const char *rel, WalkFile fn, void *user, int depth)
{
    if (depth > WALK_DEPTH_MAX)
        return true;
    char dir[KM_PATH_MAX];
    if (rel[0] ? !pathJoin(dir, sizeof(dir), root, rel) : !strCopy(dir, sizeof(dir), root))
        return true;
    DIR *d = opendir(dir);
    if (!d)
        return true;
    struct dirent *e;
    bool go = true;
    while (go && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        char child_rel[KM_PATH_MAX], child[KM_PATH_MAX];
        if (rel[0] ? !pathJoin(child_rel, sizeof(child_rel), rel, e->d_name)
                   : !strCopy(child_rel, sizeof(child_rel), e->d_name))
            continue;
        if (!pathJoin(child, sizeof(child), root, child_rel))
            continue;
        struct stat st;
        if (stat(child, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
            go = walkDir(root, child_rel, fn, user, depth + 1);
        else if (S_ISREG(st.st_mode))
            go = fn(child, child_rel, (long long)st.st_size, user);
    }
    closedir(d);
    return go;
}

bool walkFiles(const char *root, WalkFile fn, void *user)
{
    return walkDir(root, "", fn, user, 0);
}

unsigned utilNextCodePoint(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    unsigned cp;
    int extra;
    if (p[0] < 0x80) {
        cp = p[0];
        extra = 0;
    } else if ((p[0] & 0xE0) == 0xC0) {
        cp = p[0] & 0x1F;
        extra = 1;
    } else if ((p[0] & 0xF0) == 0xE0) {
        cp = p[0] & 0x0F;
        extra = 2;
    } else if ((p[0] & 0xF8) == 0xF0) {
        cp = p[0] & 0x07;
        extra = 3;
    } else {
        *s += 1;
        return '?';
    }
    for (int i = 1; i <= extra; i++) {
        if ((p[i] & 0xC0) != 0x80) {  // Also stops at the NUL terminator.
            *s += i;
            return '?';
        }
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    *s += extra + 1;
    return cp;
}

char *strCopy(char *out, size_t size, const char *in)
{
    if (!size)
        return out;
    size_t n = strlen(in);
    if (n >= size)
        n = size - 1;
    memcpy(out, in, n);
    out[n] = '\0';
    return out;
}

bool strEndsWithCase(const char *s, const char *suffix)
{
    size_t a = strlen(s), b = strlen(suffix);
    return a >= b && strcasecmp(s + a - b, suffix) == 0;
}

bool strStartsWithCase(const char *s, const char *prefix)
{
    return strncasecmp(s, prefix, strlen(prefix)) == 0;
}

const char *strFindCase(const char *haystack, const char *needle)
{
    size_t n = strlen(needle);
    if (!n)
        return haystack;
    for (const char *p = haystack; *p; p++)
        if (strncasecmp(p, needle, n) == 0)
            return p;
    return NULL;
}

char *strTrim(char *s)
{
    char *start = s;
    while (*start && isspace((unsigned char)*start))
        start++;
    size_t n = strlen(start);
    while (n && isspace((unsigned char)start[n - 1]))
        n--;
    memmove(s, start, n);
    s[n] = '\0';
    return s;
}

void strSlug(char *out, size_t size, const char *text)
{
    size_t at = 0;
    bool dash = false;
    for (const unsigned char *p = (const unsigned char *)text; *p && at + 1 < size; p++) {
        if (isalnum(*p)) {
            if (dash && at)
                out[at++] = '-';
            if (at + 1 < size)
                out[at++] = (char)tolower(*p);
            dash = false;
        } else if (*p == '_' && at && !dash) {
            out[at++] = '_';
        } else {
            dash = true;
        }
    }
    while (at && (out[at - 1] == '-' || out[at - 1] == '_'))
        at--;
    out[at] = '\0';
    if (!at)
        strCopy(out, size, "mod");
}

void strBytes(char *out, size_t size, long long bytes)
{
    if (bytes < 1024)
        snprintf(out, size, "%lld B", bytes);
    else if (bytes < 1024 * 1024)
        snprintf(out, size, "%lld KB", (bytes + 512) / 1024);
    else if (bytes < 1024LL * 1024 * 1024)
        snprintf(out, size, "%.1f MB", bytes / 1048576.0);
    else
        snprintf(out, size, "%.2f GB", bytes / 1073741824.0);
}

bool parseHex64(const char *s, uint64_t *out)
{
    uint64_t v = 0;
    for (int i = 0; i < 16; i++) {
        int c = tolower((unsigned char)s[i]);
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0)
            return false;
        v = v << 4 | (uint64_t)d;
    }
    if (isxdigit((unsigned char)s[16]))
        return false;
    *out = v;
    return true;
}

// Lowercase words of letters and digits; other bytes (accents' UTF-8 too) split them.
static int nameWords(const char *s, char words[][32], int max)
{
    int n = 0;
    size_t len = 0;
    for (const char *p = s;; p++) {
        char ch = *p;
        bool alnum = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
        if (alnum && n < max && len + 1 < 32) {
            words[n][len++] = (char)(ch >= 'A' && ch <= 'Z' ? ch + 32 : ch);
        } else if (len) {
            words[n][len] = '\0';
            n++;
            len = 0;
        }
        if (!ch)
            break;
    }
    return n;
}

static bool wordsIn(char a[][32], int na, char b[][32], int nb)
{
    for (int i = 0; i < na; i++) {
        bool hit = false;
        for (int k = 0; k < nb && !hit; k++)
            hit = !strcmp(a[i], b[k]);
        if (!hit)
            return false;
    }
    return na > 0;
}

bool gameNameMatches(const char *found, const char *want)
{
    static char f[32][32], w[32][32];
    int nf = nameWords(found, f, 32), nw = nameWords(want, w, 32);
    const char *colon = strrchr(want, ':');
    if (colon) {
        static char d[32][32];
        int nd = nameWords(colon + 1, d, 32);
        if (nd)
            return wordsIn(d, nd, f, nf);
    }
    return wordsIn(f, nf, w, nw) || wordsIn(w, nw, f, nf);
}
