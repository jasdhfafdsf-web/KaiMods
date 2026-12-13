// Host tests for the parts of KaiMods that change files: the library, turning
// mods on and off, the converter and the archive reader.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "unpack.h"
#include "check.h"
#include "convert.h"
#include "ini.h"
#include "log.h"
#include "mods.h"
#include "touch.h"
#include "util.h"

#define ROOT "/tmp/kmtest"
#define TOTK "0100f2c0115b6000"
#define ER "0400f5802371e000"
#define TOTK_BID "082CE09B06E33A123CB1E2770F5F9147709033DB"

static void put(const char *path, const char *text)
{
    mkdirsFor(path);
    FILE *f = fopen(path, "wb");
    fputs(text, f);
    fclose(f);
}

static void putBytes(const char *path, const void *data, size_t n)
{
    mkdirsFor(path);
    FILE *f = fopen(path, "wb");
    fwrite(data, 1, n, f);
    fclose(f);
}

static char *sd(const char *rel)
{
    static char buf[8][KM_PATH_MAX];
    static int at;
    at = (at + 1) % 8;
    kmSdPath(buf[at], KM_PATH_MAX, rel);
    return buf[at];
}

static bool same(const char *path, const char *text)
{
    size_t n = 0;
    char *data = fileRead(path, 1 << 20, &n);
    bool ok = data && n == strlen(text) && !memcmp(data, text, n);
    free(data);
    return ok;
}

static Mod *find(ModList *l, const char *slug)
{
    for (int i = 0; i < l->count; i++)
        if (!strcmp(l->items[i].slug, slug))
            return &l->items[i];
    return NULL;
}

static void testUtil(void)
{
    CHECK(pathIsSafeRelative("a/b.txt"));
    CHECK(!pathIsSafeRelative("../a"));
    CHECK(!pathIsSafeRelative("a/../b"));
    CHECK(!pathIsSafeRelative("/a"));
    CHECK(!pathIsSafeRelative("a\\b"));
    CHECK(!pathIsSafeRelative("c:/x"));
    CHECK(!pathIsSafeRelative("a//b"));
    CHECK(!pathIsSafeRelative("a/"));
    char slug[64];
    strSlug(slug, sizeof(slug), "Zonai Devices (v1.0) Last Longer!");
    CHECK_STR(slug, "zonai-devices-v1-0-last-longer");
    strSlug(slug, sizeof(slug), "  ");
    CHECK_STR(slug, "mod");
    char v[16];
    CHECK(convFindVersion("unbreakable_v100_c8a7c.7z", v, sizeof(v)) && !strcmp(v, "1.0.0"));
    CHECK(convFindVersion("Serfrosts Interior Defogger (Game Version 1.1.2)", v, sizeof(v)) && !strcmp(v, "1.1.2"));
    CHECK(convFindVersion("For TotK v1.2.x", v, sizeof(v)) && !strcmp(v, "1.2.0"));
    CHECK(convFindVersion("v1.0.0", v, sizeof(v)) && !strcmp(v, "1.0.0"));
    CHECK(!convFindVersion("Version 2.6.1", v, sizeof(v)));
    CHECK(!convFindVersion("Version 3.2", v, sizeof(v)));
    CHECK(!convFindVersion("10x Rocket Duration", v, sizeof(v)));
    CHECK(!convFindVersion("The Second Quest 1.15", v, sizeof(v)));
    CHECK(convVersionNumber("1.2.1") == 121);
    CHECK(convVersionNumber("x") == -1);
    char out[256];
    int from = 0;
    CHECK(convRetargetProduct("RSDB/Tag.Product.121.rstbl.byml.zs", 100, out, sizeof(out), &from));
    CHECK_STR(out, "RSDB/Tag.Product.100.rstbl.byml.zs");
    CHECK(from == 121);
    CHECK(!convRetargetProduct("Pack/Actor/Player.pack.zs", 100, out, sizeof(out), &from));
    CHECK(convRetargetProduct("System/Resource/ResourceSizeTable.Product.142.Nin_NX_NVN.rsizetable.zs", 100, out,
                              sizeof(out), &from));
    CHECK_STR(out, "System/Resource/ResourceSizeTable.Product.100.rsizetable.zs");
    // ini
    static Ini ini;
    iniParse(&ini, "\xEF\xBB\xBF# c\n[mod]\nname = A = B \nsummary=two\\nlines\n");
    CHECK_STR(iniGet(&ini, "name"), "A = B");
    CHECK_STR(iniGet(&ini, "summary"), "two\nlines");
    CHECK_STR(iniGet(&ini, "missing"), "");
}

static void makeLibrary(void)
{
    char ips[64] = "PATCH";
    memcpy(ips + 5, "\x00\x01\x00\x00\x02\xAA\xBB" "EOF", 10);
    putBytes(ROOT "/sd/kaihen/mods/" TOTK "/totk-jump-higher/exefs_patches/" TOTK_BID ".ips", ips, 15);
    put(ROOT "/sd/kaihen/mods/" TOTK "/totk-jump-higher/mod.ini", "name=Jump higher\ngame_version=1.0.0\n");
    put(ROOT "/sd/kaihen/mods/" ER "/er-runes/mod.ini", "name=Runes\nundo_note=run once\nafter_undo=newer needed\n");
    put(ROOT "/sd/kaihen/mods/" ER "/er-runes/romfs/regulation.bin", "MOD-REGULATION");
    put(ROOT "/sd/kaihen/mods/" ER "/er-runes/romfs/script/talk/m60.dcx", "MOD-TALK");
    put(ROOT "/sd/kaihen/mods/" ER "/er-runes/undo/romfs/regulation.bin", "RESTORE-REGULATION");
    put(ROOT "/sd/kaihen/mods/" ER "/er-runes/readme.txt", "not installed");
}

// The SD card refusing to delete a file (a running game keeps it open).
static int refuseSome(const char *path)
{
    if (strstr(path, "Refuse.pack"))
        return -1;
    return remove(path);
}

// Settings, Remove all mods: every mod goes, on or off, with the folders it
// used; files added by hand stay, and a mod still putting a save back stays.
static void testRemoveAll(void)
{
    char old[KM_PATH_MAX], msg[300];
    strCopy(old, sizeof(old), kmSdRoot());
    if (system("rm -rf " ROOT "/sd-all") != 0)
        return;
    kmSetSdRoot(ROOT "/sd-all");
    char ips[64] = "PATCH";
    memcpy(ips + 5, "\x00\x01\x00\x00\x02\xAA\xBB" "EOF", 10);
    putBytes(sd("kaihen/mods/" TOTK "/a/exefs_patches/" TOTK_BID ".ips"), ips, 15);
    put(sd("kaihen/mods/" TOTK "/a/mod.ini"), "name=A\n");
    put(sd("kaihen/mods/" TOTK "/a/romfs/Pack/Actor/A.pack.zs"), "A");
    put(sd("kaihen/mods/" TOTK "/b/mod.ini"), "name=B\n");
    put(sd("kaihen/mods/" TOTK "/b/romfs/Model/B.bfres"), "B");
    put(sd("kaihen/mods/" TOTK "/c/mod.ini"), "name=C\n");
    put(sd("kaihen/mods/" TOTK "/c/romfs/UI/C.sarc"), "C");
    put(sd("kaihen/mods/" ER "/er-runes/mod.ini"), "name=Runes\nundo_note=run once\n");
    put(sd("kaihen/mods/" ER "/er-runes/romfs/regulation.bin"), "MOD-REGULATION");
    put(sd("kaihen/mods/" ER "/er-runes/undo/romfs/regulation.bin"), "RESTORE-REGULATION");
    put(sd("kaihen/mods/0400a2b0007da000/game.ini"), "nexus_id=3333\n");
    put(sd("kaihen/contents/" TOTK "/romfs/Hand.txt"), "by hand");
    ModList list;
    CHECK(modsScan(TOTK, &list) && list.count == 3);
    for (int i = 0; i < list.count; i++)
        if (strcmp(list.items[i].slug, "c"))
            CHECK(modEnable(&list.items[i], NULL, msg, sizeof(msg)));
    modListFree(&list);
    CHECK(fileExists(sd("kaihen/contents/" TOTK "/romfs/Pack/Actor/A.pack.zs")));
    CHECK(fileExists(sd("kaihen/exefs_patches/a/" TOTK_BID ".ips")));
    CHECK(modsScan(ER, &list) && list.count == 1);
    CHECK(modEnable(&list.items[0], NULL, msg, sizeof(msg)) && modDisable(&list.items[0], NULL, msg, sizeof(msg)));
    CHECK(list.items[0].state == MOD_UNDO_PENDING);
    modListFree(&list);
    ModsRemoved r;
    modsRemoveAll(&r);
    CHECK(r.deleted == 3 && r.kept == 1 && r.failed == 0 && r.in_use == 0);
    CHECK(r.folders >= 1);  // The game's library folder (turning mods off takes the folders it empties).
    CHECK(modsScan(TOTK, &list) && list.count == 0);
    modListFree(&list);
    CHECK(!dirExists(sd("kaihen/mods/" TOTK)));
    CHECK(!dirExists(sd("kaihen/contents/" TOTK "/romfs/Pack")) && !dirExists(sd("kaihen/contents/" TOTK "/romfs/Model")));
    CHECK(same(sd("kaihen/contents/" TOTK "/romfs/Hand.txt"), "by hand"));  // Added by hand: stays.
    CHECK(!dirExists(sd("kaihen/exefs_patches/a")) && dirExists(sd("kaihen/exefs_patches")));
    CHECK(fileExists(sd("kaihen/mods/0400a2b0007da000/game.ini")));
    CHECK(modsScan(ER, &list) && list.count == 1 && list.items[0].state == MOD_UNDO_PENDING);  // Its save first.
    modListFree(&list);
    // Nothing left: nothing happens.
    put(sd("kaihen/contents/" TOTK "/romfs/Hand.txt"), "by hand");
    modsRemoveAll(&r);
    CHECK(r.deleted == 0 && r.kept == 1 && r.failed == 0);
    kmSetSdRoot(old);
}

