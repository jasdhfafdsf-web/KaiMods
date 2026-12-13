// Turns a downloaded or dropped-in mod (any layout: Atmosphère, emulator,
// kaiHEN, a bare romfs folder, PC Elden Ring) into a KaiMods library mod.
//
// convAnalyze reads an extracted folder and finds its parts ("options"): an
// archive often holds several variants side by side ("10x Rocket Duration",
// "Double Rocket Duration"), or one folder per game version. It preselects
// what fits the game: the variant for the game's version, and never two
// variants that replace the same file.
//
// convBuild writes the chosen options as one mod: romfs and exefs files as
// they are, .pchtxt patches as IPS32 files named by build ID, .ips files kept.
// For Tears of the Kingdom, data files named for another game version
// ("...Product.121...") are renamed to the game's own ("...Product.100..."):
// the mod is adapted down (or up) to the version you have.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gamefiles.h"
#include "util.h"

#define CONV_OPTIONS_MAX 48
#define CONV_NOTES_MAX 900

typedef struct {
    char folder[17];       // kaiHEN folder ID of the game ("0100f2c0115b6000").
    char version[24];      // The game's version ("1.0.0"), "" if unknown.
    char build_id[65];     // Its main code's build ID in hex, "" if unknown.
    const GameFiles *files;  // The game's own data files (a dump of this version), or NULL:
                             // mods are then checked against them (compatOfPaths).
} ConvGame;

typedef struct {
    char name[128];        // "10x Rocket Duration", or "Main files".
    char prefix[KM_PATH_MAX];  // Its folder in the extracted tree ("" for the top).
    int files;
    long long bytes;
    int kinds;             // MOD_KIND_* (mods.h)
    char version_hint[16]; // A game version in its folder name ("1.0.0"), or "".
    bool matches_version;
    bool selected;         // Preselected (the caller may change it).
    char title_hint[17];   // A title ID in its path, or "".
} ConvOption;

typedef struct ConvFile ConvFile;

typedef struct {
    int option_count;
    ConvOption options[CONV_OPTIONS_MAX];
    ConvFile *files;
    int file_count, file_cap;
    int skipped_pc;        // .dll, .exe, .asi: PC programs
    int skipped_tkcl;      // TotK Mod Manager packages
    int skipped_wiiu;      // Wii U (Cemu) files: content/ or aoc/ before the game's data folders
    int skipped_cheats;
    int skipped_npdm;
    bool pc_regulation;    // An Elden Ring regulation.bin (PC balance data)
    char title_hint[17];
    char root[KM_PATH_MAX];  // The folder that was analyzed.
} ConvPlan;

bool convAnalyze(const char *root, const ConvGame *game, ConvPlan *plan);
// The same from a list of paths (what GameBanana says an archive holds),
// before anything is downloaded. Sizes are 0, and the plan can't be built.
bool convAnalyzePaths(char *const *paths, int count, const ConvGame *game, ConvPlan *plan);
void convPlanFree(ConvPlan *plan);
// Whether a download can be used with kaiHEN, from its plan: false with why
// (for the user) if nothing in it can be loaded, or if all it brings is
// replacement game code (exefs NSOs), which kaiHEN can't rely on.
bool convUsable(const ConvPlan *plan, char *why, size_t why_size);
// True if options a and b replace at least one same file with different
// bytes. Parts that bring an identical copy of a file (a full pack and a
// smaller subset of it) don't clash.
bool convOptionsOverlap(const ConvPlan *plan, int a, int b);
// Chooses the options a list names ("Main;Ridiculous Rocket", ';'-separated,
// in that order), leaving out any that clash with an earlier one. Nothing
// changes if the list names none of the plan's options.
void convPickParts(ConvPlan *plan, const char *parts);
// How a plan's data files (the selected parts) compare with the game's own
// files, from a KaiMods dump.
typedef struct {
    int files;        // Data files checked.
    int replaces;     // The game has a file at that path.
    int adds;         // New files, in folders the game has.
    int unknown;      // In folders the game doesn't have.
    char example[KM_PATH_MAX];  // One of the unknown ones ("romfs/...").
} ConvFit;
void convCheckFiles(const ConvPlan *plan, const ConvGame *game, const GameFiles *files, ConvFit *out);
// False with why (for the user) when most of the files are in folders the
// game doesn't have: made for another version, another game, or laid out wrong.
bool convFitsGame(const ConvFit *fit, const char *version, char *why, size_t why_size);
// A short description of what an archive holds that can't be used (or "").
void convSkippedText(const ConvPlan *plan, char *out, size_t size);

typedef struct {
    const char *name;      // The mod's name in the list.
    const char *author;
    const char *version;   // The mod's own version.
    const char *summary;
    const char *source;    // "gamebanana:443760:1463517", "inbox:x.zip"
    const char *made_for;  // Game version the download said it was for ("1.2.1"), or "".
    const char *skip;      // Paths in the mod left out, ';'-separated prefixes ("romfs/"), or NULL.
    const char *skip_why;  // Said in the notes when something was left out that way.
} ConvInfo;

// Writes the selected options as a new library mod. out_slug gets its folder
// name. notes gets what was adapted or left out (for the user).
bool convBuild(const char *root, const ConvPlan *plan, const ConvGame *game, const ConvInfo *info,
               char *out_slug, size_t slug_size, char *notes, size_t notes_size, char *msg, size_t msg_size);

// ---- pieces, for the tests

// "1.0.0" from "v1.0.0", "v100", "Game Version 1.1.0", "1.2.x" ("1.2.0"); false if none.
bool convFindVersion(const char *text, char *out, size_t size);
// The version starting at p in text (100 for "1.0.0" or "v100"), -1 if none
// starts there. *len gets its length.
int convVersionAt(const char *text, const char *p, int *len);
// 100 for "1.0.0", 121 for "1.2.1"; -1 if not a version.
int convVersionNumber(const char *version);
// Compiles a .pchtxt into IPS32 files, one per build ID. Calls out for each.
typedef bool (*ConvIpsOut)(const char *build_id, const uint8_t *ips, size_t size, void *user);
bool convPchtxtToIps(const char *text, ConvIpsOut out, void *user, char *error, size_t error_size);
// TotK's versioned data files: "RSDB/Tag.Product.121.rstbl.byml.zs" with
// version 100 becomes "RSDB/Tag.Product.100.rstbl.byml.zs". False if the
// name has no such part. *from gets the version it had.
bool convRetargetProduct(const char *rel, int version, char *out, size_t size, int *from);
bool convIsTotk(const char *folder);
bool convIsEldenRing(const char *folder);
