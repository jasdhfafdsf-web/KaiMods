// Nexus Mods: requests KaiMods builds and the answers it reads (saved in
// fixtures/ from the real API), and kaiHEN's kaihen.ini switch.
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "loader.h"
#include "nexus.h"
#include "json.h"
#include "util.h"

static char *nxFixture(const char *name, size_t *size)
{
    char path[256];
    snprintf(path, sizeof(path), "fixtures/%s", name);
    char *data = fileRead(path, 8 << 20, size);
    CHECK(data != NULL);
    return data;
}

// A body must be JSON, or the server answers 400.
static bool isJson(const char *text)
{
    JsonDoc *doc = jsonParse(text, strlen(text));
    jsonFree(doc);
    return doc != NULL;
}

static void testRequests(void)
{
    char body[4096];
    CHECK(nxModsBody(body, sizeof(body), "legendofzeldatearsofthekingdom", "", NX_SORT_ENDORSED, 0, 20, false, NULL));
    CHECK(isJson(body));
    CHECK(strstr(body, "\"gameDomainName\":[{\"value\":\"legendofzeldatearsofthekingdom\",\"op\":\"EQUALS\"}]"));
    CHECK(strstr(body, "{\"endorsements\":{\"direction\":\"DESC\"}}"));
    CHECK(strstr(body, "\"adultContent\":[{\"value\":false"));
    CHECK(!strstr(body, "\"name\":[{"));  // No search: no name filter.
    // A search: quotes and backslashes escaped, ordered by relevance.
    CHECK(nxModsBody(body, sizeof(body), "skyrim", "sw\"ord\\ 60", NX_SORT_DOWNLOADS, 40, 20, true, NULL));
    CHECK(isJson(body));
    CHECK(strstr(body, "\"value\":\"sw\\\"ord\\\\ 60\",\"op\":\"WILDCARD\""));
    CHECK(strstr(body, "relevance") && !strstr(body, "adultContent\":["));
    CHECK(strstr(body, "\"o\":40,\"c\":20"));
    CHECK(nxModsBody(body, sizeof(body), "x", NULL, NX_SORT_UPDATED, 0, 20, false, NULL) && strstr(body, "updatedAt"));
    CHECK(nxModsBody(body, sizeof(body), "x", NULL, NX_SORT_NEWEST, 0, 20, false, NULL) && strstr(body, "createdAt"));
    CHECK(!nxModsBody(body, 50, "x", NULL, 0, 0, 20, false, NULL));  // Too small: refused, not cut.
    // One category: by its name, as Nexus' filter takes it; every mod's category is asked for.
    CHECK(nxModsBody(body, sizeof(body), "eldenring", "", NX_SORT_ENDORSED, 0, 20, false, "User \"Interface\""));
    CHECK(isJson(body) && strstr(body, "\"categoryName\":[{\"value\":\"User \\\"Interface\\\"\",\"op\":\"EQUALS\"}]"));
    CHECK(strstr(body, "modCategory { name }"));
    CHECK(nxModsBody(body, sizeof(body), "eldenring", "", NX_SORT_ENDORSED, 0, 20, false, "") &&
          !strstr(body, "categoryName"));
    // The game's categories: its mods' facets (adult mods left out, as the lists leave them out).
    CHECK(nxCategoriesBody(body, sizeof(body), "eldenring") && isJson(body));
    CHECK(strstr(body, "facets: {categoryName: []}") && strstr(body, "\"value\":\"eldenring\"") &&
          strstr(body, "\"adultContent\":[{\"value\":false"));
    CHECK(!nxCategoriesBody(body, 40, "eldenring"));
    CHECK(nxModBody(body, sizeof(body), 5363, 3) && isJson(body));
    CHECK(strstr(body, "\"m\":\"3\",\"g\":\"5363\""));
    CHECK(nxGamesBody(body, sizeof(body), "Tears of the Kingdom") && isJson(body));
    CHECK(strstr(body, "\"value\":\"Tears of the Kingdom\""));

    char line[200];
    char ctl[] = {'a', '\n', 'b', '\t', 0};
    nxJsonEscape(ctl, line, sizeof(line));
    CHECK_STR(line, "a\\u000ab\\u0009");

    char headers[600];
    nxHeaders(headers, sizeof(headers), NULL);
    CHECK_STR(headers, "Application-Name: KaiMods\nApplication-Version: " KAIMODS_VERSION "\n");
    // A key can't add a header line of its own.
    nxHeaders(headers, sizeof(headers), "abc123==\r\nX-Evil: 1");
    CHECK(strstr(headers, "apikey: abc123==X-Evil1\n") != NULL);
    CHECK(!strstr(headers, "\r") && !strstr(headers, "X-Evil:"));

    nxDownloadLinkUrl(line, sizeof(line), "legendofzeldatearsofthekingdom", 3, 31);
    CHECK_STR(line, "https://api.nexusmods.com/v1/games/legendofzeldatearsofthekingdom/mods/3/files/31/download_link.json");
    nxModPageUrl(line, sizeof(line), "skyrim", 12);
    CHECK_STR(line, "https://www.nexusmods.com/skyrim/mods/12");
    CHECK_STR(nxSortName(NX_SORT_ENDORSED), "Most endorsed");
    CHECK_STR(nxSortName(NX_SORT_COUNT + 1), nxSortName(1));
    CHECK_STR(nxSortName(-1), nxSortName(NX_SORT_COUNT - 1));
}

