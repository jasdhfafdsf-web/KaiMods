// The mod database: GameBanana's answers (saved in fixtures/), how files are
// matched to the game's version, what's inside them, and KaiMods' catalogs.
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "convert.h"
#include "db.h"
#include "mods.h"
#include "json.h"
#include "util.h"

static char *fixture(const char *name, size_t *size)
{
    char path[256];
    snprintf(path, sizeof(path), "fixtures/%s", name);
    char *data = fileRead(path, 8 << 20, size);
    CHECK(data != NULL);
    return data;
}

static int fileIndex(const DbProfile *p, int id)
{
    for (int i = 0; i < p->file_count; i++)
        if (p->files[i].id == id)
            return i;
    return -1;
}

static void testProfiles(void)
{
    static DbProfile p;
    size_t size;
    char *json = fixture("gb_mod_443760.json", &size);
    CHECK(gbParseProfile(json, size, "1.0.0", &p));
    CHECK(p.mod.id == 443760 && !strcmp(p.mod.name, "Zonai Devices Last Longer"));
    CHECK_STR(p.mod.author, "HylianLZ");
    CHECK(p.file_count == 6);
    int best = dbBestFile(&p);
    CHECK(best >= 0 && p.files[best].id == 1463517 && p.files[best].fit == FIT_EXACT);
    CHECK(strstr(p.text, "5.4 million") != NULL && !strchr(p.text, '<'));
    CHECK(p.image_count > 0 && !strncmp(p.images[0], "https://images.gamebanana.com/", 30));
    CHECK(!strncmp(p.files[0].url, "https://gamebanana.com/dl/", 26));
    CHECK(p.files[0].usable == USE_UNCHECKED);
    // Another version: v1.2.1's file fits exactly then.
    CHECK(gbParseProfile(json, size, "1.2.1", &p));
    best = dbBestFile(&p);
    CHECK(best >= 0 && p.files[best].id == 1463516);
    free(json);

    json = fixture("gb_mod_443924.json", &size);
    CHECK(gbParseProfile(json, size, "1.0.0", &p));
    best = dbBestFile(&p);
    CHECK(best >= 0 && p.files[best].id == 1463510);
    free(json);

    json = fixture("gb_mod_446995.json", &size);  // "All Game Update Versions"
    CHECK(gbParseProfile(json, size, "1.0.0", &p));
    int base = fileIndex(&p, 997373);
    CHECK(base >= 0 && p.files[base].fit == FIT_ALL);
    best = dbBestFile(&p);
    CHECK(best >= 0 && p.files[best].fit <= FIT_ALL);
    free(json);

    json = fixture("gb_mod_443839.json", &size);  // "Support for all versions 1.0.0 - v1.1.2"
    CHECK(gbParseProfile(json, size, "1.0.0", &p));
    int sages = fileIndex(&p, 1000073);
    CHECK(sages >= 0 && p.files[sages].fit == FIT_EXACT);
    CHECK(gbParseProfile(json, size, "1.1.1", &p));
    sages = fileIndex(&p, 1000073);
    CHECK(sages >= 0 && p.files[sages].fit == FIT_EXACT);  // Inside the range.
    free(json);

    json = fixture("gb_mod_557157.json", &size);  // A TKMM-only file, and two normal ones
    CHECK(gbParseProfile(json, size, "1.0.0", &p));
    int tkcl = fileIndex(&p, 1584175);
    CHECK(tkcl >= 0 && p.files[tkcl].fit == FIT_NEVER);
    best = dbBestFile(&p);
    CHECK(best >= 0 && p.files[best].id != 1584175);
    // A file that's no use is never the best one.
    for (int i = 0; i < p.file_count; i++)
        p.files[i].usable = USE_NO;
    CHECK(dbBestFile(&p) == -1);
    free(json);
}

