// SPDX-License-Identifier: MIT
// KaiMods: from asuasu/ounce-mtp (MIT), console/source/objects.c, changed for
// several storages. See third_party/ounce-mtp/.
#include "mtp_objects.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "files.h"
#include "mtp.h"

static Obj *g_objs;  // Handle h lives at g_objs[h - 1].
static uint32_t g_count, g_cap;
static uint32_t *g_table;     // Open addressing: handle or 0.
static uint32_t g_tableSize;  // Power of two.
static uint32_t g_tableUsed;
static int g_storages;

static uint32_t hashKey(uint32_t parent, const char *name)
{
    uint32_t h = 2166136261u ^ parent;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++)
        h = (h ^ *p) * 16777619u;
    return h;
}

static void tableInsert(uint32_t handle);

static void tableGrow(void)
{
    uint32_t oldSize = g_tableSize;
    uint32_t *old = g_table;
    g_tableSize = oldSize ? oldSize * 2 : 4096;
    g_table = calloc(g_tableSize, sizeof(uint32_t));
    g_tableUsed = 0;
    for (uint32_t i = 0; i < oldSize; i++)
        if (old[i] && g_objs[old[i] - 1].valid)
            tableInsert(old[i]);
    free(old);
}

static void tableInsert(uint32_t handle)
{
    if ((g_tableUsed + 1) * 2 > g_tableSize)
        tableGrow();
    if (!g_table)
        return;
    const Obj *o = &g_objs[handle - 1];
    uint32_t i = hashKey(o->parent, o->name) & (g_tableSize - 1);
    while (g_table[i])
        i = (i + 1) & (g_tableSize - 1);
    g_table[i] = handle;
    g_tableUsed++;
}

static uint32_t tableFind(uint32_t parent, const char *name)
{
    if (!g_tableSize)
        return 0;
    uint32_t i = hashKey(parent, name) & (g_tableSize - 1);
    while (g_table[i]) {
        const Obj *o = &g_objs[g_table[i] - 1];
        if (o->valid && o->parent == parent && strcmp(o->name, name) == 0)
            return g_table[i];
        i = (i + 1) & (g_tableSize - 1);
    }
    return 0;
}

void objReset(void)
{
    for (uint32_t i = 0; i < g_count; i++)
        free(g_objs[i].name);
    free(g_objs);
    free(g_table);
    g_objs = NULL;
    g_table = NULL;
    g_count = g_cap = g_tableSize = g_tableUsed = 0;
    g_storages = 0;
}

static uint32_t newObj(uint32_t parent, const char *name, bool isDir, uint8_t storage, bool isStorage)
{
    if (g_count == g_cap) {
        uint32_t cap = g_cap ? g_cap * 2 : 1024;
        Obj *n = realloc(g_objs, cap * sizeof(Obj));
        if (!n)
            return 0;
        g_objs = n;
        g_cap = cap;
    }
    Obj *o = &g_objs[g_count];
    o->name = strdup(name);
    if (!o->name)
        return 0;
    o->parent = parent;
    o->isDir = isDir;
    o->valid = true;
    o->storage = storage;
    o->isStorage = isStorage;
    return ++g_count;
}

int objAddStorage(const char *path)
{
    // Storages come first, so storage i's top is handle i + 1.
    if (g_storages >= OBJ_STORAGES_MAX || g_count != (uint32_t)g_storages)
        return -1;
    if (!newObj(OBJ_ROOT, path, true, (uint8_t)g_storages, true))
        return -1;
    return g_storages++;
}

int objStorageCount(void)
{
    return g_storages;
}

uint32_t objStorageRoot(int index)
{
    return index >= 0 && index < g_storages ? (uint32_t)index + 1 : 0;
}

const Obj *objGet(uint32_t handle)
{
    if (handle == 0 || handle > g_count)
        return NULL;
    const Obj *o = &g_objs[handle - 1];
    return o->valid ? o : NULL;
}

uint32_t objShownParent(const Obj *o)
{
    const Obj *p = objGet(o->parent);
    return !p || p->isStorage ? 0 : o->parent;
}

bool objPath(uint32_t handle, char *out, int outSize)
{
    // The names from the object up to its storage's top.
    const char *parts[64];
    int n = 0;
    const Obj *top = NULL;
    for (uint32_t h = handle;;) {
        const Obj *o = objGet(h);
        if (!o)
            return false;
        if (o->isStorage) {
            top = o;
            break;
        }
        if (n == 64)
            return false;
        parts[n++] = o->name;
        h = o->parent;
    }
    int len = snprintf(out, outSize, "%s", top->name);
    for (int i = n - 1; i >= 0 && len > 0 && len < outSize; i--) {
        bool slash = out[len - 1] == '/';
        len += snprintf(out + len, outSize - len, "%s%s", slash ? "" : "/", parts[i]);
    }
    if (len <= 0 || len >= outSize) {
        out[0] = 0;
        return false;
    }
    return true;
}