static void testMods(void)
{
    makeLibrary();
    char msg[300];
    ModList list;
    // Elden Ring: a file put there by hand is set aside, the undo flow works.
    put(sd("kaihen/contents/" ER "/romfs/regulation.bin"), "HAND-PLACED");
    modsScan(ER, &list);
    CHECK(list.count == 1);
    Mod *er = find(&list, "er-runes");
    CHECK(er && er->state == MOD_OFF && er->has_undo && er->files == 2);
    CHECK(er && (er->kinds & MOD_KIND_ROMFS));
    CHECK(er && modEnable(er, NULL, msg, sizeof(msg)));
    CHECK(same(sd("kaihen/contents/" ER "/romfs/regulation.bin"), "MOD-REGULATION"));
    CHECK(same(sd("kaihen/contents/" ER "/romfs/script/talk/m60.dcx"), "MOD-TALK"));
    CHECK(same(sd("kaihen/mods/.backup/kaihen/contents/" ER "/romfs/regulation.bin"), "HAND-PLACED"));
    CHECK(!fileExists(sd("kaihen/contents/" ER "/readme.txt")));
    CHECK(er && er->state == MOD_ON);
    CHECK(er && modDisable(er, NULL, msg, sizeof(msg)));
    CHECK(er && er->state == MOD_UNDO_PENDING);
    CHECK(same(sd("kaihen/contents/" ER "/romfs/regulation.bin"), "RESTORE-REGULATION"));
    CHECK(!fileExists(sd("kaihen/contents/" ER "/romfs/script/talk/m60.dcx")));
    CHECK(!dirExists(sd("kaihen/contents/" ER "/romfs/script")));
    CHECK(er && modFinishUndo(er, msg, sizeof(msg)));
    CHECK(er && er->state == MOD_OFF && er->restored);
    CHECK(!fileExists(sd("kaihen/contents/" ER "/romfs/regulation.bin")));
    CHECK(!dirExists(sd("kaihen/contents/" ER)));
    CHECK(dirExists(sd("kaihen/contents")));
    modListFree(&list);

    // TotK: an identical copy put there by hand is taken over as "on".
    char src[KM_PATH_MAX];
    snprintf(src, sizeof(src), ROOT "/sd/kaihen/mods/" TOTK "/totk-jump-higher/exefs_patches/" TOTK_BID ".ips");
    char error[200];
    CHECK(fileCopyChecked(src, sd("kaihen/exefs_patches/totk-jump-higher/" TOTK_BID ".ips"), NULL, NULL, error,
                          sizeof(error)));
    modsScan(TOTK, &list);
    Mod *jump = find(&list, "totk-jump-higher");
    CHECK(jump && jump->state == MOD_ON && (jump->kinds & MOD_KIND_IPS));
    CHECK(fileExists(sd("kaihen/mods/.state/" TOTK "/totk-jump-higher.on")));
    CHECK(jump && modDisable(jump, NULL, msg, sizeof(msg)) && jump->state == MOD_OFF);
    CHECK(!fileExists(sd("kaihen/exefs_patches/totk-jump-higher/" TOTK_BID ".ips")));
    CHECK(!dirExists(sd("kaihen/exefs_patches/totk-jump-higher")));
    CHECK(dirExists(sd("kaihen/exefs_patches")));
    modListFree(&list);

    // Two library mods that replace the same file: one at a time.
    put(sd("kaihen/mods/" TOTK "/a/mod.ini"), "name=Rocket A\n");
    put(sd("kaihen/mods/" TOTK "/a/romfs/Pack/Actor/SpObj_Rocket_A_01.pack.zs"), "AAAA");
    put(sd("kaihen/mods/" TOTK "/b/mod.ini"), "name=Rocket B\n");
    put(sd("kaihen/mods/" TOTK "/b/romfs/Pack/Actor/SpObj_Rocket_A_01.pack.zs"), "BBBBBB");
    put(sd("kaihen/mods/" TOTK "/b/romfs/Pack/Actor/Other.pack.zs"), "OTHER");
    modsScan(TOTK, &list);
    CHECK(list.count == 3);
    Mod *a = find(&list, "a"), *b = find(&list, "b");
    CHECK(a && b && !strcmp(list.items[0].slug, "totk-jump-higher"));
    CHECK(a && modEnable(a, NULL, msg, sizeof(msg)));
    ModConflicts conflicts;
    modFindConflicts(b, &conflicts);
    CHECK(conflicts.count == 1 && !strcmp(conflicts.slugs[0], "a") && !strcmp(conflicts.names[0], "Rocket A"));
    CHECK(conflicts.shared_files == 1);
    CHECK(b && !modEnable(b, NULL, msg, sizeof(msg)));
    CHECK(same(sd("kaihen/contents/" TOTK "/romfs/Pack/Actor/SpObj_Rocket_A_01.pack.zs"), "AAAA"));
    CHECK(!fileExists(sd("kaihen/contents/" TOTK "/romfs/Pack/Actor/Other.pack.zs")));
    CHECK(b && b->state == MOD_OFF);
    CHECK(a && modDisable(a, NULL, msg, sizeof(msg)));
    CHECK(b && modEnable(b, NULL, msg, sizeof(msg)) && b->state == MOD_ON);
    // A file changed by hand afterwards: "partly on", and turning off leaves it.
    put(sd("kaihen/contents/" TOTK "/romfs/Pack/Actor/Other.pack.zs"), "CHANGED BY HAND");
    modRefresh(b);
    CHECK(b->state == MOD_PARTIAL && b->missing == 1);
    CHECK(modDisable(b, NULL, msg, sizeof(msg)) && strstr(msg, "left in place"));
    CHECK(same(sd("kaihen/contents/" TOTK "/romfs/Pack/Actor/Other.pack.zs"), "CHANGED BY HAND"));
    // Those hand-made files: taken over as a mod.
    Unmanaged un;
    modsFindUnmanaged(TOTK, &un);
    CHECK(un.files == 1);
    CHECK(modsAdoptUnmanaged(TOTK, msg, sizeof(msg)));
    modsFindUnmanaged(TOTK, &un);
    CHECK(un.files == 0);
    modListFree(&list);
    modsScan(TOTK, &list);
    Mod *hand = find(&list, "files-added-by-hand");
    CHECK(hand && hand->state == MOD_ON && hand->files == 1);
    CHECK(hand && modDisable(hand, NULL, msg, sizeof(msg)));
    CHECK(!fileExists(sd("kaihen/contents/" TOTK "/romfs/Pack/Actor/Other.pack.zs")));
    CHECK(hand && modDelete(hand, NULL, msg, sizeof(msg)));
    CHECK(!dirExists(sd("kaihen/mods/" TOTK "/files-added-by-hand")));
    modListFree(&list);

    // A mod that's on but whose folder is gone: no folder in the library, so its record is
    // let go and its patch shows as added by hand.
    put(sd("kaihen/mods/.state/" TOTK "/gone-glider.on"),
        "kaihen/exefs_patches/gone-glider/" TOTK_BID ".ips\t11\t0\n");
    put(sd("kaihen/exefs_patches/gone-glider/" TOTK_BID ".ips"), "PATCHabcEOF");
    UnmanagedPatches up;
    modsFindUnmanagedPatches(TOTK, TOTK_BID, &up);
    CHECK(up.count == 0);
    CHECK(modsReleaseOrphans(NULL) == 1);
    CHECK(!fileExists(sd("kaihen/mods/.state/" TOTK "/gone-glider.on")));
    CHECK(fileExists(sd("kaihen/exefs_patches/gone-glider/" TOTK_BID ".ips")));
    modsFindUnmanagedPatches(TOTK, TOTK_BID, &up);
    CHECK(up.count == 1 && !strcmp(up.names[0], "gone-glider"));
    CHECK(modsReleaseOrphans(TOTK) == 0);
    CHECK(removeTree(sd("kaihen/exefs_patches/gone-glider")));

    // An old code patch folder left by hand (the 5x materials mod), and one for another game.
    put(sd("kaihen/exefs_patches/totk-5x-materials/" TOTK_BID ".ips"), "PATCHxyzEOF");
    put(sd("kaihen/exefs_patches/other-game/0123456789ABCDEF01234567.ips"), "PATCHEOF");
    modsFindUnmanagedPatches(TOTK, TOTK_BID, &up);
    CHECK(up.count == 1 && !strcmp(up.names[0], "totk-5x-materials"));
    modsFindUnmanagedPatches(TOTK, "", &up);
    CHECK(up.count == 0);
    modsFindUnmanagedPatches(TOTK, TOTK_BID, &up);
    int none = -1;
    CHECK(modsAdoptUnmanagedPatches(TOTK, TOTK_BID, &none, msg, sizeof(msg)) && none == 0);
    modsFindUnmanagedPatches(TOTK, TOTK_BID, &up);
    CHECK(up.count == 0);
    modsScan(TOTK, &list);
    Mod *old = find(&list, "totk-5x-materials");
    CHECK(old && old->state == MOD_ON && (old->kinds & MOD_KIND_IPS));
    CHECK(old && modDisable(old, NULL, msg, sizeof(msg)) && old->state == MOD_OFF);
    CHECK(!dirExists(sd("kaihen/exefs_patches/totk-5x-materials")));
    CHECK(fileExists(sd("kaihen/exefs_patches/other-game/0123456789ABCDEF01234567.ips")));
    CHECK(old && modEnable(old, NULL, msg, sizeof(msg)));
    CHECK(fileExists(sd("kaihen/exefs_patches/totk-5x-materials/" TOTK_BID ".ips")));
    CHECK(old && modDisable(old, NULL, msg, sizeof(msg)));
    modListFree(&list);

    // Which bytes a patch writes: IPS32 and IPS records, and runs.
    static const uint8_t three[] = {'I', 'P', 'S', '3', '2', 0x01, 0xC0, 0x00, 0x10, 0, 4, 1, 2, 3, 4,
                                    0x01, 0xC0, 0x00, 0x40, 0, 0, 0, 8, 0x1F, 'E', 'E', 'O', 'F'};
    static const uint8_t five[] = {'I', 'P', 'S', '3', '2', 0x01, 0xC0, 0x00, 0x12, 0, 2, 9, 9, 'E', 'E', 'O', 'F'};
    static const uint8_t elsewhere[] = {'P', 'A', 'T', 'C', 'H', 0x10, 0x00, 0x00, 0, 3, 7, 7, 7, 'E', 'O', 'F'};
    static const uint8_t run_end[] = {'I', 'P', 'S', '3', '2', 0x01, 0xC0, 0x00, 0x47, 0, 1, 5, 'E', 'E', 'O', 'F'};
    static const uint8_t run_after[] = {'I', 'P', 'S', '3', '2', 0x01, 0xC0, 0x00, 0x48, 0, 1, 5, 'E', 'E', 'O', 'F'};
    putBytes(ROOT "/x/ips/three.ips", three, sizeof(three));
    putBytes(ROOT "/x/ips/five.ips", five, sizeof(five));
    putBytes(ROOT "/x/ips/elsewhere.ips", elsewhere, sizeof(elsewhere));
    putBytes(ROOT "/x/ips/run_end.ips", run_end, sizeof(run_end));
    putBytes(ROOT "/x/ips/run_after.ips", run_after, sizeof(run_after));
    put(ROOT "/x/ips/cut.ips", "PATCH\x01\x02");
    CHECK(modsPatchesOverlap(ROOT "/x/ips/three.ips", ROOT "/x/ips/five.ips"));
    CHECK(modsPatchesOverlap(ROOT "/x/ips/five.ips", ROOT "/x/ips/three.ips"));
    CHECK(!modsPatchesOverlap(ROOT "/x/ips/three.ips", ROOT "/x/ips/elsewhere.ips"));
    CHECK(modsPatchesOverlap(ROOT "/x/ips/three.ips", ROOT "/x/ips/run_end.ips"));
    CHECK(!modsPatchesOverlap(ROOT "/x/ips/three.ips", ROOT "/x/ips/run_after.ips"));
    CHECK(!modsPatchesOverlap(ROOT "/x/ips/three.ips", ROOT "/x/ips/cut.ips"));
    CHECK(!modsPatchesOverlap(ROOT "/x/ips/three.ips", ROOT "/x/ips/missing.ips"));

    // An old 5x materials folder beside the app's 3x (the same addresses):
    // taken over, but kept off while 3x is on, and the two switch.
    putBytes(ROOT "/sd/kaihen/mods/" TOTK "/totk-3x-materials/exefs_patches/" TOTK_BID ".ips", three, sizeof(three));
    put(ROOT "/sd/kaihen/mods/" TOTK "/totk-3x-materials/mod.ini", "name=3x materials\n");
    modsScan(TOTK, &list);
    Mod *x3 = find(&list, "totk-3x-materials");
    CHECK(x3 && x3->state == MOD_OFF && modEnable(x3, NULL, msg, sizeof(msg)));
    ModConflicts cc;
    Mod *jump2 = find(&list, "totk-jump-higher");
    CHECK(jump2 != NULL);
    if (jump2) {
        modFindConflicts(jump2, &cc);  // Its patch is at other bytes.
        CHECK(cc.count == 0);
    }
    modListFree(&list);
    putBytes(sd("kaihen/exefs_patches/totk-5x-old/" TOTK_BID ".ips"), five, sizeof(five));
    modsFindUnmanagedPatches(TOTK, TOTK_BID, &up);
    CHECK(up.count == 1 && !strcmp(up.names[0], "totk-5x-old"));
    int kept = -1;
    CHECK(modsAdoptUnmanagedPatches(TOTK, TOTK_BID, &kept, msg, sizeof(msg)));
    CHECK(kept == 1 && strstr(msg, "kept off") && strstr(msg, "3x materials"));
    CHECK(!dirExists(sd("kaihen/exefs_patches/totk-5x-old")));
    CHECK(fileExists(sd("kaihen/exefs_patches/totk-3x-materials/" TOTK_BID ".ips")));
    CHECK(fileExists(sd("kaihen/mods/" TOTK "/totk-5x-old/exefs_patches/" TOTK_BID ".ips")));
    modsFindUnmanagedPatches(TOTK, TOTK_BID, &up);
    CHECK(up.count == 0);
    modsScan(TOTK, &list);
    Mod *x5 = find(&list, "totk-5x-old");
    x3 = find(&list, "totk-3x-materials");
    CHECK(x5 && x5->state == MOD_OFF && x3 && x3->state == MOD_ON);
    if (x5) {
        modFindConflicts(x5, &cc);
        CHECK(cc.count == 1 && cc.shared_code == 1 && cc.shared_files == 0);
        CHECK(!strcmp(cc.slugs[0], "totk-3x-materials") && !strcmp(cc.names[0], "3x materials"));
    }
    CHECK(x3 && modDisable(x3, NULL, msg, sizeof(msg)));
    CHECK(x5 && modEnable(x5, NULL, msg, sizeof(msg)) && x5->state == MOD_ON);
    CHECK(fileExists(sd("kaihen/exefs_patches/totk-5x-old/" TOTK_BID ".ips")));
    if (x3) {
        modFindConflicts(x3, &cc);
        CHECK(cc.count == 1 && cc.shared_code == 1 && !strcmp(cc.slugs[0], "totk-5x-old"));
    }
    CHECK(x5 && modDisable(x5, NULL, msg, sizeof(msg)));
    modListFree(&list);

    // Turning a mod off while the SD card refuses to delete one of its files
    // (the running game keeps them open): it's off at once, and that file
    // waits in a list until it can go.
    put(sd("kaihen/mods/" TOTK "/sky/mod.ini"), "name=Sky\n");
    put(sd("kaihen/mods/" TOTK "/sky/romfs/Pack/Refuse.pack.zs"), "REFUSE");
    put(sd("kaihen/mods/" TOTK "/sky/romfs/Pack/Fine.pack.zs"), "FINE");
    modsScan(TOTK, &list);
    Mod *sky = find(&list, "sky");
    CHECK(sky && modEnable(sky, NULL, msg, sizeof(msg)) && sky->state == MOD_ON);
    modsTestSetRemove(refuseSome);
    char big[400];
    Unmanaged left;
    CHECK(sky && modDisable(sky, NULL, big, sizeof(big)) && strstr(big, "It's off"));
    CHECK(sky && sky->state == MOD_OFF && sky->pending == 1);
    CHECK(same(sd("kaihen/contents/" TOTK "/romfs/Pack/Refuse.pack.zs"), "REFUSE"));
    CHECK(!fileExists(sd("kaihen/contents/" TOTK "/romfs/Pack/Fine.pack.zs")));
    CHECK(fileExists(sd("kaihen/mods/.state/" TOTK "/sky~1.gone")));
    CHECK(!fileExists(sd("kaihen/mods/.state/" TOTK "/sky.on")));
    modsFindUnmanaged(TOTK, &left);
    CHECK(left.files == 0);  // Not "added by hand": it's on its way out.
    // Turned back on while the game still runs: the file it left is its own again.
    CHECK(sky && modEnable(sky, NULL, big, sizeof(big)) && sky->state == MOD_ON && sky->pending == 0);
    CHECK(!fileExists(sd("kaihen/mods/.state/" TOTK "/sky~1.gone")));
    CHECK(same(sd("kaihen/contents/" TOTK "/romfs/Pack/Fine.pack.zs"), "FINE"));
    // Off again, then the game is closed: the next retry removes the leftover.
    CHECK(sky && modDisable(sky, NULL, big, sizeof(big)) && sky->pending == 1);
    modsTestSetRemove(NULL);
    int gone_now = -1;
    CHECK(modsRetryRemovals(NULL, &gone_now) == 0 && gone_now == 1);
    CHECK(!fileExists(sd("kaihen/contents/" TOTK "/romfs/Pack/Refuse.pack.zs")));
    CHECK(!fileExists(sd("kaihen/mods/.state/" TOTK "/sky~1.gone")));
    CHECK(sky && (modRefresh(sky), sky->state == MOD_OFF && sky->pending == 0));
    CHECK(fileExists(sd("kaihen/mods/.state/" TOTK "/sky.off")));
    modListFree(&list);
    // Its files put back by hand: a mod the user turned off is never turned
    // back on by itself (the files show up as added by hand instead).
    put(sd("kaihen/contents/" TOTK "/romfs/Pack/Refuse.pack.zs"), "REFUSE");
    put(sd("kaihen/contents/" TOTK "/romfs/Pack/Fine.pack.zs"), "FINE");
    modsScan(TOTK, &list);
    sky = find(&list, "sky");
    CHECK(sky && sky->state == MOD_OFF);
    CHECK(!fileExists(sd("kaihen/mods/.state/" TOTK "/sky.on")));
    modsFindUnmanaged(TOTK, &left);
    CHECK(left.files == 2);
    // Deleting it: gone for good, with its state.
    CHECK(sky && modDelete(sky, NULL, msg, sizeof(msg)));
    CHECK(!dirExists(sd("kaihen/mods/" TOTK "/sky")));
    CHECK(!fileExists(sd("kaihen/mods/.state/" TOTK "/sky.off")));
    modListFree(&list);
    modsScan(TOTK, &list);
    CHECK(find(&list, "sky") == NULL);
    modListFree(&list);
    remove(sd("kaihen/contents/" TOTK "/romfs/Pack/Refuse.pack.zs"));
    remove(sd("kaihen/contents/" TOTK "/romfs/Pack/Fine.pack.zs"));
    // Turned on again later: the off mark goes, so it works as before.
    put(sd("kaihen/mods/" TOTK "/sky2/mod.ini"), "name=Sky 2\n");
    put(sd("kaihen/mods/" TOTK "/sky2/romfs/Pack/Two.pack.zs"), "TWO");
    modsScan(TOTK, &list);
    Mod *sky2 = find(&list, "sky2");
    CHECK(sky2 && modEnable(sky2, NULL, msg, sizeof(msg)) && modDisable(sky2, NULL, msg, sizeof(msg)));
    CHECK(sky2 && modEnable(sky2, NULL, msg, sizeof(msg)) && sky2->state == MOD_ON);
    CHECK(!fileExists(sd("kaihen/mods/.state/" TOTK "/sky2.off")));
    CHECK(sky2 && modDisable(sky2, NULL, msg, sizeof(msg)) && modDelete(sky2, NULL, msg, sizeof(msg)));
    modListFree(&list);

    // Deleting a mod that's on in one step, while the game holds one of its
    // files: the mod goes at once, that file waits and goes the next time.
    put(sd("kaihen/mods/" TOTK "/sky3/mod.ini"), "name=Sky 3\n");
    put(sd("kaihen/mods/" TOTK "/sky3/romfs/Pack/Refuse.pack.zs"), "REFUSE3");
    put(sd("kaihen/mods/" TOTK "/sky3/romfs/Pack/Fine3.pack.zs"), "FINE3");
    modsScan(TOTK, &list);
    Mod *sky3 = find(&list, "sky3");
    CHECK(sky3 && modEnable(sky3, NULL, msg, sizeof(msg)) && sky3->state == MOD_ON);
    modsTestSetRemove(refuseSome);
    int waiting = -1, removed = -1;
    CHECK(sky3 && modDelete(sky3, &waiting, big, sizeof(big)) && waiting == 1 && strstr(big, "next time"));
    CHECK(!dirExists(sd("kaihen/mods/" TOTK "/sky3")));
    CHECK(!fileExists(sd("kaihen/mods/.state/" TOTK "/sky3.on")));
    CHECK(fileExists(sd("kaihen/mods/.state/" TOTK "/sky3~1.gone")));
    CHECK(same(sd("kaihen/contents/" TOTK "/romfs/Pack/Refuse.pack.zs"), "REFUSE3"));
    CHECK(!fileExists(sd("kaihen/contents/" TOTK "/romfs/Pack/Fine3.pack.zs")));
    modListFree(&list);
    modsScan(TOTK, &list);
    CHECK(find(&list, "sky3") == NULL);  // Never back, never "on" again.
    modsFindUnmanaged(TOTK, &left);
    CHECK(left.files == 0);  // Not "added by hand" either: it's on its way out.
    CHECK(modsRetryRemovals(TOTK, &removed) == 1 && removed == 0);  // Still in use.
    modListFree(&list);
    // Got again under the same name before the leftover went: it's that mod's
    // own file, so turning it on takes the file back and the leftover list goes.
    put(sd("kaihen/mods/" TOTK "/sky3/mod.ini"), "name=Sky 3\n");
    put(sd("kaihen/mods/" TOTK "/sky3/romfs/Pack/Refuse.pack.zs"), "REFUSE3-NEW");
    modsScan(TOTK, &list);
    sky3 = find(&list, "sky3");
    CHECK(sky3 && sky3->state == MOD_OFF && sky3->pending == 1);
    modsTestSetRemove(NULL);
    CHECK(sky3 && modEnable(sky3, NULL, msg, sizeof(msg)) && sky3->state == MOD_ON && sky3->pending == 0);
    CHECK(same(sd("kaihen/contents/" TOTK "/romfs/Pack/Refuse.pack.zs"), "REFUSE3-NEW"));
    CHECK(!fileExists(sd("kaihen/mods/.state/" TOTK "/sky3~1.gone")));
    CHECK(modsRetryRemovals(NULL, &removed) == 0 && removed == 0);
    // A leftover list naming a file that a mod that's on owns now: it stays.
    put(sd("kaihen/mods/.state/" TOTK "/old~1.gone"), "kaihen/contents/" TOTK "/romfs/Pack/Refuse.pack.zs\t11\t0\n");
    CHECK(modsRetryRemovals(TOTK, &removed) == 0 && removed == 0);
    CHECK(same(sd("kaihen/contents/" TOTK "/romfs/Pack/Refuse.pack.zs"), "REFUSE3-NEW"));
    CHECK(!fileExists(sd("kaihen/mods/.state/" TOTK "/old~1.gone")));
    CHECK(sky3 && modDelete(sky3, &waiting, msg, sizeof(msg)) && waiting == 0);
    CHECK(!fileExists(sd("kaihen/contents/" TOTK "/romfs/Pack/Refuse.pack.zs")));
    modListFree(&list);

    // removeTree with many files and folders (names read first, then deleted).
    for (int i = 0; i < 70; i++) {
        char p[KM_PATH_MAX];
        snprintf(p, sizeof(p), ROOT "/x/tree/a%02d/b/file%02d.bin", i % 7, i);
        put(p, "x");
    }
    CHECK(removeTree(ROOT "/x/tree") && !dirExists(ROOT "/x/tree"));
}

