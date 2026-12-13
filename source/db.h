// The mod database: GameBanana, where KaiMods downloads mods from.
//
// For a game with a KaiMods catalog (romfs:/catalog/<game folder>.json), only
// the mods in it are offered: each was downloaded or looked into on the PC
// and run through KaiMods' converter for that game version (tools/catalog).
// For other games the live GameBanana lists are used, and each file's
// contents (GameBanana lists what's inside an archive) are checked before it
// can be installed. Parsing is separate from fetching, so the PC tests can
// check it with saved answers.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define DB_TEXT_MAX 6000
#define DB_FILES_MAX 24
#define DB_IMAGES_MAX 10
#define DB_URL_MAX 320
#define DB_PATHS_MAX 20000
#define GB_API "https://gamebanana.com/apiv11"

typedef struct {
    int id;
    char name[160];
    char author[64];
    char category[64];
    char version[40];
    char summary[320];
    long long likes;
    long long downloads;  // Downloads (catalog), or views (GameBanana's lists give no download count).
    char thumb_url[DB_URL_MAX];
} DbMod;

// A site's category of mods for a game: GameBanana's top categories, Nexus
// Mods' categories. Lists can be asked for one category.
#define DB_CATEGORIES_MAX 12
typedef struct {
    int id;         // GameBanana's (Nexus asks by name: 0).
    char name[48];
    int count;      // Mods in it.
} DbCategory;
// The most mods first (the same count: A to Z).
void dbSortCategories(DbCategory *cats, int count);

// How a downloadable file fits the game's version.
typedef enum {
    FIT_EXACT,    // Made for this version (or a range that includes it).
    FIT_ALL,      // Says it works on every version.
    FIT_UNKNOWN,  // Doesn't say.
    FIT_OTHER,    // Made for another version.
    FIT_NEVER,    // Can't be used here (a TotK Mod Manager package).
} Fit;

// Whether a file can be used with kaiHEN, from what's inside it.
typedef enum {
    USE_UNCHECKED,
    USE_OK,
    USE_NO,
} Usable;

typedef struct {
    int id;
    char name[160];        // The file's name ("unbreakable_v100_c8a7c.7z").
    char description[240];
    char tag[24];          // A label shown with it ("Main", "Optional", "Old"), or "".
    long long size;
    long long downloads;
    char url[DB_URL_MAX];  // The download address.
    char made_for[16];     // A game version it names ("1.0.0"), or "".
    Fit fit;
    Usable usable;
    int verdict;           // What KaiMods found about it for kaiHEN: a Compat (compat.h).
    char why[200];         // Why it can't be used, or what was found.
    char parts[200];       // From the catalog: parts to choose (convert.h), or "".
    char skip[120];        // From the catalog: paths left out, or "".
    char skip_why[200];
} DbFile;

typedef struct {
    DbMod mod;
    char text[DB_TEXT_MAX];  // Its description, as plain text.
    int file_count;
    DbFile files[DB_FILES_MAX];
    int image_count;
    char images[DB_IMAGES_MAX][DB_URL_MAX];      // Its pictures, about the size its page shows them.
    char images_big[DB_IMAGES_MAX][DB_URL_MAX];  // The same, as large as the site has them (else as images).
    char page_url[DB_URL_MAX];
} DbProfile;

// ---- GameBanana
// category_id: one of the game's categories (gbCategoriesUrl), 0 for every one.
void gbListUrl(char *out, size_t size, int game_id, const char *sort, int page, int per_page, int category_id);
void gbSearchUrl(char *out, size_t size, int game_id, const char *query, int page);
void gbProfileUrl(char *out, size_t size, int mod_id);
void gbFileUrl(char *out, size_t size, int file_id);
void gbGameSearchUrl(char *out, size_t size, const char *name);
// A list (Mod/Index or Util/Search/Results). total gets how many there are in all.
bool gbParseList(const char *json, size_t size, DbMod *out, int max, int *count, int *total);
// The game's top categories of mods (Mod/Categories).
void gbCategoriesUrl(char *out, size_t size, int game_id);
// Those with mods in them, not obsolete, the most mods first (at most max).
bool gbParseCategories(const char *json, size_t size, DbCategory *out, int max, int *count);
bool gbParseProfile(const char *json, size_t size, const char *game_version, DbProfile *out);
// The first game in a game search, 0 if none.
int gbParseGameSearch(const char *json, size_t size, char *name, size_t name_size);
// The same, taking only a game whose name is want's (gameNameMatches).
int gbParseGameSearchFor(const char *json, size_t size, const char *want, char *name, size_t name_size);
// The paths inside a file's archive (File/<id>'s _aArchiveFileTree). *paths
// gets a list to free with dbPathsFree. False if the answer has no tree.
bool gbParseFileTree(const char *json, size_t size, char ***paths, int *count);
void dbPathsFree(char **paths, int count);

// ---- KaiMods' catalog
#define CAT_FILES_MAX 4

typedef struct {
    int id;                // GameBanana file
    char name[160];
    char label[200];       // What it is ("Base Defogger, all versions"), or "".
    long long size;
    char parts[200];
    char skip[120];
    char skip_why[200];
} CatFile;

typedef struct {
    DbMod mod;             // id, name, author, summary, likes, downloads, thumb_url
    char image[DB_URL_MAX];
    long long updated;     // Unix time
    bool pick;             // One of KaiMods' picks: shown first.
    int file_count;
    CatFile files[CAT_FILES_MAX];
} CatMod;

typedef struct {
    char folder[17];
    char version[24];      // The game version it was checked for.
    char checked[16];      // When ("2026-12-01").
    char note[600];        // Why it holds no mods, when it holds none.
    int count;
    CatMod *mods;
} Catalog;

// Reads dir/<folder>.json. False (and an empty catalog) if there's none for
// the folder or it wasn't checked for this version: then the live lists are
// used. A catalog names its version ("version", "*" for any) or versions
// ("versions": [...]); a file with "for": [...] is only for those versions,
// so each version gets the files checked for it. game_version may be ""
// (unknown): a catalog then isn't used either.
bool dbCatalogLoad(const char *dir, const char *folder, const char *game_version, Catalog *out);
void dbCatalogFree(Catalog *c);
// A mod page's files from a catalog mod: only its checked files, with what
// the catalog says about them. The rest of the page is left as it is.
void dbCatalogFiles(const CatMod *m, const char *version, DbProfile *p);
// GameBanana's game ID for a game folder (known ones), 0 if not known.
int dbGameBananaId(const char *folder);

// ---- pieces, for the tests
// How well a file fits: from its description and name.
Fit dbFit(const char *description, const char *file_name, const char *game_version, char *made_for, size_t size);
// HTML to plain text: tags dropped, <br> and paragraphs as line breaks, entities decoded.
void dbHtmlToText(const char *html, char *out, size_t size);
// The best file to install for the game's version (-1 if none can be used).
int dbBestFile(const DbProfile *p);
