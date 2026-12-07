// SPDX-License-Identifier: MIT
// KaiMods: from asuasu/ounce-mtp (MIT), console/source/objects.h, changed for
// several storages (SD card, kaiHEN mods, External Storage). See
// third_party/ounce-mtp/.
//
// MTP object handles for files and folders. Each storage's top folder is an
// object of its own (handles 1..storages, parent OBJ_ROOT, its path as its
// name); everything else is assigned a handle the first time its folder is
// listed, valid until objReset.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define OBJ_ROOT 0u  // Parent of the storages' top folders.
#define OBJ_PATH_MAX 1024
#define OBJ_STORAGES_MAX 8

typedef struct {
    uint32_t parent;  // Handle of the parent folder (a storage's top for the top level).
    char *name;       // A storage's top: its path ("sdmc:/kaihen/contents").
    uint8_t storage;  // Index of its storage.
    bool isDir;
    bool valid;
    bool isStorage;
} Obj;

// Forgets every handle and storage.
void objReset(void);
// Adds a storage whose top is the folder at path. Its index (or -1).
int objAddStorage(const char *path);
int objStorageCount(void);
uint32_t objStorageRoot(int index);  // Its top folder's handle.
const Obj *objGet(uint32_t handle);  // NULL if unknown or deleted.
// Full path ("sdmc:/a/b").
bool objPath(uint32_t handle, char *out, int outSize);
// The parent MTP shows: 0 for a storage's top level.
uint32_t objShownParent(const Obj *o);
// Finds or makes the handle of name in parent.
uint32_t objIntern(uint32_t parent, const char *name, bool isDir);
// Lists a folder and returns its children's handles (recursive: all below
// it). Returns how many, or -1. *out is malloc'd; free it.
int objList(uint32_t parent, bool recursive, uint32_t **out);
void objRename(uint32_t handle, const char *newName);
void objMove(uint32_t handle, uint32_t newParent);
// Marks handle and everything under it as deleted.
void objForget(uint32_t handle);
bool objIsHidden(uint32_t parent, const char *name);
// out = dir + "/" + name. False (and no path) if it doesn't fit.
bool objJoin(char *out, int outSize, const char *dir, const char *name);
