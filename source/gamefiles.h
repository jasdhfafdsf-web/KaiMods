// A game's own data files, from a DumpTruck dump (romfs_list.txt): KaiMods
// checks mods against them, so what it offers fits the player's own version
// of the game, not just the one KaiMods' catalog was made with.
#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    const char *p;
    int len;
} GameDir;

typedef struct {
    char *text;        // The list, lower-cased (the paths point into it).
    char **paths;      // "pack/actor/x.pack.zs", sorted.
    int count;
    GameDir *dirs;     // Every folder ("pack/actor", "pack"), sorted, each once.
    int dir_count;
    char version[24];  // The game version the list was made for.
} GameFiles;

// Loads a romfs_list.txt ("size<TAB>/path" lines). False if it can't be read
// or lists nothing.
bool gameFilesLoad(const char *list_path, const char *version, GameFiles *out);
void gameFilesFree(GameFiles *f);
// Whether the game has this file or folder (any case, with or without a leading '/').
bool gameFilesHas(const GameFiles *f, const char *path);
bool gameFilesHasDir(const GameFiles *f, const char *dir);

// A list kept loaded by one thread (the checker, the worker): loaded again
// only when the list or the version changes.
typedef struct {
    GameFiles files;
    bool ok, tried;
    char path[768];
    char version[24];
} GameFilesKeep;
// The list at list_path ("" or NULL: none), or NULL when there's none or it can't be read.
const GameFiles *gameFilesKeep(GameFilesKeep *k, const char *list_path, const char *version);
void gameFilesKeepFree(GameFilesKeep *k);
