#include "mods.h"

#include <ctype.h>
#include <errno.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "ini.h"
#include "log.h"

#define MANIFEST_MAX (16 * 1024 * 1024)
#define ADOPT_MAX_BYTES (96LL * 1024 * 1024)  // Bigger mods aren't compared byte for byte at each scan.
#define MODS_MAX 512

// ---------------------------------------------------------------- file lists

typedef struct {
    char *src;     // Full path of the mod's file (NULL for a manifest entry).
    char *target;  // Relative to the SD card's root: "kaihen/contents/...".
    long long size;
    bool backup;   // A file that was there before was moved to the backup folder.
} Entry;

typedef struct {
    Entry *e;
    int count, cap;
} Entries;

static void entriesFree(Entries *list)
{
    for (int i = 0; i < list->count; i++) {
        free(list->e[i].src);
        free(list->e[i].target);
    }
    free(list->e);
    memset(list, 0, sizeof(*list));
}

static bool entriesAdd(Entries *list, const char *src, const char *target, long long size, bool backup)
{
    if (list->count == list->cap) {
        int cap = list->cap ? list->cap * 2 : 64;
        Entry *grown = realloc(list->e, (size_t)cap * sizeof(Entry));
        if (!grown)
            return false;
        list->e = grown;
        list->cap = cap;
    }
    Entry *e = &list->e[list->count];
    e->src = src ? strdup(src) : NULL;
    e->target = strdup(target);
    e->size = size;
    e->backup = backup;
    if ((src && !e->src) || !e->target) {
        free(e->src);
        free(e->target);
        return false;
    }
    list->count++;
    return true;
}

static bool entriesHasTarget(const Entries *list, const char *target)
{
    for (int i = 0; list && i < list->count; i++)
        if (!strcmp(list->e[i].target, target))
            return true;
    return false;
}

// Where a file of the mod goes, relative to the SD card's root. False for
// files that aren't installed (mod.ini, readme, pictures), and for undo files
// unless undo is set (then only for them).
static bool targetOf(const Mod *m, const char *rel, bool undo, char *out, size_t size)
{
    if (undo) {
        if (strncmp(rel, "undo/", 5) != 0)
            return false;
        rel += 5;
    } else if (strncmp(rel, "undo/", 5) == 0) {
        return false;
    }
    int n = -1;
    if (!strncmp(rel, "romfs/", 6) || !strncmp(rel, "exefs/", 6))
        n = snprintf(out, size, "kaihen/contents/%s/%s", m->folder, rel);
    else if (!strcmp(rel, "romfs.bin") || !strcmp(rel, "exefs.nsp"))
        n = snprintf(out, size, "kaihen/contents/%s/%s", m->folder, rel);
    else if (!strncmp(rel, "exefs_patches/", 14) && strrchr(rel, '/') == rel + 13 &&
             (strEndsWithCase(rel, ".ips") || strEndsWithCase(rel, ".ips32")))
        n = snprintf(out, size, "kaihen/exefs_patches/%s/%s", m->slug, rel + 14);
    else if (!strncmp(rel, "nro_patches/", 12) && strrchr(rel, '/') == rel + 11 &&
             (strEndsWithCase(rel, ".ips") || strEndsWithCase(rel, ".ips32")))
        n = snprintf(out, size, "kaihen/nro_patches/%s/%s", m->slug, rel + 12);
    return n > 0 && (size_t)n < size;
}

typedef struct {
    const Mod *m;
    bool undo;
    Entries *list;
    bool ok;
} CollectCtx;

static bool collectOne(const char *full, const char *rel, long long size, void *user)
{
    CollectCtx *c = user;
    char target[KM_PATH_MAX];
    if (targetOf(c->m, rel, c->undo, target, sizeof(target)) && !entriesAdd(c->list, full, target, size, false))
        c->ok = false;
    return c->ok;
}

static bool collect(const Mod *m, bool undo, Entries *out)
{
    memset(out, 0, sizeof(*out));
    CollectCtx c = {m, undo, out, true};
    walkFiles(m->base, collectOne, &c);
    if (!c.ok)
        entriesFree(out);
    return c.ok;
}

// ---------------------------------------------------------------- manifests

static bool statePath(const char *folder, const char *slug, const char *ext, char *out, size_t size)
{
    char rel[KM_PATH_MAX];
    snprintf(rel, sizeof(rel), "kaihen/mods/.state/%s/%s.%s", folder, slug, ext);
    return kmSdPath(out, size, rel);
}

static bool manifestLoad(const char *path, Entries *out)
{
    memset(out, 0, sizeof(*out));
    char *text = fileRead(path, MANIFEST_MAX, NULL);
    if (!text)
        return false;
    for (char *line = strtok(text, "\n"); line; line = strtok(NULL, "\n")) {
        char *tab1 = strchr(line, '\t');
        char *tab2 = tab1 ? strchr(tab1 + 1, '\t') : NULL;
        if (!tab1 || !tab2)
            continue;
        *tab1 = '\0';
        *tab2 = '\0';
        if (!pathIsSafeRelative(line) || strncmp(line, "kaihen/", 7) != 0)
            continue;  // Only ever kaiHEN's folders.
        entriesAdd(out, NULL, line, strtoll(tab1 + 1, NULL, 10), atoi(tab2 + 1) != 0);
    }
    free(text);
    return true;
}

static bool manifestSave(const char *path, const Entries *list)
{
    size_t cap = 64;
    for (int i = 0; i < list->count; i++)
        cap += strlen(list->e[i].target) + 32;
    char *text = malloc(cap);
    if (!text)
        return false;
    size_t at = 0;
    for (int i = 0; i < list->count; i++)
        at += (size_t)snprintf(text + at, cap - at, "%s\t%lld\t%d\n", list->e[i].target, list->e[i].size,
                               list->e[i].backup ? 1 : 0);
    bool ok = fileWrite(path, text, at);
    free(text);
    return ok;
}

// ---------------------------------------------------------------- owners

typedef struct {
    char *target;
    int owner;  // Index into Owners.slugs.
} Owned;

typedef struct {
    Owned *items;
    int count, cap;
    char slugs[MODS_MAX][MOD_SLUG_MAX];
    bool gone[MODS_MAX];  // A deleted mod's files waiting to be removed (<slug>~<n>.gone).
    int slug_count;
} Owners;

static int compareOwned(const void *a, const void *b)
{
    return strcmp(((const Owned *)a)->target, ((const Owned *)b)->target);
}

static void ownersFree(Owners *o)
{
    for (int i = 0; i < o->count; i++)
        free(o->items[i].target);
    free(o->items);
    free(o);
}

// True if a leftover list's name ("<slug>~<n>", without ".gone") is one of slug's.
static bool goneOf(const char *list_name, const char *slug)
{
    size_t n = strlen(slug);
    return !strncmp(list_name, slug, n) && list_name[n] == '~';
}

// Every file the mods of a game that are on (or have undo files in) own,
// except skip_slug's, and the files of deleted mods still waiting to be removed.
static Owners *ownersLoad(const char *folder, const char *skip_slug)
{
    Owners *o = calloc(1, sizeof(Owners));
    if (!o)
        return NULL;
    char dir[KM_PATH_MAX], rel[KM_PATH_MAX];
    snprintf(rel, sizeof(rel), "kaihen/mods/.state/%s", folder);
    kmSdPath(dir, sizeof(dir), rel);
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d)) && o->slug_count < MODS_MAX) {
        const char *name = e->d_name;
        size_t n = strlen(name);
        bool on = n > 3 && !strcmp(name + n - 3, ".on");
        bool undo = n > 5 && !strcmp(name + n - 5, ".undo");
        bool gone = n > 5 && !strcmp(name + n - 5, ".gone");
        if (!on && !undo && !gone)
            continue;
        char slug[MOD_SLUG_MAX];
        size_t sl = n - (on ? 3 : 5);
        if (sl >= sizeof(slug))
            continue;
        memcpy(slug, name, sl);
        slug[sl] = '\0';
        if (skip_slug && !strcmp(slug, skip_slug))
            continue;
        // skip_slug's own leftovers (turned off while its game ran) are its own too.
        if (skip_slug && gone && goneOf(slug, skip_slug))
            continue;
        int owner = -1;
        for (int i = 0; i < o->slug_count; i++)
            if (!strcmp(o->slugs[i], slug))
                owner = i;
        if (owner < 0) {
            owner = o->slug_count++;
            strCopy(o->slugs[owner], MOD_SLUG_MAX, slug);
            o->gone[owner] = gone;
        }
        char path[KM_PATH_MAX];
        pathJoin(path, sizeof(path), dir, name);
        Entries list;
        if (!manifestLoad(path, &list))
            continue;
        for (int i = 0; i < list.count; i++) {
            if (o->count == o->cap) {
                int cap = o->cap ? o->cap * 2 : 256;
                Owned *grown = realloc(o->items, (size_t)cap * sizeof(Owned));
                if (!grown)
                    break;
                o->items = grown;
                o->cap = cap;
            }
            o->items[o->count].target = list.e[i].target;
            o->items[o->count].owner = owner;
            list.e[i].target = NULL;
            o->count++;
        }
        entriesFree(&list);
    }
    if (d)
        closedir(d);
    if (o->count)
        qsort(o->items, (size_t)o->count, sizeof(Owned), compareOwned);
    return o;
}

