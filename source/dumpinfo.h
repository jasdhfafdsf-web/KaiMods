// What has been dumped of a game: KaiMods' dumper writes it, and KaiMods
// reads it to check mods against the player's own version of the game. It
// lives next to the dump: sdmc:/kaihen-dump/<PROGRAM ID>/kaimods-dump.ini.
// Older dumps are read too: their dumptruck.ini (the name before 1.1), or
// before that (GameDump, KaiMods 1.0's dumper) their info.txt.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "select.h"

#define DUMP_ROOT "kaihen-dump"

typedef struct {
    bool found;
    char name[256];
    char code_version[24];  // The game's version when its code was dumped ("" if never).
    char build_id[65];      // Its main code's build ID (hex).
    bool code_readable;     // Switch 1 code: unpacked into code/ for reading.
    char data_version[24];  // The version when the data file list was made ("" if never).
    long long data_files, data_bytes;
    long long data_copied;  // Data files copied into romfs/.
    bool data_all;          // Every data file was copied.
    char saves_version[24]; // The version when the saves were backed up ("" if never).
    long long updated;      // When it last changed (Unix time).
} DumpInfo;

// sdmc:/kaihen-dump/<PROGRAM ID> (upper-case hex, as GameDump made it).
void dumpInfoFolder(uint64_t program_id, char *out, size_t size);
// False (and found false) if the game was never dumped.
bool dumpInfoLoad(uint64_t program_id, DumpInfo *out);
bool dumpInfoSave(uint64_t program_id, const DumpInfo *in);
// The data file list (romfs_list.txt) if it was made for this version.
bool dumpInfoListFor(uint64_t program_id, const char *version, char *out, size_t size);
// Adds patterns to the game's want.txt next to its dump (the dumper copies the
// files they match), each once: what's there already stays, as a want.txt
// made by hand does (want.txt.txt when that's the one there, as Windows names
// it). *added gets how many were new. False if it couldn't be written.
bool dumpWantAdd(uint64_t program_id, const WantList *add, int *added);