static void testLists(void)
{
    static DbMod mods[60];
    int count = 0, total = 0;
    size_t size;
    char *json = fixture("gb_list.json", &size);
    CHECK(gbParseList(json, size, mods, 60, &count, &total));
    CHECK(count == 50 && total > 1000);
    CHECK(mods[0].id == 480138);
    CHECK(strstr(mods[0].thumb_url, "images.gamebanana.com") != NULL);
    CHECK(mods[0].likes > 0 && mods[0].category[0]);
    CHECK_STR(mods[0].category, "Visual Overhaul");  // Its top category (GameBanana's _aRootCategory).
    free(json);
    // The game's top categories (a saved answer): those with mods, the most first.
    json = fixture("gb_cats.json", &size);
    DbCategory cats[DB_CATEGORIES_MAX];
    int cat_count = 0;
    CHECK(gbParseCategories(json, size, cats, DB_CATEGORIES_MAX, &cat_count) && cat_count == 11);
    CHECK_STR(cats[0].name, "Models");
    CHECK(cats[0].id == 22388 && cats[0].count == 727);
    CHECK_STR(cats[1].name, "Effects");
    bool gameplay = false;
    for (int i = 0; i < cat_count; i++) {
        gameplay |= !strcmp(cats[i].name, "Gameplay") && cats[i].id == 22865 && cats[i].count == 153;
        if (i)
            CHECK(cats[i - 1].count >= cats[i].count);
    }
    CHECK(gameplay);
    CHECK(gbParseCategories(json, size, cats, 4, &cat_count) && cat_count == 4);
    free(json);
    const char *odd = "[{\"_idRow\":1,\"_sName\":\"Empty\",\"_nItemCount\":0},"
                      "{\"_idRow\":2,\"_sName\":\"Old\",\"_nItemCount\":9,\"_bIsObsolete\":true},"
                      "{\"_idRow\":3,\"_sName\":\"Kept\",\"_nItemCount\":\"4\"}]";
    CHECK(gbParseCategories(odd, strlen(odd), cats, DB_CATEGORIES_MAX, &cat_count) && cat_count == 1);
    CHECK(cats[0].id == 3 && cats[0].count == 4);
    CHECK(!gbParseCategories("{}", 2, cats, DB_CATEGORIES_MAX, &cat_count) && cat_count == 0);
    char list_url[DB_URL_MAX];
    gbCategoriesUrl(list_url, sizeof(list_url), 7617);
    CHECK_STR(list_url, "https://gamebanana.com/apiv11/Mod/Categories?_idGameRow=7617&_sSort=a_to_z&_bShowEmpty=true");
    gbListUrl(list_url, sizeof(list_url), 7617, "Generic_MostDownloaded", 2, 20, 22865);
    CHECK_STR(list_url, "https://gamebanana.com/apiv11/Mod/Index?_nPage=2&_nPerpage=20&_aFilters%5BGeneric_Game%5D=7617"
                        "&_sSort=Generic_MostDownloaded&_aFilters%5BGeneric_Category%5D=22865");
    gbListUrl(list_url, sizeof(list_url), 7617, "Generic_MostDownloaded", 1, 20, 0);
    CHECK(!strstr(list_url, "Generic_Category"));
    json = fixture("gb_search.json", &size);
    CHECK(gbParseList(json, size, mods, 60, &count, &total));
    CHECK(count >= 5);
    bool found = false;
    for (int i = 0; i < count; i++)
        found |= mods[i].id == 557157;
    CHECK(found);
    free(json);
    json = fixture("gb_games.json", &size);
    char name[100];
    CHECK(gbParseGameSearch(json, size, name, sizeof(name)) == 7617);
    // A site's game must be the game: Tears of the Kingdom isn't the Ocarina of Time remake.
    CHECK(!gameNameMatches("The Legend of Zelda: Tears of the Kingdom", "The Legend of Zelda: Ocarina of Time"));
    CHECK(!gameNameMatches("The Legend of Zelda", "The Legend of Zelda: Ocarina of Time"));
    CHECK(gameNameMatches("The Legend of Zelda Ocarina of Time", "The Legend of Zelda: Ocarina of Time"));
    CHECK(gameNameMatches("The Legend of Zelda: Tears of the Kingdom", "The Legend of Zelda: Tears of the Kingdom"));
    CHECK(gameNameMatches("Elden Ring", "ELDEN RING Tarnished Edition"));
    CHECK(!gameNameMatches("Kart Racing Deluxe", "Sky Islands Explorer"));
    CHECK_STR(name, "The Legend of Zelda: Tears of the Kingdom");
    free(json);
    char url[DB_URL_MAX];
    gbSearchUrl(url, sizeof(url), 7617, "zonai & rocket", 1);
    CHECK(strstr(url, "_sSearchString=zonai%20%26%20rocket") != NULL);
    gbFileUrl(url, sizeof(url), 1463517);
    CHECK_STR(url, "https://gamebanana.com/apiv11/File/1463517");
}

static bool hasPath(char **paths, int count, const char *path)
{
    for (int i = 0; i < count; i++)
        if (!strcmp(paths[i], path))
            return true;
    return false;
}

