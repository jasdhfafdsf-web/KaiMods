// Nexus Mods: its public GraphQL API (v2) for lists, searches, games and
// mod pages, which needs no account, and its v1 API for download links,
// which needs the player's own API key (and, on Nexus' side, Premium: free
// accounts get download links only on the website).
//
// Requests are built and answers parsed here, apart from the network, so the
// PC tests check them with saved answers. Mods and files come out as the same
// DbMod / DbProfile / DbFile as GameBanana's (db.h), so the screens show both
// the same way.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "db.h"

#define NX_GRAPHQL "https://api.nexusmods.com/v2/graphql"
#define NX_API "https://api.nexusmods.com/v1"
#define NX_KEY_MAX 400

typedef struct {
    int id;              // Nexus' game ID (5363)
    char name[160];
    char domain[96];     // "legendofzeldatearsofthekingdom"
    int mods;
} NxGame;

// Orders of a mod list.
enum { NX_SORT_ENDORSED, NX_SORT_DOWNLOADS, NX_SORT_UPDATED, NX_SORT_NEWEST, NX_SORT_COUNT };
const char *nxSortName(int sort);

// The header lines every request sends ("Name: value\n" each), with the API
// key when there is one (api_key may be NULL or "").
void nxHeaders(char *out, size_t size, const char *api_key);

// GraphQL bodies (JSON) for netFetchTextEx's post_json.
bool nxGamesBody(char *out, size_t size, const char *name);
// category: one of the game's categories by name (nxCategoriesBody), or NULL/"" for every one.
bool nxModsBody(char *out, size_t size, const char *domain, const char *query, int sort, int offset, int count,
                bool adult, const char *category);
// The game's categories and how many mods each has (its mods' facets).
bool nxCategoriesBody(char *out, size_t size, const char *domain);
bool nxModBody(char *out, size_t size, int game_id, int mod_id);
// v1 addresses.
void nxDownloadLinkUrl(char *out, size_t size, const char *domain, int mod_id, int file_id);
void nxValidateUrl(char *out, size_t size);
// The mod's page on the website (to open on a phone or PC).
void nxModPageUrl(char *out, size_t size, const char *domain, int mod_id);

// Answers. False if it isn't one (or the server sent errors).
bool nxParseGames(const char *json, size_t size, NxGame *out, int max, int *count);
bool nxParseMods(const char *json, size_t size, DbMod *out, int max, int *count, int *total);
// nxCategoriesBody's answer: the most mods first (at most max).
bool nxParseCategories(const char *json, size_t size, DbCategory *out, int max, int *count);
// A mod and its files. Files are ordered main files first, newest first,
// old and archived ones last; each one's fit is worked out for game_version.
bool nxParseProfile(const char *json, size_t size, const char *domain, const char *game_version, DbProfile *out);
// The first address of a download_link.json answer.
bool nxParseDownloadLink(const char *json, size_t size, char *url, size_t url_size);
// validate.json: the account's name and whether it's Premium.
bool nxParseUser(const char *json, size_t size, char *name, size_t name_size, bool *premium);

// Nexus' descriptions are BBCode with HTML line breaks and entities: plain text.
void nxBbcodeToText(const char *bb, char *out, size_t size);
// Text as a JSON string's inside (quotes, backslashes and control characters escaped).
void nxJsonEscape(const char *in, char *out, size_t size);
