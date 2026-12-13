// Sorting mods into the ones that work with kaiHEN and the ones that don't:
// real GameBanana and Nexus answers for Tears of the Kingdom (fixtures/),
// served by a stand-in network, through the background checker.
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "checker.h"
#include "compat.h"
#include "image.h"
#include "json.h"
#include "util.h"

// ---------------------------------------------------------------- the network, from fixtures

struct NetClient {
    int unused;
};

static int g_requests;

NetClient *netClientOpen(void)
{
    return calloc(1, sizeof(NetClient));
}

void netClientClose(NetClient *c)
{
    free(c);
}

void netClientSetCancel(NetClient *c, const volatile bool *cancel)
{
    (void)c;
    (void)cancel;
}

void netResponseFree(NetResponse *r)
{
    free(r->data);
    r->data = NULL;
}

bool netFetchTextEx(NetClient *c, const char *url, const char *post_json, const char *headers, size_t max_bytes,
                    NetResponse *out)
{
    (void)c;
    memset(out, 0, sizeof(*out));
    __atomic_add_fetch(&g_requests, 1, __ATOMIC_SEQ_CST);
    char name[128] = "";
    int id = 0;
    const char *at;
    if (post_json && strstr(post_json, "modFiles("))
        snprintf(name, sizeof(name), "nx_files.json");
    else if (strstr(url, "/Mod/Multi"))
        snprintf(name, sizeof(name), "gb_multi.json");
    else if ((at = strstr(url, "/File/")) && sscanf(at, "/File/%d", &id) == 1)
        snprintf(name, sizeof(name), "gb_file_%d.json", id);
    else if (strstr(url, "/files.json") && headers && strstr(headers, "apikey: goodkey"))
        snprintf(name, sizeof(name), "nx_filelist_3.json");
    else if (strstr(url, "file-metadata.nexusmods.com"))
        snprintf(name, sizeof(name), "nx_preview_3.json");
    char path[256];
    snprintf(path, sizeof(path), "fixtures/%s", name);
    out->data = name[0] ? fileRead(path, max_bytes, &out->size) : NULL;
    out->status = out->data ? 200 : (strstr(url, "/files.json") ? 401 : 404);
    if (!out->data)
        snprintf(out->error, sizeof(out->error), "HTTP %ld", out->status);
    return out->data != NULL;
}

bool netFetchText(NetClient *c, const char *url, const char *post_json, size_t max_bytes, NetResponse *out)
{
    return netFetchTextEx(c, url, post_json, NULL, max_bytes, out);
}

// ---------------------------------------------------------------- checks

static const char *verdictOf(Site site, int id, Compat *v)
{
    static char why[200];
    for (int i = 0; i < 3000; i++) {  // Up to 30 seconds.
        if (checkerGet(site, id, v, why, sizeof(why)))
            return why;
        usleep(10000);
    }
    *v = COMPAT_UNCHECKED;
    return "(timed out)";
}

