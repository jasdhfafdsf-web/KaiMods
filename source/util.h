// Small helpers shared by every part of KaiMods: paths on the SD card, files,
// folders and text. Plain C and POSIX, so the same code runs on the PC tests.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KM_PATH_MAX 768

// The SD card's root: "sdmc:/" on the console. The PC tests point it at a
// folder ("/tmp/sd/"). Always ends in '/'.
void kmSetSdRoot(const char *root);
const char *kmSdRoot(void);
// root + relative ("kaihen/mods/x") into out. False if it doesn't fit.
bool kmSdPath(char *out, size_t size, const char *relative);

// "a" + "/" + "b" (one '/' between them). False if it doesn't fit.
bool pathJoin(char *out, size_t size, const char *a, const char *b);
// The part after the last '/'.
const char *pathName(const char *path);
// True if a relative path is safe to write below a folder: not empty, not
// absolute, no "." or ".." part, no '\\' or ':' (archive entries).
bool pathIsSafeRelative(const char *rel);

bool fileExists(const char *path);
bool dirExists(const char *path);
// -1 if it can't be read.
long long fileSize(const char *path);
// Creates every folder of path up to its last '/' ("a/b/c.txt" makes a and a/b).
bool mkdirsFor(const char *path);
// Creates the folder and its parents.
bool mkdirs(const char *dir);
// Copies a file, then reads the copy back and compares it. On failure the
// copy is removed. progress (may be NULL) gets bytes done so far.
typedef bool (*CopyProgress)(long long done, void *user);  // false cancels
bool fileCopyChecked(const char *from, const char *to, CopyProgress progress, void *user, char *error,
                     size_t error_size);
// True if both files exist and hold the same bytes.
bool filesEqual(const char *a, const char *b);
// Moves a file (rename, or copy then delete when rename can't).
bool fileMove(const char *from, const char *to);
// Removes a folder and everything in it. False if anything stays.
bool removeTree(const char *dir);
// Removes dir and its parents while they are empty, stopping at stop (never
// removed). dir must be below stop.
void pruneEmptyDirs(const char *dir, const char *stop);

// The whole file as NUL-terminated text, at most max bytes (NULL if larger
// or unreadable). *size gets its length when not NULL.
char *fileRead(const char *path, size_t max, size_t *size);
bool fileWrite(const char *path, const void *data, size_t size);

// Walks every file below root (not folders). rel is the path relative to root.
// Returning false stops the walk. Depth is limited to 32 levels.
typedef bool (*WalkFile)(const char *full, const char *rel, long long size, void *user);
bool walkFiles(const char *root, WalkFile fn, void *user);

// UTF-8: the next code point, advancing *s ('?' for broken bytes).
unsigned utilNextCodePoint(const char **s);

// Copies at most size-1 bytes and terminates. Returns out.
char *strCopy(char *out, size_t size, const char *in);
bool strEndsWithCase(const char *s, const char *suffix);
bool strStartsWithCase(const char *s, const char *prefix);
// Case-insensitive search.
const char *strFindCase(const char *haystack, const char *needle);
// Removes spaces at both ends, in place.
char *strTrim(char *s);
// A folder name made from any text: letters, digits, '-' and '_' only,
// lowercase, at most size-1 characters ("Zonai Devices (v1.0)" -> "zonai-devices-v1-0").
void strSlug(char *out, size_t size, const char *text);
// "12.3 MB", "512 KB", "1.20 GB".
void strBytes(char *out, size_t size, long long bytes);
// True if a site's game named found is the game named want. With a colon in
// want, its subtitle's words must all be in found ("The Legend of Zelda:
// Ocarina of Time" needs ocarina, of, time: Tears of the Kingdom isn't it).
// Without one, either name's words must all be in the other ("Elden Ring" is
// "ELDEN RING Tarnished Edition").
bool gameNameMatches(const char *found, const char *want);
// Parses 16 hex digits (a title or program ID). False if it isn't one.
bool parseHex64(const char *s, uint64_t *out);