static int ownerOf(const Owners *o, const char *target)
{
    if (!o->count)
        return -1;
    Owned key = {(char *)target, 0};
    const Owned *hit = bsearch(&key, o->items, (size_t)o->count, sizeof(Owned), compareOwned);
    return hit ? hit->owner : -1;
}

// ---------------------------------------------------------------- loading

bool modLoad(const char *folder, const char *base, const char *slug, Mod *out)
{
    memset(out, 0, sizeof(*out));
    strCopy(out->folder, sizeof(out->folder), folder);
    strCopy(out->slug, sizeof(out->slug), slug);
    strCopy(out->base, sizeof(out->base), base);
    char path[KM_PATH_MAX];
    pathJoin(path, sizeof(path), base, "mod.ini");
    static Ini ini;
    if (!iniLoad(&ini, path))
        return false;
    strCopy(out->name, sizeof(out->name), iniGet(&ini, "name")[0] ? iniGet(&ini, "name") : slug);
    strCopy(out->author, sizeof(out->author), iniGet(&ini, "author"));
    strCopy(out->version, sizeof(out->version), iniGet(&ini, "version"));
    strCopy(out->game_version, sizeof(out->game_version), iniGet(&ini, "game_version"));
    strCopy(out->summary, sizeof(out->summary), iniGet(&ini, "summary"));
    strCopy(out->source, sizeof(out->source), iniGet(&ini, "source"));
    strCopy(out->notes, sizeof(out->notes), iniGet(&ini, "notes"));
    strCopy(out->undo_note, sizeof(out->undo_note), iniGet(&ini, "undo_note"));
    strCopy(out->after_undo, sizeof(out->after_undo), iniGet(&ini, "after_undo"));
    strCopy(out->group, sizeof(out->group), iniGet(&ini, "group"));
    Entries files, undo;
    if (!collect(out, false, &files))
        return false;
    for (int i = 0; i < files.count; i++) {
        out->bytes += files.e[i].size;
        const char *t = files.e[i].target;
        if (strstr(t, "/romfs/") || strEndsWithCase(t, "/romfs.bin"))
            out->kinds |= MOD_KIND_ROMFS;
        else if (strstr(t, "/exefs/") || strEndsWithCase(t, "/exefs.nsp"))
            out->kinds |= MOD_KIND_EXEFS;
        else if (!strncmp(t, "kaihen/exefs_patches/", 21))
            out->kinds |= MOD_KIND_IPS;
        else if (!strncmp(t, "kaihen/nro_patches/", 19))
            out->kinds |= MOD_KIND_NRO_IPS;
    }
    out->files = files.count;
    entriesFree(&files);
    if (collect(out, true, &undo)) {
        out->has_undo = undo.count > 0;
        entriesFree(&undo);
    }
    return out->files > 0;
}

// True if every one of the mod's files is in place exactly (for mods that
// were copied by hand before KaiMods knew them).
static bool allInPlace(const Entries *files)
{
    for (int i = 0; i < files->count; i++) {
        char target[KM_PATH_MAX];
        kmSdPath(target, sizeof(target), files->e[i].target);
        if (fileSize(target) != files->e[i].size || !filesEqual(files->e[i].src, target))
            return false;
    }
    return files->count > 0;
}

static int ownGoneCount(const char *folder, const char *slug);

void modRefresh(Mod *m)
{
    char path[KM_PATH_MAX];
    m->present = m->missing = m->pending = 0;
    statePath(m->folder, m->slug, "restored", path, sizeof(path));
    m->restored = fileExists(path);
    statePath(m->folder, m->slug, "undo", path, sizeof(path));
    if (fileExists(path)) {
        m->state = MOD_UNDO_PENDING;
        return;
    }
    statePath(m->folder, m->slug, "on", path, sizeof(path));
    Entries list;
    if (manifestLoad(path, &list)) {
        for (int i = 0; i < list.count; i++) {
            char target[KM_PATH_MAX];
            kmSdPath(target, sizeof(target), list.e[i].target);
            if (fileSize(target) == list.e[i].size)
                m->present++;
            else
                m->missing++;
        }
        entriesFree(&list);
        m->state = m->missing ? MOD_PARTIAL : MOD_ON;
        return;
    }
    m->state = MOD_OFF;
    m->pending = ownGoneCount(m->folder, m->slug);
    if (m->bytes > ADOPT_MAX_BYTES || m->pending)
        return;
    // Turned off by the user: stays off, whatever is found in kaiHEN's folders.
    statePath(m->folder, m->slug, "off", path, sizeof(path));
    if (fileExists(path))
        return;
    statePath(m->folder, m->slug, "on", path, sizeof(path));
    // Already copied in by hand? Then it's on, and KaiMods takes it over, unless
    // another mod already owns those files.
    Entries files;
    if (!collect(m, false, &files))
        return;
    char first[KM_PATH_MAX];
    bool candidate = files.count > 0 && kmSdPath(first, sizeof(first), files.e[0].target) && fileExists(first);
    if (candidate) {
        Owners *owners = ownersLoad(m->folder, m->slug);
        for (int i = 0; owners && i < files.count; i++)
            if (ownerOf(owners, files.e[i].target) >= 0)
                candidate = false;
        if (owners)
            ownersFree(owners);
    }
    if (candidate && allInPlace(&files) && manifestSave(path, &files)) {
        m->state = MOD_ON;
        m->present = files.count;
        logLine("mods: %s/%s was already in place: now managed", m->folder, m->slug);
    }
    entriesFree(&files);
}

static Mod *listAdd(ModList *list, int *cap)
{
    if (list->count == *cap) {
        int grown_cap = *cap ? *cap * 2 : 16;
        Mod *grown = realloc(list->items, (size_t)grown_cap * sizeof(Mod));
        if (!grown)
            return NULL;
        list->items = grown;
        *cap = grown_cap;
    }
    return &list->items[list->count];
}

static void scanDir(const char *folder, const char *dir, ModList *list, int *cap)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d)) && list->count < MODS_MAX) {
        if (e->d_name[0] == '.')
            continue;
        char base[KM_PATH_MAX];
        if (!pathJoin(base, sizeof(base), dir, e->d_name) || !dirExists(base))
            continue;
        Mod *m = listAdd(list, cap);
        if (m && modLoad(folder, base, e->d_name, m)) {
            modRefresh(m);
            list->count++;
        }
    }
    if (d)
        closedir(d);
}

static int compareMods(const void *a, const void *b)
{
    const Mod *x = a, *y = b;
    return strcasecmp(x->name, y->name);
}

bool modsScan(const char *folder, ModList *out)
{
    memset(out, 0, sizeof(*out));
    int cap = 0;
    char dir[KM_PATH_MAX];
    if (modsLibraryDir(folder, dir, sizeof(dir)))
        scanDir(folder, dir, out, &cap);
    if (out->count)
        qsort(out->items, (size_t)out->count, sizeof(Mod), compareMods);
    return true;
}

void modsCount(const char *folder, int *total, int *on)
{
    *total = *on = 0;
    char lib[KM_PATH_MAX];
    modsLibraryDir(folder, lib, sizeof(lib));
    {
        DIR *d = opendir(lib);
        struct dirent *e;
        while (d && (e = readdir(d))) {
            if (e->d_name[0] == '.')
                continue;
            char base[KM_PATH_MAX], ini[KM_PATH_MAX];
            if (pathJoin(base, sizeof(base), lib, e->d_name) && pathJoin(ini, sizeof(ini), base, "mod.ini") &&
                fileExists(ini))
                (*total)++;
        }
        if (d)
            closedir(d);
    }
    char dir[KM_PATH_MAX], rel[KM_PATH_MAX];
    snprintf(rel, sizeof(rel), "kaihen/mods/.state/%s", folder);
    kmSdPath(dir, sizeof(dir), rel);
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        size_t n = strlen(e->d_name);
        if (n > 3 && !strcmp(e->d_name + n - 3, ".on"))
            (*on)++;
    }
    if (d)
        closedir(d);
    if (*on > *total)
        *on = *total;
}

void modListFree(ModList *list)
{
    free(list->items);
    memset(list, 0, sizeof(*list));
}

bool modsLibraryDir(const char *folder, char *out, size_t size)
{
    char rel[KM_PATH_MAX];
    snprintf(rel, sizeof(rel), "kaihen/mods/%s", folder);
    return kmSdPath(out, size, rel);
}