static bool g_ips_seen;
static bool takeIps(const char *id, const uint8_t *ips, size_t size, void *user)
{
    (void)user;
    // IPS32: one record at 0x100+0x10 with 4 bytes, one string record, end.
    static const uint8_t want[] = {'I', 'P', 'S', '3', '2', 0, 0, 0x01, 0x10, 0, 4, 0x1F, 0x20, 0x03, 0xD5,
                                   0, 0, 0x02, 0x00, 0, 2, 'h', 'i', 'E', 'E', 'O', 'F'};
    CHECK_STR(id, "082CE09B06E33A123CB1E2770F5F9147");
    CHECK(size == sizeof(want) && !memcmp(ips, want, sizeof(want)));
    g_ips_seen = true;
    return true;
}

static void testPchtxt(void)
{
    const char *text = "@little-endian\n@nsobid-082ce09b06e33a123cb1e2770f5f9147\n\n@flag offset_shift 0x100\n"
                       "// a comment\n@enabled\n00000010 1F2003D5 // nop\n@disabled\n00000020 00000000\n@enabled\n"
                       "00000100 \"hi\"\n@stop\n00000300 FFFF\n";
    char error[200];
    CHECK(convPchtxtToIps(text, takeIps, NULL, error, sizeof(error)));
    CHECK(g_ips_seen);
    CHECK(!convPchtxtToIps("00000010 00\n", takeIps, NULL, error, sizeof(error)));
    CHECK(!convPchtxtToIps("@nsobid-1234\n", takeIps, NULL, error, sizeof(error)));
}