static void testWords(void)
{
    char why[200];
    CHECK(compatOfText("The True Ultimate Starter Save", "", why, sizeof(why)) == COMPAT_UNLIKELY);
    CHECK(compatOfText("Save File", "Download. Extract. Enjoy!!", why, sizeof(why)) == COMPAT_UNLIKELY);
    CHECK(compatOfText("BOTWAndTOTKSaveEditor0.9-55-0-9.exe", "", why, sizeof(why)) == COMPAT_UNLIKELY);
    CHECK(compatOfText("Reshade Of All Time", "", why, sizeof(why)) == COMPAT_UNLIKELY);
    CHECK(compatOfText("TotK Tools Mod Manager", "", why, sizeof(why)) == COMPAT_UNLIKELY);
    CHECK(compatOfText("x.tkcl", "", why, sizeof(why)) == COMPAT_UNLIKELY);
    CHECK(compatOfText("No Decayed Weapons", "Drop the romfs folder in atmosphere/contents", why, sizeof(why)) ==
          COMPAT_LIKELY);
    CHECK(compatOfText("No Fog", "Works on Yuzu and Switch", why, sizeof(why)) == COMPAT_LIKELY);
    CHECK(compatOfText("Mod", "Merge it with TKMM", why, sizeof(why)) == COMPAT_UNLIKELY);
    CHECK(compatOfText("Mod", "Nothing to say", why, sizeof(why)) == COMPAT_UNCHECKED);
    // Words inside other words don't count.
    CHECK(compatOfText("Saved Hyrule", "", why, sizeof(why)) == COMPAT_UNCHECKED);
    CHECK(compatOfText("Unsaved", "", why, sizeof(why)) == COMPAT_UNCHECKED);
    // "Not a ..." doesn't count either.
    CHECK(compatOfText("Better Fog  (Not a Reshade)", "romfs", why, sizeof(why)) == COMPAT_LIKELY);
    CHECK(compatOfText("Mod", "No TKMM needed: drop it in your mods folder on Switch", why, sizeof(why)) ==
          COMPAT_LIKELY);

    CHECK(compatArea(COMPAT_WORKS) == AREA_WORKS && compatArea(COMPAT_LIKELY) == AREA_WORKS);
    CHECK(compatArea(COMPAT_NO) == AREA_NO && compatArea(COMPAT_OTHER) == AREA_NO);
    CHECK(compatArea(COMPAT_UNCHECKED) == AREA_CHECKING);
    CHECK(compatBetter(COMPAT_NO, COMPAT_WORKS) == COMPAT_WORKS);
    CHECK(compatBetter(COMPAT_OTHER, COMPAT_NO) == COMPAT_OTHER);
    CHECK(compatBetter(COMPAT_WORKS, COMPAT_LIKELY) == COMPAT_WORKS);
}

static void testPaths(void)
{
    ConvGame g;
    memset(&g, 0, sizeof(g));
    strCopy(g.folder, sizeof(g.folder), "0100f2c0115b6000");
    strCopy(g.version, sizeof(g.version), "1.2.1");
    char why[200];
    char *romfs[] = {"MyMod/romfs/Pack/Actor/A.pack.zs", "MyMod/readme.txt"};
    CHECK(compatOfPaths(romfs, 2, &g, why, sizeof(why)) == COMPAT_WORKS);
    char *atmos[] = {"atmosphere/contents/0100F2C0115B6000/exefs/main.npdm",
                     "atmosphere/contents/0100F2C0115B6000/romfs/UI/Font.bfarc"};
    CHECK(compatOfPaths(atmos, 2, &g, why, sizeof(why)) == COMPAT_WORKS);
    char *pchtxt[] = {"60fps/exefs_patches/fps/082CE09B06E33A12.pchtxt"};
    CHECK(compatOfPaths(pchtxt, 1, &g, why, sizeof(why)) == COMPAT_WORKS);
    // A BCML package for Wii U (Cemu), as PS4 UI Complete's .bnp: big-endian files, Won't work.
    char *wiiu[] = {"rules.txt", "content/Pack/Bootup.pack", "content/Font/Font_US.sbfarc", "logs/packs.log",
                    "aoc/0010/Pack/AocMainField.pack"};
    CHECK(compatOfPaths(wiiu, 5, &g, why, sizeof(why)) == COMPAT_NO && strstr(why, "Wii U"));
    // The Switch one (BCML's Switch layout): works.
    char *bnp_nx[] = {"rules.txt", "01007EF00011E000/romfs/Pack/Bootup.pack"};
    CHECK(compatOfPaths(bnp_nx, 2, &g, why, sizeof(why)) == COMPAT_WORKS);
    // A Wii U title ID as a folder (a Cemu graphic pack's install): Won't work.
    char *wiiu_id[] = {"00050000101C9400/content/Actor/Pack/X.sbactorpack"};
    CHECK(compatOfPaths(wiiu_id, 1, &g, why, sizeof(why)) == COMPAT_NO && strstr(why, "Wii U"));
    // Words, when the contents can't be seen: Cemu alone is Wii U; with Switch it's fine.
    CHECK(compatOfText("PS4 UI", "If you've already changed Cemu's input settings...", why, sizeof(why)) ==
              COMPAT_UNLIKELY &&
          strstr(why, "Wii U"));
    CHECK(compatOfText("Better UI", "Works on Switch and Cemu.", why, sizeof(why)) == COMPAT_LIKELY);
    char *pc[] = {"Tool/Tool.exe", "Tool/lib.dll"};
    CHECK(compatOfPaths(pc, 2, &g, why, sizeof(why)) == COMPAT_NO && strstr(why, "PC"));
    char *tkcl[] = {"mod.tkcl"};
    CHECK(compatOfPaths(tkcl, 1, &g, why, sizeof(why)) == COMPAT_NO && strstr(why, "PC tool"));
    char *save[] = {"slot_00/progress.sav", "slot_00/caption.jpg"};
    CHECK(compatOfPaths(save, 2, &g, why, sizeof(why)) == COMPAT_NO);
    CHECK(compatOfPaths(NULL, 0, &g, why, sizeof(why)) == COMPAT_NO);

    char *paths_ = NULL;
    (void)paths_;
    size_t size;
    char *json = fileRead("fixtures/nx_preview_3.json", 1 << 20, &size);
    CHECK(json != NULL);
    char **paths = NULL;
    int count = 0;
    CHECK(json && nxParsePreview(json, size, &paths, &count) && count == 2);
    CHECK(count == 2 && !strcmp(paths[0], "Master Sword - Glow/romfs/Pack/Actor/Weapon_Sword_070.pack.zs"));
    dbPathsFree(paths, count);
    free(json);
    CHECK(!nxParsePreview("[]", 2, &paths, &count));
}