void modsUniqueSlug(const char *folder, const char *name, char *out, size_t size)
{
    char base[MOD_SLUG_MAX];
    strSlug(base, sizeof(base) - 4, name);
    for (int n = 1; n < 1000; n++) {
        if (n == 1)
            strCopy(out, size, base);
        else
            snprintf(out, size, "%s-%d", base, n);
        char lib[KM_PATH_MAX], path[KM_PATH_MAX];
        modsLibraryDir(folder, lib, sizeof(lib));
        pathJoin(path, sizeof(path), lib, out);
        if (!dirExists(path))
            return;
    }
}

// ---------------------------------------------------------------- conflicts

// ---------------------------------------------------------------- code patches that change the same bytes

typedef struct {
    uint32_t start, end;  // [start, end)
} Span;

#define SPANS_MAX 8192

// The byte ranges an IPS or IPS32 patch writes; -1 if the file isn't one.
static int patchSpans(const char *path, Span *out, int max)
{
    size_t n = 0;
    uint8_t *d = (uint8_t *)fileRead(path, 64 << 20, &n);
    if (!d)
        return -1;
    int count = -1;
    bool is32 = n >= 5 && !memcmp(d, "IPS32", 5);
    if (is32 || (n >= 5 && !memcmp(d, "PATCH", 5))) {
        size_t at = 5, off_len = is32 ? 4 : 3;
        count = 0;
        while (at + off_len <= n && count < max) {
            if (is32 ? !memcmp(d + at, "EEOF", 4) : !memcmp(d + at, "EOF", 3))
                break;
            uint32_t off = 0;
            for (size_t i = 0; i < off_len; i++)
                off = off << 8 | d[at + i];
            at += off_len;
            if (at + 2 > n) {
                count = -1;
                break;
            }
            uint32_t len = (uint32_t)d[at] << 8 | d[at + 1];
            at += 2;
            if (len == 0) {  // A run: its length, then the one byte repeated.
                if (at + 3 > n) {
                    count = -1;
                    break;
                }
                len = (uint32_t)d[at] << 8 | d[at + 1];
                at += 3;
            } else {
                if (at + len > n) {
                    count = -1;
                    break;
                }
                at += len;
            }
            out[count].start = off;
            out[count].end = off + len;
            count++;
        }
    }
    free(d);
    return count;
}

bool modsPatchesOverlap(const char *a, const char *b)
{
    Span *sa = malloc(sizeof(Span) * SPANS_MAX), *sb = malloc(sizeof(Span) * SPANS_MAX);
    int na = sa && sb ? patchSpans(a, sa, SPANS_MAX) : -1;
    int nb = na > 0 ? patchSpans(b, sb, SPANS_MAX) : -1;
    bool hit = false;
    for (int i = 0; i < na && !hit; i++)
        for (int k = 0; k < nb && !hit; k++)
            hit = sa[i].start < sb[k].end && sb[k].start < sa[i].end;
    free(sa);
    free(sb);
    return hit;
}

static bool patchForBuild(const char *name, const char *build_id);

// The kaiHEN patch area a target is in ("kaihen/exefs_patches/" or
// "kaihen/nro_patches/"): its length, 0 if it's in neither.
static size_t patchArea(const char *target)
{
    if (!strncmp(target, "kaihen/exefs_patches/", 21))
        return 21;
    if (!strncmp(target, "kaihen/nro_patches/", 19))
        return 19;
    return 0;
}

// True if two installed patch targets are for the same code: the same area
// and the same build ID ("<build id>.ips", in different mods' folders).
static bool sameCode(const char *a, const char *b)
{
    size_t area = patchArea(a);
    if (!area || area != patchArea(b) || strncmp(a, b, area) != 0 || !strcmp(a, b))
        return false;
    char id[80];
    strCopy(id, sizeof(id), pathName(a));
    char *dot = strchr(id, '.');
    if (dot)
        *dot = '\0';
    return patchForBuild(pathName(b), id);
}

// The name of one of a game's mods, from its mod.ini.
static void modNameOf(const char *folder, const char *slug, char *out, size_t size)
{
    static Mod other;
    char base[KM_PATH_MAX], dir[KM_PATH_MAX];
    modsLibraryDir(folder, dir, sizeof(dir));
    pathJoin(base, sizeof(base), dir, slug);
    bool named = modLoad(folder, base, slug, &other);
    strCopy(out, size, named ? other.name : slug);
}

static void noteConflict(ModConflicts *out, bool *seen, const Owners *owners, int owner, const char *target,
                         const char *folder, bool code)
{
    if (code)
        out->shared_code++;
    else
        out->shared_files++;
    if (!out->example[0] || (!code && out->shared_files == 1))
        strCopy(out->example, sizeof(out->example), target);
    if (seen[owner] || out->count >= MOD_CONFLICTS_MAX)
        return;
    seen[owner] = true;
    strCopy(out->slugs[out->count], MOD_SLUG_MAX, owners->slugs[owner]);
    if (owners->gone[owner])
        strCopy(out->names[out->count], sizeof(out->names[out->count]), "A mod turned off while the game ran (its files go when it closes)");
    else
        modNameOf(folder, owners->slugs[owner], out->names[out->count], sizeof(out->names[out->count]));
    out->count++;
}

void modFindConflicts(const Mod *m, ModConflicts *out)
{
    memset(out, 0, sizeof(*out));
    Entries files;
    if (!collect(m, false, &files))
        return;
    Owners *owners = ownersLoad(m->folder, m->slug);
    bool seen[MODS_MAX] = {false};
    for (int i = 0; owners && i < files.count; i++) {
        int owner = ownerOf(owners, files.e[i].target);
        if (owner >= 0)
            noteConflict(out, seen, owners, owner, files.e[i].target, m->folder, false);
    }
    // Code patches in other mods' folders, for the same build, that change
    // some of the same bytes: kaiHEN would apply both, and one would win.
    for (int i = 0; owners && i < files.count; i++) {
        const char *t = files.e[i].target;
        if (!patchArea(t) || ownerOf(owners, t) >= 0)
            continue;
        for (int k = 0; k < owners->count; k++) {
            const Owned *o = &owners->items[k];
            if (!sameCode(t, o->target))
                continue;
            char installed[KM_PATH_MAX];
            kmSdPath(installed, sizeof(installed), o->target);
            if (modsPatchesOverlap(files.e[i].src, installed))
                noteConflict(out, seen, owners, o->owner, o->target, m->folder, true);
        }
    }
    if (owners)
        ownersFree(owners);
    entriesFree(&files);
}

// ---------------------------------------------------------------- leftovers of a mod turned off while its game ran

// The names (without ".gone") of a mod's own leftover lists. Returns how many.
#define GONE_LISTS_MAX 32
static int ownGoneLists(const char *folder, const char *slug, char (*names)[MOD_SLUG_MAX + 16], int max)
{
    char dir[KM_PATH_MAX], rel[KM_PATH_MAX];
    snprintf(rel, sizeof(rel), "kaihen/mods/.state/%s", folder);
    kmSdPath(dir, sizeof(dir), rel);
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    int count = 0;
    struct dirent *e;
    while ((e = readdir(d)) && count < max) {
        size_t n = strlen(e->d_name);
        if (n <= 5 || n - 5 >= (size_t)(MOD_SLUG_MAX + 16) || strcmp(e->d_name + n - 5, ".gone") != 0)
            continue;
        char name[MOD_SLUG_MAX + 16];
        memcpy(name, e->d_name, n - 5);
        name[n - 5] = '\0';
        if (goneOf(name, slug))
            strCopy(names[count++], sizeof(names[0]), name);
    }
    closedir(d);
    return count;
}

// Adds the files of a mod's own leftover lists to into (they're still its files).
static void ownGoneLoad(const char *folder, const char *slug, Entries *into)
{
    char names[GONE_LISTS_MAX][MOD_SLUG_MAX + 16];
    int n = ownGoneLists(folder, slug, names, GONE_LISTS_MAX);
    for (int i = 0; i < n; i++) {
        char path[KM_PATH_MAX];
        Entries list;
        if (!statePath(folder, names[i], "gone", path, sizeof(path)) || !manifestLoad(path, &list))
            continue;
        for (int k = 0; k < list.count; k++)
            if (!entriesHasTarget(into, list.e[k].target))
                entriesAdd(into, NULL, list.e[k].target, list.e[k].size, list.e[k].backup);
        entriesFree(&list);
    }
}