static ConvGame totkGame(void)
{
    ConvGame g = {TOTK, "1.0.0", TOTK_BID, NULL};
    return g;
}

static int optionNamed(const ConvPlan *p, const char *name)
{
    for (int i = 0; i < p->option_count; i++)
        if (!strcmp(p->options[i].name, name))
            return i;
    return -1;
}

static void testConvert(void)
{
    ConvGame totk = totkGame();
    ConvPlan plan;
    char slug[64], notes[CONV_NOTES_MAX], msg[300];
    // Zonai Devices Last Longer (v1.0.0): four variants, three of them rockets.
    const char *z = ROOT "/x/zonai";
    char path[KM_PATH_MAX];
    const char *variants[] = {"10x Rocket Duration", "Double Rocket Duration", "Ridiculous Rocket"};
    for (int i = 0; i < 3; i++) {
        snprintf(path, sizeof(path), "%s/%s/romfs/Pack/Actor/SpObj_Rocket_A_01.pack.zs", z, variants[i]);
        put(path, variants[i]);
    }
    for (int i = 0; i < 5; i++) {
        snprintf(path, sizeof(path), "%s/Zonai Devices Last Longer/romfs/Pack/Actor/SpObj_%d.pack.zs", z, i);
        put(path, "device");
    }
    put(ROOT "/x/zonai/readme.txt", "hi");
    CHECK(convAnalyze(z, &totk, &plan));
    CHECK(plan.option_count == 4);
    int main_opt = optionNamed(&plan, "Zonai Devices Last Longer");
    int ten = optionNamed(&plan, "10x Rocket Duration"), dbl = optionNamed(&plan, "Double Rocket Duration");
    int rid = optionNamed(&plan, "Ridiculous Rocket");
    CHECK(main_opt >= 0 && ten >= 0 && dbl >= 0 && rid >= 0);
    CHECK(plan.options[main_opt].selected && plan.options[ten].selected);
    CHECK(!plan.options[dbl].selected && !plan.options[rid].selected);
    CHECK(convOptionsOverlap(&plan, ten, rid) && !convOptionsOverlap(&plan, ten, main_opt));
    plan.options[ten].selected = false;
    plan.options[rid].selected = true;
    ConvInfo info = {"Zonai Devices Last Longer", "HylianLZ", "", "Fly free", "gamebanana:443760:1463517", "1.0.0", NULL, NULL};
    CHECK(convBuild(z, &plan, &totk, &info, slug, sizeof(slug), notes, sizeof(notes), msg, sizeof(msg)));
    CHECK_STR(slug, "zonai-devices-last-longer");
    CHECK(same(sd("kaihen/mods/" TOTK "/zonai-devices-last-longer/romfs/Pack/Actor/SpObj_Rocket_A_01.pack.zs"),
               "Ridiculous Rocket"));
    CHECK(fileExists(sd("kaihen/mods/" TOTK "/zonai-devices-last-longer/romfs/Pack/Actor/SpObj_4.pack.zs")));
    CHECK(!fileExists(sd("kaihen/mods/" TOTK "/zonai-devices-last-longer/readme.txt")));
    convPlanFree(&plan);
    static Ini ini;
    CHECK(iniLoad(&ini, sd("kaihen/mods/" TOTK "/zonai-devices-last-longer/mod.ini")));
    CHECK_STR(iniGet(&ini, "parts"), "Ridiculous Rocket, Zonai Devices Last Longer");
    CHECK_STR(iniGet(&ini, "source"), "gamebanana:443760:1463517");
    // A pick's parts, in its order: the second rocket clashes with the first.
    CHECK(convAnalyze(z, &totk, &plan));
    convPickParts(&plan, "Zonai Devices Last Longer;Ridiculous Rocket;10x Rocket Duration");
    CHECK(plan.options[main_opt].selected && plan.options[rid].selected);
    CHECK(!plan.options[ten].selected && !plan.options[dbl].selected);
    convPickParts(&plan, "Some other mod's part");  // Names none: nothing changes.
    CHECK(plan.options[main_opt].selected && plan.options[rid].selected && !plan.options[ten].selected);
    convPlanFree(&plan);

    // Unbreakable Equipment: the smaller parts are byte-identical copies of
    // files in the main one, so they don't clash and nothing is copied twice.
    for (int i = 0; i < 6; i++) {
        snprintf(path, sizeof(path), ROOT "/x/unbr/Unbreakable_Equipment/romfs/Pack/Actor/Weapon_Bow_%03d.pack.zs", i);
        put(path, i == 2 ? "bow two" : "bow");
    }
    put(ROOT "/x/unbr/Champion_Equipment/romfs/Pack/Actor/Weapon_Bow_002.pack.zs", "bow two");
    put(ROOT "/x/unbr/Amiibo_Equipment/romfs/Pack/Actor/Weapon_Bow_004.pack.zs", "bow");
    put(ROOT "/x/unbr/Other_Bow/romfs/Pack/Actor/Weapon_Bow_004.pack.zs", "a different bow");
    CHECK(convAnalyze(ROOT "/x/unbr", &totk, &plan));
    int unbr = optionNamed(&plan, "Unbreakable_Equipment"), champ = optionNamed(&plan, "Champion_Equipment");
    int amiibo = optionNamed(&plan, "Amiibo_Equipment"), other = optionNamed(&plan, "Other_Bow");
    CHECK(unbr >= 0 && champ >= 0 && amiibo >= 0 && other >= 0);
    CHECK(!convOptionsOverlap(&plan, unbr, champ) && !convOptionsOverlap(&plan, amiibo, unbr));
    CHECK(convOptionsOverlap(&plan, other, unbr) && convOptionsOverlap(&plan, amiibo, other));
    CHECK(plan.options[unbr].selected && plan.options[champ].selected && plan.options[amiibo].selected);
    CHECK(!plan.options[other].selected);
    ConvInfo uinfo = {"Unbreakable Equipment", "HylianLZ", "", "", "test", "1.0.0", NULL, NULL};
    CHECK(convBuild(ROOT "/x/unbr", &plan, &totk, &uinfo, slug, sizeof(slug), notes, sizeof(notes), msg,
                    sizeof(msg)));
    CHECK(!strstr(notes, "more than one"));  // Identical copies aren't "replaced".
    CHECK(same(sd("kaihen/mods/" TOTK "/unbreakable-equipment/romfs/Pack/Actor/Weapon_Bow_002.pack.zs"), "bow two"));
    convPlanFree(&plan);

    // One folder per game version: the one for 1.0.0 is chosen.
    const char *versions[] = {"1.0.0", "1.1.0", "1.2.1"};
    for (int i = 0; i < 3; i++) {
        snprintf(path, sizeof(path), ROOT "/x/defog/Interior Defogger (Game Version %s)/romfs/Pack/Bootup.pack.zs",
                 versions[i]);
        put(path, versions[i]);
    }
    CHECK(convAnalyze(ROOT "/x/defog", &totk, &plan));
    CHECK(plan.option_count == 3);
    for (int i = 0; i < plan.option_count; i++)
        CHECK(plan.options[i].selected == !strcmp(plan.options[i].version_hint, "1.0.0"));
    convPlanFree(&plan);
    // Only newer versions: the oldest is chosen, and versioned files renamed.
    put(ROOT "/x/newer/Mod 1.2.1/romfs/RSDB/Tag.Product.121.rstbl.byml.zs", "121");
    put(ROOT "/x/newer/Mod 1.1.0/romfs/RSDB/Tag.Product.110.rstbl.byml.zs", "110");
    CHECK(convAnalyze(ROOT "/x/newer", &totk, &plan));
    CHECK(plan.option_count == 2);
    int v110 = -1;
    for (int i = 0; i < plan.option_count; i++)
        if (!strcmp(plan.options[i].version_hint, "1.1.0"))
            v110 = i;
    CHECK(v110 >= 0 && plan.options[v110].selected && !plan.options[1 - v110].selected);
    ConvInfo info2 = {"Newer", "", "", "", "inbox:newer", "1.1.0", NULL, NULL};
    CHECK(convBuild(ROOT "/x/newer", &plan, &totk, &info2, slug, sizeof(slug), notes, sizeof(notes), msg,
                    sizeof(msg)));
    CHECK(same(sd("kaihen/mods/" TOTK "/newer/romfs/RSDB/Tag.Product.100.rstbl.byml.zs"), "110"));
    CHECK(!fileExists(sd("kaihen/mods/" TOTK "/newer/romfs/RSDB/Tag.Product.110.rstbl.byml.zs")));
    CHECK(strstr(notes, "renamed from 1.1.0") != NULL);
    convPlanFree(&plan);
    // Both copies in one option: the closer one wins.
    put(ROOT "/x/both/romfs/RSDB/Tag.Product.121.rstbl.byml.zs", "121");
    put(ROOT "/x/both/romfs/RSDB/Tag.Product.112.rstbl.byml.zs", "112");
    CHECK(convAnalyze(ROOT "/x/both", &totk, &plan));
    ConvInfo info3 = {"Both", "", "", "", "", "", NULL, NULL};
    CHECK(convBuild(ROOT "/x/both", &plan, &totk, &info3, slug, sizeof(slug), notes, sizeof(notes), msg,
                    sizeof(msg)));
    CHECK(same(sd("kaihen/mods/" TOTK "/both/romfs/RSDB/Tag.Product.100.rstbl.byml.zs"), "112"));
    convPlanFree(&plan);

    // Atmosphère layout with a pchtxt for 1.0.0 and one for another version.
    put(ROOT "/x/atmo/atmosphere/contents/0100F2C0115B6000/romfs/Pack/Actor/Player.pack.zs", "player");
    put(ROOT "/x/atmo/atmosphere/contents/0100F2C0115B6000/exefs/1.0.0.pchtxt",
        "@nsobid-082CE09B06E33A123CB1E2770F5F9147\n@flag offset_shift 0x100\n@enabled\n0010 1F2003D5\n");
    put(ROOT "/x/atmo/atmosphere/contents/0100F2C0115B6000/exefs/1.2.1.pchtxt",
        "@nsobid-AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA\n@enabled\n0010 1F2003D5\n");
    put(ROOT "/x/atmo/atmosphere/contents/0100F2C0115B6000/exefs/main.npdm", "npdm");
    put(ROOT "/x/atmo/atmosphere/contents/0100F2C0115B6000/cheats/082CE09B06E33A12.txt", "[x]");
    CHECK(convAnalyze(ROOT "/x/atmo", &totk, &plan));
    CHECK(plan.option_count == 1 && !strcmp(plan.options[0].name, "Main files"));
    CHECK_STR(plan.title_hint, "0100F2C0115B6000");
    CHECK(plan.skipped_cheats == 1 && plan.skipped_npdm == 1);
    ConvInfo info4 = {"Atmo", "", "", "", "", "", NULL, NULL};
    CHECK(convBuild(ROOT "/x/atmo", &plan, &totk, &info4, slug, sizeof(slug), notes, sizeof(notes), msg,
                    sizeof(msg)));
    CHECK(fileExists(sd("kaihen/mods/" TOTK "/atmo/exefs_patches/" TOTK_BID ".ips32")));
    CHECK(fileExists(sd("kaihen/mods/" TOTK "/atmo/romfs/Pack/Actor/Player.pack.zs")));
    CHECK(!fileExists(sd("kaihen/mods/" TOTK "/atmo/exefs/main.npdm")));
    CHECK(strstr(notes, "1 code patch for other game versions") != NULL);
    // Left out on purpose (a curated download whose data part needs a newer game).
    ConvInfo info4b = {"Atmo code only", "", "", "", "", "", "romfs/", "the rocket pack is for 1.1.0 and newer."};
    CHECK(convBuild(ROOT "/x/atmo", &plan, &totk, &info4b, slug, sizeof(slug), notes, sizeof(notes), msg,
                    sizeof(msg)));
    CHECK(fileExists(sd("kaihen/mods/" TOTK "/atmo-code-only/exefs_patches/" TOTK_BID ".ips32")));
    CHECK(!dirExists(sd("kaihen/mods/" TOTK "/atmo-code-only/romfs")));
    CHECK(strstr(notes, "1 file left out: the rocket pack") != NULL);
    convPlanFree(&plan);
    // ... and the installed mod puts the patch where kaiHEN reads it.
    ModList list;
    modsScan(TOTK, &list);
    Mod *atmo = find(&list, "atmo");
    CHECK(atmo && atmo->kinds == (MOD_KIND_ROMFS | MOD_KIND_IPS));
    CHECK(atmo && modEnable(atmo, NULL, msg, sizeof(msg)));
    CHECK(fileExists(sd("kaihen/exefs_patches/atmo/" TOTK_BID ".ips32")));
    CHECK(fileExists(sd("kaihen/contents/" TOTK "/romfs/Pack/Actor/Player.pack.zs")));
    CHECK(atmo && modDisable(atmo, NULL, msg, sizeof(msg)));
    modListFree(&list);

    // A patch for another version only: nothing to install.
    put(ROOT "/x/other/exefs/1.2.1.pchtxt", "@nsobid-AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA\n0010 00\n");
    CHECK(convAnalyze(ROOT "/x/other", &totk, &plan));
    ConvInfo info5 = {"Other", "", "", "", "", "", NULL, NULL};
    CHECK(!convBuild(ROOT "/x/other", &plan, &totk, &info5, slug, sizeof(slug), notes, sizeof(notes), msg,
                     sizeof(msg)));
    CHECK(strstr(msg, "another version") != NULL);
    CHECK(!dirExists(sd("kaihen/mods/" TOTK "/other")));
    convPlanFree(&plan);

    // A PC Elden Ring mod: DLL and regulation.bin are left out, data kept.
    ConvGame er = {ER, "1.0.1", "", NULL};
    put(ROOT "/x/erpc/ModEngine/dinput8.dll", "MZ");
    put(ROOT "/x/erpc/mod/regulation.bin", "PC");
    put(ROOT "/x/erpc/mod/parts/wp_a_0100.partsbnd.dcx", "parts");
    CHECK(convAnalyze(ROOT "/x/erpc", &er, &plan));
    CHECK(plan.skipped_pc == 1 && plan.pc_regulation);
    CHECK(plan.option_count == 1);
    ConvInfo info6 = {"ER PC", "", "", "", "", "", NULL, NULL};
    CHECK(convBuild(ROOT "/x/erpc", &plan, &er, &info6, slug, sizeof(slug), notes, sizeof(notes), msg, sizeof(msg)));
    CHECK(fileExists(sd("kaihen/mods/" ER "/er-pc/romfs/parts/wp_a_0100.partsbnd.dcx")));
    CHECK(!fileExists(sd("kaihen/mods/" ER "/er-pc/romfs/regulation.bin")));
    CHECK(strstr(notes, "regulation.bin was left out") != NULL);
    convPlanFree(&plan);
    // A bare romfs folder (no "romfs" in it).
    put(ROOT "/x/bare/BetterSages/Pack/Actor/Sage.pack.zs", "sage");
    CHECK(convAnalyze(ROOT "/x/bare", &totk, &plan));
    CHECK(plan.option_count == 1 && !strcmp(plan.options[0].name, "BetterSages"));
    convPlanFree(&plan);
}