// What's inside a file, from GameBanana's list, through the converter.
static void testTrees(void)
{
    ConvGame totk = {"0100f2c0115b6000", "1.0.0", "082CE09B06E33A123CB1E2770F5F9147709033DB", NULL};
    static ConvPlan plan;
    char why[200];
    size_t size;
    char **paths;
    int count;
    char *json = fixture("gb_file_1463517.json", &size);  // Zonai Devices for 1.0.0: four parts
    CHECK(gbParseFileTree(json, size, &paths, &count));
    CHECK(count == 37);
    CHECK(hasPath(paths, count, "Ridiculous Rocket/romfs/Pack/Actor/SpObj_Rocket_A_01.pack.zs"));
    CHECK(hasPath(paths, count, "Zonai Devices Last Longer/romfs/Pack/Actor/SpObj_Cannon_A_01.pack.zs"));
    CHECK(convAnalyzePaths(paths, count, &totk, &plan));
    CHECK(plan.option_count == 4 && convUsable(&plan, why, sizeof(why)));
    convPickParts(&plan, "Zonai Devices Last Longer;Ridiculous Rocket");
    int chosen = 0;
    for (int i = 0; i < plan.option_count; i++)
        chosen += plan.options[i].selected;
    CHECK(chosen == 2);
    convPlanFree(&plan);
    dbPathsFree(paths, count);
    free(json);

    json = fixture("gb_file_1581292.json", &size);  // .pchtxt patches and romfs
    CHECK(gbParseFileTree(json, size, &paths, &count));
    CHECK(hasPath(paths, count, "Infinite Rocket Shield/exefs/100_InfiniteRocketShield.pchtxt"));
    CHECK(convAnalyzePaths(paths, count, &totk, &plan) && convUsable(&plan, why, sizeof(why)));
    CHECK(plan.options[0].kinds & MOD_KIND_IPS);
    convPlanFree(&plan);
    dbPathsFree(paths, count);
    free(json);

    json = fixture("gb_file_1584175.json", &size);  // a TotK Mod Manager package: nested, so nothing listed
    CHECK(gbParseFileTree(json, size, &paths, &count));
    CHECK(convAnalyzePaths(paths, count, &totk, &plan));
    CHECK(count == 0 && !convUsable(&plan, why, sizeof(why)) && strstr(why, "nothing"));
    convPlanFree(&plan);
    dbPathsFree(paths, count);
    free(json);

    // Made-up lists: PC files, replacement code, unsafe names, nothing usable.
    char *pc[] = {"mod/regulation.bin", "dinput8.dll", "readme.txt"};
    ConvGame er = {"0400f5802371e000", "1.0.1", "", NULL};
    CHECK(convAnalyzePaths(pc, 3, &er, &plan));
    CHECK(plan.skipped_pc == 1 && plan.pc_regulation);
    convPlanFree(&plan);
    char *code[] = {"UltraCam/exefs/subsdk9", "UltraCam/exefs/main.npdm"};
    CHECK(convAnalyzePaths(code, 2, &totk, &plan));
    CHECK(convUsable(&plan, why, sizeof(why)));  // kaiHEN can replace code now: the player decides.
    convPlanFree(&plan);
    char *bad[] = {"../../evil/romfs/a.zs", "/abs/romfs/b.zs", "docs/readme.txt", "folder/"};
    CHECK(convAnalyzePaths(bad, 4, &totk, &plan));
    CHECK(plan.option_count == 0 && !convUsable(&plan, why, sizeof(why)) && strstr(why, "nothing"));
    convPlanFree(&plan);
    const char *no_tree = "{\"_idRow\":1}";
    CHECK(!gbParseFileTree(no_tree, strlen(no_tree), &paths, &count) && count == 0);
}