// Leaves out of a mod's leftover lists the files it owns again (taken lists
// that end up empty are removed).
static void ownGoneDrop(const char *folder, const char *slug, const Entries *owned)
{
    char names[GONE_LISTS_MAX][MOD_SLUG_MAX + 16];
    int n = ownGoneLists(folder, slug, names, GONE_LISTS_MAX);
    for (int i = 0; i < n; i++) {
        char path[KM_PATH_MAX];
        Entries list, keep = {0};
        if (!statePath(folder, names[i], "gone", path, sizeof(path)) || !manifestLoad(path, &list))
            continue;
        for (int k = 0; k < list.count; k++)
            if (!entriesHasTarget(owned, list.e[k].target))
                entriesAdd(&keep, NULL, list.e[k].target, list.e[k].size, list.e[k].backup);
        if (keep.count)
            manifestSave(path, &keep);
        else
            remove(path);
        entriesFree(&keep);
        entriesFree(&list);
    }
}

// How many of a mod's files wait to be removed (its game had them open).
static int ownGoneCount(const char *folder, const char *slug)
{
    Entries list = {0};
    ownGoneLoad(folder, slug, &list);
    int n = list.count;
    entriesFree(&list);
    return n;
}

// ---------------------------------------------------------------- on and off

typedef struct {
    const ModOps *ops;
    long long done, total;
    const char *file;
} Progress;

static bool onCopy(long long done, void *user)
{
    Progress *p = user;
    if (!p->ops || !p->ops->progress)
        return true;
    return p->ops->progress(p->file, p->done + done, p->total, p->ops->user);
}

static bool backupPath(const char *target_rel, const char *area, char *out, size_t size)
{
    char rel[KM_PATH_MAX];
    if (snprintf(rel, sizeof(rel), "kaihen/mods/%s/%s", area, target_rel) >= (int)sizeof(rel))
        return false;
    return kmSdPath(out, size, rel);
}

static void pruneTarget(const char *target_rel)
{
    char dir[KM_PATH_MAX], stop[KM_PATH_MAX];
    kmSdPath(dir, sizeof(dir), target_rel);
    char *slash = strrchr(dir, '/');
    if (!slash)
        return;
    *slash = '\0';
    // Stop at kaiHEN's own top folders: kaihen/contents, kaihen/exefs_patches...
    const char *second = strchr(target_rel + 7, '/');
    if (!second)
        return;
    char top[KM_PATH_MAX];
    snprintf(top, sizeof(top), "%.*s", (int)(second - target_rel), target_rel);
    kmSdPath(stop, sizeof(stop), top);
    pruneEmptyDirs(dir, stop);
}

static bool entriesHas(const Entries *list, const char *target)
{
    for (int i = 0; list && i < list->count; i++)
        if (!strcmp(list->e[i].target, target))
            return true;
    return false;
}

// Takes files away again (after a failure, or to turn a mod off): each one that
// still has the size we put there is deleted, and a backed-up file goes back,
// unless keep_away lists it (an undo file takes its place). Returns how many
// had been changed since (left in place).
// How installed files are removed (the tests put a stand-in here).
static int (*g_remove)(const char *path) = remove;

void modsTestSetRemove(int (*fn)(const char *path))
{
    g_remove = fn ? fn : remove;
}

// Removes the installed files of a list, putting back what was there before.
// changed counts files changed since (left in place). Files the SD card
// refuses to delete (a game that's running keeps its files open) are counted
// in *failed and kept in *kept (when given), so they can be tried again.
static int removeInstalledFrom(const Entries *list, const char *area, const Entries *keep_away, int *failed,
                               Entries *kept)
{
    int changed = 0;
    if (failed)
        *failed = 0;
    for (int i = 0; i < list->count; i++) {
        char target[KM_PATH_MAX];
        kmSdPath(target, sizeof(target), list->e[i].target);
        long long size = fileSize(target);
        bool removed = size < 0;
        if (size >= 0) {
            if (size == list->e[i].size) {
                removed = g_remove(target) == 0;
                if (!removed) {
                    logLine("mods: couldn't remove %s: %s", list->e[i].target, strerror(errno));
                    if (failed)
                        (*failed)++;
                    if (kept)
                        entriesAdd(kept, NULL, list->e[i].target, list->e[i].size, list->e[i].backup);
                    continue;
                }
            } else {
                changed++;
            }
        }
        if (list->e[i].backup && removed && entriesHas(keep_away, list->e[i].target))
            logLine("mods: the earlier %s stays in the backup folder (an undo file replaces it)", list->e[i].target);
        else if (list->e[i].backup && removed) {
            char backup[KM_PATH_MAX];
            if (backupPath(list->e[i].target, area, backup, sizeof(backup)) && fileExists(backup)) {
                if (!fileMove(backup, target))
                    logLine("mods: couldn't put back %s", list->e[i].target);
                else {
                    char backup_dir[KM_PATH_MAX], stop[KM_PATH_MAX], rel[KM_PATH_MAX];
                    strCopy(backup_dir, sizeof(backup_dir), backup);
                    *strrchr(backup_dir, '/') = '\0';
                    snprintf(rel, sizeof(rel), "kaihen/mods/%s", area);
                    kmSdPath(stop, sizeof(stop), rel);
                    pruneEmptyDirs(backup_dir, stop);
                }
            }
        }
        if (removed)
            pruneTarget(list->e[i].target);
    }
    return changed;
}

static int removeInstalled(const Entries *list, const char *area)
{
    return removeInstalledFrom(list, area, NULL, NULL, NULL);
}

static bool queueRemovals(const char *folder, const char *slug, const Entries *kept);

// The message for files the SD card wouldn't let go of.
static void refusedText(int failed, char *msg, size_t msg_size)
{
    snprintf(msg, msg_size,
             "%d of its file%s couldn't be removed from kaiHEN's folder: the SD card refused. That happens while "
             "the game is running (KaiMods was opened from it by holding R). Close the game, open KaiMods from "
             "another game, and try again.",
             failed, failed == 1 ? "" : "s");
}

// ---------------------------------------------------------------- turn-on journal

// A turn-on logs each step in the mod's ".journal" before it takes it: "B" for
// an old file moved to the backup folder, "C" for a copy about to be written.
// The log goes once the list of installed files is saved. If the console turns
// off partway, the next start (or the next turn-on) undoes what the log lists.
static bool journalNote(const char *path, char kind, const char *target)
{
    if (!path)
        return true;
    if (!mkdirsFor(path))
        return false;
    FILE *f = fopen(path, "ab");
    if (!f)
        return false;
    bool wrote = fprintf(f, "%c\t%s\n", kind, target) > 0;
    return fclose(f) == 0 && wrote;
}

// Undoes an unfinished turn-on, in reverse: a copy goes unless the saved list
// of installed files names it (the turn-on had got that far), and a moved-aside
// file comes back if its place is empty.
static void journalRollBack(const char *folder, const char *slug)
{
    char journal[KM_PATH_MAX], on_path[KM_PATH_MAX];
    if (!statePath(folder, slug, "journal", journal, sizeof(journal)) || !fileExists(journal))
        return;
    Entries steps, committed;
    memset(&steps, 0, sizeof(steps));
    char *text = fileRead(journal, MANIFEST_MAX, NULL);
    for (char *line = text ? strtok(text, "\n") : NULL; line; line = strtok(NULL, "\n")) {
        if ((line[0] == 'B' || line[0] == 'C') && line[1] == '\t' && pathIsSafeRelative(line + 2) &&
            !strncmp(line + 2, "kaihen/", 7))
            entriesAdd(&steps, NULL, line + 2, 0, line[0] == 'B');
    }
    free(text);
    statePath(folder, slug, "on", on_path, sizeof(on_path));
    manifestLoad(on_path, &committed);  // Empty if the turn-on never saved its list.
    for (int i = steps.count - 1; i >= 0; i--) {
        Entry *s = &steps.e[i];
        char target[KM_PATH_MAX], backup[KM_PATH_MAX];
        if (!kmSdPath(target, sizeof(target), s->target))
            continue;
        if (s->backup) {
            if (backupPath(s->target, ".backup", backup, sizeof(backup)) && fileExists(backup) && !fileExists(target))
                fileMove(backup, target);
        } else if (!entriesHas(&committed, s->target) && fileExists(target)) {
            remove(target);
            pruneTarget(s->target);
        }
    }
    logLine("mods: undid a turn-on that stopped partway: %s/%s (%d steps)", folder, slug, steps.count);
    remove(journal);
    entriesFree(&steps);
    entriesFree(&committed);
}

