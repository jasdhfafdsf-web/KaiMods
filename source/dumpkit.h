// DumpTruck's mod kit, made from a dump on the console (platform-free, so the
// PC tests run it): the game's code unpacked into something people and AI
// can read, and AI-README.md, the guide to making mods from the dump.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// LZ4 block decompression (what Switch 1 code files use). Returns the bytes
// written, or -1 if the data is broken or doesn't fit.
long lz4Decompress(const uint8_t *src, size_t src_size, uint8_t *dst, size_t dst_size);

typedef struct {
    char build_id[65];         // Hex, without the zero padding.
    uint32_t text[2], rodata[2], data[2];  // Address and size of each part.
    uint32_t bss_size;
    long long image_size;
    int symbols, imports;
    bool zbic;                 // Switch 2 code (zstd): not unpacked.
} NsoFacts;

// Unpacks a code file (NSO: main, rtld, sdk, subsdk*) into out_base.bin, the
// code as it sits in memory (address 0 = the file's start), and out_base.txt:
// its parts, how a kaiHEN code patch offset is worked out, and the names the
// file itself carries (exported functions, and imports with their GOT slot).
bool nsoUnpack(const char *nso_path, const char *out_base, NsoFacts *facts, char *error, size_t error_size);

typedef struct {
    const char *name;          // "The Legend of Zelda: Tears of the Kingdom"
    uint64_t program_id;       // What it runs as (the folder of the dump).
    const char *folder;        // kaiHEN's folder for its mods ("0100f2c0115b6000").
    const char *version;       // "1.0.0"
    const char *build_id;      // "" if the code wasn't dumped.
    bool switch2;              // A Switch 2 game (its code can't be read or patched).
    bool code_readable;        // code/ holds the unpacked code.
    bool saves;                // A save backup is in save/.
} GuideFacts;

// Writes <folder>/AI-README.md from the facts and what's in the folder
// (romfs_list.txt, romfs/, exefs/, code/).
bool dumpWriteGuide(const char *folder, const GuideFacts *facts);
