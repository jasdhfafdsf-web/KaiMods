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

// path starts with '/'.
bool selectDefault(const char* path, int64_t size);
