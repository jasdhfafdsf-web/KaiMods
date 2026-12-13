// The game list on the console: content databases (ncm) for what is
// installed or on the card, names and icons from ns (or the game's own
// control.nacp), as GameDump 1.6 does it on Switch 2 with kaiHEN.
#ifdef __SWITCH__

#include <switch.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "dump.h"
#include "dumpinfo.h"
#include "games.h"
#include "ini.h"
#include "inflate.h"
#include "log.h"
#include "util.h"

static Game *findId(GameList *list, uint64_t id)
{
    for (int i = 0; i < list->count; i++)
        if (list->items[i].id == id)
            return &list->items[i];
    return NULL;
}

static Game *addGame(GameList *list, uint64_t id)
{
    Game *g = findId(list, id);
    if (g || list->count == GAMES_MAX)
        return g;
    g = &list->items[list->count++];
    memset(g, 0, sizeof(*g));
    g->id = id;
    return g;
}

static void scanStorage(GameList *list, NcmStorageId storage)
{
    NcmContentMetaDatabase db;
    Result rc = ncmOpenContentMetaDatabase(&db, storage);
    if (R_FAILED(rc))
        return;
    static NcmApplicationContentMetaKey keys[GAMES_MAX];
    const NcmContentMetaType types[2] = {NcmContentMetaType_Application, NcmContentMetaType_Patch};
    for (int t = 0; t < 2; t++) {
        s32 total = 0, written = 0;
        rc = ncmContentMetaDatabaseListApplication(&db, &total, &written, keys, GAMES_MAX, types[t]);
        if (R_FAILED(rc))
            continue;
        for (s32 i = 0; i < written; i++) {
            Game *g = addGame(list, keys[i].application_id);
            if (!g)
                continue;
            GameLocation *where = t ? g->updates : g->bases;
            int *count = t ? &g->update_count : &g->base_count;
            if (*count < 3) {
                where[*count].storage = storage;
                memcpy(where[*count].key, &keys[i].key, sizeof(NcmContentMetaKey));
                where[*count].version = keys[i].key.version;
                (*count)++;
            }
            if (t) {
                g->has_update = true;
                if (keys[i].key.version > g->update_version)
                    g->update_version = keys[i].key.version;
            } else {
                g->has_base = true;
                g->base_version = keys[i].key.version;
                if (storage == NcmStorageId_GameCard)
                    g->on_card = true;
            }
        }
    }
    ncmContentMetaDatabaseClose(&db);
}

// The DLC each game has installed (add-on content, counted once each).
static void countDlc(GameList *list, NcmStorageId storage, uint64_t *seen, int *seen_count, int seen_max)
{
    NcmContentMetaDatabase db;
    if (R_FAILED(ncmOpenContentMetaDatabase(&db, storage)))
        return;
    static NcmApplicationContentMetaKey keys[1024];
    s32 total = 0, written = 0;
    if (R_SUCCEEDED(ncmContentMetaDatabaseListApplication(&db, &total, &written, keys, 1024,
                                                          NcmContentMetaType_AddOnContent))) {
        for (s32 i = 0; i < written; i++) {
            Game *g = findId(list, keys[i].application_id);
            if (!g)
                continue;
            bool again = false;
            for (int k = 0; k < *seen_count && !again; k++)
                again = seen[k] == keys[i].key.id;
            if (again)
                continue;
            if (*seen_count < seen_max)
                seen[(*seen_count)++] = keys[i].key.id;
            g->dlc_count++;
        }
    }
    ncmContentMetaDatabaseClose(&db);
}

static void nacpName(const NacpStruct *nacp, char *out, size_t capacity)
{
    static NacpLanguageEntry entries[32];
    const NacpLanguageEntry *list = nacp->lang_data.lang;
    size_t count = 16;
    out[0] = '\0';
    if (nacp->titles_data_format == 1) {
        size_t size = nacp->lang_data.compressed_data.buffer_size;
        size_t got = 0;
        if (size > sizeof(nacp->lang_data.compressed_data.buffer) ||
            rawInflate(nacp->lang_data.compressed_data.buffer, size, (u8 *)entries, sizeof(entries), &got) != 0)
            return;
        list = entries;
        count = got / sizeof(NacpLanguageEntry);
    }
    for (size_t i = 0; i < count; i++) {
        if (list[i].name[0]) {
            snprintf(out, capacity, "%.*s", (int)sizeof(list[i].name), list[i].name);
            return;
        }
    }
}

