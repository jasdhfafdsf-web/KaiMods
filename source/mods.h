// The mod library and turning mods on and off in kaiHEN's folders.
//
// A mod is a folder with a mod.ini and the files it brings, laid out like
// kaiHEN's own folders (layeredfs/README.md):
//   romfs/...            -> sdmc:/kaihen/contents/<game folder>/romfs/...
//   exefs/...            -> sdmc:/kaihen/contents/<game folder>/exefs/...
//   romfs.bin, exefs.nsp -> sdmc:/kaihen/contents/<game folder>/
//   exefs_patches/X.ips  -> sdmc:/kaihen/exefs_patches/<mod folder>/X.ips
//   nro_patches/X.ips    -> sdmc:/kaihen/nro_patches/<mod folder>/X.ips
//   undo/romfs/...       -> installed when the mod is turned off (see below)
// Mods live in the library on the SD card (sdmc:/kaihen/mods/<game
// folder>/<mod>/), where downloads and imports go.
//
// Turning a mod on copies its files into kaiHEN's folders and records them in
// sdmc:/kaihen/mods/.state/<game folder>/<mod>.on. A file that was already
// there and belongs to no mod is moved to sdmc:/kaihen/mods/.backup/ first and
// put back when the mod is turned off. The game's own files are never touched:
// kaiHEN lays the mod over them at launch.
//
// A mod with an undo/ folder (Elden Ring keeps a copy of its balance data in
// the save) installs those files when turned off. After the game has run once
// with them, "Finish" removes them too.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "util.h"

#define MOD_SLUG_MAX 64
#define MOD_FOLDER_MAX 17

typedef enum {
    MOD_OFF,
    MOD_ON,
    MOD_PARTIAL,        // On, but some of its files are gone or changed.
    MOD_UNDO_PENDING,   // Its undo files are installed: run the game once, then Finish.
} ModState;

enum {
    MOD_KIND_ROMFS = 1,
    MOD_KIND_EXEFS = 2,
    MOD_KIND_IPS = 4,
    MOD_KIND_NRO_IPS = 8,
};

typedef struct {
    char folder[MOD_FOLDER_MAX];  // The game's kaiHEN folder ID, lowercase.
    char slug[MOD_SLUG_MAX];      // The mod's folder name.
    char base[KM_PATH_MAX];       // Where mod.ini and its files are.
    char name[128];
    char author[96];
    char version[48];
    char game_version[64];        // What it was made for ("1.0.0", "all").
    char summary[600];
    char source[200];             // "gamebanana:443760:1463517", "kaimods", "inbox:file.zip".
    char notes[600];              // What the converter did, warnings.
    char undo_note[400];          // Shown when it's turned off.
    char after_undo[400];         // Shown when it's turned on after its undo ran.
    char group[48];               // Mods of one group replace the same files: one at a time.
    int kinds;                    // MOD_KIND_*
    int files;
    long long bytes;
    bool has_undo;
    bool restored;                // Its undo has run (Finish was chosen) before.
    ModState state;
    int present, missing;         // For MOD_PARTIAL.
    int pending;                  // Off, but this many of its files wait to be removed (its game had them open).
} Mod;

typedef struct {
    Mod *items;
    int count;
} ModList;

// Every mod for a game folder (its library on the SD card), with states.
bool modsScan(const char *folder, ModList *out);
// How many mods a game has and how many are on, without reading them (fast:
// for the games list). Counts folders and the on-lists only.
void modsCount(const char *folder, int *total, int *on);
void modListFree(ModList *list);
// Reads one mod folder (no state). False if it has no mod.ini or no files.
bool modLoad(const char *folder, const char *base, const char *slug, Mod *out);
// Lets go of on and undo records whose mod folder is gone (deleted by
// hand): their files show as added by hand. NULL: every game.
// Returns how many.
int modsReleaseOrphans(const char *folder);
// Works out m->state again from the SD card.
void modRefresh(Mod *m);

typedef struct {
    // Called as files are copied. Returns false to cancel.
    bool (*progress)(const char *file, long long done, long long total, void *user);
    void *user;
} ModOps;

#define MOD_CONFLICTS_MAX 8

