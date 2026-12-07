// Checks in the background whether the mods of a list work with kaiHEN
// (compat.h), a page of mods at a time, so the Get mods screen can show the
// ones that work apart from the ones that don't while the player browses.
//
// GameBanana: one request gives the files of 20 mods, then each mod's newest
// files' contents (GameBanana lists them) go through the converter, until
// one works. Verdicts per file are kept on the SD card, so a list seen before
// is sorted at once. Nexus: one request gives the files and descriptions of
// 20 mods; with the player's API key each file's contents are checked too.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "compat.h"
#include "net.h"
#include "nexus.h"

typedef enum { SITE_GAMEBANANA, SITE_NEXUS, SITE_COUNT } Site;

typedef struct {
    char folder[17];
    char version[24];
    char build_id[65];
    int nx_game_id;           // Nexus
    char nx_domain[96];
    char nx_key[NX_KEY_MAX];  // The player's API key, or "".
    char files_list[768];     // The game's own files (a dump of this version), or "": mods are
                              // then checked against them.
} CheckGame;

// The game whose mods are checked (for a site). Another game forgets the
// verdicts of the one before.
void checkerSetGame(Site site, const CheckGame *g);
// Asks for these mods to be checked (those known or waiting are skipped).
void checkerAsk(Site site, const int *mod_ids, int count);
// A mod's verdict: false while it waits to be checked.
bool checkerGet(Site site, int mod_id, Compat *verdict, char *why, size_t why_size);
// Mods that couldn't be checked (offline...) are asked again.
void checkerRetry(void);
// Counts up as verdicts come in (the screen redraws).
unsigned checkerChanges(void);
void checkerStop(void);

// One file, for a mod's page as well (on the caller's thread).
Compat checkerGbFile(NetClient *c, CompatCache *cache, const ConvGame *game, const CompatFile *f, char *why,
                     size_t why_size);
// preview: the file's contents preview address (with an API key), or "".
// mod_text: the mod's own description, for when only words can tell.
Compat checkerNxFile(NetClient *c, CompatCache *cache, const ConvGame *game, const char *preview,
                     const CompatFile *f, const char *mod_text, char *why, size_t why_size);