static void testArchive(void)
{
    ArchiveStats stats;
    char msg[300];
    CHECK(system("cd " ROOT "/x/zonai && zip -qr " ROOT "/z.zip . && 7z a -bd -bso0 " ROOT "/z.7z . >/dev/null") == 0);
    CHECK(archiveExtract(ROOT "/z.zip", ROOT "/unz", NULL, NULL, &stats, msg, sizeof(msg)));
    CHECK(stats.files == 9);
    CHECK(same(ROOT "/unz/Ridiculous Rocket/romfs/Pack/Actor/SpObj_Rocket_A_01.pack.zs", "Ridiculous Rocket"));
    CHECK(archiveExtract(ROOT "/z.7z", ROOT "/un7", NULL, NULL, &stats, msg, sizeof(msg)));
    CHECK(stats.files == 9);
    // Entries that try to leave the folder are left out.
    CHECK(system("python3 -c \"import zipfile; z=zipfile.ZipFile('" ROOT "/evil.zip','w'); "
                 "z.writestr('../escape.txt','x'); z.writestr('/abs.txt','x'); z.writestr('ok/a.txt','fine'); "
                 "z.writestr('win\\\\\\\\path.txt','w'); z.close()\"") == 0);
    CHECK(archiveExtract(ROOT "/evil.zip", ROOT "/unevil", NULL, NULL, &stats, msg, sizeof(msg)));
    CHECK(!fileExists(ROOT "/escape.txt") && !fileExists(ROOT "/unevil/../escape.txt"));
    CHECK(same(ROOT "/unevil/ok/a.txt", "fine"));
    CHECK(same(ROOT "/unevil/abs.txt", "x"));  // The leading '/' is dropped.
    CHECK(same(ROOT "/unevil/win/path.txt", "w"));
    CHECK(stats.skipped == 1);
    put(ROOT "/notarchive.zip", "hello");
    CHECK(!archiveExtract(ROOT "/notarchive.zip", ROOT "/unbad", NULL, NULL, &stats, msg, sizeof(msg)));
    CHECK(archiveIsArchiveName("a.7Z") && archiveIsArchiveName("b.tar.gz") && !archiveIsArchiveName("c.txt"));
}