typedef struct {
    int count;
    char slugs[MOD_CONFLICTS_MAX][MOD_SLUG_MAX];
    char names[MOD_CONFLICTS_MAX][128];
    int shared_files;             // Files both replace.
    int shared_code;              // Code patches (in their own folders) that change the same bytes.
    char example[KM_PATH_MAX];    // One file they share.
} ModConflicts;

// The other mods that are on and replace one of m's files, or patch some of
// the same bytes of the game's code (like 3x and 5x materials).
void modFindConflicts(const Mod *m, ModConflicts *out);
// True if two IPS/IPS32 patch files write to some of the same bytes.
bool modsPatchesOverlap(const char *a, const char *b);
// For the tests: what removes installed files (NULL: the C library's remove).
void modsTestSetRemove(int (*fn)(const char *path));

// Turns a mod on. Fails (and changes nothing) if another mod that's on
// replaces one of its files: turn that one off first (modFindConflicts).
bool modEnable(Mod *m, const ModOps *ops, char *msg, size_t msg_size);
// Turns a mod off. A mod with undo files installs them (MOD_UNDO_PENDING).
// Files the running game keeps open don't stop it: the mod is off, and they
// wait in a list (m->pending) until modsRetryRemovals can remove them; msg
// says so. (A mod with undo files still fails then.)
bool modDisable(Mod *m, const ModOps *ops, char *msg, size_t msg_size);
// Removes the undo files once the game has run with them.
bool modFinishUndo(Mod *m, char *msg, size_t msg_size);
// Deletes a library mod, turning it off first (without installing undo
// files). Files the SD card won't let go of (a running game keeps them open)
// are removed later by modsRetryRemovals: *left (may be NULL) gets how many,
// and msg says so. The app's own mods can't be deleted.
bool modDelete(Mod *m, int *left, char *msg, size_t msg_size);
// What modsRemoveAll did.
typedef struct {
    int deleted;  // Mods deleted.
    int kept;     // Mods still putting a save back (MOD_UNDO_PENDING): left, to be finished first.
    int failed;   // Mods that couldn't be deleted.
    int in_use;   // Files a running game keeps open: they go the next time KaiMods starts.
    int folders;  // Empty folders removed.
} ModsRemoved;
// Settings, Remove all mods: deletes every library mod of every game, each
// turned off first (as modDelete), then removes the folders mods used that are
// empty now: each game's kaihen/contents/<game> and library folder, the code
// patch folders in kaihen/exefs_patches and kaihen/nro_patches, and KaiMods'
// own records. Files added by hand stay.
void modsRemoveAll(ModsRemoved *out);
// Undoes the turn-ons that were left unfinished (the console turned off partway
// through one). Run once at start. Returns how many were undone.
int modsRecoverTurnOns(void);
// Removes deleted mods' files that were in use then (folder NULL: every
// game's). Returns how many are still in use; *removed (may be NULL) gets
// how many went now.
int modsRetryRemovals(const char *folder, int *removed);

// Files in a game's kaiHEN folder that belong to no mod (copied by hand).
typedef struct {
    int files;
    long long bytes;
    char example[KM_PATH_MAX];
} Unmanaged;
void modsFindUnmanaged(const char *folder, Unmanaged *out);
// Moves those files into a new library mod ("Files added by hand") that is on.
bool modsAdoptUnmanaged(const char *folder, char *msg, size_t msg_size);

// Code patch folders in sdmc:/kaihen/exefs_patches/ with a patch for this build
// ID that belong to no mod (copied by hand, like an old mod left behind).
#define UNMANAGED_PATCHES_MAX 8
typedef struct {
    int count;
    char names[UNMANAGED_PATCHES_MAX][MOD_SLUG_MAX];
} UnmanagedPatches;
void modsFindUnmanagedPatches(const char *folder, const char *build_id, UnmanagedPatches *out);
// Each becomes a library mod, named after its folder, that is on, unless it
// changes the same game code as a mod that's on: then it's kept off (its files
// leave kaiHEN's folder, the library keeps them) and counted in *kept_off.
bool modsAdoptUnmanagedPatches(const char *folder, const char *build_id, int *kept_off, char *msg,
                               size_t msg_size);

// The library folder of a game: sdmc:/kaihen/mods/<folder>.
bool modsLibraryDir(const char *folder, char *out, size_t size);
// A slug not used by any mod of that game, from a name.
void modsUniqueSlug(const char *folder, const char *name, char *out, size_t size);