static void testGameBanana(void)
{
    // The 20 mods of GameBanana's list for Tears of the Kingdom, version 1.0.0.
    size_t size;
    char *json = fileRead("fixtures/gb_multi.json", 1 << 20, &size);
    CompatMod *mods = calloc(20, sizeof(CompatMod));
    int n = json && mods ? gbParseMultiFiles(json, size, mods, 20) : 0;
    CHECK(n == 20);
    CHECK(n && mods[0].mod_id == 480138 && mods[0].file_count >= 3 && mods[0].files[0].id == 1349811);
    free(json);

    char url[1024];
    int some[] = {1, 22, 333};
    gbMultiFilesUrl(url, sizeof(url), some, 3);
    CHECK_STR(url, "https://gamebanana.com/apiv11/Mod/Multi?_csvProperties=_idRow,_aFiles&_csvRowIds=1,22,333");

    CheckGame g;
    memset(&g, 0, sizeof(g));
    strCopy(g.folder, sizeof(g.folder), "0100f2c0115b6000");
    strCopy(g.version, sizeof(g.version), "1.0.0");
    checkerSetGame(SITE_GAMEBANANA, &g);
    int ids[20];
    for (int i = 0; i < n; i++)
        ids[i] = mods[i].mod_id;
    g_requests = 0;
    checkerAsk(SITE_GAMEBANANA, ids, n);
    int works = 0, no = 0, unknown = 0;
    for (int i = 0; i < n; i++) {
        Compat v;
        const char *why = verdictOf(SITE_GAMEBANANA, ids[i], &v);
        works += compatArea(v) == AREA_WORKS;
        no += compatArea(v) == AREA_NO;
        unknown += compatArea(v) == AREA_CHECKING;
        if (getenv("COMPAT_VERBOSE"))
            printf("  gb %d %-24s %s\n", ids[i], compatLabel(v), why);
    }
    printf("  GameBanana: %d work, %d don't, %d unknown (%d requests)\n", works, no, unknown, g_requests);
    Compat v;
    // Depths of the Kingdom: a TotK Mod Manager package only.
    verdictOf(SITE_GAMEBANANA, 578624, &v);
    CHECK(v == COMPAT_NO);
    // Zonai Devices: a file for 1.0.0.
    verdictOf(SITE_GAMEBANANA, 443760, &v);
    CHECK(v == COMPAT_WORKS);
    // Save files, said so.
    CHECK(strstr(verdictOf(SITE_GAMEBANANA, 445439, &v), "save") && v == COMPAT_NO);
    // GameBanana couldn't open it: not known, not "won't work".
    verdictOf(SITE_GAMEBANANA, 450989, &v);
    CHECK(v == COMPAT_UNCHECKED);
    CHECK(works >= 12 && no >= 5);

    // Seen before: from the SD card, without asking for the files' contents again.
    checkerStop();
    checkerSetGame(SITE_GAMEBANANA, &g);
    g_requests = 0;
    checkerAsk(SITE_GAMEBANANA, ids, n);
    for (int i = 0; i < n; i++)
        verdictOf(SITE_GAMEBANANA, ids[i], &v);
    printf("  GameBanana again: %d requests\n", g_requests);
    CHECK(g_requests <= 4);
    free(mods);
}