int g_checks, g_failures;
void testNet(void);
void testGallery(void);
void testTls(void);
void testDumpKit(void);
void testNexus(void);
void testCompat(void);
void testFiles(void);
void testPhone(void);
void testXferLog(void);

// A turn-on the console stopped partway through is undone at the next start:
// an old file it moved aside comes back, and a copy it made goes unless the
// mod's saved list of installed files names it.
static void testJournal(void)
{
#define JR "0100000000000777"
    put(sd("kaihen/contents/" JR "/romfs/a.bin"), "NEW-A");
    put(sd("kaihen/contents/" JR "/romfs/b.bin"), "NEW-");  // Half written.
    put(sd("kaihen/mods/.backup/kaihen/contents/" JR "/romfs/b.bin"), "OLD-B");
    put(sd("kaihen/contents/" JR "/romfs/c.bin"), "NEW-C");
    put(sd("kaihen/mods/.state/" JR "/jr.journal"),
        "B\tkaihen/contents/" JR "/romfs/b.bin\n"
        "C\tkaihen/contents/" JR "/romfs/a.bin\n"
        "C\tkaihen/contents/" JR "/romfs/b.bin\n"
        "C\tkaihen/contents/" JR "/romfs/c.bin\n");
    put(sd("kaihen/mods/.state/" JR "/jr.on"), "kaihen/contents/" JR "/romfs/c.bin\t5\t0\n");
    CHECK(modsRecoverTurnOns() == 1);
    CHECK(!fileExists(sd("kaihen/contents/" JR "/romfs/a.bin")));
    CHECK(same(sd("kaihen/contents/" JR "/romfs/b.bin"), "OLD-B"));
    CHECK(!fileExists(sd("kaihen/mods/.backup/kaihen/contents/" JR "/romfs/b.bin")));
    CHECK(same(sd("kaihen/contents/" JR "/romfs/c.bin"), "NEW-C"));  // Named by the saved list: kept.
    CHECK(!fileExists(sd("kaihen/mods/.state/" JR "/jr.journal")));
    CHECK(modsRecoverTurnOns() == 0);
#undef JR
}

