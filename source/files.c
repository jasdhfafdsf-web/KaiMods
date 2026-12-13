// The Files tab's file work (files.h).
#include "files.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#ifdef __SWITCH__
#include <switch.h>
#endif

#include "log.h"

#define SPACE_MARGIN (1024LL * 1024)  // Kept free on top of what a copy needs.

static char g_self[KM_PATH_MAX];
static bool g_self_free;
static long long (*g_limit)(const char *path);

void filesSetSelf(const char *path)
{
    strCopy(g_self, sizeof(g_self), path ? path : "");
}

void filesSetSelfFree(bool free)
{
    g_self_free = free;
}

bool filesSelfReplaceable(const char *path)
{
    return g_self_free && g_self[0] && path && !strcasecmp(path, g_self);
}

void filesSetLimitHook(long long (*limit)(const char *path))
{
    g_limit = limit;
}

// ---------------------------------------------------------------- names and kinds

static bool hasExt(const char *name, const char *const *exts)
{
    for (int i = 0; exts[i]; i++)
        if (strEndsWithCase(name, exts[i]))
            return true;
    return false;
}

FileKind filesKind(const char *name, bool folder)
{
    static const char *const pictures[] = {".jpg", ".jpeg", ".png", ".webp", NULL};
    static const char *const texts[] = {".txt", ".ini", ".json", ".md", ".log", ".cfg", ".xml", ".csv",
                                        ".yml", ".yaml", ".toml", ".nfo", NULL};
    static const char *const archives[] = {".zip", ".7z", ".rar", ".tar", ".tar.gz", ".tgz", ".bnp", NULL};
    static const char *const videos[] = {".mp4", ".webm", ".mkv", ".mov", ".avi", NULL};
    if (folder)
        return FILE_FOLDER;
    if (hasExt(name, pictures))
        return FILE_PICTURE;
    if (hasExt(name, texts))
        return FILE_TEXT;
    if (hasExt(name, archives))
        return FILE_ARCHIVE;
    if (hasExt(name, videos))
        return FILE_VIDEO;
    return FILE_OTHER;
}

bool filesNameOk(const char *name)
{
    if (!name || !name[0] || !strcmp(name, ".") || !strcmp(name, "..") || strlen(name) >= FILES_NAME_MAX)
        return false;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++)
        if (*p < 0x20 || *p >= 0x7F || strchr("/\\:*?\"<>|", *p))
            return false;
    // Windows and FAT drop a trailing dot or space.
    char last = name[strlen(name) - 1];
    return last != '.' && last != ' ';
}