// Undoes every unfinished turn-on. Run once at start. Returns how many.
int modsRecoverTurnOns(void)
{
    char dir[KM_PATH_MAX];
    kmSdPath(dir, sizeof(dir), "kaihen/mods/.state");
    DIR *top = opendir(dir);
    if (!top)
        return 0;
    int found = 0;
    for (struct dirent *f; (f = readdir(top));) {
        if (f->d_name[0] == '.')
            continue;
        char sub[KM_PATH_MAX];
        pathJoin(sub, sizeof(sub), dir, f->d_name);
        DIR *d = opendir(sub);
        if (!d)
            continue;
        for (struct dirent *e; (e = readdir(d));) {
            size_t n = strlen(e->d_name);
            if (n <= 8 || strcmp(e->d_name + n - 8, ".journal") != 0 || n - 8 >= MOD_SLUG_MAX)
                continue;
            char slug[MOD_SLUG_MAX];
            memcpy(slug, e->d_name, n - 8);
            slug[n - 8] = '\0';
            journalRollBack(f->d_name, slug);
            found++;
        }
        closedir(d);
    }
    closedir(top);
    return found;
}

// Copies files to their targets. A file already there that no mod owns and
// that differs is moved to the backup area first. Rolls everything back on
// failure. journal (may be NULL) logs each step (see journalNote).
static bool installFiles(Entries *files, const Entries *previous, const char *area, const char *journal,
                         const Owners *owners, const ModOps *ops, char *msg, size_t msg_size)
{
    Progress p = {ops, 0, 0, NULL};
    for (int i = 0; i < files->count; i++)
        p.total += files->e[i].size;
    Entries done = {0};
    bool ok = true;
    for (int i = 0; i < files->count && ok; i++) {
        Entry *f = &files->e[i];
        char target[KM_PATH_MAX];
        if (!kmSdPath(target, sizeof(target), f->target)) {
            snprintf(msg, msg_size, "A file's path is too long: %s", f->target);
            ok = false;
            break;
        }
        f->backup = false;
        for (int k = 0; previous && k < previous->count; k++)
            if (!strcmp(previous->e[k].target, f->target))
                f->backup = previous->e[k].backup;  // Repairing: keep what was backed up then.
        if (fileExists(target) && !f->backup) {
            bool ours = false;
            for (int k = 0; previous && k < previous->count; k++)
                ours |= !strcmp(previous->e[k].target, f->target);
            int owner = !ours && owners ? ownerOf(owners, f->target) : -1;
            if (owner >= 0) {
                if (owners->gone[owner])
                    snprintf(msg, msg_size,
                             "%s belongs to a mod that was turned off or deleted while this game ran, and the game still "
                             "uses it. Close the game, open KaiMods from another game (it finishes removing it), "
                             "then try again.",
                             pathName(f->target));
                else
                    snprintf(msg, msg_size, "Another mod that's on replaces %s", pathName(f->target));
                ok = false;
                break;
            }
            if (!ours && !filesEqual(f->src, target)) {
                char backup[KM_PATH_MAX];
                if (!backupPath(f->target, area, backup, sizeof(backup)) || !journalNote(journal, 'B', f->target) ||
                    !fileMove(target, backup)) {
                    snprintf(msg, msg_size, "Couldn't set aside the file already there: %s", pathName(f->target));
                    ok = false;
                    break;
                }
                f->backup = true;
                logLine("mods: kept the old %s in the backup folder", f->target);
            }
        }
        p.file = pathName(f->target);
        // Already there with the same bytes (a repair, or turned back on while
        // its game still has the file open): nothing to copy.
        if (entriesHasTarget(previous, f->target) && fileSize(target) == f->size && filesEqual(f->src, target)) {
            p.done += f->size;
            continue;
        }
        char error[200];
        if (!journalNote(journal, 'C', f->target)) {
            snprintf(msg, msg_size, "Couldn't write the turn-on log on the SD card");
            if (f->backup) {
                char backup[KM_PATH_MAX];
                if (backupPath(f->target, area, backup, sizeof(backup)))
                    fileMove(backup, target);
            }
            ok = false;
            break;
        }
        if (!fileCopyChecked(f->src, target, onCopy, &p, error, sizeof(error))) {
            snprintf(msg, msg_size, "Copying failed: %s", error);
            if (f->backup) {
                char backup[KM_PATH_MAX];
                if (backupPath(f->target, area, backup, sizeof(backup)))
                    fileMove(backup, target);
            }
            ok = false;
            break;
        }
        p.done += f->size;
        entriesAdd(&done, NULL, f->target, f->size, f->backup);
    }
    if (!ok)
        removeInstalled(&done, area);
    entriesFree(&done);
    return ok;
}

bool modEnable(Mod *m, const ModOps *ops, char *msg, size_t msg_size)
{
    msg[0] = '\0';
    journalRollBack(m->folder, m->slug);  // A turn-on that the console stopped partway through.
    char journal[KM_PATH_MAX];
    statePath(m->folder, m->slug, "journal", journal, sizeof(journal));
    char on_path[KM_PATH_MAX], undo_path[KM_PATH_MAX];
    statePath(m->folder, m->slug, "on", on_path, sizeof(on_path));
    statePath(m->folder, m->slug, "undo", undo_path, sizeof(undo_path));
    if (fileExists(undo_path)) {
        // Back on before Finish: the undo files go first.
        Entries undo;
        if (manifestLoad(undo_path, &undo)) {
            removeInstalled(&undo, ".backup-undo");
            entriesFree(&undo);
        }
        remove(undo_path);
    }
    Entries files, previous;
    if (!collect(m, false, &files)) {
        snprintf(msg, msg_size, "Out of memory");
        return false;
    }
    bool had_previous = manifestLoad(on_path, &previous);
    if (!had_previous)
        memset(&previous, 0, sizeof(previous));
    // Files it left behind when it was turned off while its game ran are still its own.
    ownGoneLoad(m->folder, m->slug, &previous);
    had_previous = previous.count > 0;
    Owners *owners = ownersLoad(m->folder, m->slug);
    bool ok = installFiles(&files, had_previous ? &previous : NULL, ".backup", journal, owners, ops, msg, msg_size);
    if (ok && !manifestSave(on_path, &files)) {
        removeInstalled(&files, ".backup");
        snprintf(msg, msg_size, "Couldn't save the list of installed files on the SD card");
        ok = false;
    }
    if (ok) {
        ownGoneDrop(m->folder, m->slug, &files);
        char off_path[KM_PATH_MAX];
        statePath(m->folder, m->slug, "off", off_path, sizeof(off_path));
        remove(off_path);
        logLine("mods: on: %s/%s (%d files)", m->folder, m->slug, files.count);
    } else {
        logLine("mods: turning on %s/%s failed: %s", m->folder, m->slug, msg);
    }
    remove(journal);  // Done, or rolled back by installFiles.
    if (owners)
        ownersFree(owners);
    entriesFree(&previous);
    entriesFree(&files);
    modRefresh(m);
    return ok;
}

bool modDisable(Mod *m, const ModOps *ops, char *msg, size_t msg_size)
{
    msg[0] = '\0';
    char on_path[KM_PATH_MAX];
    statePath(m->folder, m->slug, "on", on_path, sizeof(on_path));
    Entries list, undo = {0};
    if (m->has_undo && !collect(m, true, &undo)) {
        snprintf(msg, msg_size, "Out of memory");
        return false;
    }
    int changed = 0, failed = 0;
    if (manifestLoad(on_path, &list)) {
        Entries kept = {0};
        changed = removeInstalledFrom(&list, ".backup", &undo, &failed, &kept);
        entriesFree(&list);
        // The game that's running (KaiMods opened from it, holding R) keeps its
        // mod files open, and the SD card won't delete them. The mod is off
        // anyway: those files wait in a list and go as soon as they can (when
        // KaiMods opens again after the game is closed). kaiHEN only reads mods
        // when a game starts, so nothing changes for the running game either way.
        // A mod with undo files can't do that (they'd go over the same files).
        if (failed && (m->has_undo || !queueRemovals(m->folder, m->slug, &kept))) {
            // Still on (in part): the files that are left stay on its list, to try again.
            manifestSave(on_path, &kept);
            entriesFree(&kept);
            entriesFree(&undo);
            refusedText(failed, msg, msg_size);
            logLine("mods: turning off %s/%s: %d files refused", m->folder, m->slug, failed);
            modRefresh(m);
            return false;
        }
        entriesFree(&kept);
        remove(on_path);
        if (failed)
            logLine("mods: off: %s/%s: %d files in use, removed later", m->folder, m->slug, failed);
    }
    // Turned off by the user: never taken back as "already in place" by itself.
    char off_path[KM_PATH_MAX];
    statePath(m->folder, m->slug, "off", off_path, sizeof(off_path));
    fileWrite(off_path, "off\n", 4);
    bool ok = true;
    if (m->has_undo) {
        Owners *owners = ownersLoad(m->folder, m->slug);
        char undo_path[KM_PATH_MAX];
        statePath(m->folder, m->slug, "undo", undo_path, sizeof(undo_path));
        ok = installFiles(&undo, NULL, ".backup-undo", NULL, owners, ops, msg, msg_size) &&
             manifestSave(undo_path, &undo);
        if (!ok && !msg[0])
            snprintf(msg, msg_size, "Couldn't save the list of installed files on the SD card");
        if (owners)
            ownersFree(owners);
        entriesFree(&undo);
    }
    if (ok && failed)
        snprintf(msg, msg_size,
                 "It's off. This game is running (KaiMods was opened from it), and it keeps %d of the mod's file%s "
                 "open, so KaiMods removes %s later: close the game and open KaiMods from another game once. "
                 "Until then the game would still load %s.",
                 failed, failed == 1 ? "" : "s", failed == 1 ? "that one" : "them", failed == 1 ? "it" : "them");
    else if (ok && changed)
        snprintf(msg, msg_size, "%d file%s changed since the mod was turned on and %s left in place", changed,
                 changed == 1 ? " was" : "s were", changed == 1 ? "was" : "were");
    logLine("mods: off: %s/%s%s (%d changed files kept)", m->folder, m->slug, m->has_undo ? " (undo installed)" : "",
            changed);
    modRefresh(m);
    return ok;
}