// Touch, as on a phone: a tap presses the place under the finger at once; a
// drag scrolls the list it began on, px for px, and never taps; a flick glides
// on, and a finger on a gliding list only stops it; a quick sideways swipe
// turns a page (a slow one is nothing).
static void testTouch(void)
{
    TouchState t;
    TouchEvents e;
    TouchHit pressed;
    int hit = 0;
    touchClear();
    touchAdd(100, 100, 200, 50, &hit, 3, 7);
    memset(&t, 0, sizeof(t));
    CHECK(!touchFrame(&t, true, 150, 120, 1000).tap);
    CHECK(touchPressed(&t, &pressed) && pressed.value == 3 && touchActive(&t));
    e = touchFrame(&t, false, 0, 0, 50000000ull);  // Lifted: where it was counts.
    CHECK(e.tap && e.hit.var == &hit && e.hit.value == 3 && e.hit.key == 7 && !e.swipe && !e.scroll);
    CHECK(!touchPressed(&t, NULL) && !touchActive(&t));
    // A wobble within TOUCH_SLOP is still a tap.
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 150, 120, 1000);
    touchFrame(&t, true, 150 + TOUCH_SLOP, 120 - TOUCH_SLOP, 16000000ull);
    CHECK(touchFrame(&t, false, 0, 0, 32000000ull).tap);
    // Off every place: nothing.
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 700, 120, 1000);
    CHECK(!touchPressed(&t, NULL) && !touchFrame(&t, false, 0, 0, 32000000ull).tap);
    // Inside a clip (a scrolled list), a place half outside it is tapped only inside.
    touchClear();
    touchClip(0, 200, 1280, 400);
    touchAdd(100, 150, 200, 100, &hit, 4, 7);
    touchAdd(100, 100, 200, 50, &hit, 5, 7);  // Wholly outside: not recorded.
    touchClipOff();
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 150, 170, 1000);
    CHECK(!touchFrame(&t, false, 0, 0, 2000000ull).tap);
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 150, 120, 1000);
    CHECK(!touchFrame(&t, false, 0, 0, 2000000ull).tap);
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 150, 220, 1000);
    e = touchFrame(&t, false, 0, 0, 2000000ull);
    CHECK(e.tap && e.hit.value == 4 && e.hit.y == 200 && e.hit.h == 50);

    // Dragged up 200 px in ten frames on a list (over a row): the list follows
    // the finger px for px once it's past TOUCH_SLOP, nothing is tapped, and
    // after the lift it glides on, slower and slower, then stops.
    touchClear();
    touchAdd(0, 200, 1280, 400, &hit, 9, 7);
    touchScrollArea(0, 200, 1280, 400, 5);
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 500, 500, 1000);
    int moved = 0, y = 500;
    uint64_t now = 1000;
    for (int i = 0; i < 10; i++) {
        y -= 20;
        now += 16000000ull;
        e = touchFrame(&t, true, 500, y, now);
        CHECK(!e.tap && !touchPressed(&t, NULL));
        CHECK(!e.scroll || e.area == 5);
        moved += e.scroll;
    }
    CHECK(moved == -180);  // The first 20 px only told it from a tap.
    now += 16000000ull;
    e = touchFrame(&t, false, 0, 0, now);
    CHECK(!e.tap && !e.swipe && t.glide < 0 && touchActive(&t));
    int glide = 0, frames = 0;
    for (int i = 0; i < 300; i++) {
        now += 16000000ull;
        e = touchFrame(&t, false, 0, 0, now);
        CHECK(!e.tap && e.scroll <= 0);
        glide += e.scroll;
        frames += e.scroll != 0;
    }
    CHECK(glide < -200 && glide > -1000 && frames > 20 && t.glide == 0 && !touchActive(&t));
    // A finger on a gliding list stops it, and doesn't tap the row under it.
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 500, 500, 1000);
    touchFrame(&t, true, 500, 400, 16000000ull);
    touchFrame(&t, true, 500, 300, 32000000ull);
    touchFrame(&t, false, 0, 0, 40000000ull);
    CHECK(t.glide < 0);
    e = touchFrame(&t, true, 500, 450, 56000000ull);
    CHECK(t.glide == 0 && !e.scroll && !touchPressed(&t, NULL));
    CHECK(!touchFrame(&t, false, 0, 0, 72000000ull).tap);
    // Then the next tap taps.
    touchFrame(&t, true, 500, 450, 90000000ull);
    CHECK(touchFrame(&t, false, 0, 0, 100000000ull).tap);
    // Held still before the lift: no glide.
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 500, 500, 1000);
    touchFrame(&t, true, 500, 400, 16000000ull);
    touchFrame(&t, true, 500, 300, 32000000ull);
    for (now = 48000000ull; now < 300000000ull; now += 16000000ull)
        touchFrame(&t, true, 500, 300, now);
    touchFrame(&t, false, 0, 0, now);
    CHECK(t.glide == 0 && !touchActive(&t));
    // A drag that began outside every list scrolls nothing.
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 500, 150, 1000);
    touchFrame(&t, true, 500, 100, 16000000ull);
    e = touchFrame(&t, true, 500, 40, 32000000ull);
    CHECK(!e.scroll && !e.area);
    touchFrame(&t, false, 0, 0, 40000000ull);
    CHECK(t.glide == 0);
    // A quick flick to the right: a swipe (a page or tab back), and no scroll.
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 600, 300, 1000);
    CHECK(!touchFrame(&t, true, 750, 305, 50000000ull).scroll);
    CHECK(!touchFrame(&t, true, 900, 300, 80000000ull).scroll);
    e = touchFrame(&t, false, 0, 0, 100000000ull);
    CHECK(e.swipe == 1 && !e.tap && !e.scroll && t.glide == 0);
    // The same move, slowly: no swipe, and no tap either.
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 600, 300, 1000);
    touchFrame(&t, true, 900, 300, 900000000ull);
    e = touchFrame(&t, false, 0, 0, 900000000ull);
    CHECK(e.swipe == 0 && !e.tap);

    // A sideways drag pans (the page follows it): from where it was told from
    // a tap, so the page doesn't jump; on the lift, how fast it was going.
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 300, 300, 1000);
    e = touchFrame(&t, true, 330, 302, 16000000ull);  // Past TOUCH_SLOP.
    CHECK(e.pan && e.pan_dx == 0 && e.pan_sx == 300 && e.pan_total == 30 && !e.scroll);
    now = 16000000ull;
    for (int x = 360; x <= 630; x += 30) {
        now += 16000000ull;
        e = touchFrame(&t, true, x, 300, now);
        CHECK(e.pan && e.pan_dx == x - 330 && e.pan_total == x - 300 && !e.pan_end);
    }
    e = touchFrame(&t, false, 0, 0, now + 8000000ull);
    CHECK(e.pan_end && !e.pan && e.pan_dx == 300 && e.pan_total == 330 && e.pan_vx > 1500.0f && e.pan_vx < 2000.0f);
    CHECK(!e.tap && t.glide == 0);
    // Dragged left, then held still before the lift: no speed (it settles where it is).
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 900, 300, 1000);
    touchFrame(&t, true, 860, 300, 16000000ull);
    e = touchFrame(&t, true, 700, 300, 32000000ull);
    CHECK(e.pan && e.pan_dx == -160 && e.pan_total == -200);
    for (now = 48000000ull; now < 600000000ull; now += 16000000ull)
        CHECK(touchFrame(&t, true, 700, 300, now).pan);
    e = touchFrame(&t, false, 0, 0, now);
    CHECK(e.pan_end && e.pan_vx == 0.0f && e.swipe == 0 && e.pan_total == -200);
    // An up-and-down drag never pans.
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 500, 500, 1000);
    CHECK(!touchFrame(&t, true, 510, 440, 16000000ull).pan);
    CHECK(!touchFrame(&t, true, 600, 400, 32000000ull).pan);
    CHECK(!touchFrame(&t, false, 0, 0, 48000000ull).pan_end);
    // Reduce motion (calm): a flicked list stops when the finger lifts.
    touchClear();
    touchScrollArea(0, 200, 1280, 400, 5);
    memset(&t, 0, sizeof(t));
    t.calm = true;
    touchFrame(&t, true, 500, 500, 1000);
    touchFrame(&t, true, 500, 400, 16000000ull);
    e = touchFrame(&t, true, 500, 300, 32000000ull);
    CHECK(e.scroll == -100);
    touchFrame(&t, false, 0, 0, 40000000ull);
    CHECK(t.glide == 0 && !touchActive(&t));
    // Muted (the page is moving): places drawn aren't recorded, so nothing is tapped.
    touchClear();
    touchMute(true);
    touchAdd(100, 100, 200, 50, &hit, 3, 7);
    touchMute(false);
    memset(&t, 0, sizeof(t));
    touchFrame(&t, true, 150, 120, 1000);
    CHECK(!touchFrame(&t, false, 0, 0, 2000000ull).tap);
    touchAdd(100, 100, 200, 50, &hit, 3, 7);
    touchFrame(&t, true, 150, 120, 3000000ull);
    CHECK(touchFrame(&t, false, 0, 0, 4000000ull).tap);
    touchClear();
}

int main(void)
{
    CHECK(system("rm -rf " ROOT " && mkdir -p " ROOT "/sd") == 0);
    kmSetSdRoot(ROOT "/sd");
    logOpen();
    testUtil();
    testMods();
    testRemoveAll();
    testJournal();
    testTouch();
    testPchtxt();
    testConvert();
    testArchive();
    testNet();
    testGallery();
    testTls();
    testDumpKit();
    testNexus();
    testCompat();
    testFiles();
    testPhone();
    testXferLog();
    logClose();
    printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
