// Dumping a game for modding (KaiMods' dumper; proven on Switch 2 with kaiHEN
// as GameDump 1.6): its code (ExeFS, from cartridges and installed games, then
// unpacked for reading), a list of its data files (RomFS) plus the key ones
// or all of them, and a read-only backup of its saves. Everything goes to
// sdmc:/kaihen-dump/<program ID>/, with kaimods-dump.ini (dumpinfo.h) and
// AI-README.md (dumpkit.h). It only reads the game.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "games.h"

enum {
    DUMP_CODE = 1,
    DUMP_DATA = 2,     // The list of data files, and the key ones.
    DUMP_SAVE = 4,
    DUMP_ALLDATA = 8,  // Every data file (with DUMP_DATA's list).
};

typedef struct {
    // A line for the screen and the dump's log.
    void (*say)(const char *line, void *user);
    // Progress of the step running (what, bytes or files done, total). Returns false to stop.
    bool (*progress)(const char *what, long long done, long long total, void *user);
    void *user;
} DumpUi;

// Dumps what's asked (DUMP_*). summary gets one line for the end.
bool dumpGame(const GameList *games, const Game *g, int what, const DumpUi *ui, char *summary, size_t size);
// Reads the build ID of a game's main code (Switch 1 games), "" if it can't.
bool dumpReadBuildId(const Game *g, char *out, size_t size);
// How a game's main code is stored, from its header: 1 code KaiMods can read and kaiHEN can patch,
// 0 Switch 2 code (ZBIC), -1 it couldn't be opened. A Switch 1 game's Switch 2 update runs as a 04...
// program, so the program ID alone doesn't tell.
int dumpCodeKind(const Game *g);
// Where a game's dump goes: sdmc:/kaihen-dump/<program ID>.
void dumpFolder(const Game *g, char *out, size_t size);
// Free space on the SD card in bytes, -1 if unknown.
long long dumpFreeSpace(void);
void dumpExit(void);