static void testAnswers(void)
{
    size_t size;
    char *json = nxFixture("nx_games.json", &size);
    NxGame games[4];
    int count = 0;
    CHECK(nxParseGames(json, size, games, 4, &count) && count == 1);
    CHECK(games[0].id == 5363 && games[0].mods == 145);
    CHECK_STR(games[0].domain, "legendofzeldatearsofthekingdom");
    CHECK_STR(games[0].name, "The Legend of Zelda: Tears of the Kingdom");
    free(json);

    json = nxFixture("nx_mods.json", &size);
    DbMod *mods = calloc(20, sizeof(DbMod));
    int total = 0;
    CHECK(nxParseMods(json, size, mods, 20, &count, &total));
    CHECK(count == 20 && total == 145);
    CHECK(mods[0].id == 3 && mods[0].likes == 305 && mods[0].downloads == 17154);
    CHECK_STR(mods[0].name, "Awakened Master Sword");
    CHECK_STR(mods[0].author, "SilverEzredes");
    CHECK_STR(mods[0].version, "1.0.2");
    CHECK(strStartsWithCase(mods[0].thumb_url, "https://staticdelivery.nexusmods.com/mods/5363/images/thumbnails/3/"));
    CHECK(mods[1].id == 34);
    // Fewer slots than mods: the first ones.
    CHECK(nxParseMods(json, size, mods, 3, &count, &total) && count == 3);
    free(mods);
    free(json);

    json = nxFixture("nx_mod_3.json", &size);
    DbProfile *p = calloc(1, sizeof(DbProfile));
    CHECK(nxParseProfile(json, size, "legendofzeldatearsofthekingdom", "1.2.1", p));
    CHECK(p->mod.id == 3);
    CHECK_STR(p->page_url, "https://www.nexusmods.com/legendofzeldatearsofthekingdom/mods/3");
    CHECK(p->image_count == 1);
    // Main file first, then optional ones newest first, old versions last.
    static const int order[] = {3, 36, 35, 34, 33, 32, 31, 16, 15, 14, 13, 5, 4};
    CHECK(p->file_count == (int)(sizeof(order) / sizeof(order[0])));
    for (int i = 0; i < p->file_count && i < (int)(sizeof(order) / sizeof(order[0])); i++)
        CHECK(p->files[i].id == order[i]);
    CHECK_STR(p->files[0].tag, "Main");
    CHECK_STR(p->files[1].tag, "Optional");
    CHECK_STR(p->files[12].tag, "Old");
    CHECK_STR(p->files[0].name, "Master Sword - Glow-3-1-0-0-1684432806.rar");
    CHECK(p->files[0].size == 1118);
    CHECK_STR(p->files[0].url, "nexus:legendofzeldatearsofthekingdom:3:3");
    CHECK(strstr(p->files[0].description, "Master Sword - Glow") != NULL);
    CHECK(p->files[0].usable == USE_UNCHECKED);
    // BBCode gone, entities decoded, pictures dropped.
    CHECK(!strstr(p->text, "[size") && !strstr(p->text, "[/color]") && !strstr(p->text, "imgur"));
    CHECK(strstr(p->text, ">>_CHANGELOG") != NULL);
    CHECK(strstr(p->text, "atmosphere\\contents\\0100F2C0115B6000") != NULL);
    CHECK(strstr(p->text, "\xE2\x80\xA2 Initial release.") != NULL);
    free(json);

    // Categories (saved answers): Elden Ring's ten biggest, the most mods first; Tears of the Kingdom's one.
    json = nxFixture("nx_cats_er.json", &size);
    DbCategory cats[DB_CATEGORIES_MAX];
    CHECK(nxParseCategories(json, size, cats, DB_CATEGORIES_MAX, &count) && count == 10);
    CHECK_STR(cats[0].name, "Armour");
    CHECK(cats[0].count == 2046 && cats[0].id == 0);
    CHECK_STR(cats[1].name, "Gameplay");
    CHECK_STR(cats[9].name, "Magic");
    for (int i = 1; i < count; i++)
        CHECK(cats[i - 1].count >= cats[i].count);
    CHECK(nxParseCategories(json, size, cats, 3, &count) && count == 3);
    free(json);
    json = nxFixture("nx_cats.json", &size);
    CHECK(nxParseCategories(json, size, cats, DB_CATEGORIES_MAX, &count) && count == 1);
    CHECK_STR(cats[0].name, "Miscellaneous");
    free(json);
    CHECK(!nxParseCategories("{\"data\":null}", 13, cats, DB_CATEGORIES_MAX, &count) && count == 0);
    // A list asked for one category: each mod's category comes with it.
    json = nxFixture("nx_mods_gameplay.json", &size);
    DbMod *some = calloc(20, sizeof(DbMod));
    CHECK(some && nxParseMods(json, size, some, 20, &count, &total) && count == 5 && total == 1686);
    for (int i = 0; some && i < count; i++)
        CHECK_STR(some[i].category, "Gameplay");
    free(some);
    free(json);

    // A mod that isn't there: errors and no data.
    const char *missing = "{\"errors\":[{\"message\":\"Could not find mod\"}],\"data\":null}";
    CHECK(!nxParseProfile(missing, strlen(missing), "x", "1.0.0", p));
    CHECK(!nxParseMods(missing, strlen(missing), NULL, 0, &count, &total) && count == 0);
    CHECK(!nxParseMods("not json", 8, NULL, 0, &count, NULL));
    free(p);

    const char *link = "[{\"name\":\"Nexus CDN\",\"short_name\":\"Nexus CDN\",\"URI\":\"https://cf-files.nexusmods.com/x.rar?md5=1\"}]";
    char url[DB_URL_MAX];
    CHECK(nxParseDownloadLink(link, strlen(link), url, sizeof(url)));
    CHECK_STR(url, "https://cf-files.nexusmods.com/x.rar?md5=1");
    const char *http = "[{\"URI\":\"http://insecure/x\"}]";
    CHECK(!nxParseDownloadLink(http, strlen(http), url, sizeof(url)));
    const char *refused = "{\"code\":403,\"message\":\"You don't have permission to get download links\"}";
    CHECK(!nxParseDownloadLink(refused, strlen(refused), url, sizeof(url)));

    const char *user = "{\"user_id\":1,\"key\":\"k\",\"name\":\"Player\",\"is_premium\":true,\"is_supporter\":false}";
    char name[64];
    bool premium = false;
    CHECK(nxParseUser(user, strlen(user), name, sizeof(name), &premium) && premium);
    CHECK_STR(name, "Player");
    const char *free_user = "{\"name\":\"Free\",\"is_premium\":false}";
    CHECK(nxParseUser(free_user, strlen(free_user), name, sizeof(name), &premium) && !premium);
    const char *bad = "{\"message\":\"Please provide a valid API Key\"}";
    CHECK(!nxParseUser(bad, strlen(bad), name, sizeof(name), &premium));
}

