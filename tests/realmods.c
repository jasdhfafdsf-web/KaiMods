// Installs the real KaiMods picks (the catalog's) the way the app does, from GameBanana files
// downloaded on the PC: the catalog says which file and which parts,
// libarchive unpacks it, the converter chooses the parts, builds the library
// mod, and the mod is turned on into a made-up SD card. Prints what each step
// did and what ends up in kaiHEN's folders, so the result can be checked by
// eye before it reaches the console.
//
//   realmods <folder with <file id>.bin downloads> [catalog folder]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "convert.h"
#include "db.h"
#include "log.h"
#include "mods.h"
#include "unpack.h"
#include "util.h"

#define ROOT "/tmp/kmreal"
#define TOTK "0100f2c0115b6000"
#define TOTK_BID "082CE09B06E33A123CB1E2770F5F9147709033DB"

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

static bool listOne(const char *full, const char *rel, long long size, void *user)
{
    (void)user;
    printf("    %-90s %9lld", rel, size);
    if (strEndsWithCase(rel, ".ips32") || strEndsWithCase(rel, ".ips")) {
        size_t n = 0;
        unsigned char *d = (unsigned char *)fileRead(full, 1 << 20, &n);
        printf("  ");
        for (size_t i = 0; d && i < n && i < 64; i++)
            printf("%02X", d[i]);
        free(d);
    }
    printf("\n");
    return true;
}

static bool counter(const char *full, const char *rel, long long size, void *user)
{
    (void)full, (void)rel, (void)size;
    (*(int *)user)++;
    return true;
}

static int filesIn(const char *dir)
{
    int n = 0;
    if (dirExists(dir))
        walkFiles(dir, counter, &n);
    return n;
}

// One install, as app.c's installFile and installTree do it, without the screens.
static bool install(const char *archive, const char *name, const char *author, const char *source,
                    const char *summary, const char *made_for, const char *parts, const char *skip,
                    const char *skip_why, bool select_all, char *slug, size_t slug_size)
{
    ConvGame cg = {TOTK, "1.0.0", TOTK_BID, NULL};
    char work[KM_PATH_MAX];
    snprintf(work, sizeof(work), ROOT "/sd/kaihen/mods/.work/%s", pathName(archive));
    removeTree(work);
    ArchiveStats stats;
    char msg[300];
    if (!archiveExtract(archive, work, NULL, NULL, &stats, msg, sizeof(msg))) {
        printf("  unpack failed: %s\n", msg);
        return false;
    }
    printf("  unpacked %d files, %lld bytes, %d left out\n", stats.files, stats.bytes, stats.skipped);
    static ConvPlan plan;
    if (!convAnalyze(work, &cg, &plan)) {
        printf("  analyze failed\n");
        return false;
    }
    char skipped[700];
    convSkippedText(&plan, skipped, sizeof(skipped));
    if (skipped[0])
        printf("  can't be used: %s\n", skipped);
    convPickParts(&plan, parts);
    if (select_all)
        for (int i = 0; i < plan.option_count; i++)
            plan.options[i].selected = true;
    printf("  parts (%d):\n", plan.option_count);
    for (int i = 0; i < plan.option_count; i++) {
        const ConvOption *o = &plan.options[i];
        printf("    [%c] %-45s %4d files %9lld bytes  version %-6s%s\n", o->selected ? 'x' : ' ', o->name, o->files,
               o->bytes, o->version_hint[0] ? o->version_hint : "-", o->matches_version ? " (yours)" : "");
    }
    for (int i = 0; i < plan.option_count; i++)
        for (int k = i + 1; k < plan.option_count; k++)
            if (convOptionsOverlap(&plan, i, k))
                printf("    clash: %s <-> %s\n", plan.options[i].name, plan.options[k].name);
    ConvInfo info = {name, author, "", summary, source, made_for, skip, skip_why};
    char notes[CONV_NOTES_MAX];
    bool ok = convBuild(work, &plan, &cg, &info, slug, slug_size, notes, sizeof(notes), msg, sizeof(msg));
    convPlanFree(&plan);
    removeTree(work);
    if (!ok) {
        printf("  build failed: %s\n", msg);
        return false;
    }
    printf("  library mod: %s\n  notes: %s\n", slug, notes[0] ? notes : "(none)");
    return true;
}

static Mod *findMod(ModList *list, const char *slug)
{
    for (int i = 0; i < list->count; i++)
        if (!strcmp(list->items[i].slug, slug))
            return &list->items[i];
    return NULL;
}