static void takeIcon(Game *g, const uint8_t *jpeg, size_t size)
{
    Image img;
    if (size > 4 && jpeg[0] == 0xFF && jpeg[1] == 0xD8 && imageDecode(jpeg, size, 256, 256, 0, &img)) {
        free(g->icon);
        g->icon = img.pixels;
    }
}

static void loadNames(GameList *list)
{
    const size_t buffer_size = 1024 * 1024;
    u8 *buffer = malloc(buffer_size);
    bool ns_ok = R_SUCCEEDED(nsInitialize());
    for (int i = 0; i < list->count; i++) {
        Game *g = &list->items[i];
        if (!ns_ok || !buffer)
            break;
        u64 size = 0;
        Result rc = nsGetApplicationControlData(NsApplicationControlSource_Storage, g->id,
                                                (NsApplicationControlData *)buffer, buffer_size, &size);
        if (R_SUCCEEDED(rc) && size >= sizeof(NacpStruct)) {
            const NacpStruct *nacp = (const NacpStruct *)buffer;
            nacpName(nacp, g->name, sizeof(g->name));
            snprintf(g->version, sizeof(g->version), "%.*s", (int)sizeof(nacp->display_version),
                     nacp->display_version);
            if (size > sizeof(NacpStruct))
                takeIcon(g, buffer + sizeof(NacpStruct), size - sizeof(NacpStruct));
        } else {
            logLine("games: no control data for %016llX (0x%08X)", (unsigned long long)g->id, rc);
        }
    }
    if (ns_ok)
        nsExit();
    free(buffer);
}

static void folderOf(uint64_t program_id, char *out)
{
    snprintf(out, 17, "%016llx", (unsigned long long)(program_id & ~0xFFFULL));
}

static int compareGames(const void *a, const void *b)
{
    const Game *x = a, *y = b;
    if (x->running != y->running)
        return x->running ? -1 : 1;
    int named = (x->name[0] != 0) - (y->name[0] != 0);
    if (named)
        return -named;
    return strcasecmp(x->name, y->name);
}

void gamesLoad(GameList *list)
{
    memset(list, 0, sizeof(*list));
    list->items = calloc(GAMES_MAX, sizeof(Game));
    if (!list->items)
        return;
    u64 current = 0;
    svcGetInfo(&current, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);
    list->running_program = current;
    if (R_SUCCEEDED(ncmInitialize())) {
        scanStorage(list, NcmStorageId_GameCard);
        scanStorage(list, NcmStorageId_BuiltInUser);
        scanStorage(list, NcmStorageId_SdCard);
        static uint64_t seen[2048];
        int seen_count = 0;
        countDlc(list, NcmStorageId_GameCard, seen, &seen_count, 2048);
        countDlc(list, NcmStorageId_BuiltInUser, seen, &seen_count, 2048);
        countDlc(list, NcmStorageId_SdCard, seen, &seen_count, 2048);
        ncmExit();
    }
    if (current >= 0x0100000000010000ULL) {
        Game *g = addGame(list, current & ~0xFFFULL);
        if (g)
            g->running = true;
    }
    loadNames(list);
    // A Switch 1 game with its Switch 2 Edition runs as the 04... program, so
    // kaiHEN reads its mods from that folder (layeredfs/README.md). The two
    // entries become one, named after the game.
    for (int i = 0; i < list->count; i++) {
        Game *g = &list->items[i];
        g->program_id = g->id;
        g->switch2 = (g->id >> 56) == 0x04;
    }
    for (int i = 0; i < list->count; i++) {
        Game *s2 = &list->items[i];
        if (!s2->switch2)
            continue;
        Game *base = findId(list, (s2->id & 0x00FFFFFFFFFFFFFFULL) | 0x0100000000000000ULL);
        if (!base)
            continue;
        base->program_id = s2->id;
        base->s2_edition = true;
        base->running |= s2->running;
        base->dlc_count += s2->dlc_count;
        if (!base->icon && s2->icon) {
            base->icon = s2->icon;
            s2->icon = NULL;
        }
        s2->id = 0;  // Merged: dropped below.
    }
    int kept = 0;
    for (int i = 0; i < list->count; i++) {
        if (!list->items[i].id) {
            free(list->items[i].icon);
            continue;
        }
        list->items[kept++] = list->items[i];
    }
    list->count = kept;
    for (int i = 0; i < list->count; i++) {
        Game *g = &list->items[i];
        folderOf(g->program_id, g->folder);
        if (!g->name[0])
            snprintf(g->name, sizeof(g->name), "%016llX", (unsigned long long)g->id);
        // What KaiMods learned before (build ID).
        static Ini ini;
        char rel[128], path[KM_PATH_MAX];
        snprintf(rel, sizeof(rel), "kaihen/mods/%s/game.ini", g->folder);
        kmSdPath(path, sizeof(path), rel);
        if (iniLoad(&ini, path) && !strcmp(iniGet(&ini, "version"), g->version))
            strCopy(g->build_id, sizeof(g->build_id), iniGet(&ini, "build_id"));
        logLine("games: %016llX folder %s v%u/%u \"%s\" %s%s%s%s dlc %d", (unsigned long long)g->id, g->folder,
                g->base_version, g->update_version, g->name, g->version, g->running ? " running" : "",
                g->s2_edition ? " +S2E" : "", g->on_card ? " card" : "", g->dlc_count);
    }
    qsort(list->items, (size_t)list->count, sizeof(Game), compareGames);
}