bool modFinishUndo(Mod *m, char *msg, size_t msg_size)
{
    msg[0] = '\0';
    char undo_path[KM_PATH_MAX], restored[KM_PATH_MAX];
    statePath(m->folder, m->slug, "undo", undo_path, sizeof(undo_path));
    statePath(m->folder, m->slug, "restored", restored, sizeof(restored));
    Entries undo;
    if (manifestLoad(undo_path, &undo)) {
        Entries kept = {0};
        int failed = 0;
        int changed = removeInstalledFrom(&undo, ".backup-undo", NULL, &failed, &kept);
        entriesFree(&undo);
        if (failed) {
            manifestSave(undo_path, &kept);
            entriesFree(&kept);
            refusedText(failed, msg, msg_size);
            modRefresh(m);
            return false;
        }
        if (changed)
            snprintf(msg, msg_size, "%d file%s changed since and %s left in place", changed,
                     changed == 1 ? " was" : "s were", changed == 1 ? "was" : "were");
    }
    remove(undo_path);
    time_t now = time(NULL);
    char stamp[64];
    snprintf(stamp, sizeof(stamp), "%lld\n", (long long)now);
    fileWrite(restored, stamp, strlen(stamp));
    logLine("mods: finished the undo of %s/%s", m->folder, m->slug);
    modRefresh(m);
    return true;
}

// Keeps the files the SD card wouldn't let go of in a <slug>~<n>.gone list, for
// modsRetryRemovals. The name never matches a mod, so a mod installed again
// under the same name doesn't take that list for its own.
static bool queueRemovals(const char *folder, const char *slug, const Entries *kept)
{
    for (int n = 1; n < 1000; n++) {
        char name[MOD_SLUG_MAX + 8], path[KM_PATH_MAX];
        snprintf(name, sizeof(name), "%s~%d", slug, n);
        if (!statePath(folder, name, "gone", path, sizeof(path)))
            return false;
        if (!fileExists(path))
            return manifestSave(path, kept);
    }
    return false;
}

bool modDelete(Mod *m, int *left, char *msg, size_t msg_size)
{
    int dummy;
    if (!left)
        left = &dummy;
    *left = 0;
    msg[0] = '\0';
    if (m->state == MOD_UNDO_PENDING) {
        snprintf(msg, msg_size,
                 "This mod is putting your game back. Start the game once, then choose Finish on it, and delete it "
                 "after that.");
        return false;
    }
    char lib[KM_PATH_MAX];
    modsLibraryDir(m->folder, lib, sizeof(lib));
    size_t n = strlen(lib);
    if (strncmp(m->base, lib, n) != 0 || m->base[n] != '/') {
        snprintf(msg, msg_size, "This mod isn't in the library");
        return false;
    }
    // On: its files leave kaiHEN's folder first (no undo files: it's going away).
    // Files a running game keeps open wait in a list and go the next time
    // KaiMods starts, so the mod itself is always deleted.
    char on_path[KM_PATH_MAX];
    statePath(m->folder, m->slug, "on", on_path, sizeof(on_path));
    Entries list;
    if (manifestLoad(on_path, &list)) {
        Entries kept = {0};
        int failed = 0;
        removeInstalledFrom(&list, ".backup", NULL, &failed, &kept);
        entriesFree(&list);
        if (failed && !queueRemovals(m->folder, m->slug, &kept)) {
            manifestSave(on_path, &kept);
            entriesFree(&kept);
            refusedText(failed, msg, msg_size);
            modRefresh(m);
            return false;
        }
        entriesFree(&kept);
        remove(on_path);
        *left = failed;
        if (failed)
            logLine("mods: %s/%s: %d files in use, removed later", m->folder, m->slug, failed);
    }
    bool ok = removeTree(m->base);
    char path[KM_PATH_MAX];
    statePath(m->folder, m->slug, "restored", path, sizeof(path));
    remove(path);
    statePath(m->folder, m->slug, "off", path, sizeof(path));
    remove(path);
    if (!ok)
        snprintf(msg, msg_size, "Couldn't delete every file of %s", m->name);
    else if (*left)
        snprintf(msg, msg_size,
                 "Deleted %s. The running game is still using %d of its file%s: KaiMods removes %s the next time it "
                 "starts. Until then the game still loads %s.",
                 m->name, *left, *left == 1 ? "" : "s", *left == 1 ? "it" : "them", *left == 1 ? "it" : "them");
    else
        snprintf(msg, msg_size, "Deleted %s", m->name);
    logLine("mods: deleted %s/%s: %s", m->folder, m->slug, ok ? "ok" : "incomplete");
    m->state = MOD_OFF;
    return ok;
}

// One game's leftover lists (folder: its name in .state).
static int retryFolder(const char *folder, int *removed)
{
    char dir[KM_PATH_MAX], rel[KM_PATH_MAX];
    snprintf(rel, sizeof(rel), "kaihen/mods/.state/%s", folder);
    kmSdPath(dir, sizeof(dir), rel);
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    // Names first (removing while reading a folder skips entries on the console).
    char names[64][MOD_SLUG_MAX + 16];
    int count = 0;
    struct dirent *e;
    while ((e = readdir(d)) && count < 64) {
        size_t n = strlen(e->d_name);
        if (n > 5 && n < sizeof(names[0]) && !strcmp(e->d_name + n - 5, ".gone"))
            strCopy(names[count++], sizeof(names[0]), e->d_name);
    }
    closedir(d);
    int waiting = 0;
    for (int i = 0; i < count; i++) {
        char path[KM_PATH_MAX];
        pathJoin(path, sizeof(path), dir, names[i]);
        Entries list;
        if (!manifestLoad(path, &list)) {
            remove(path);
            continue;
        }
        // A file a mod that's on owns now is that mod's: it stays.
        Owners *owners = ownersLoad(folder, NULL);
        Entries mine = {0};
        for (int k = 0; k < list.count; k++) {
            int owner = owners ? ownerOf(owners, list.e[k].target) : -1;
            if (owner < 0 || owners->gone[owner])
                entriesAdd(&mine, NULL, list.e[k].target, list.e[k].size, list.e[k].backup);
        }
        if (owners)
            ownersFree(owners);
        entriesFree(&list);
        Entries kept = {0};
        int failed = 0;
        removeInstalledFrom(&mine, ".backup", NULL, &failed, &kept);
        *removed += mine.count - failed;
        if (failed)
            manifestSave(path, &kept);
        else
            remove(path);
        waiting += failed;
        entriesFree(&kept);
        entriesFree(&mine);
    }
    return waiting;
}

// A game's on and undo records whose mod folder is gone (a folder deleted
// by hand, for example). Their files stay
// where they are, now owned by no mod: the game's page offers to take them
// over as "added by hand". Returns how many were let go.
static int releaseFolder(const char *folder)
{
    char dir[KM_PATH_MAX], rel[KM_PATH_MAX], lib[KM_PATH_MAX];
    snprintf(rel, sizeof(rel), "kaihen/mods/.state/%s", folder);
    kmSdPath(dir, sizeof(dir), rel);
    modsLibraryDir(folder, lib, sizeof(lib));
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    char names[64][MOD_SLUG_MAX + 8];
    int count = 0;
    struct dirent *e;
    while ((e = readdir(d)) && count < 64) {
        size_t n = strlen(e->d_name);
        bool on = n > 3 && !strcmp(e->d_name + n - 3, ".on");
        bool undo = n > 5 && !strcmp(e->d_name + n - 5, ".undo");
        if ((on || undo) && n < sizeof(names[0]))
            strCopy(names[count++], sizeof(names[0]), e->d_name);
    }
    closedir(d);
    int released = 0;
    for (int i = 0; i < count; i++) {
        char slug[MOD_SLUG_MAX + 8], base[KM_PATH_MAX], path[KM_PATH_MAX];
        strCopy(slug, sizeof(slug), names[i]);
        *strrchr(slug, '.') = '\0';
        pathJoin(base, sizeof(base), lib, slug);
        if (dirExists(base))
            continue;
        pathJoin(path, sizeof(path), dir, names[i]);
        if (remove(path) == 0) {
            released++;
            logLine("mods: %s/%s has no folder any more: its files are left as added by hand", folder, slug);
        }
    }
    return released;
}