uint32_t objIntern(uint32_t parent, const char *name, bool isDir)
{
    const Obj *p = objGet(parent);
    if (!p)
        return 0;
    uint32_t h = tableFind(parent, name);
    if (h) {
        g_objs[h - 1].isDir = isDir;
        return h;
    }
    h = newObj(parent, name, isDir, p->storage, false);
    if (h)
        tableInsert(h);
    return h;
}

bool objIsHidden(uint32_t parent, const char *name)
{
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return true;
    if (strEndsWithCase(name, FILES_PART))
        return true;  // A copy still being written.
    // The console's own data (saves, installed content) at the SD card's top.
    const Obj *p = objGet(parent);
    if (p && p->isStorage && strcasecmp(name, "Nintendo") == 0) {
        char path[OBJ_PATH_MAX], child[OBJ_PATH_MAX];
        return objPath(parent, path, sizeof(path)) && objJoin(child, sizeof(child), path, name) &&
               filesProtected(child) != NULL;
    }
    return false;
}

typedef struct {
    uint32_t *v;
    int n, cap;
} Vec;

static void vecPush(Vec *v, uint32_t x)
{
    if (v->n == v->cap) {
        int cap = v->cap ? v->cap * 2 : 256;
        uint32_t *grown = realloc(v->v, cap * sizeof(uint32_t));
        if (!grown)
            return;
        v->v = grown;
        v->cap = cap;
    }
    v->v[v->n++] = x;
}

static bool listOne(uint32_t parent, Vec *out, Vec *dirs)
{
    char path[OBJ_PATH_MAX];
    if (!objPath(parent, path, sizeof(path)))
        return false;
    DIR *d = opendir(path);
    if (!d)
        return false;
    struct dirent *e;
    errno = 0;
    while ((e = readdir(d))) {
        if (objIsHidden(parent, e->d_name))
            continue;
        bool isDir = e->d_type == DT_DIR;
        if (e->d_type == DT_UNKNOWN) {
            char child[OBJ_PATH_MAX];
            struct stat st;
            isDir = objJoin(child, sizeof(child), path, e->d_name) && stat(child, &st) == 0 && S_ISDIR(st.st_mode);
        }
        uint32_t h = objIntern(parent, e->d_name, isDir);
        if (!h)
            continue;
        vecPush(out, h);
        if (isDir && dirs)
            vecPush(dirs, h);
    }
    if (errno && errno != ENOENT)
        mtpLog("readdir %s failed (errno %d)", path, errno);
    closedir(d);
    return true;
}

int objList(uint32_t parent, bool recursive, uint32_t **out)
{
    const Obj *o = objGet(parent);
    if (!o || !o->isDir)
        return -1;
    Vec res = {0}, todo = {0};
    if (!listOne(parent, &res, recursive ? &todo : NULL)) {
        free(res.v);
        return -1;
    }
    for (int i = 0; recursive && i < todo.n; i++)
        listOne(todo.v[i], &res, &todo);
    free(todo.v);
    *out = res.v;
    return res.n;
}

void objRename(uint32_t handle, const char *newName)
{
    if (!objGet(handle) || g_objs[handle - 1].isStorage)
        return;
    Obj *o = &g_objs[handle - 1];
    char *name = strdup(newName);
    if (!name)
        return;
    free(o->name);
    o->name = name;
    tableInsert(handle);  // The old slot no longer matches and is skipped.
}

void objMove(uint32_t handle, uint32_t newParent)
{
    const Obj *p = objGet(newParent);
    if (!objGet(handle) || !p || g_objs[handle - 1].isStorage)
        return;
    g_objs[handle - 1].parent = newParent;
    g_objs[handle - 1].storage = p->storage;
    tableInsert(handle);
}

static bool isUnder(uint32_t h, uint32_t ancestor)
{
    for (int depth = 0; h != OBJ_ROOT && depth < 64; depth++) {
        if (h == ancestor)
            return true;
        if (h == 0 || h > g_count)
            return false;
        h = g_objs[h - 1].parent;
    }
    return false;
}

void objForget(uint32_t handle)
{
    if (!objGet(handle) || g_objs[handle - 1].isStorage)
        return;
    if (g_objs[handle - 1].isDir) {
        for (uint32_t h = 1; h <= g_count; h++)
            if (h != handle && g_objs[h - 1].valid && isUnder(h, handle))
                g_objs[h - 1].valid = false;
    }
    g_objs[handle - 1].valid = false;
}

bool objJoin(char *out, int outSize, const char *dir, const char *name)
{
    size_t dl = strlen(dir);
    const char *sep = dl && dir[dl - 1] == '/' ? "" : "/";
    int n = snprintf(out, outSize, "%s%s%s", dir, sep, name);
    if (n < 0 || n >= outSize) {
        out[0] = 0;
        return false;
    }
    return true;
}