static bool isDir(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

bool filesInside(const char *path, const char *dir)
{
    size_t n = strlen(dir);
    while (n > 1 && dir[n - 1] == '/')
        n--;
    return !strncasecmp(path, dir, n) && (path[n] == '\0' || path[n] == '/' || dir[n - 1] == '/');
}

bool filesMirror(const char *from, const char *to)
{
    if (!isDir(from)) {
        size_t size = 0, old_size = 0;
        char *data = fileRead(from, 64u << 20, &size);
        if (!data)
            return false;
        char *old = isDir(to) ? NULL : fileRead(to, 64u << 20, &old_size);
        bool same = old && old_size == size && !memcmp(old, data, size);
        free(old);
        if (!same && isDir(to))
            removeTree(to);
        bool ok = same || fileWrite(to, data, size);
        free(data);
        return ok;
    }
    if (exists(to) && !isDir(to))
        remove(to);
    if (!mkdirs(to))
        return false;
    DIR *d = opendir(from);
    if (!d)
        return false;
    bool ok = true;
    for (struct dirent *e; (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        char a[KM_PATH_MAX], b[KM_PATH_MAX];
        if (!pathJoin(a, sizeof(a), from, e->d_name) || !pathJoin(b, sizeof(b), to, e->d_name)) {
            ok = false;
            continue;
        }
        ok = filesMirror(a, b) && ok;
    }
    closedir(d);
    // What from no longer has, one at a time (a listing isn't changed while it's read).
    for (bool again = true; again;) {
        again = false;
        d = opendir(to);
        if (!d)
            break;
        char a[KM_PATH_MAX], b[KM_PATH_MAX];
        for (struct dirent *e; (e = readdir(d));) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
                continue;
            if (pathJoin(a, sizeof(a), from, e->d_name) && pathJoin(b, sizeof(b), to, e->d_name) && !exists(a)) {
                again = true;
                break;
            }
        }
        closedir(d);
        if (again && !(isDir(b) ? removeTree(b) : remove(b) == 0)) {
            ok = false;
            break;
        }
    }
    return ok;
}

// ---------------------------------------------------------------- protection

// path relative to the SD card ("kaihen/mods"), or NULL if it isn't on it.
static const char *sdRelative(const char *path)
{
    const char *root = kmSdRoot();
    size_t n = strlen(root);
    while (n && root[n - 1] == '/')
        n--;
    if (strncasecmp(path, root, n) != 0 || (path[n] != '\0' && path[n] != '/'))
        return NULL;
    path += n;
    while (*path == '/')
        path++;
    return path;
}

// rel is name or inside it (case ignored, as the SD card does).
static bool under(const char *rel, const char *name)
{
    size_t n = strlen(name);
    return !strncasecmp(rel, name, n) && (rel[n] == '\0' || rel[n] == '/');
}

static bool same(const char *rel, const char *name)
{
    size_t n = strlen(rel);
    while (n && rel[n - 1] == '/')
        n--;
    return n == strlen(name) && !strncasecmp(rel, name, n);
}

const char *filesProtected(const char *path)
{
    if (g_self[0] && !strcasecmp(path, g_self))
        return "KaiMods is running from it";
    const char *rel = sdRelative(path);
    if (!rel)
        return NULL;
    if (!rel[0])
        return "it's the SD card itself";
    if (under(rel, "Nintendo"))
        return "it's the console's own data (the Nintendo folder)";
    if (same(rel, "hbmenu.nro"))
        return "it's the Homebrew Menu";
    static const char *const folders[] = {"kaihen", "kaihen/contents", "kaihen/exefs_patches", "kaihen/mods",
                                          "switch", "switch/kaimods", NULL};
    for (int i = 0; folders[i]; i++)
        if (same(rel, folders[i]))
            return "kaiHEN or KaiMods needs this folder";
    if (under(rel, "kaihen/mods/.state") || under(rel, "kaihen/mods/.cache"))
        return "it's KaiMods' record of what it installed";
    if (under(rel, "kaihen") && !under(rel, "kaihen/contents") && !under(rel, "kaihen/exefs_patches") &&
        !under(rel, "kaihen/mods"))
        return "it's one of kaiHEN's own files";
    return NULL;
}

// ---------------------------------------------------------------- listing

static int compareEntries(const void *a, const void *b)
{
    const FileEntry *x = a, *y = b;
    bool fx = x->kind == FILE_FOLDER, fy = y->kind == FILE_FOLDER;
    if (fx != fy)
        return fx ? -1 : 1;
    int c = strcasecmp(x->name, y->name);
    return c ? c : strcmp(x->name, y->name);
}

bool filesList(const char *dir, FileList *out)
{
    memset(out, 0, sizeof(*out));
    DIR *d = opendir(dir);
    if (!d)
        return false;
    const char *rel = sdRelative(dir);
    bool sd_top = rel && !rel[0];
    int cap = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (sd_top && !strcasecmp(e->d_name, "Nintendo"))
            continue;
        if (out->count == FILES_LIST_MAX) {
            out->more = true;
            break;
        }
        if (out->count == cap) {
            int grown_cap = cap ? cap * 2 : 64;
            FileEntry *grown = realloc(out->items, sizeof(FileEntry) * (size_t)grown_cap);
            if (!grown)
                break;
            out->items = grown;
            cap = grown_cap;
        }
        FileEntry *f = &out->items[out->count];
        strCopy(f->name, sizeof(f->name), e->d_name);
        char full[KM_PATH_MAX];
        struct stat st;
        bool folder = false;
        f->size = 0;
        if (pathJoin(full, sizeof(full), dir, e->d_name) && stat(full, &st) == 0) {
            folder = S_ISDIR(st.st_mode);
            f->size = folder ? -1 : (long long)st.st_size;
        } else {
#ifdef DT_DIR
            folder = e->d_type == DT_DIR;
#endif
        }
        f->kind = filesKind(f->name, folder);
        out->count++;
    }
    closedir(d);
    if (out->count)
        qsort(out->items, (size_t)out->count, sizeof(FileEntry), compareEntries);
    return true;
}

void filesListFree(FileList *l)
{
    free(l->items);
    memset(l, 0, sizeof(*l));
}

// ---------------------------------------------------------------- sizes