void gamesFree(GameList *list)
{
    for (int i = 0; list->items && i < list->count; i++)
        free(list->items[i].icon);
    free(list->items);
    memset(list, 0, sizeof(*list));
}

Game *gamesFind(GameList *list, const char *folder)
{
    for (int i = 0; i < list->count; i++)
        if (!strcasecmp(list->items[i].folder, folder))
            return &list->items[i];
    return NULL;
}

// Known build IDs, for games whose code KaiMods may not be able to read.
static const struct {
    const char *folder;
    const char *version;
    const char *build_id;
} KNOWN[] = {
    // TotK (the Switch 1 game: its Switch 2 Edition runs as 04... with code of its own).
    // 1.0.0 and 1.2.0 from dumps; the others from mods' code patches for every version,
    // whose patches for those two name the same builds.
    {"0100f2c0115b6000", "1.0.0", "082CE09B06E33A123CB1E2770F5F9147709033DB"},
    {"0100f2c0115b6000", "1.1.0", "D5AD6AC71EF53E3E52417C1B81DBC9B4142AA3B3"},
    {"0100f2c0115b6000", "1.1.1", "168DD518D925C7A327677286E72FEDA833314919"},
    {"0100f2c0115b6000", "1.1.2", "9A10ED9435C06733DA597D8094D9000AB5D3EE60"},
    {"0100f2c0115b6000", "1.2.0", "6F32C68DD3BC7D77AA714B80E92A096A737CDA77"},
    {"0100f2c0115b6000", "1.2.1", "9B4E43650501A4D4489B4BBFDB740F26AF3CF850"},
    {"0100f2c0115b6000", "1.4.0", "6265F94D606242CE730EF721A8037DDA8E4BFC63"},
    {"0100f2c0115b6000", "1.4.1", "965EAB9CEB8EB867F747DA772022C95065C9B927"},
    {"0100f2c0115b6000", "1.4.2", "5CB42B1CF25469FB0635FD046453D843C18BC8AB"},
    {"0100f2c0115b6000", "1.4.3", "277178B7DBA1B6D4949A84778D4ABC58B31B34F5"},
};

void gamesBuildId(Game *g)
{
    if (g->build_id[0])
        return;
    // A KaiMods (or GameDump) dump of this game, made for the version it has now.
    static DumpInfo dumped;
    if (dumpInfoLoad(g->program_id, &dumped) && dumped.build_id[0] && !strcmp(dumped.code_version, g->version))
        strCopy(g->build_id, sizeof(g->build_id), dumped.build_id);
    for (size_t i = 0; !g->build_id[0] && i < sizeof(KNOWN) / sizeof(KNOWN[0]); i++)
        if (!strcasecmp(KNOWN[i].folder, g->folder) && !strcmp(KNOWN[i].version, g->version))
            strCopy(g->build_id, sizeof(g->build_id), KNOWN[i].build_id);
    if (!g->build_id[0] && !g->switch2)
        dumpReadBuildId(g, g->build_id, sizeof(g->build_id));
    if (g->build_id[0])
        gamesRemember(g);
    logLine("games: build ID of %s: %s", g->folder, g->build_id[0] ? g->build_id : "unknown");
}

void gamesRemember(const Game *g)
{
    static Ini ini;
    char rel[128], path[KM_PATH_MAX];
    snprintf(rel, sizeof(rel), "kaihen/mods/%s/game.ini", g->folder);
    kmSdPath(path, sizeof(path), rel);
    iniLoad(&ini, path);
    iniSet(&ini, "name", g->name);
    iniSet(&ini, "version", g->version);
    if (g->build_id[0])
        iniSet(&ini, "build_id", g->build_id);
    iniSave(&ini, path);
}

#endif
