// What has been dumped of a game: DumpTruck writes it, KaiMods reads it to
// check mods against the player's own version of the game. It lives next to
// the dump: sdmc:/kaihen-dump/<PROGRAM ID>/dumptruck.ini. Dumps made before
// DumpTruck (GameDump, KaiMods 1.0's dumper) are read from their info.txt.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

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