static bool turnOn(const char *slug)
{
    ModList list;
    if (!modsScan(TOTK, &list))
        return false;
    Mod *m = findMod(&list, slug);
    bool ok = false;
    if (m) {
        ModConflicts c;
        modFindConflicts(m, &c);
        for (int i = 0; i < c.count; i++)
            printf("  conflicts with: %s (%d files, e.g. %s)\n", c.names[i], c.shared_files, c.example);
        char msg[300];
        ok = modEnable(m, NULL, msg, sizeof(msg));
        modRefresh(m);
        printf("  turn on: %s%s%s, state %d, %d files\n", ok ? "ok" : "FAILED", msg[0] ? ": " : "", msg, m->state,
               m->files);
        ok = ok && m->state == MOD_ON;
    }
    modListFree(&list);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: realmods <downloads>\n");
        return 2;
    }
    const char *dl = argv[1];
    const char *catalog_dir = argc > 2 ? argv[2] : "../romfs/catalog";
    if (system("rm -rf " ROOT " && mkdir -p " ROOT "/sd") != 0)
        return 1;
    kmSetSdRoot(ROOT "/sd");
    logOpen();

    // The catalog's picks, with what it says about their files, as the app reads it.
    static Catalog cat;
    EXPECT(dbCatalogLoad(catalog_dir, TOTK, "1.0.0", &cat), "no catalog for 1.0.0 in %s", catalog_dir);
    int picks = 0;
    for (int i = 0; i < cat.count; i++) {
        const CatMod *c = &cat.mods[i];
        if (!c->pick)
            continue;
        picks++;
        static DbProfile profile;
        memset(&profile, 0, sizeof(profile));
        profile.mod = c->mod;
        dbCatalogFiles(c, "1.0.0", &profile);
        const DbFile *file = &profile.files[0];
        printf("\n== %s (GameBanana %d, file %d %s)\n", c->mod.name, c->mod.id, file->id, file->name);
        char path[KM_PATH_MAX];
        snprintf(path, sizeof(path), "%s/%d.bin", dl, file->id);
        EXPECT(fileExists(path), "%s wasn't downloaded", path);
        if (!fileExists(path))
            continue;
        char source[96], slug[MOD_SLUG_MAX];
        snprintf(source, sizeof(source), "gamebanana:%d:%d", c->mod.id, file->id);
        bool ok = install(path, c->mod.name, c->mod.author, source, c->mod.summary, file->made_for,
                          file->parts[0] ? file->parts : NULL, file->skip[0] ? file->skip : NULL,
                          file->skip_why[0] ? file->skip_why : NULL, false, slug, sizeof(slug));
        EXPECT(ok, "install failed");
        if (ok)
            EXPECT(turnOn(slug), "turning it on failed");
    }
    printf("\n%d picks in the catalog\n", picks);
    EXPECT(picks == 5, "expected the 5 picks");
    dbCatalogFree(&cat);

    // The same Unbreakable Equipment download with every part ticked: the
    // smaller parts are copies of files in the main one, so nothing clashes.
    printf("\n== Unbreakable Equipment, every part chosen\n");
    char path[KM_PATH_MAX], slug[MOD_SLUG_MAX];
    snprintf(path, sizeof(path), "%s/1463510.bin", dl);
    if (fileExists(path)) {
        bool ok = install(path, "Unbreakable (all parts)", "HylianLZ", "test", "", "1.0.0", NULL, NULL, NULL, true,
                          slug, sizeof(slug));
        EXPECT(ok, "install failed");
        char dir[KM_PATH_MAX];
        snprintf(dir, sizeof(dir), ROOT "/sd/kaihen/mods/" TOTK "/%s/romfs", slug);
        int files = filesIn(dir);
        printf("  %d romfs files in the mod\n", files);
        EXPECT(files == 194, "expected the 194 files of the main part, got %d", files);
    }

    // A download for a newer version (Zonai Devices for 1.4.1) on 1.0.0: what
    // the downgrade does, without a pick to choose its parts.
    printf("\n== Zonai Devices Last Longer, the 1.4.1 file on 1.0.0\n");
    snprintf(path, sizeof(path), "%s/1463514.bin", dl);
    if (fileExists(path)) {
        bool ok = install(path, "Zonai 1.4.1", "HylianLZ", "test", "", "1.4.1", NULL, NULL, NULL, false, slug,
                          sizeof(slug));
        EXPECT(ok, "install failed");
    }

    printf("\n== kaiHEN's folders after turning the picks on\n");
    walkFiles(ROOT "/sd/kaihen/contents", listOne, NULL);
    walkFiles(ROOT "/sd/kaihen/exefs_patches", listOne, NULL);
    int contents = filesIn(ROOT "/sd/kaihen/contents/" TOTK "/romfs");
    printf("  %d romfs files in contents/" TOTK "\n", contents);
    printf("\n== the library\n");
    char lib[KM_PATH_MAX];
    modsLibraryDir(TOTK, lib, sizeof(lib));
    walkFiles(lib, listOne, NULL);
    for (int i = 0; i < logCount(); i++)
        if (strstr(logGet(i), "convert:") || strstr(logGet(i), "mods:"))
            printf("log: %s\n", logGet(i));
    logClose();
    printf("\n%s (%d failed)\n", g_failed ? "FAILED" : "all good", g_failed);
    return g_failed ? 1 : 0;
}
