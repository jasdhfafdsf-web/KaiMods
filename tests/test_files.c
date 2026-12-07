// Files: listing, safe copy and move, protected places, names.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "check.h"
#include "files.h"
#include "util.h"

#define FROOT "/tmp/kmtest/sd"

static void put(const char *path, const char *text)
{
    mkdirsFor(path);
    FILE *f = fopen(path, "wb");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static long long g_limit_bytes;
static long long limitHook(const char *path)
{
    return strstr(path, "/fat32/") ? g_limit_bytes : 0;
}

static bool cancelAfterFirst(const FilesProgress *p, void *user)
{
    (void)p;
    int *calls = user;
    return (*calls)++ < 0;
}

void testFiles(void)
{
    char error[300], out[KM_PATH_MAX];
    // Kinds and names.
    CHECK(filesKind("a.PNG", false) == FILE_PICTURE);
    CHECK(filesKind("mod.7z", false) == FILE_ARCHIVE);
    CHECK(filesKind("readme.txt", false) == FILE_TEXT);
    CHECK(filesKind("x", true) == FILE_FOLDER);
    CHECK(filesNameOk("Cool Mod v2"));
    CHECK(!filesNameOk("a/b"));
    CHECK(!filesNameOk("what?"));
    CHECK(!filesNameOk(".."));
    CHECK(!filesNameOk("caf\xC3\xA9"));  // Not ASCII: the SD card would hide it.
    CHECK(!filesNameOk("trailing."));

    // Protected places.
    CHECK(filesProtected(FROOT "/Nintendo") != NULL);
    CHECK(filesProtected(FROOT "/nintendo/Contents/x") != NULL);
    CHECK(filesProtected(FROOT "/hbmenu.nro") != NULL);
    CHECK(filesProtected(FROOT "/kaihen") != NULL);
    CHECK(filesProtected(FROOT "/kaihen/config/kaihen.ini") != NULL);
    CHECK(filesProtected(FROOT "/kaihen/mods/.state/x/y.on") != NULL);
    CHECK(filesProtected(FROOT "/kaihen/contents") != NULL);
    CHECK(filesProtected(FROOT "/kaihen/contents/0100f2c0115b6000") == NULL);
    CHECK(filesProtected(FROOT "/kaihen/mods/inbox/a.zip") == NULL);
    CHECK(filesProtected(FROOT "/Downloads/a.zip") == NULL);
    CHECK(filesProtected(FROOT) != NULL);
    filesSetSelf(FROOT "/switch/kaimods/KaiMods.nro");
    CHECK(filesProtected(FROOT "/switch/kaimods/KaiMods.nro") != NULL);
    CHECK(filesProtected("/tmp/kmtest/usb/anything") == NULL);

    // KaiMods' own file: a PC may replace it only once KaiMods has let go of
    // it (its romfs copied out); Files on the console keeps it safe either way.
    put(FROOT "/switch/kaimods/KaiMods.nro", "nro");
    CHECK(!filesSelfReplaceable(FROOT "/switch/kaimods/KaiMods.nro"));
    filesSetSelfFree(true);
    CHECK(filesSelfReplaceable(FROOT "/switch/kaimods/KaiMods.nro"));
    CHECK(filesSelfReplaceable(FROOT "/switch/kaimods/kaimods.NRO"));
    CHECK(!filesSelfReplaceable(FROOT "/switch/kaimods/Other.nro"));
    CHECK(!filesSelfReplaceable(FROOT "/hbmenu.nro"));
    CHECK(!filesSelfReplaceable(FROOT "/switch/kaimods"));
    CHECK(!filesSelfReplaceable(NULL));
    CHECK(filesProtected(FROOT "/switch/kaimods/KaiMods.nro") != NULL);
    CHECK(!filesDelete(FROOT "/switch/kaimods/KaiMods.nro", error, sizeof(error)));
    CHECK(fileExists(FROOT "/switch/kaimods/KaiMods.nro"));
    filesSetSelfFree(false);
    CHECK(!filesSelfReplaceable(FROOT "/switch/kaimods/KaiMods.nro"));
    remove(FROOT "/switch/kaimods/KaiMods.nro");

    // Mirroring (KaiMods' own files to the SD card): equal bytes aren't
    // written again, changes are, and what the source no longer has goes.
    {
        const char *from = "/tmp/kmtest/mirror/from", *to = "/tmp/kmtest/mirror/to";
        removeTree("/tmp/kmtest/mirror");
        put("/tmp/kmtest/mirror/from/phone.html", "<html>");
        put("/tmp/kmtest/mirror/from/catalog/a.json", "{\"a\":1}");
        put("/tmp/kmtest/mirror/from/catalog/b.json", "{}");
        put("/tmp/kmtest/mirror/from/empty.txt", "");
        CHECK(filesMirror(from, to));
        CHECK(filesEqual("/tmp/kmtest/mirror/from/phone.html", "/tmp/kmtest/mirror/to/phone.html"));
        CHECK(filesEqual("/tmp/kmtest/mirror/from/catalog/a.json", "/tmp/kmtest/mirror/to/catalog/a.json"));
        CHECK(filesEqual("/tmp/kmtest/mirror/from/catalog/b.json", "/tmp/kmtest/mirror/to/catalog/b.json"));
        CHECK(fileSize("/tmp/kmtest/mirror/to/empty.txt") == 0);
        struct stat before, after, other;
        CHECK(stat("/tmp/kmtest/mirror/to/catalog/a.json", &before) == 0);
        CHECK(stat("/tmp/kmtest/mirror/to/catalog/b.json", &other) == 0);
        put("/tmp/kmtest/mirror/from/catalog/a.json", "{\"a\":2}");
        put("/tmp/kmtest/mirror/to/stale.txt", "old");
        put("/tmp/kmtest/mirror/to/catalog/gone.json", "old");
        put("/tmp/kmtest/mirror/to/oldfolder/x/y.txt", "old");
        CHECK(filesMirror(from, to));
        size_t size = 0;
        char *text = fileRead("/tmp/kmtest/mirror/to/catalog/a.json", 100, &size);
        CHECK(text && !strcmp(text, "{\"a\":2}"));
        free(text);
        CHECK(stat("/tmp/kmtest/mirror/to/catalog/a.json", &after) == 0 && after.st_ino != before.st_ino);
        CHECK(stat("/tmp/kmtest/mirror/to/catalog/b.json", &after) == 0 && after.st_ino == other.st_ino);
        CHECK(!fileExists("/tmp/kmtest/mirror/to/stale.txt"));
        CHECK(!fileExists("/tmp/kmtest/mirror/to/catalog/gone.json"));
        CHECK(!dirExists("/tmp/kmtest/mirror/to/oldfolder"));
        CHECK(fileExists("/tmp/kmtest/mirror/to/phone.html"));
        // A file where a folder was, and a folder where a file was.
        removeTree("/tmp/kmtest/mirror/to/catalog");
        put("/tmp/kmtest/mirror/to/catalog", "a file");
        mkdirs("/tmp/kmtest/mirror/to/phone.html/inside");
        CHECK(filesMirror(from, to));
        CHECK(dirExists("/tmp/kmtest/mirror/to/catalog"));
        CHECK(filesEqual("/tmp/kmtest/mirror/from/catalog/b.json", "/tmp/kmtest/mirror/to/catalog/b.json"));
        CHECK(filesEqual("/tmp/kmtest/mirror/from/phone.html", "/tmp/kmtest/mirror/to/phone.html"));
        // One file, and a source that isn't there.
        CHECK(filesMirror("/tmp/kmtest/mirror/from/phone.html", "/tmp/kmtest/mirror/one/page.html"));
        CHECK(filesEqual("/tmp/kmtest/mirror/from/phone.html", "/tmp/kmtest/mirror/one/page.html"));
        CHECK(!filesMirror("/tmp/kmtest/mirror/missing", "/tmp/kmtest/mirror/x"));
        CHECK(!fileExists("/tmp/kmtest/mirror/x"));
        removeTree("/tmp/kmtest/mirror");
    }

    // Listing: folders first, then A to Z; Nintendo left out at the top.
    put(FROOT "/Nintendo/Album/x.jpg", "jpg");
    put(FROOT "/fdl/b.txt", "bee");
    put(FROOT "/fdl/A.zip", "zip");
    put(FROOT "/fdl/sub/c.png", "png");
    FileList l;
    CHECK(filesList(FROOT "/fdl", &l));
    CHECK(l.count == 3);
    if (l.count == 3) {
        CHECK_STR(l.items[0].name, "sub");
        CHECK_STR(l.items[1].name, "A.zip");
        CHECK_STR(l.items[2].name, "b.txt");
        CHECK(l.items[2].size == 3);
    }
    filesListFree(&l);
    CHECK(filesList(FROOT, &l));
    for (int i = 0; i < l.count; i++)
        CHECK(strcmp(l.items[i].name, "Nintendo") != 0);
    filesListFree(&l);

    // Copy: a free name, nothing overwritten, no temporary left.
    mkdirs("/tmp/kmtest/usb");
    CHECK(filesCopy(FROOT "/fdl/b.txt", "/tmp/kmtest/usb", out, sizeof(out), NULL, NULL, error, sizeof(error)));
    CHECK_STR(out, "/tmp/kmtest/usb/b.txt");
    CHECK(filesCopy(FROOT "/fdl/b.txt", "/tmp/kmtest/usb", out, sizeof(out), NULL, NULL, error, sizeof(error)));
    CHECK_STR(out, "/tmp/kmtest/usb/b (2).txt");
    CHECK(filesEqual(FROOT "/fdl/b.txt", "/tmp/kmtest/usb/b (2).txt"));
    CHECK(!fileExists("/tmp/kmtest/usb/b.txt" FILES_PART));
    // A folder, and everything in it.
    CHECK(filesCopy(FROOT "/fdl", "/tmp/kmtest/usb", out, sizeof(out), NULL, NULL, error, sizeof(error)));
    CHECK(fileExists("/tmp/kmtest/usb/fdl/sub/c.png"));
    CHECK(!dirExists("/tmp/kmtest/usb/fdl" FILES_PART));
    // Never into itself.
    CHECK(!filesCopy(FROOT "/fdl", FROOT "/fdl/sub", out, sizeof(out), NULL, NULL, error, sizeof(error)));
    // Cancelled: nothing left behind.
    int calls = 0;
    CHECK(!filesCopy(FROOT "/fdl", "/tmp/kmtest/usb/cancel", out, sizeof(out), cancelAfterFirst, &calls, error,
                     sizeof(error)) ||
          !dirExists("/tmp/kmtest/usb/cancel"));
    mkdirs("/tmp/kmtest/usb/cancel");
    calls = 0;
    CHECK(!filesCopy(FROOT "/fdl", "/tmp/kmtest/usb/cancel", out, sizeof(out), cancelAfterFirst, &calls, error,
                     sizeof(error)));
    CHECK(!dirExists("/tmp/kmtest/usb/cancel/fdl" FILES_PART) && !dirExists("/tmp/kmtest/usb/cancel/fdl"));
    // A drive's file size limit (FAT32).
    mkdirs("/tmp/kmtest/usb/fat32");
    filesSetLimitHook(limitHook);
    g_limit_bytes = 2;
    CHECK(!filesCopy(FROOT "/fdl/b.txt", "/tmp/kmtest/usb/fat32", out, sizeof(out), NULL, NULL, error,
                     sizeof(error)));
    CHECK(strstr(error, "too big") != NULL);
    CHECK(!fileExists("/tmp/kmtest/usb/fat32/b.txt"));
    filesSetLimitHook(NULL);
    // Nothing is written into protected places.
    CHECK(!filesCopy(FROOT "/fdl/b.txt", FROOT "/kaihen", out, sizeof(out), NULL, NULL, error, sizeof(error)) ||
          !dirExists(FROOT "/kaihen"));
    mkdirs(FROOT "/kaihen/config");
    CHECK(!filesCopy(FROOT "/fdl/b.txt", FROOT "/kaihen/config", out, sizeof(out), NULL, NULL, error,
                     sizeof(error)));
    CHECK(!fileExists(FROOT "/kaihen/config/b.txt"));

    // Move: a rename on the same drive.
    put(FROOT "/fdl/move.txt", "moving");
    mkdirs(FROOT "/fdl/to");
    CHECK(filesMove(FROOT "/fdl/move.txt", FROOT "/fdl/to", out, sizeof(out), NULL, NULL, error, sizeof(error)));
    CHECK(fileExists(FROOT "/fdl/to/move.txt") && !fileExists(FROOT "/fdl/move.txt"));
    // Already there: nothing to do.
    CHECK(filesMove(FROOT "/fdl/to/move.txt", FROOT "/fdl/to", out, sizeof(out), NULL, NULL, error, sizeof(error)));
    CHECK(fileExists(FROOT "/fdl/to/move.txt"));
    // Protected things stay put.
    put(FROOT "/kaihen/config/kaihen.ini", "[x]");
    CHECK(!filesMove(FROOT "/kaihen/config/kaihen.ini", FROOT "/fdl", out, sizeof(out), NULL, NULL, error,
                     sizeof(error)));
    CHECK(fileExists(FROOT "/kaihen/config/kaihen.ini"));

    // Rename, new folder, delete.
    CHECK(filesRename(FROOT "/fdl/to/move.txt", "moved.txt", error, sizeof(error)));
    CHECK(fileExists(FROOT "/fdl/to/moved.txt"));
    CHECK(!filesRename(FROOT "/fdl/to/moved.txt", "bad:name", error, sizeof(error)));
    CHECK(!filesRename(FROOT "/kaihen/config/kaihen.ini", "x.ini", error, sizeof(error)));
    CHECK(filesMakeFolder(FROOT "/fdl", "New folder", error, sizeof(error)));
    CHECK(dirExists(FROOT "/fdl/New folder"));
    CHECK(!filesMakeFolder(FROOT "/fdl", "New folder", error, sizeof(error)));
    CHECK(filesDelete(FROOT "/fdl/to", error, sizeof(error)));
    CHECK(!dirExists(FROOT "/fdl/to"));
    CHECK(!filesDelete(FROOT "/Nintendo", error, sizeof(error)));
    CHECK(dirExists(FROOT "/Nintendo/Album"));
    CHECK(!filesDelete(FROOT "/kaihen/config/kaihen.ini", error, sizeof(error)));

    // Sizes and space.
    int files = 0;
    CHECK(filesTreeSize(FROOT "/fdl", &files) > 0 && files >= 3);
    CHECK(filesFreeSpace(FROOT "/fdl") > 0);
    CHECK(filesFreeSpace(FROOT "/fdl/not-made-yet.txt") > 0);
    CHECK(filesInside(FROOT "/fdl/sub", FROOT "/fdl"));
    CHECK(!filesInside(FROOT "/fdl2", FROOT "/fdl"));
}