static void testBbcode(void)
{
    char out[300];
    nxBbcodeToText("[b]Bold[/b] [url=https://x]link[/url]<br />[list][*]one[*]two[/list]after", out, sizeof(out));
    CHECK_STR(out, "Bold link\n\xE2\x80\xA2 one\n\xE2\x80\xA2 two\nafter");
    // Brackets that aren't tags stay.
    nxBbcodeToText("Press [ZR] to fire [1.2.1]", out, sizeof(out));
    CHECK_STR(out, "Press [ZR] to fire [1.2.1]");
    nxBbcodeToText("[img]https://a/b.png[/img]x[youtube]abc[/youtube]y", out, sizeof(out));
    CHECK_STR(out, "xy");
    nxBbcodeToText("[unclosed", out, sizeof(out));
    CHECK_STR(out, "[unclosed");
    nxBbcodeToText("", out, sizeof(out));
    CHECK_STR(out, "");
    char tiny[4];
    nxBbcodeToText("[b]abcdef[/b]", tiny, sizeof(tiny));
    CHECK_STR(tiny, "abc");
}

static void testKaihenIni(void)
{
    CHECK(loaderIniEnabled(NULL) == -1);
    CHECK(loaderIniEnabled("") == -1);
    CHECK(loaderIniEnabled("[layeredfs]\nenabled = 0\n") == 0);
    CHECK(loaderIniEnabled("[layeredfs]\r\nenabled=1\r\n") == 1);
    CHECK(loaderIniEnabled("[other]\nenabled = 0\n[LayeredFS]\n ; note\n Enabled = 0 \n") == 0);
    CHECK(loaderIniEnabled("[other]\nenabled = 0\n") == -1);  // Another section's key.

    char *t = loaderIniSetEnabled(NULL, false);
    CHECK(t && loaderIniEnabled(t) == 0);
    free(t);
    // Everything else stays as it was.
    const char *ini = "; kaiHEN\n[general]\nlog = 1\n[layeredfs]\nenabled = 1\nother = 5\n[cheats]\nenabled = 1\n";
    t = loaderIniSetEnabled(ini, false);
    CHECK(t && loaderIniEnabled(t) == 0);
    CHECK(t && strstr(t, "; kaiHEN\n[general]\nlog = 1\n[layeredfs]\n") && strstr(t, "other = 5\n"));
    CHECK(t && strstr(t, "[cheats]\nenabled = 1\n"));
    char *back = t ? loaderIniSetEnabled(t, true) : NULL;
    CHECK(back && !strcmp(back, ini));
    free(back);
    free(t);
    // A section with no key gets one; a file with no section gets both.
    t = loaderIniSetEnabled("[layeredfs]\nother = 2\n", false);
    CHECK(t && loaderIniEnabled(t) == 0 && strstr(t, "other = 2"));
    free(t);
    t = loaderIniSetEnabled("[general]\nlog = 1", true);
    CHECK(t && loaderIniEnabled(t) == 1 && strstr(t, "[general]\nlog = 1\n"));
    free(t);
}

void testNexus(void)
{
    testRequests();
    testAnswers();
    testBbcode();
    testKaihenIni();
}