static void testNexusWords(void)
{
    CheckGame g;
    memset(&g, 0, sizeof(g));
    strCopy(g.folder, sizeof(g.folder), "0100f2c0115b6000");
    strCopy(g.version, sizeof(g.version), "1.2.1");
    g.nx_game_id = 5363;
    strCopy(g.nx_domain, sizeof(g.nx_domain), "legendofzeldatearsofthekingdom");
    checkerSetGame(SITE_NEXUS, &g);
    int ids[] = {3, 34, 93, 67, 55, 123, 27, 54, 2, 65, 7, 35, 86, 96, 88, 94, 122, 77, 26, 49};
    int n = (int)(sizeof(ids) / sizeof(ids[0]));
    checkerAsk(SITE_NEXUS, ids, n);
    int works = 0, no = 0, unknown = 0;
    for (int i = 0; i < n; i++) {
        Compat v;
        const char *why = verdictOf(SITE_NEXUS, ids[i], &v);
        works += compatArea(v) == AREA_WORKS;
        no += compatArea(v) == AREA_NO;
        unknown += compatArea(v) == AREA_CHECKING;
        if (getenv("COMPAT_VERBOSE"))
            printf("  nx %d %-24s %s\n", ids[i], compatLabel(v), why);
    }
    printf("  Nexus by words: %d work, %d don't, %d unknown\n", works, no, unknown);
    Compat v;
    verdictOf(SITE_NEXUS, 34, &v);  // The True Ultimate Starter Save
    CHECK(v == COMPAT_UNLIKELY);
    verdictOf(SITE_NEXUS, 2, &v);  // Reshade Of All Time
    CHECK(v == COMPAT_UNLIKELY);
    verdictOf(SITE_NEXUS, 122, &v);  // TotK Tools Mod Manager
    CHECK(v == COMPAT_UNLIKELY);
    verdictOf(SITE_NEXUS, 54, &v);  // No Decayed Weapons: "romfs"
    CHECK(v == COMPAT_LIKELY);
    verdictOf(SITE_NEXUS, 27, &v);  // Better Fog (Not a Reshade)
    CHECK(v == COMPAT_LIKELY);
    CHECK(works >= 10);

    // With an API key: mod 3's file contents are looked into.
    strCopy(g.nx_key, sizeof(g.nx_key), "goodkey");
    checkerSetGame(SITE_NEXUS, &g);
    checkerAsk(SITE_NEXUS, ids, 1);
    char why[200];
    strCopy(why, sizeof(why), verdictOf(SITE_NEXUS, 3, &v));
    CHECK(v == COMPAT_WORKS);
    if (getenv("COMPAT_VERBOSE"))
        printf("  nx 3 with a key: %s %s\n", compatLabel(v), why);
}

static void testWebp(void)
{
    // Nexus sends its pictures as WebP, whatever their address says.
    size_t size;
    char *data = fileRead("fixtures/nx_thumb.webp", 1 << 20, &size);
    Image img;
    CHECK(data && imageDecode(data, size, 192, 108, 8, &img));
    CHECK(img.pixels && img.w == 192 && img.h == 108);
    // Opaque in the middle, rounded at the corner.
    CHECK(img.pixels && (img.pixels[54 * 192 + 96] >> 24) == 255 && (img.pixels[0] >> 24) < 255);
    imageFree(&img);
    CHECK(data && !imageDecode(data, 40, 192, 108, 0, &img));  // Cut short: refused.
    free(data);
}

void testCompat(void)
{
    testWebp();
    testWords();
    testPaths();
    testGameBanana();
    testNexusWords();
    checkerStop();
}
