// Checks that GameBanana still answers the way KaiMods reads it, with the
// app's own addresses and parsers, and that every mod and file in KaiMods'
// catalog is still there:
//   livecheck urls [catalog folder]          prints "name<TAB>url" for each request
//   livecheck parse <dir> [catalog folder]   reads the answers saved as <dir>/<name>.json
// (the requests are made on the PC in between; see the Makefile's live target).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "convert.h"
#include "db.h"
#include "util.h"

#define TOTK "0100f2c0115b6000"
#define ER "0400f5802371e000"

static int g_failed;

#define EXPECT(cond, ...)                                                                                              \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            g_failed++;                                                                                                \
            printf("  FAILED: ");                                                                                      \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

static Catalog g_cat;

static void urls(void)
{
    char url[DB_URL_MAX];
    gbListUrl(url, sizeof(url), dbGameBananaId(TOTK), "Generic_MostDownloaded", 1, 20, 0);
    printf("gb_list\t%s\n", url);
    gbSearchUrl(url, sizeof(url), dbGameBananaId(TOTK), "rocket", 1);
    printf("gb_search\t%s\n", url);
    gbListUrl(url, sizeof(url), dbGameBananaId(ER), "Generic_MostLiked", 1, 20, 0);
    printf("gb_er_list\t%s\n", url);
    gbGameSearchUrl(url, sizeof(url), "Super Mario Odyssey");
    printf("gb_games\t%s\n", url);
    gbFileUrl(url, sizeof(url), 1463517);
    printf("gb_file\t%s\n", url);
    for (int i = 0; i < g_cat.count; i++) {
        gbProfileUrl(url, sizeof(url), g_cat.mods[i].mod.id);
        printf("gb_mod_%d\t%s\n", g_cat.mods[i].mod.id, url);
    }
}

static char *load(const char *dir, const char *name, size_t *size)
{
    char path[KM_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s.json", dir, name);
    char *json = fileRead(path, 32 << 20, size);
    EXPECT(json, "%s wasn't saved", path);
    return json;
}

static void list(const char *dir, const char *name)
{
    size_t size = 0;
    char *json = load(dir, name, &size);
    if (!json)
        return;
    static DbMod mods[40];
    int count = 0, total = 0;
    bool ok = gbParseList(json, size, mods, 40, &count, &total);
    free(json);
    printf("%s: %s, %d of %d\n", name, ok ? "parsed" : "NOT PARSED", count, total);
    EXPECT(ok && count > 0 && total >= count, "%s: no mods", name);
    for (int i = 0; i < count && i < 3; i++)
        printf("  %-50.50s by %-16.16s %6lld likes  thumb %s\n", mods[i].name, mods[i].author, mods[i].likes,
               mods[i].thumb_url[0] ? "yes" : "NO");
    for (int i = 0; i < count; i++)
        EXPECT(mods[i].id > 0 && mods[i].name[0], "%s: entry %d has no id or name", name, i);
}

static void parse(const char *dir)
{
    list(dir, "gb_list");
    list(dir, "gb_search");
    list(dir, "gb_er_list");
    size_t size = 0;
    char *json = load(dir, "gb_games", &size);
    if (json) {
        char game[96] = "";
        int id = gbParseGameSearch(json, size, game, sizeof(game));
        printf("gb_games: %d (%s)\n", id, game);
        EXPECT(id > 0, "the game search found nothing");
        free(json);
    }
    json = load(dir, "gb_file", &size);
    if (json) {
        char **paths;
        int count;
        bool ok = gbParseFileTree(json, size, &paths, &count);
        printf("gb_file: %s, %d paths\n", ok ? "parsed" : "NOT PARSED", count);
        EXPECT(ok && count == 37, "the file's contents list changed");
        if (ok)
            dbPathsFree(paths, count);
        free(json);
    }
    int gone = 0;
    for (int i = 0; i < g_cat.count; i++) {
        const CatMod *c = &g_cat.mods[i];
        char name[32];
        snprintf(name, sizeof(name), "gb_mod_%d", c->mod.id);
        json = load(dir, name, &size);
        if (!json)
            continue;
        static DbProfile p;
        bool ok = gbParseProfile(json, size, "1.0.0", &p);
        free(json);
        EXPECT(ok, "%s (%d): the page didn't parse", c->mod.name, c->mod.id);
        for (int k = 0; ok && k < c->file_count; k++) {
            bool found = false;
            for (int f = 0; f < p.file_count; f++)
                found |= p.files[f].id == c->files[k].id;
            if (!found) {
                gone++;
                printf("  gone: %s (%d), file %d %s\n", c->mod.name, c->mod.id, c->files[k].id, c->files[k].name);
            }
        }
    }
    printf("catalog: %d mods checked, %d files gone\n", g_cat.count, gone);
    EXPECT(gone == 0, "%d catalog files are no longer on GameBanana", gone);
    printf("\n%s (%d failed)\n", g_failed ? "FAILED" : "all good", g_failed);
}

int main(int argc, char **argv)
{
    bool want_urls = argc >= 2 && !strcmp(argv[1], "urls");
    bool want_parse = argc >= 3 && !strcmp(argv[1], "parse");
    if (!want_urls && !want_parse) {
        fprintf(stderr, "usage: livecheck urls [catalog] | livecheck parse <dir> [catalog]\n");
        return 2;
    }
    const char *catalog = argc > (want_urls ? 2 : 3) ? argv[want_urls ? 2 : 3] : "../romfs/catalog";
    if (!dbCatalogLoad(catalog, TOTK, "1.0.0", &g_cat))
        fprintf(stderr, "no TotK 1.0.0 catalog in %s\n", catalog);
    if (want_urls)
        urls();
    else
        parse(argv[2]);
    dbCatalogFree(&g_cat);
    return g_failed ? 1 : 0;
}