long long filesFreeSpace(const char *path)
{
    char dir[KM_PATH_MAX];
    strCopy(dir, sizeof(dir), path);
    // A file's (or a name not made yet) drive: its folder's.
    while (dir[0] && !isDir(dir)) {
        char *slash = strrchr(dir, '/');
        if (!slash)
            return -1;
        if (slash == dir || slash[-1] == ':')
            slash[1] = '\0';
        else
            *slash = '\0';
        if (slash[1] == '\0' && !isDir(dir))
            return -1;
    }
    struct statvfs st;
    if (statvfs(dir, &st) != 0)
        return -1;
    unsigned long block = st.f_frsize ? st.f_frsize : st.f_bsize;
    return (long long)st.f_bavail * (long long)block;
}

static long long treeSize(const char *path, int *files, int depth)
{
    struct stat st;
    if (stat(path, &st) != 0)
        return 0;
    if (!S_ISDIR(st.st_mode)) {
        (*files)++;
        return (long long)st.st_size;
    }
    if (depth > 64)
        return 0;
    long long total = 0;
    DIR *d = opendir(path);
    if (!d)
        return 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        char child[KM_PATH_MAX];
        if (pathJoin(child, sizeof(child), path, e->d_name))
            total += treeSize(child, files, depth + 1);
    }
    closedir(d);
    return total;
}

long long filesTreeSize(const char *path, int *files)
{
    int n = 0;
    long long total = treeSize(path, &n, 0);
    if (files)
        *files = n;
    return total;
}

// ---------------------------------------------------------------- copying

// dir/name, or "name (2)", "name (3)"... when that's taken (as is a copy of it
// still being written).
static bool freeName(const char *dir, const char *name, bool folder, char *out, size_t size)
{
    char stem[FILES_NAME_MAX], ext[FILES_NAME_MAX] = "";
    strCopy(stem, sizeof(stem), name);
    char *dot = folder ? NULL : strrchr(stem, '.');
    if (dot && dot != stem) {
        strCopy(ext, sizeof(ext), dot);
        *dot = '\0';
    }
    for (int i = 1; i < 1000; i++) {
        char candidate[FILES_NAME_MAX + 16], part[KM_PATH_MAX + 16];
        if (i == 1)
            snprintf(candidate, sizeof(candidate), "%s", name);
        else
            snprintf(candidate, sizeof(candidate), "%s (%d)%s", stem, i, ext);
        if (!pathJoin(out, size, dir, candidate))
            return false;
        snprintf(part, sizeof(part), "%s" FILES_PART, out);
        if (!exists(out) && !exists(part))
            return true;
    }
    return false;
}

typedef struct {
    FilesProgressFn fn;
    void *user;
    FilesProgress p;
    long long base;  // Bytes of the files done before this one.
    char *error;
    size_t error_size;
} CopyCtx;

static bool copyProgress(long long done, void *user)
{
    CopyCtx *c = user;
    c->p.done = c->base + done;
    return !c->fn || c->fn(&c->p, c->user);
}

static bool copyTree(const char *from, const char *to, CopyCtx *c, int depth)
{
    struct stat st;
    if (stat(from, &st) != 0) {
        snprintf(c->error, c->error_size, "can't read %s", pathName(from));
        return false;
    }
    if (!S_ISDIR(st.st_mode)) {
        long long limit = g_limit ? g_limit(to) : 0;
        if (limit > 0 && (long long)st.st_size > limit) {
            snprintf(c->error, c->error_size, "%s is too big for this drive (FAT32 holds files up to 4 GB)",
                     pathName(from));
            return false;
        }
        c->p.name = pathName(from);
        bool ok = fileCopyChecked(from, to, copyProgress, c, c->error, c->error_size);
        c->base += (long long)st.st_size;
        return ok;
    }
    if (depth > 64) {
        snprintf(c->error, c->error_size, "folders nested too deep");
        return false;
    }
    if (mkdir(to, 0777) != 0 && !isDir(to)) {
        snprintf(c->error, c->error_size, "can't create the folder %s", pathName(to));
        return false;
    }
    DIR *d = opendir(from);
    if (!d) {
        snprintf(c->error, c->error_size, "can't open the folder %s", pathName(from));
        return false;
    }
    bool ok = true;
    struct dirent *e;
    while (ok && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        char a[KM_PATH_MAX], b[KM_PATH_MAX];
        if (!pathJoin(a, sizeof(a), from, e->d_name) || !pathJoin(b, sizeof(b), to, e->d_name)) {
            snprintf(c->error, c->error_size, "a path is too long: %s", e->d_name);
            ok = false;
            break;
        }
        ok = copyTree(a, b, c, depth + 1);
    }
    closedir(d);
    return ok;
}

