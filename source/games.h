// The games on the console, with what KaiMods needs to know about each:
// names, icons, versions, kaiHEN's folder for its mods, and where its
// content is (for dumping). games_switch.c reads them from the system; the
// PC preview makes up a few.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "image.h"

#define GAMES_MAX 256

typedef struct {
    int storage;      // NcmStorageId
    uint8_t key[16];  // NcmContentMetaKey (id, version, type...)
    uint32_t version;
} GameLocation;

typedef struct {
    uint64_t id;            // The game's ID (application).
    uint64_t program_id;    // What it runs as: the Switch 2 Edition's 04... when there is one.
    char folder[17];        // kaiHEN's folder for its mods.
    char name[256];
    char version[24];       // "1.0.0" (from the game's data); "" if unknown.
    uint32_t base_version, update_version;
    bool has_base, has_update, running, on_card, switch2, s2_edition;
    GameLocation bases[3], updates[3];
    int base_count, update_count;
    char build_id[65];      // Its main code's build ID (hex), "" until known.
    uint32_t *icon;         // 256 x 256 RGBA, or NULL.
    int dlc_count;            // DLC (add-on content) installed for it.
    int mods_total, mods_on;  // Filled in by the app.
    int dump_state;           // By the app: DUMP_STATE_* (KaiMods' app.c).
} Game;

typedef struct {
    Game *items;
    int count;
    uint64_t running_program;  // What hbmenu runs inside (holding R on a game).
} GameList;

void gamesLoad(GameList *list);
void gamesFree(GameList *list);
Game *gamesFind(GameList *list, const char *folder);

// The build ID of the game's main code: from a dump, from KaiMods' notes, from
// what's known, or read from the game (Switch 1 games). "" if it can't be had.
void gamesBuildId(Game *g);
// Saves what was learned about a game (build ID) in sdmc:/kaihen/mods/<folder>/game.ini.
void gamesRemember(const Game *g);
