// Which RomFS files GameDump copies: small key files by default, plus the
// patterns in a want.txt list. Plain C with no Switch calls, so it is tested
// on the PC (tests/host_test.c).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SELECT_MAX_PATTERNS 256
#define SELECT_PATTERN_SIZE 0x302

// Default picks: regulation.bin anywhere, archive headers (.bhd, .bhd5) up to
// 64 MiB, and files in the RomFS root up to 8 MiB.
#define SELECT_HEADER_CAP (64LL * 1024 * 1024)
#define SELECT_ROOT_CAP (8LL * 1024 * 1024)
#define SELECT_DEFAULT_TOTAL_CAP (1024LL * 1024 * 1024)

typedef struct {
    int count;
    char patterns[SELECT_MAX_PATTERNS][SELECT_PATTERN_SIZE];
} WantList;

// Case-insensitive match: '*' matches any run of characters (including '/'),
// '?' one character. A pattern ending in '/' matches everything below it.
bool selectMatch(const char* pattern, const char* path);

// Parses want.txt text: one RomFS path or pattern per line, '#' comments,
// blank lines ignored, a leading '/' added when missing.
void selectParseWant(const char* text, WantList* out);

bool selectWanted(const WantList* want, const char* path);

// What someone typed on the console as patterns, added to out (not cleared;
// one already there isn't added again): several separated by ',' or ';'.
// With a '/', a path from the RomFS root ("Pack/Actor/" is a folder); without
// one, found anywhere in a file's path: a word alone ("zonai") is any path
// holding it, and '*' or '?' keep their meaning ("*.bfres"). Every pattern
// starts with '/', as selectParseWant reads it back. Returns how many were added.
int selectFromInput(const char* input, WantList* out);

// How many files of a romfs_list.txt ("size<TAB>path" lines, '#' comments)
// the list matches; *bytes (may be NULL) gets their size together.
int selectCountList(const WantList* want, const char* list_text, long long* bytes);

// path starts with '/'.
bool selectDefault(const char* path, int64_t size);

// What's right inside one folder of a romfs_list.txt, for picking files from
// a list: a folder (with the files below it) or a file.
#define SELECT_NAME_SIZE 256
typedef struct {
    char name[SELECT_NAME_SIZE];
    bool folder;
    int files;        // A folder: the files anywhere below it. A file: 1.
    long long bytes;  // Their size together.
} SelectEntry;

// The folders and files right inside folder ("/" or "/Pack/Actor/", ending in
// '/') of a romfs_list.txt text: folders first, then files, each by name (case
// ignored). Returns how many went into out (at most max); *total (may be NULL)
// gets how many there are.
int selectListFolder(const char* list_text, const char* folder, SelectEntry* out, int max, int* total);

// Picks a file ("/Pack/a.zs") or a whole folder ("/Pack/", ending in '/'), or
// unpicks it if it's picked. A folder picked takes the place of the picks
// inside it. Returns true if it's picked now (false: unpicked, or no room).
bool selectToggle(WantList* want, const char* path);

// 2: path is picked; 1: a folder it's in is; 0: neither. Typed patterns
// (selectFromInput) aren't matched here: selectWanted says what they copy.
int selectPicked(const WantList* want, const char* path);