static void removeAny(const char *path)
{
    if (isDir(path))
        removeTree(path);
    else
        remove(path);
}

// Checks shared by copy and move: where the copy goes, and that it fits.
static bool prepareCopy(const char *from, const char *dir, char *final, size_t final_size, long long *bytes,
                        char *error, size_t error_size)
{
    bool folder = isDir(from);
    if (!exists(from)) {
        snprintf(error, error_size, "%s isn't there any more", pathName(from));
        return false;
    }
    if (!isDir(dir)) {
        snprintf(error, error_size, "the folder to copy to isn't there");
        return false;
    }
    if (folder && filesInside(dir, from)) {
        snprintf(error, error_size, "a folder can't go inside itself");
        return false;
    }
    if (!freeName(dir, pathName(from), folder, final, final_size)) {
        snprintf(error, error_size, "no free name for %s there", pathName(from));
        return false;
    }
    const char *why = filesProtected(final);
    if (why) {
        snprintf(error, error_size, "KaiMods doesn't write there: %s", why);
        return false;
    }
    int files = 0;
    *bytes = filesTreeSize(from, &files);
    long long space = filesFreeSpace(dir);
    if (space >= 0 && *bytes + SPACE_MARGIN > space) {
        char need[32], have[32];
        strBytes(need, sizeof(need), *bytes);
        strBytes(have, sizeof(have), space);
        snprintf(error, error_size, "not enough space: it needs %s and the drive has %s free", need, have);
        return false;
    }
    return true;
}

static bool copyInto(const char *from, const char *final, long long bytes, FilesProgressFn fn, void *user,
                     char *error, size_t error_size)
{
    char part[KM_PATH_MAX + 16];
    snprintf(part, sizeof(part), "%s" FILES_PART, final);
    CopyCtx c = {fn, user, {0, bytes, pathName(from)}, 0, error, error_size};
    if (!copyTree(from, part, &c, 0)) {
        removeAny(part);
        logLine("files: copy of %s failed: %s", from, error);
        return false;
    }
    if (rename(part, final) != 0) {
        removeAny(part);
        snprintf(error, error_size, "couldn't give the copy its name (%s)", strerror(errno));
        return false;
    }
    return true;
}

bool filesCopy(const char *from, const char *dir, char *out, size_t out_size, FilesProgressFn fn, void *user,
               char *error, size_t error_size)
{
    char final[KM_PATH_MAX];
    long long bytes = 0;
    if (!prepareCopy(from, dir, final, sizeof(final), &bytes, error, error_size) ||
        !copyInto(from, final, bytes, fn, user, error, error_size))
        return false;
    logLine("files: copied %s to %s", from, final);
    if (out)
        strCopy(out, out_size, final);
    return true;
}

// "a/b/" -> "a/b", but "sdmc:/" stays.
static void trimSlash(char *p)
{
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/' && p[n - 2] != ':')
        p[--n] = '\0';
}

// "sdmc" of "sdmc:/a", "" for paths without a device (the PC).
static void deviceOf(const char *path, char *out, size_t size)
{
    const char *colon = strchr(path, ':');
    const char *slash = strchr(path, '/');
    size_t n = colon && (!slash || colon < slash) ? (size_t)(colon - path) : 0;
    if (n >= size)
        n = size - 1;
    memcpy(out, path, n);
    out[n] = '\0';
}

bool filesMove(const char *from, const char *dir, char *out, size_t out_size, FilesProgressFn fn, void *user,
               char *error, size_t error_size)
{
    const char *why = filesProtected(from);
    if (why) {
        snprintf(error, error_size, "KaiMods keeps it where it is: %s", why);
        return false;
    }
    char parent[KM_PATH_MAX], there[KM_PATH_MAX];
    strCopy(parent, sizeof(parent), from);
    char *slash = strrchr(parent, '/');
    if (slash)
        slash[slash > parent && slash[-1] == ':' ? 1 : 0] = '\0';  // "sdmc:/a" -> "sdmc:/"
    strCopy(there, sizeof(there), dir);
    trimSlash(parent);
    trimSlash(there);
    if (!strcasecmp(parent, there)) {
        if (out)
            strCopy(out, out_size, from);
        return true;  // Already there.
    }
    char final[KM_PATH_MAX];
    long long bytes = 0;
    if (!prepareCopy(from, dir, final, sizeof(final), &bytes, error, error_size))
        return false;
    char a[16], b[16];
    deviceOf(from, a, sizeof(a));
    deviceOf(dir, b, sizeof(b));
    if (!strcmp(a, b) && rename(from, final) == 0) {
        logLine("files: moved %s to %s", from, final);
        if (out)
            strCopy(out, out_size, final);
        return true;
    }
    // Another drive: a checked copy first, the original only after.
    if (!copyInto(from, final, bytes, fn, user, error, error_size))
        return false;
    if (!filesDelete(from, error, error_size)) {
        char why_not[200];
        strCopy(why_not, sizeof(why_not), error);
        snprintf(error, error_size, "it was copied, but the original couldn't be deleted (%s)", why_not);
        if (out)
            strCopy(out, out_size, final);
        return false;
    }
    logLine("files: moved %s to %s (copied)", from, final);
    if (out)
        strCopy(out, out_size, final);
    return true;
}

