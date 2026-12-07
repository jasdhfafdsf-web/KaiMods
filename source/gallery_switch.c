// The Album folders on the console: console memory's and the SD card's,
// through FS's image directory file systems (read only here), or the SD
// card's Nintendo/Album folder if those can't be opened.
#ifdef __SWITCH__

#include <switch.h>

#include <stdio.h>
#include <string.h>

#include "gallery.h"
#include "log.h"

static bool g_nand, g_sd, g_tried;

static void mountAll(void)
{
    if (g_tried)
        return;
    g_tried = true;
    FsFileSystem fs;
    Result rc = fsOpenImageDirectoryFileSystem(&fs, FsImageDirectoryId_Nand);
    if (R_SUCCEEDED(rc))
        g_nand = fsdevMountDevice("album", fs) >= 0;
    logLine("gallery: console memory album 0x%08X %s", rc, g_nand ? "mounted" : "");
    rc = fsOpenImageDirectoryFileSystem(&fs, FsImageDirectoryId_Sd);
    if (R_SUCCEEDED(rc))
        g_sd = fsdevMountDevice("albumsd", fs) >= 0;
    logLine("gallery: SD album 0x%08X %s", rc, g_sd ? "mounted" : "");
}

int galleryRoots(char roots[][KM_PATH_MAX], int max, char *where, size_t where_size)
{
    mountAll();
    int n = 0;
    if (g_nand && n < max)
        strCopy(roots[n++], KM_PATH_MAX, "album:/");
    if (g_sd && n < max)
        strCopy(roots[n++], KM_PATH_MAX, "albumsd:/");
    else if (n < max && dirExists("sdmc:/Nintendo/Album"))
        strCopy(roots[n++], KM_PATH_MAX, "sdmc:/Nintendo/Album");
    bool sd = g_sd || (n && !strncmp(roots[n - 1], "sdmc:", 5));
    snprintf(where, where_size, "%s", g_nand && sd ? "Console memory and SD card" : g_nand ? "Console memory"
                                      : sd                                                     ? "SD card"
                                                                                               : "No album found");
    return n;
}

void galleryUnmount(void)
{
    if (g_nand)
        fsdevUnmountDevice("album");
    if (g_sd)
        fsdevUnmountDevice("albumsd");
    g_nand = g_sd = g_tried = false;
}

#endif
