// KaiMods' mod kit and what KaiMods reads from a dump: LZ4, unpacking a
// code file (NSO) with its names, the dump record (new and GameDump's),
// AI-README.md, the game's file list and checking a mod against it.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "convert.h"
#include "dumpinfo.h"
#include "dumpkit.h"
#include "gamefiles.h"
#include "select.h"
#include "util.h"

#define DK "/tmp/kmtest/dumpkit"
#define TOTK_ID 0x0100F2C0115B6000ULL
#define ER_ID 0x0400F5802371E000ULL

static void putText(const char *path, const char *text)
{
    mkdirsFor(path);
    fileWrite(path, text, strlen(text));
}

static bool fileHas(const char *path, const char *needle)
{
    char *text = fileRead(path, 4 << 20, NULL);
    bool found = text && strstr(text, needle);
    if (!found)
        printf("    (%s doesn't have \"%s\")\n", path, needle);
    free(text);
    return found;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void put64(uint8_t *p, uint64_t v)
{
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}

// A small LZ4 block writer: runs of a repeated byte become matches (offset 1),
// everything else literals. Enough to make real LZ4 for the unpacker.
static size_t lz4Length(uint8_t *out, size_t o, size_t extra)
{
    while (extra >= 255) {
        out[o++] = 255;
        extra -= 255;
    }
    out[o++] = (uint8_t)extra;
    return o;
}

static size_t lz4Encode(const uint8_t *in, size_t n, uint8_t *out)
{
    size_t i = 0, start = 0, o = 0;
    while (i < n) {
        size_t run = 0;
        if (i > 0)
            while (i + run < n && in[i + run] == in[i - 1])
                run++;
        if (run < 4 || i + run >= n) {
            i++;
            continue;
        }
        size_t lit = i - start, ml = run - 4;
        out[o++] = (uint8_t)((lit < 15 ? lit : 15) << 4 | (ml < 15 ? ml : 15));
        if (lit >= 15)
            o = lz4Length(out, o, lit - 15);
        memcpy(out + o, in + start, lit);
        o += lit;
        out[o++] = 1;
        out[o++] = 0;
        if (ml >= 15)
            o = lz4Length(out, o, ml - 15);
        i += run;
        start = i;
    }
    size_t lit = n - start;
    out[o++] = (uint8_t)((lit < 15 ? lit : 15) << 4);
    if (lit >= 15)
        o = lz4Length(out, o, lit - 15);
    memcpy(out + o, in + start, lit);
    return o + lit;
}

static void testLz4(void)
{
    // "abcd", then 12 bytes copied from 4 back (overlapping), then "xyz".
    static const uint8_t block[] = {0x48, 'a', 'b', 'c', 'd', 4, 0, 0x30, 'x', 'y', 'z'};
    uint8_t out[64];
    CHECK(lz4Decompress(block, sizeof(block), out, sizeof(out)) == 19 && !memcmp(out, "abcdabcdabcdabcdxyz", 19));
    CHECK(lz4Decompress(block, sizeof(block), out, 10) == -1);  // Doesn't fit.
    static const uint8_t far[] = {0x10, 'a', 9, 0, 0x00};      // Points before the start.
    CHECK(lz4Decompress(far, sizeof(far), out, sizeof(out)) == -1);
    static const uint8_t cut[] = {0xF0, 255};                  // Length runs off the end.
    CHECK(lz4Decompress(cut, sizeof(cut), out, sizeof(out)) == -1);
    // Long literals and long matches, through the writer.
    static uint8_t data[5000], packed[6000], back[5000];
    for (int i = 0; i < 5000; i++)
        data[i] = i < 300 ? (uint8_t)(i * 7) : i < 4000 ? 0 : (uint8_t)(i * 13);
    size_t n = lz4Encode(data, sizeof(data), packed);
    CHECK(n < 2000);
    CHECK(lz4Decompress(packed, n, back, sizeof(back)) == 5000 && !memcmp(back, data, 5000));
}

// A code file like a Switch 1 game's: text and rodata LZ4-compressed, data
// stored, MOD0 leading to a dynamic section with one export and one import.
static size_t makeNso(uint8_t *file, uint8_t *memory, uint32_t flags)
{
    memset(memory, 0, 0x3000);
    for (int i = 8; i < 0x100; i++)
        memory[i] = (uint8_t)(i * 3);           // "Code".
    put32(memory + 4, 0x100);                   // MOD0 at text + 0x100.
    memcpy(memory + 0x100, "MOD0", 4);
    put32(memory + 0x104, 0x2000 - 0x100);      // Dynamic section at 0x2000.
    // rodata: symbols at 0x1100, names at 0x1400.
    static const char names[] = "\0nnMain\0_ZN2nn2fs8OpenFileEv";
    memcpy(memory + 0x1400, names, sizeof(names));
    uint8_t *sym = memory + 0x1100 + 24;        // 1: nnMain, a function at 0x200.
    put32(sym, 1);
    sym[4] = 0x12;                               // GLOBAL FUNC
    sym[6] = 1;
    put64(sym + 8, 0x200);
    put64(sym + 16, 0x40);
    sym += 24;                                   // 2: an import.
    put32(sym, 8);
    sym[4] = 0x12;
    // data: the dynamic section, and a JUMP_SLOT relocation for the import.
    uint8_t *dyn = memory + 0x2000;
    const uint64_t tags[][2] = {{23, 0x2200}, {2, 24}, {6, 0x1100}, {5, 0x1400}, {10, sizeof(names)}, {0, 0}};
    for (int i = 0; i < 6; i++) {
        put64(dyn + i * 16, tags[i][0]);
        put64(dyn + i * 16 + 8, tags[i][1]);
    }
    put64(memory + 0x2200, 0x2800);
    put64(memory + 0x2208, (2ULL << 32) | 1026);
    memset(file, 0, 0x100);
    memcpy(file, "NSO0", 4);
    put32(file + 0x0C, flags);
    static const uint8_t bid[20] = {0x08, 0x2C, 0xE0, 0x9B, 0x06, 0xE3, 0x3A, 0x12, 0x3C, 0xB1,
                                    0xE2, 0x77, 0x0F, 0x5F, 0x91, 0x47, 0x70, 0x90, 0x33, 0xDB};
    memcpy(file + 0x40, bid, 20);
    size_t at = 0x100;
    for (int s = 0; s < 3; s++) {
        uint8_t *seg = file + 0x10 + s * 0x10;
        put32(seg, (uint32_t)at);
        put32(seg + 4, (uint32_t)(s * 0x1000));
        put32(seg + 8, 0x1000);
        size_t stored;
        if (flags & (1u << s))
            stored = lz4Encode(memory + s * 0x1000, 0x1000, file + at);
        else {
            memcpy(file + at, memory + s * 0x1000, 0x1000);
            stored = 0x1000;
        }
        put32(file + 0x60 + s * 4, (uint32_t)stored);
        at += stored;
    }
    put32(file + 0x3C, 0x500);                  // bss
    put32(file + 0x90, 0x400);                  // dynstr, from rodata
    put32(file + 0x94, sizeof(names));
    put32(file + 0x98, 0x100);                  // dynsym, from rodata
    put32(file + 0x9C, 72);
    return at;
}

static void testNso(void)
{
    static uint8_t file[0x8000], memory[0x3000];
    size_t size = makeNso(file, memory, 3);
    CHECK(fileWrite(DK "/exefs/main", file, size));
    NsoFacts f;
    char error[200] = "";
    CHECK(nsoUnpack(DK "/exefs/main", DK "/code/main", &f, error, sizeof(error)));
    if (error[0])
        printf("    %s\n", error);
    CHECK_STR(f.build_id, "082CE09B06E33A123CB1E2770F5F9147709033DB");
    CHECK(f.image_size == 0x3000 && f.text[1] == 0x1000 && f.rodata[0] == 0x1000 && f.bss_size == 0x500);
    CHECK(f.symbols == 1 && f.imports == 1);
    size_t got = 0;
    char *image = fileRead(DK "/code/main.bin", 1 << 20, &got);
    CHECK(image && got == 0x3000 && !memcmp(image, memory, 0x3000));
    free(image);
    CHECK(fileHas(DK "/code/main.txt", "build_id=082CE09B06E33A123CB1E2770F5F9147709033DB"));
    CHECK(fileHas(DK "/code/main.txt", "0x00000200  func   nnMain"));
    CHECK(fileHas(DK "/code/main.txt", "0x00002800  import _ZN2nn2fs8OpenFileEv"));
    CHECK(fileHas(DK "/code/main.txt", "+ 0x100"));
    // Switch 2 code (ZBIC) isn't unpacked; a cut file or another file is refused.
    size = makeNso(file, memory, 0x83);
    fileWrite(DK "/exefs/zbic", file, size);
    CHECK(!nsoUnpack(DK "/exefs/zbic", DK "/code/zbic", &f, error, sizeof(error)) && f.zbic);
    size = makeNso(file, memory, 3);
    fileWrite(DK "/exefs/cut", file, size - 40);
    CHECK(!nsoUnpack(DK "/exefs/cut", DK "/code/cut", &f, error, sizeof(error)) && strstr(error, "cut short"));
    putText(DK "/exefs/npdm", "META not a code file");
    CHECK(!nsoUnpack(DK "/exefs/npdm", DK "/code/npdm", &f, error, sizeof(error)));
}

static void testDumpInfo(void)
{
    // A GameDump dump (info.txt) is read as it is.
    char folder[KM_PATH_MAX], path[KM_PATH_MAX];
    dumpInfoFolder(TOTK_ID, folder, sizeof(folder));
    CHECK(strstr(folder, "kaihen-dump/0100F2C0115B6000") != NULL);
    pathJoin(path, sizeof(path), folder, "info.txt");
    putText(path, "game=The Legend of Zelda: Tears of the Kingdom\nprogram_id=0100F2C0115B6000\n"
                  "display_version=1.0.0\nrunning_now=yes\ncode_from=base v0 (cartridge)\n"
                  "file=exefs/main size=123 sha256=ab\n"
                  "nso=main build_id=082CE09B06E33A123CB1E2770F5F9147709033DB000000000000000000000000 "
                  "ips_name=082CE09B06E33A123CB1E2770F5F9147709033DB.ips flags=0x3F compression=LZ4 "
                  "kaihen_ips_patches=yes\nromfs_files=5 romfs_bytes=1234 listing_errors=0\n");
    pathJoin(path, sizeof(path), folder, "romfs_list.txt");
    putText(path, "# size\tpath (every file in the game's RomFS)\n"
                  "100\t/Pack/Actor/SpObj_Rocket_A_01.pack.zs\n200\t/Pack/Actor/Weapon_Sword_001.pack.zs\n"
                  "300\t/System/Resource/ResourceSizeTable.Product.100.rsizetable.zs\n"
                  "400\t/Pack/ZsDic.pack.zs\n234\t/Mals/USen.Product.100.sarc.zs\n");
    DumpInfo d;
    CHECK(dumpInfoLoad(TOTK_ID, &d) && d.found);
    CHECK_STR(d.name, "The Legend of Zelda: Tears of the Kingdom");
    CHECK_STR(d.build_id, "082CE09B06E33A123CB1E2770F5F9147709033DB");
    CHECK_STR(d.code_version, "1.0.0");
    CHECK_STR(d.data_version, "1.0.0");
    CHECK(d.data_files == 5 && d.data_bytes == 1234 && d.code_readable);
    char list[KM_PATH_MAX];
    CHECK(dumpInfoListFor(TOTK_ID, "1.0.0", list, sizeof(list)) && strstr(list, "romfs_list.txt"));
    CHECK(!dumpInfoListFor(TOTK_ID, "1.2.1", list, sizeof(list)));  // The game was updated since.
    // KaiMods' own record (kaimods-dump.ini) wins, and keeps each part's version.
    d.data_all = true;
    strCopy(d.code_version, sizeof(d.code_version), "1.0.0");
    strCopy(d.data_version, sizeof(d.data_version), "1.2.1");
    CHECK(dumpInfoSave(TOTK_ID, &d));
    DumpInfo again;
    CHECK(dumpInfoLoad(TOTK_ID, &again) && again.data_all && !strcmp(again.data_version, "1.2.1"));
    CHECK(!strcmp(again.build_id, d.build_id) && again.data_files == 5 && again.updated > 0);
    pathJoin(path, sizeof(path), folder, "kaimods-dump.ini");
    CHECK(fileExists(path));
    pathJoin(path, sizeof(path), folder, "dumptruck.ini");
    CHECK(!fileExists(path));  // No other name is written.
    // A record under the name dumps had before 1.1 (dumptruck.ini) is still read.
    DumpInfo older;
    memset(&older, 0, sizeof(older));
    strCopy(older.name, sizeof(older.name), "Elden Ring");
    strCopy(older.code_version, sizeof(older.code_version), "1.0.0");
    strCopy(older.data_version, sizeof(older.data_version), "1.0.0");
    CHECK(dumpInfoSave(0x0400F5802371E000ULL, &older));
    char er_folder[KM_PATH_MAX], er_new[KM_PATH_MAX], er_old[KM_PATH_MAX];
    dumpInfoFolder(0x0400F5802371E000ULL, er_folder, sizeof(er_folder));
    pathJoin(er_new, sizeof(er_new), er_folder, "kaimods-dump.ini");
    pathJoin(er_old, sizeof(er_old), er_folder, "dumptruck.ini");
    CHECK(rename(er_new, er_old) == 0);
    DumpInfo read_old;
    CHECK(dumpInfoLoad(0x0400F5802371E000ULL, &read_old) && read_old.found);
    CHECK_STR(read_old.name, "Elden Ring");
    CHECK_STR(read_old.data_version, "1.0.0");
    CHECK(dumpInfoListFor(TOTK_ID, "1.2.1", list, sizeof(list)));
    strCopy(d.data_version, sizeof(d.data_version), "1.0.0");
    CHECK(dumpInfoSave(TOTK_ID, &d));
    DumpInfo none;
    CHECK(!dumpInfoLoad(0x0100000000999000ULL, &none) && !none.found);
}

static void testGuide(void)
{
    char folder[KM_PATH_MAX], path[KM_PATH_MAX];
    dumpInfoFolder(TOTK_ID, folder, sizeof(folder));
    pathJoin(path, sizeof(path), folder, "romfs/Pack/ZsDic.pack.zs");
    putText(path, "dictionaries");
    pathJoin(path, sizeof(path), folder, "code/main.bin");
    putText(path, "code");
    GuideFacts g = {"The Legend of Zelda: Tears of the Kingdom", TOTK_ID, "0100f2c0115b6000", "1.0.0",
                    "082CE09B06E33A123CB1E2770F5F9147709033DB", false, true, false};
    CHECK(dumpWriteGuide(folder, &g));
    pathJoin(path, sizeof(path), folder, "AI-README.md");
    CHECK(fileHas(path, "# The Legend of Zelda: Tears of the Kingdom 1.0.0: mod kit"));
    CHECK(fileHas(path, "sdmc:/kaihen/contents/0100f2c0115b6000/romfs/<path>"));
    CHECK(fileHas(path, "0100F2C0115B6000/romfs/<path of each data file>"));
    // Install as mod's layout: the program ID folder, for a code patch too (so the game is known).
    CHECK(fileHas(path, "0100F2C0115B6000/exefs/082CE09B06E33A123CB1E2770F5F9147709033DB.ips"));
    CHECK(fileHas(path, "a `mod.ini` in it isn't read"));
    CHECK(fileHas(path, "sdmc:/kaihen/mods/0100f2c0115b6000/<mod folder>/"));
    CHECK(fileHas(path, "`exefs_patches/<BUILD ID>.ips` (IPS only)"));
    // .pchtxt's two silent traps, and where each code file's .ips name is.
    CHECK(fileHas(path, "must come after the\n  `@nsobid-<BUILD ID>` line"));
    CHECK(fileHas(path, "only the first byte would be kept"));
    CHECK(fileHas(path, "`info.txt` lists every code file"));
    // Pick files and Every game file (the dump menu), and the longer guide.
    CHECK(fileHas(path, "**Pick files**: tick files and whole folders"));
    CHECK(fileHas(path, "pick **Every game file**"));
    CHECK(!fileHas(path, "Choose files"));
    CHECK(fileHas(path, "`docs/MAKING_MODS_WITH_AI.md`"));
    CHECK(!fileHas(path, "folder with mod.ini"));
    CHECK(fileHas(path, "| `pack.zs` | 3 |"));
    CHECK(fileHas(path, "| `Pack/` | 3 |"));
    CHECK(fileHas(path, "ResourceSizeTable.Product.100.rsizetable.zs"));
    CHECK(!fileHas(path, "Product.100.Nin_NX_NVN"));
    CHECK(fileHas(path, "`code/main.bin`"));
    CHECK(fileHas(path, "(5 files,"));
    CHECK(fileHas(path, "game_version=1.0.0"));
    // A Switch 2 game: no code, the Elden Ring notes, and no list yet.
    char er[KM_PATH_MAX];
    dumpInfoFolder(ER_ID, er, sizeof(er));
    mkdirs(er);
    GuideFacts e = {"ELDEN RING Tarnished Edition", ER_ID, "0400f5802371e000", "1.0.1", "", true, false, true};
    CHECK(dumpWriteGuide(er, &e));
    pathJoin(path, sizeof(path), er, "AI-README.md");
    CHECK(fileHas(path, "can't be read or patched"));
    CHECK(fileHas(path, "regulation.bin"));
    CHECK(fileHas(path, "weren't listed yet"));
    CHECK(fileHas(path, "0400F5802371E000/romfs/"));
    CHECK(!fileHas(path, ".pchtxt") && !fileHas(path, "exefs_patches/<BUILD ID>.ips"));  // No code mods.
    // Tears of the Kingdom's Switch 2 Edition (it runs as 0400...): the same notes, and from 1.4.0
    // the size table's name has the platform in it.
    char s2[KM_PATH_MAX];
    dumpInfoFolder(0x0400F2C0115B6000ULL, s2, sizeof(s2));
    mkdirs(s2);
    GuideFacts t2 = {"The Legend of Zelda: Tears of the Kingdom", 0x0400F2C0115B6000ULL, "0400f2c0115b6000", "1.4.2",
                     "", false, false, false};
    CHECK(dumpWriteGuide(s2, &t2));
    pathJoin(path, sizeof(path), s2, "AI-README.md");
    CHECK(fileHas(path, "## Notes for Tears of the Kingdom"));
    CHECK(fileHas(path, "ResourceSizeTable.Product.142.Nin_NX_NVN.rsizetable.zs"));
}

static void testGameFiles(void)
{
    char folder[KM_PATH_MAX], list[KM_PATH_MAX];
    dumpInfoFolder(TOTK_ID, folder, sizeof(folder));
    pathJoin(list, sizeof(list), folder, "romfs_list.txt");
    GameFiles gf;
    CHECK(gameFilesLoad(list, "1.0.0", &gf) && gf.count == 5);
    CHECK(gameFilesHas(&gf, "Pack/Actor/SpObj_Rocket_A_01.pack.zs"));
    CHECK(gameFilesHas(&gf, "/pack/actor/spobj_rocket_a_01.PACK.zs"));
    CHECK(!gameFilesHas(&gf, "Pack/Actor/Other.pack.zs"));
    CHECK(gameFilesHasDir(&gf, "Pack/Actor") && gameFilesHasDir(&gf, "/pack/") && gameFilesHasDir(&gf, "System"));
    CHECK(gameFilesHasDir(&gf, "System/Resource") && !gameFilesHasDir(&gf, "Model"));
    CHECK(!gameFilesHasDir(&gf, "Pack/ZsDic.pack.zs") && !gameFilesHasDir(&gf, "Pack/Act"));
    // A mod checked against it: the size table for 1.2.1 is renamed for 1.0.0, so it counts.
    ConvGame game = {"0100f2c0115b6000", "1.0.0", "", NULL};
    char *paths[] = {"Rocket/romfs/Pack/Actor/SpObj_Rocket_A_01.pack.zs", "Rocket/romfs/Pack/Actor/New.pack.zs",
                     "Rocket/romfs/Model/Rocket.bfres.zs",
                     "Rocket/romfs/System/Resource/ResourceSizeTable.Product.121.rsizetable.zs"};
    static ConvPlan plan;
    CHECK(convAnalyzePaths(paths, 4, &game, &plan));
    ConvFit fit;
    convCheckFiles(&plan, &game, &gf, &fit);
    CHECK(fit.files == 4 && fit.replaces == 2 && fit.adds == 1 && fit.unknown == 1);
    CHECK(!strcmp(fit.example, "romfs/Model/Rocket.bfres.zs"));
    char why[400];
    CHECK(convFitsGame(&fit, "1.0.0", why, sizeof(why)) && !why[0]);
    convPlanFree(&plan);
    // Most files where the game has none: made for something else.
    char *other[] = {"Skin/romfs/parts/am_m_1000.partsbnd.dcx", "Skin/romfs/chr/c0000.texbnd.dcx",
                     "Skin/romfs/Pack/Actor/SpObj_Rocket_A_01.pack.zs"};
    CHECK(convAnalyzePaths(other, 3, &game, &plan));
    convCheckFiles(&plan, &game, &gf, &fit);
    CHECK(fit.files == 3 && fit.unknown == 2 && fit.replaces == 1);
    CHECK(!convFitsGame(&fit, "1.0.0", why, sizeof(why)) && strstr(why, "2 of 3 files"));
    convPlanFree(&plan);
    gameFilesFree(&gf);
    CHECK(!gameFilesLoad(DK "/no-such-list.txt", "1.0.0", &gf));
    putText(DK "/empty-list.txt", "# size\tpath\n");
    CHECK(!gameFilesLoad(DK "/empty-list.txt", "1.0.0", &gf));
}

// want.txt as Notepad or PowerShell saves it (a byte-order mark, Windows line
// ends and slashes), and the default picks, which take nothing from Mario Kart.
static void testSelect(void)
{
    static WantList w;
    selectParseWant("\xEF\xBB\xBF/RaceCommon/Item/ItemKoura/\r\nDriver\\Mario.bfres\r\n# note\r\n\r\n", &w);
    CHECK(w.count == 2);
    CHECK(selectWanted(&w, "/RaceCommon/Item/ItemKoura/Koura.bfres"));
    CHECK(selectWanted(&w, "/driver/mario.bfres"));
    CHECK(!selectWanted(&w, "/Kart/Mario.bfres"));
    CHECK(!selectDefault("/Driver/Mario.bfres", 1000));
    CHECK(selectDefault("/regulation.bin", 1925376));
}

// Choose files (the dump question, Y): what's typed on the console becomes
// want.txt's patterns, counted against the list from the last dump.
static void testChooseFiles(void)
{
    static WantList w;
    memset(&w, 0, sizeof(w));
    CHECK(selectFromInput(" zonai, Pack\\Actor\\ ;*.bfres,, regulation.bin ,ZONAI", &w) == 4);
    CHECK(w.count == 4);
    CHECK_STR(w.patterns[0], "/*zonai*");
    CHECK_STR(w.patterns[1], "/Pack/Actor/");
    CHECK_STR(w.patterns[2], "/**.bfres");
    CHECK_STR(w.patterns[3], "/*regulation.bin*");
    CHECK(selectWanted(&w, "/Pack/Actor/SpObj_Rocket_A_01.pack.zs"));    // The folder.
    CHECK(selectWanted(&w, "/Model/ZonaiDevice/Zonai_Fan.bfres"));       // A word, any case.
    CHECK(selectWanted(&w, "/Model/Link.bfres"));                        // A name pattern, any folder.
    CHECK(selectWanted(&w, "/Bfres.bfres"));                             // ... and the top one.
    CHECK(selectWanted(&w, "/regulation.bin"));
    CHECK(!selectWanted(&w, "/System/Resource/ResourceSizeTable.Product.100.rsizetable.zs"));
    CHECK(!selectWanted(&w, "/Pack/ActorInfo.byml"));  // Not in the folder Pack/Actor/.
    CHECK(selectFromInput("/Pack/Actor/, zonai", &w) == 0 && w.count == 4);  // Typed again: once.
    CHECK(selectFromInput("  , ;", &w) == 0);
    // Counted against the list (Windows line ends too).
    const char *list = "# size\tpath\n100\t/Pack/Actor/SpObj_Rocket_A_01.pack.zs\r\n250\t/Model/Zonai_Fan.bfres\n"
                       "300\t/System/Resource/ResourceSizeTable.Product.100.rsizetable.zs\n7\t/Mals/USen.sarc.zs";
    long long bytes = 0;
    CHECK(selectCountList(&w, list, &bytes) == 2 && bytes == 350);
    static WantList none;
    memset(&none, 0, sizeof(none));
    selectFromInput("Mals/", &none);
    CHECK(selectCountList(&none, list, NULL) == 1);
    // Saved to want.txt next to the dump (made the first time), each pattern once, and read by the
    // dumper as typed. What's there already (written by hand) stays.
    char folder[KM_PATH_MAX], path[KM_PATH_MAX];
    dumpInfoFolder(TOTK_ID, folder, sizeof(folder));
    pathJoin(path, sizeof(path), folder, "want.txt");
    remove(path);
    int added = -1;
    CHECK(dumpWantAdd(TOTK_ID, &w, &added) && added == 4);
    static WantList back;
    char *text = fileRead(path, 65536, NULL);
    CHECK(text && text[0] == '#');
    selectParseWant(text, &back);
    free(text);
    CHECK(back.count == 4 && !strcmp(back.patterns[1], "/Pack/Actor/") && !strcmp(back.patterns[2], "/**.bfres"));
    CHECK(dumpWantAdd(TOTK_ID, &w, &added) && added == 0);
    putText(path, "/Mals/USen.Product.100.sarc.zs");  // By hand, with no line end.
    CHECK(dumpWantAdd(TOTK_ID, &none, &added) && added == 1);
    CHECK(dumpWantAdd(TOTK_ID, &w, &added) && added == 4);
    text = fileRead(path, 65536, NULL);
    selectParseWant(text, &back);
    free(text);
    CHECK(back.count == 6 && !strcmp(back.patterns[0], "/Mals/USen.Product.100.sarc.zs") &&
          !strcmp(back.patterns[1], "/Mals/"));
    remove(path);
    // A want.txt.txt (as Windows names a text file called want.txt) is the one added to.
    char other[KM_PATH_MAX];
    pathJoin(other, sizeof(other), folder, "want.txt.txt");
    putText(other, "/regulation.bin\n");
    CHECK(dumpWantAdd(TOTK_ID, &none, &added) && added == 1 && !fileExists(path));
    text = fileRead(other, 65536, NULL);
    CHECK(text && strstr(text, "/regulation.bin\n/Mals/\n"));
    free(text);
    remove(other);
}

// Picking files from the list (Pick files in the dump menu): a folder's
// folders and files, picks of files and whole folders.
static void testPickFiles(void)
{
    const char *list = "# size\tpath\n100\t/Pack/Actor/Zonai_Rocket.pack.zs\n50\t/Pack/Actor/Player.pack.zs\r\n"
                       "7\t/Pack/ActorInfo.byml\n1000\t/Model/Zonai_Fan.bfres\n3\t/version.txt\n"
                       "20\t/Pack/Actor/zonai_Fan.pack.zs\n9\t/event/Opening.bfevfl\n5\t/Alpha.txt\n"
                       "4\t/Pack/Sub/Deep/x.bin\n";
    static SelectEntry e[16];
    int total = -1;
    int n = selectListFolder(list, "/", e, 16, &total);
    CHECK(n == 5 && total == 5);
    // Folders first, by name with case ignored; then files.
    CHECK_STR(e[0].name, "event");
    CHECK(e[0].folder && e[0].files == 1 && e[0].bytes == 9);
    CHECK_STR(e[1].name, "Model");
    CHECK_STR(e[2].name, "Pack");
    CHECK(e[2].folder && e[2].files == 5 && e[2].bytes == 181);
    CHECK_STR(e[3].name, "Alpha.txt");
    CHECK(!e[3].folder && e[3].files == 1 && e[3].bytes == 5);
    CHECK_STR(e[4].name, "version.txt");
    n = selectListFolder(list, "/Pack/", e, 16, &total);
    CHECK(n == 3 && total == 3);
    CHECK_STR(e[0].name, "Actor");
    CHECK(e[0].files == 3 && e[0].bytes == 170);
    CHECK_STR(e[1].name, "Sub");
    CHECK_STR(e[2].name, "ActorInfo.byml");
    n = selectListFolder(list, "/Pack/Actor/", e, 16, NULL);
    CHECK(n == 3 && !strcmp(e[0].name, "Player.pack.zs") && !strcmp(e[2].name, "Zonai_Rocket.pack.zs"));
    CHECK(e[0].bytes == 50);  // Windows line ends too.
    n = selectListFolder(list, "/Pack/", e, 2, &total);  // No room for all: how many there are.
    CHECK(n == 2 && total == 3);
    CHECK(selectListFolder(list, "/Nothing/", e, 16, &total) == 0 && total == 0);
    // Picks: files and whole folders; a folder takes the place of the picks inside it.
    static WantList w;
    memset(&w, 0, sizeof(w));
    CHECK(selectToggle(&w, "/Pack/Actor/Player.pack.zs") && w.count == 1);
    CHECK(selectPicked(&w, "/Pack/Actor/Player.pack.zs") == 2);
    CHECK(selectPicked(&w, "/pack/actor/player.pack.zs") == 2);
    CHECK(selectPicked(&w, "/Pack/Actor/") == 0);
    selectFromInput("zonai", &w);  // Typed: kept when a folder is picked.
    CHECK(w.count == 2 && selectPicked(&w, "/Model/Zonai_Fan.bfres") == 0);
    CHECK(selectToggle(&w, "/Pack/") && w.count == 2);
    CHECK_STR(w.patterns[0], "/*zonai*");
    CHECK_STR(w.patterns[1], "/Pack/");
    CHECK(selectPicked(&w, "/Pack/Actor/Player.pack.zs") == 1 && selectPicked(&w, "/Pack/Actor/") == 1);
    CHECK(selectPicked(&w, "/Pack/") == 2 && selectPicked(&w, "/PackX/a") == 0);
    long long bytes = 0;
    CHECK(selectCountList(&w, list, &bytes) == 6 && bytes == 1181);  // Pack/ (5) and Zonai_Fan.bfres.
    CHECK(!selectToggle(&w, "/Pack/") && w.count == 1);  // Unpicked.
    CHECK(!selectToggle(&w, "") && !selectToggle(&w, "Pack/") && w.count == 1);
    memset(&w, 0, sizeof(w));
    char path[32];
    for (int i = 0; i < SELECT_MAX_PATTERNS; i++) {
        snprintf(path, sizeof(path), "/f%d", i);
        selectToggle(&w, path);
    }
    CHECK(w.count == SELECT_MAX_PATTERNS && !selectToggle(&w, "/one-more") && w.count == SELECT_MAX_PATTERNS);
    CHECK(!selectToggle(&w, "/f7") && w.count == SELECT_MAX_PATTERNS - 1);  // Room again.
}

void testDumpKit(void)
{
    testSelect();
    testChooseFiles();
    testPickFiles();
    testLz4();
    testNso();
    testDumpInfo();
    testGuide();
    testGameFiles();
}