static void testCatalog(void)
{
    static Catalog c;
    CHECK(dbCatalogLoad("fixtures/catalog", "0100f2c0115b6000", "1.0.0", &c));
    CHECK(c.count == 3);  // The mod without files isn't listed.
    CHECK_STR(c.version, "1.0.0");
    CHECK(c.mods[0].mod.id == 443760 && c.mods[0].pick && c.mods[0].file_count == 1);
    CHECK(c.mods[0].mod.downloads == 42709 && c.mods[0].updated == 1750604057);
    CHECK_STR(c.mods[0].files[0].parts, "Zonai Devices Last Longer;Ridiculous Rocket");
    CHECK(!c.mods[1].pick && c.mods[1].files[0].parts[0] == '\0');
    static DbProfile p;
    memset(&p, 0, sizeof(p));
    dbCatalogFiles(&c.mods[2], "1.0.0", &p);
    CHECK(p.file_count == 1 && p.files[0].id == 1581292 && p.files[0].usable == USE_OK);
    CHECK(p.files[0].fit == FIT_EXACT && !strcmp(p.files[0].made_for, "1.0.0"));
    CHECK_STR(p.files[0].url, "https://gamebanana.com/dl/1581292");
    CHECK_STR(p.files[0].skip, "romfs/");
    CHECK(dbBestFile(&p) == 0);
    dbCatalogFree(&c);
    CHECK(c.count == 0 && !c.mods);
    // Another version of the game, or an unknown one: no catalog.
    CHECK(!dbCatalogLoad("fixtures/catalog", "0100f2c0115b6000", "1.2.1", &c) && c.count == 0);
    CHECK(!dbCatalogLoad("fixtures/catalog", "0100f2c0115b6000", "", &c));
    CHECK(!dbCatalogLoad("fixtures/catalog", "0100aaaaaaaaa000", "1.0.0", &c));
    // A catalog for every version, with no mods: why there are none.
    CHECK(dbCatalogLoad("fixtures/catalog", "0400f5802371e000", "1.0.1", &c));
    CHECK(c.count == 0 && strstr(c.note, "PC mods"));
    dbCatalogFree(&c);
    // A catalog checked for several versions: each gets only its own files.
    CHECK(dbCatalogLoad("fixtures/catalog_versions", "0100f2c0115b6000", "1.2.0", &c));
    CHECK(c.count == 3);  // The mod with a file for 1.0.0 only isn't listed.
    CHECK_STR(c.version, "1.2.0");
    CHECK(c.mods[0].file_count == 1 && c.mods[0].files[0].id == 1463515 && c.mods[0].pick);
    CHECK(c.mods[1].file_count == 1 && c.mods[1].files[0].id == 997373);
    CHECK(c.mods[2].file_count == 1 && c.mods[2].files[0].id == 1581292 && !c.mods[2].files[0].skip[0]);
    dbCatalogFree(&c);
    CHECK(dbCatalogLoad("fixtures/catalog_versions", "0100f2c0115b6000", "1.0.0", &c));
    CHECK(c.count == 4 && c.mods[0].files[0].id == 1463517);
    CHECK_STR(c.mods[2].files[0].skip, "romfs/");
    CHECK(c.mods[3].file_count == 1 && c.mods[3].files[0].id == 1239006);
    dbCatalogFree(&c);
    // A version it wasn't checked for: no catalog (the live lists are used).
    CHECK(!dbCatalogLoad("fixtures/catalog_versions", "0100f2c0115b6000", "1.1.0", &c) && c.count == 0);
    CHECK(dbGameBananaId("0100f2c0115b6000") == 7617);
}

static void testText(void)
{
    char out[200];
    dbHtmlToText("A&amp;B<br>line<b>two</b> &#233;t&eacute; <ul><li>x</li><li>y</li></ul>end", out, sizeof(out));
    CHECK_STR(out, "A&B\nlinetwo \xC3\xA9t&eacute;\n\xE2\x80\xA2 x\n\xE2\x80\xA2 y\nend");
    char v[16];
    CHECK(dbFit("v1.0.0 (Finally, right?)", "zonai_devices_v100.7z", "1.0.0", v, sizeof(v)) == FIT_EXACT);
    CHECK(dbFit("v1.2.1", "x.7z", "1.0.0", v, sizeof(v)) == FIT_OTHER && !strcmp(v, "1.2.1"));
    CHECK(dbFit("For TotK v1.2.x", "nolootboxes-v3_0_0.zip", "1.0.0", v, sizeof(v)) == FIT_OTHER);
    CHECK(dbFit("", "unbreakable_v100_c8a7c.7z", "1.0.0", v, sizeof(v)) == FIT_EXACT);
    CHECK(dbFit("Base Defogger, All Game Update Versions", "a.zip", "1.0.0", v, sizeof(v)) == FIT_ALL);
    CHECK(dbFit("TKCL File for TKMM only", "a.zip", "1.0.0", v, sizeof(v)) == FIT_NEVER);
    CHECK(dbFit("", "a.tkcl", "1.0.0", v, sizeof(v)) == FIT_NEVER);
    CHECK(dbFit("Version 2.6.1", "ultracam.zip", "1.0.0", v, sizeof(v)) == FIT_UNKNOWN);
    CHECK(dbFit("For versions 1.1.0 to 1.2.1", "a.zip", "1.1.2", v, sizeof(v)) == FIT_EXACT);
    CHECK(dbFit("For versions 1.1.0 to 1.2.1", "a.zip", "1.0.0", v, sizeof(v)) == FIT_OTHER && !strcmp(v, "1.1.0"));
    // "All versions" as words, not "install" or "additionally" next to "version".
    CHECK(dbFit("Unbreakable version, additionally edits LifeParam", "a.zip", "1.0.0", v, sizeof(v)) == FIT_UNKNOWN);
    CHECK(dbFit("Only install one version to avoid conflicts", "a.rar", "1.0.0", v, sizeof(v)) == FIT_UNKNOWN);
    CHECK(dbFit("", "v2_double_the_durability_all_versions.zip", "1.0.0", v, sizeof(v)) == FIT_ALL);
    CHECK(dbFit("Compatible with any version", "a.zip", "1.0.0", v, sizeof(v)) == FIT_ALL);
    CHECK(dbFit("Works on every game version", "a.zip", "1.0.0", v, sizeof(v)) == FIT_ALL);
}

void testNet(void)
{
    testProfiles();
    testLists();
    testTrees();
    testCatalog();
    testText();
}