int modsReleaseOrphans(const char *folder)
{
    if (folder)
        return releaseFolder(folder);
    char dir[KM_PATH_MAX];
    kmSdPath(dir, sizeof(dir), "kaihen/mods/.state");
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    char folders[64][32];
    int count = 0;
    struct dirent *e;
    while ((e = readdir(d)) && count < 64)
        if (strlen(e->d_name) == 16)
            strCopy(folders[count++], sizeof(folders[0]), e->d_name);
    closedir(d);
    int released = 0;
    for (int i = 0; i < count; i++)
        released += releaseFolder(folders[i]);
    return released;
}

int modsRetryRemovals(const char *folder, int *removed)
{
    int dummy = 0;
    if (!removed)
        removed = &dummy;
    *removed = 0;
    if (folder)
        return retryFolder(folder, removed);
    char dir[KM_PATH_MAX];
    kmSdPath(dir, sizeof(dir), "kaihen/mods/.state");
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    char folders[64][32];
    int count = 0;
    struct dirent *e;
    while ((e = readdir(d)) && count < 64)
        if (strlen(e->d_name) == 16)
            strCopy(folders[count++], sizeof(folders[0]), e->d_name);
    closedir(d);
    int waiting = 0;
    for (int i = 0; i < count; i++)
        waiting += retryFolder(folders[i], removed);
    if (*removed || waiting)
        logLine("mods: deleted mods' leftover files: %d removed, %d still in use", *removed, waiting);
    return waiting;
}

// ---------------------------------------------------------------- files copied by hand

typedef struct {
    const Owners *owners;
    const char *prefix;  // "kaihen/contents/<folder>/"
    Unmanaged *out;
    Entries *list;       // When adopting: every such file.
} UnmanagedCtx;

static bool unmanagedOne(const char *full, const char *rel, long long size, void *user)
{
    (void)full;
    UnmanagedCtx *c = user;
    char target[KM_PATH_MAX];
    snprintf(target, sizeof(target), "%s%s", c->prefix, rel);
    if (strncmp(rel, "romfs/", 6) && strncmp(rel, "exefs/", 6) && strcmp(rel, "romfs.bin") &&
        strcmp(rel, "exefs.nsp"))
        return true;
    if (c->owners && ownerOf(c->owners, target) >= 0)
        return true;
    if (!c->out->files)
        strCopy(c->out->example, sizeof(c->out->example), target);
    c->out->files++;
    c->out->bytes += size;
    if (c->list)
        entriesAdd(c->list, full, rel, size, false);
    return true;
}

static void findUnmanaged(const char *folder, Unmanaged *out, Entries *list)
{
    memset(out, 0, sizeof(*out));
    char prefix[KM_PATH_MAX], root[KM_PATH_MAX];
    snprintf(prefix, sizeof(prefix), "kaihen/contents/%s/", folder);
    kmSdPath(root, sizeof(root), prefix);
    if (!dirExists(root))
        return;
    Owners *owners = ownersLoad(folder, NULL);
    UnmanagedCtx c = {owners, prefix, out, list};
    walkFiles(root, unmanagedOne, &c);
    if (owners)
        ownersFree(owners);
}

void modsFindUnmanaged(const char *folder, Unmanaged *out)
{
    findUnmanaged(folder, out, NULL);
}

bool modsAdoptUnmanaged(const char *folder, char *msg, size_t msg_size)
{
    Unmanaged found;
    Entries list = {0};
    findUnmanaged(folder, &found, &list);
    if (!list.count) {
        snprintf(msg, msg_size, "There are no files to take over");
        entriesFree(&list);
        return false;
    }
    char slug[MOD_SLUG_MAX], lib[KM_PATH_MAX], base[KM_PATH_MAX];
    modsUniqueSlug(folder, "files-added-by-hand", slug, sizeof(slug));
    modsLibraryDir(folder, lib, sizeof(lib));
    pathJoin(base, sizeof(base), lib, slug);
    // Copies them into the library (they stay where they are, now owned by the new mod).
    bool ok = true;
    for (int i = 0; i < list.count && ok; i++) {
        char to[KM_PATH_MAX], error[200];
        pathJoin(to, sizeof(to), base, list.e[i].target);
        ok = fileCopyChecked(list.e[i].src, to, NULL, NULL, error, sizeof(error));
        if (!ok)
            snprintf(msg, msg_size, "Copying failed: %s", error);
    }
    static Ini ini;
    memset(&ini, 0, sizeof(ini));
    iniSet(&ini, "name", "Files added by hand");
    iniSet(&ini, "summary", "Files that were in this game's kaiHEN folder before KaiMods managed it.");
    iniSet(&ini, "source", "kaihen folder");
    char path[KM_PATH_MAX];
    pathJoin(path, sizeof(path), base, "mod.ini");
    ok = ok && iniSave(&ini, path);
    if (ok) {
        Entries manifest = {0};
        for (int i = 0; i < list.count; i++) {
            char target[KM_PATH_MAX];
            snprintf(target, sizeof(target), "kaihen/contents/%s/%s", folder, list.e[i].target);
            entriesAdd(&manifest, NULL, target, list.e[i].size, false);
        }
        statePath(folder, slug, "on", path, sizeof(path));
        ok = manifestSave(path, &manifest);
        entriesFree(&manifest);
    }
    if (!ok)
        removeTree(base);
    else
        snprintf(msg, msg_size, "%d file%s now in the mod \"Files added by hand\"", list.count,
                 list.count == 1 ? " is" : "s are");
    entriesFree(&list);
    return ok;
}

// ---------------------------------------------------------------- code patches copied by hand

// True if a patch file's name ("<build id>.ips") is for this build ID: the
// same hex with trailing zero bytes left out, or one a prefix of the other
// (at least 16 digits).
static bool patchForBuild(const char *name, const char *build_id)
{
    char a[80], b[80];
    size_t na = 0, nb = 0;
    while (name[na] && name[na] != '.' && na + 1 < sizeof(a)) {
        a[na] = (char)toupper((unsigned char)name[na]);
        na++;
    }
    a[na] = '\0';
    if (!strEndsWithCase(name, ".ips") && !strEndsWithCase(name, ".ips32"))
        return false;
    for (; build_id[nb] && nb + 1 < sizeof(b); nb++)
        b[nb] = (char)toupper((unsigned char)build_id[nb]);
    b[nb] = '\0';
    while (na >= 2 && a[na - 1] == '0' && a[na - 2] == '0')
        a[na -= 2] = '\0';
    while (nb >= 2 && b[nb - 1] == '0' && b[nb - 2] == '0')
        b[nb -= 2] = '\0';
    size_t common = na < nb ? na : nb;
    for (size_t i = 0; i < na; i++)
        if (!isxdigit((unsigned char)a[i]))
            return false;
    return common >= 16 && !strncmp(a, b, common);
}

void modsFindUnmanagedPatches(const char *folder, const char *build_id, UnmanagedPatches *out)
{
    memset(out, 0, sizeof(*out));
    if (!build_id || strlen(build_id) < 16)
        return;
    char root[KM_PATH_MAX];
    kmSdPath(root, sizeof(root), "kaihen/exefs_patches");
    DIR *d = opendir(root);
    if (!d)
        return;
    Owners *owners = ownersLoad(folder, NULL);
    struct dirent *e;
    while ((e = readdir(d)) && out->count < UNMANAGED_PATCHES_MAX) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= MOD_SLUG_MAX)
            continue;
        char dir[KM_PATH_MAX];
        pathJoin(dir, sizeof(dir), root, e->d_name);
        DIR *inner = opendir(dir);
        bool found = false;
        struct dirent *f;
        while (inner && !found && (f = readdir(inner))) {
            if (!patchForBuild(f->d_name, build_id))
                continue;
            char target[KM_PATH_MAX];
            snprintf(target, sizeof(target), "kaihen/exefs_patches/%s/%s", e->d_name, f->d_name);
            found = !owners || ownerOf(owners, target) < 0;
        }
        if (inner)
            closedir(inner);
        if (found)
            strCopy(out->names[out->count++], MOD_SLUG_MAX, e->d_name);
    }
    closedir(d);
    if (owners)
        ownersFree(owners);
}