// ---------------------------------------------------------------- the rest

#ifdef __SWITCH__
// The SD card's own recursive delete: it also removes entries a listing
// doesn't show (names the card can't list).
static bool sdDeleteTree(const char *path)
{
    if (strncmp(path, "sdmc:/", 6) != 0)
        return false;
    FsFileSystem *fs = fsdevGetDeviceFileSystem("sdmc");
    char p[FS_MAX_PATH] = {0};
    if (!fs || strlen(path + 5) >= sizeof(p))
        return false;
    memcpy(p, path + 5, strlen(path + 5) + 1);
    return R_SUCCEEDED(fsFsDeleteDirectoryRecursively(fs, p));
}
#endif

bool filesDelete(const char *path, char *error, size_t error_size)
{
    const char *why = filesProtected(path);
    if (why) {
        snprintf(error, error_size, "KaiMods keeps it safe: %s", why);
        return false;
    }
    bool ok;
    if (isDir(path)) {
        ok = removeTree(path);
#ifdef __SWITCH__
        if (!ok)
            ok = sdDeleteTree(path);
#endif
    } else {
        ok = remove(path) == 0;
    }
    if (!ok) {
        snprintf(error, error_size, "couldn't delete %s (%s)", pathName(path), strerror(errno));
        return false;
    }
    logLine("files: deleted %s", path);
    return true;
}

bool filesRename(const char *path, const char *name, char *error, size_t error_size)
{
    if (!filesNameOk(name)) {
        snprintf(error, error_size, "use letters, numbers and simple symbols only (no / \\ : * ? \" < > |)");
        return false;
    }
    const char *why = filesProtected(path);
    if (why) {
        snprintf(error, error_size, "KaiMods keeps its name: %s", why);
        return false;
    }
    char dir[KM_PATH_MAX], to[KM_PATH_MAX];
    strCopy(dir, sizeof(dir), path);
    char *slash = strrchr(dir, '/');
    if (!slash) {
        snprintf(error, error_size, "can't rename that");
        return false;
    }
    slash[slash > dir && slash[-1] == ':' ? 1 : 0] = '\0';
    if (!pathJoin(to, sizeof(to), dir, name)) {
        snprintf(error, error_size, "the name is too long");
        return false;
    }
    why = filesProtected(to);
    if (why) {
        snprintf(error, error_size, "that name is kept for something else: %s", why);
        return false;
    }
    if (strcasecmp(pathName(path), name) != 0 && exists(to)) {
        snprintf(error, error_size, "something called %s is already there", name);
        return false;
    }
    if (rename(path, to) != 0) {
        snprintf(error, error_size, "couldn't rename it (%s)", strerror(errno));
        return false;
    }
    logLine("files: renamed %s to %s", path, name);
    return true;
}

bool filesMakeFolder(const char *dir, const char *name, char *error, size_t error_size)
{
    if (!filesNameOk(name)) {
        snprintf(error, error_size, "use letters, numbers and simple symbols only (no / \\ : * ? \" < > |)");
        return false;
    }
    char path[KM_PATH_MAX];
    if (!pathJoin(path, sizeof(path), dir, name)) {
        snprintf(error, error_size, "the name is too long");
        return false;
    }
    const char *why = filesProtected(path);
    if (why) {
        snprintf(error, error_size, "KaiMods doesn't write there: %s", why);
        return false;
    }
    if (exists(path)) {
        snprintf(error, error_size, "something called %s is already there", name);
        return false;
    }
    if (mkdir(path, 0777) != 0) {
        snprintf(error, error_size, "couldn't make the folder (%s)", strerror(errno));
        return false;
    }
    return true;
}
