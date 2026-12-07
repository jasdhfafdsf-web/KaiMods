// Whether a mod works with kaiHEN, worked out before it's downloaded, so a
// game's mod lists show the ones that work apart from the ones that don't.
//
// kaiHEN's LayeredFS loads, per game: romfs/ files and a romfs.bin image
// (the game's data), exefs/ files and an exefs.nsp package (its code), and
// IPS patches named by build ID (exefs_patches, nro_patches). KaiMods'
// converter turns Atmosphère, Yuzu/Ryujinx and .pchtxt layouts into those.
// It can't use PC programs (.dll, .exe), TotK Mod Manager packages (.tkcl),
// cheats, save files or anything else.
//
// GameBanana lists what's inside each archive, so its mods are checked
// exactly, file by file. Nexus shows an archive's contents only to an
// account (the player's API key); without one its mods are sorted by what
// their files and words say. A verdict for a file never changes for the same
// game version, so verdicts are kept on the SD card.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "convert.h"
#include "db.h"

typedef enum {
    COMPAT_UNCHECKED,  // Not known (yet, or it couldn't be checked).
    COMPAT_WORKS,      // Holds what kaiHEN loads, for this version of the game.
    COMPAT_LIKELY,     // Its words say it's a console mod (contents not seen).
    COMPAT_OTHER,      // Works with kaiHEN, but made for another version of the game.
    COMPAT_UNLIKELY,   // Its words say it's for PC, a mod manager or a save (contents not seen).
    COMPAT_NO,         // Nothing in it can be loaded by kaiHEN.
} Compat;

// Which area of a list a verdict goes in.
typedef enum { AREA_WORKS, AREA_CHECKING, AREA_NO } CompatArea;
CompatArea compatArea(Compat c);
// A short label ("Works with kaiHEN", "Won't work").
const char *compatLabel(Compat c);
// "Won't work: a PC mod." (why may be "" or NULL).
void compatSentence(Compat c, const char *why, char *out, size_t size);
// Of two verdicts for one mod's files, the one that speaks for the mod
// (any file that works makes the mod work).
Compat compatBetter(Compat a, Compat b);

// A file's verdict from the paths in its archive, through the converter.
Compat compatOfPaths(char *const *paths, int count, const ConvGame *game, char *why, size_t why_size);
// What a file's description and name say about its game version (dbFit):
// COMPAT_NO or COMPAT_OTHER when that settles it, else COMPAT_UNCHECKED.
Compat compatOfFit(Fit fit, const char *made_for, const char *version, char *why, size_t why_size);
// From words only: name is a mod's or file's name (and file names), text its
// description. LIKELY, UNLIKELY or UNCHECKED (they say nothing either way).
Compat compatOfText(const char *name, const char *text, char *why, size_t why_size);

// ---- GameBanana: one request for the files of a page of mods.
#define COMPAT_FILES_MAX 6

typedef struct {
    int id;
    char name[160];
    char description[400];
    long long size;
    long long date;
} CompatFile;

typedef struct {
    int mod_id;
    int file_count;  // Main files first, newest first; archived ones left out.
    CompatFile files[COMPAT_FILES_MAX];
    char name[160];  // Nexus: the mod's name.
    char *text;      // Nexus: its summary and description (BBCode), or NULL. Free with compatModsFree.
} CompatMod;
void compatModsFree(CompatMod *mods, int count);

void gbMultiFilesUrl(char *out, size_t size, const int *mod_ids, int count);
int gbParseMultiFiles(const char *json, size_t size, CompatMod *out, int max);

// ---- Nexus
// The files and descriptions of several mods in one GraphQL request
// (aliases m<mod id> and d<mod id>).
bool nxFilesBody(char *out, size_t size, int game_id, const int *mod_ids, int count);
int nxParseFiles(const char *json, size_t size, CompatMod *out, int max);
// v1's file list for a mod (needs a key): each file's contents preview address.
void nxFileListUrl(char *out, size_t size, const char *domain, int mod_id);
typedef struct {
    int file_id;
    char preview[DB_URL_MAX];
} NxPreview;
int nxParseFileList(const char *json, size_t size, NxPreview *out, int max);
// A contents preview: the paths of the files in the archive (dbPathsFree).
bool nxParsePreview(const char *json, size_t size, char ***paths, int *count);

// ---- verdicts kept on the SD card, per game (sdmc:/kaihen/mods/.cache/compat/<folder>.txt)
typedef struct CompatCache CompatCache;
CompatCache *compatCacheOpen(const char *folder);
void compatCacheClose(CompatCache *c);
// site: 'g' GameBanana, 'n' Nexus (exact) or 'w' Nexus by words.
bool compatCacheGet(CompatCache *c, char site, int file_id, const char *version, Compat *verdict, char *why,
                    size_t why_size);
void compatCachePut(CompatCache *c, char site, int file_id, const char *version, Compat verdict, const char *why);