// True if a patch file installed at target changes some of the same bytes as
// one of the mods that are on. who gets that mod's name.
static bool codeTaken(const char *folder, const char *target, char *who, size_t who_size)
{
    Owners *owners = ownersLoad(folder, NULL);
    bool taken = false;
    char mine[KM_PATH_MAX];
    kmSdPath(mine, sizeof(mine), target);
    for (int k = 0; owners && k < owners->count && !taken; k++) {
        const Owned *o = &owners->items[k];
        if (!sameCode(target, o->target))
            continue;
        char theirs[KM_PATH_MAX];
        kmSdPath(theirs, sizeof(theirs), o->target);
        taken = modsPatchesOverlap(mine, theirs);
        if (taken)
            modNameOf(folder, owners->slugs[o->owner], who, who_size);
    }
    if (owners)
        ownersFree(owners);
    return taken;
}

bool modsAdoptUnmanagedPatches(const char *folder, const char *build_id, int *kept_off, char *msg,
                               size_t msg_size)
{
    if (kept_off)
        *kept_off = 0;
    UnmanagedPatches found;
    modsFindUnmanagedPatches(folder, build_id, &found);
    if (!found.count) {
        snprintf(msg, msg_size, "There are no code patches to take over");
        return false;
    }
    int adopted = 0, off = 0;
    char off_names[300] = "", off_who[128] = "";
    for (int i = 0; i < found.count; i++) {
        const char *name = found.names[i];
        char slug[MOD_SLUG_MAX], lib[KM_PATH_MAX], base[KM_PATH_MAX], src_dir[KM_PATH_MAX], rel[KM_PATH_MAX];
        modsUniqueSlug(folder, name, slug, sizeof(slug));
        modsLibraryDir(folder, lib, sizeof(lib));
        pathJoin(base, sizeof(base), lib, slug);
        snprintf(rel, sizeof(rel), "kaihen/exefs_patches/%s", name);
        kmSdPath(src_dir, sizeof(src_dir), rel);
        Entries manifest = {0};
        bool ok = true;
        DIR *d = opendir(src_dir);
        struct dirent *f;
        while (ok && d && (f = readdir(d))) {
            if (!patchForBuild(f->d_name, build_id))
                continue;  // Patches for other games stay where they are.
            char from[KM_PATH_MAX], to[KM_PATH_MAX], target[KM_PATH_MAX], error[200];
            pathJoin(from, sizeof(from), src_dir, f->d_name);
            snprintf(to, sizeof(to), "%s/exefs_patches/%s", base, f->d_name);
            ok = fileCopyChecked(from, to, NULL, NULL, error, sizeof(error));
            snprintf(target, sizeof(target), "kaihen/exefs_patches/%s/%s", name, f->d_name);
            if (ok)
                entriesAdd(&manifest, NULL, target, fileSize(from), false);
            else
                snprintf(msg, msg_size, "Copying failed: %s", error);
        }
        if (d)
            closedir(d);
        static Ini ini;
        memset(&ini, 0, sizeof(ini));
        char title[MOD_SLUG_MAX];
        strCopy(title, sizeof(title), name);
        for (char *c = title; *c; c++)
            if (*c == '-' || *c == '_')
                *c = ' ';
        title[0] = (char)toupper((unsigned char)title[0]);
        iniSet(&ini, "name", title);
        iniSet(&ini, "summary", "A code patch that was in kaiHEN's exefs_patches folder before KaiMods managed it.");
        iniSet(&ini, "source", "kaihen exefs_patches");
        char path[KM_PATH_MAX];
        pathJoin(path, sizeof(path), base, "mod.ini");
        ok = ok && manifest.count && iniSave(&ini, path);
        // A patch at the same place in the code as a mod that's on (an old
        // 5x materials beside 3x): kaiHEN would apply both. It's kept off.
        char who[128] = "";
        bool clash = false;
        for (int k = 0; ok && k < manifest.count && !clash; k++)
            clash = codeTaken(folder, manifest.e[k].target, who, sizeof(who));
        if (ok && clash) {
            for (int k = 0; k < manifest.count; k++) {
                char installed[KM_PATH_MAX];
                kmSdPath(installed, sizeof(installed), manifest.e[k].target);
                remove(installed);
                pruneTarget(manifest.e[k].target);
            }
            size_t at = strlen(off_names);
            snprintf(off_names + at, sizeof(off_names) - at, "%s%s", off ? ", " : "", title);
            strCopy(off_who, sizeof(off_who), who);
            off++;
        } else if (ok) {
            statePath(folder, slug, "on", path, sizeof(path));
            ok = manifestSave(path, &manifest);
        }
        if (!ok)
            removeTree(base);
        else
            adopted++;
        entriesFree(&manifest);
        logLine("mods: took over the code patch folder %s as %s/%s: %s", name, folder, slug,
                !ok ? "failed" : clash ? "kept off (same code as a mod that's on)" : "ok");
    }
    if (kept_off)
        *kept_off = off;
    if (adopted == found.count && off)
        snprintf(msg, msg_size,
                 "%d code patch folder%s now managed by KaiMods. %s %s kept off: %s the same game code as %s, which "
                 "is on. Turning %s on switches between them.",
                 adopted, adopted == 1 ? " is" : "s are", off_names, off == 1 ? "was" : "were",
                 off == 1 ? "it changes" : "they change", off_who, off == 1 ? "it" : "one");
    else if (adopted == found.count)
        snprintf(msg, msg_size, "%d code patch folder%s now managed by KaiMods", adopted, adopted == 1 ? " is" : "s are");
    return adopted == found.count;
}

// ---- Remove all mods

// Removes the empty folders inside dir, and dir too when it's empty then
// (unless keep). Returns how many folders went.
static int pruneEmpty(const char *dir, bool keep)
{
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    // The names first, then the removing (as removeTree).
    char **names = NULL;
    int count = 0, cap = 0, removed = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (count == cap) {
            int grown_cap = cap ? cap * 2 : 32;
            char **grown = realloc(names, sizeof(char *) * (size_t)grown_cap);
            if (!grown)
                break;
            names = grown;
            cap = grown_cap;
        }
        if ((names[count] = strdup(e->d_name)))
            count++;
    }
    closedir(d);
    for (int i = 0; i < count; i++) {
        char child[KM_PATH_MAX];
        snprintf(child, sizeof(child), "%s/%s", dir, names[i]);
        if (dirExists(child))
            removed += pruneEmpty(child, false);
        free(names[i]);
    }
    free(names);
    if (!keep && rmdir(dir) == 0)  // Only an empty folder goes.
        removed++;
    return removed;
}

void modsRemoveAll(ModsRemoved *out)
{
    memset(out, 0, sizeof(*out));
    char dir[KM_PATH_MAX], path[KM_PATH_MAX];
    kmSdPath(dir, sizeof(dir), "kaihen/mods");
    DIR *d = opendir(dir);
    if (!d)
        return;
    char (*folders)[MOD_FOLDER_MAX] = calloc(256, MOD_FOLDER_MAX);
    int count = 0;
    struct dirent *e;
    while (folders && (e = readdir(d)) && count < 256)
        if (strlen(e->d_name) == MOD_FOLDER_MAX - 1 && e->d_name[0] != '.')
            strCopy(folders[count++], MOD_FOLDER_MAX, e->d_name);
    closedir(d);
    for (int i = 0; i < count; i++) {
        ModList list;
        if (modsScan(folders[i], &list)) {
            for (int k = 0; k < list.count; k++) {
                Mod *m = &list.items[k];
                if (m->state == MOD_UNDO_PENDING) {  // Its save first: play once, then Finish.
                    out->kept++;
                    continue;
                }
                char msg[400];
                int left = 0;
                if (modDelete(m, &left, msg, sizeof(msg))) {
                    out->deleted++;
                    out->in_use += left;
                } else {
                    out->failed++;
                    logLine("mods: remove all: %s/%s: %s", m->folder, m->slug, msg);
                }
            }
            modListFree(&list);
        }
        snprintf(path, sizeof(path), "kaihen/contents/%s", folders[i]);
        kmSdPath(dir, sizeof(dir), path);
        out->folders += pruneEmpty(dir, false);
        snprintf(path, sizeof(path), "kaihen/mods/%s", folders[i]);
        kmSdPath(dir, sizeof(dir), path);
        out->folders += pruneEmpty(dir, false);  // A game.ini (its Nexus page) keeps it.
    }
    free(folders);
    static const char *const ROOTS[] = {"kaihen/exefs_patches", "kaihen/nro_patches", "kaihen/mods/.state",
                                        "kaihen/mods/.backup"};
    for (size_t i = 0; i < sizeof(ROOTS) / sizeof(ROOTS[0]); i++) {
        kmSdPath(dir, sizeof(dir), ROOTS[i]);
        out->folders += pruneEmpty(dir, true);
    }
    logLine("mods: remove all: %d deleted, %d kept (save to finish), %d failed, %d files in use, %d folders",
            out->deleted, out->kept, out->failed, out->in_use, out->folders);
}
