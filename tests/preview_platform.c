// The PC stand-ins for the console parts of KaiMods, for the screen previews:
// a few made-up games (with drawn icons), the network answering from saved
// fixtures, a dumper that only talks, the gallery in a folder, no CJK fonts.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "dump.h"
#include "dumpinfo.h"
#include "font.h"
#include "font_system.h"
#include "gallery.h"
#include "games.h"
#include "gfx.h"
#include "net.h"
#include "places.h"
#include "xferlog.h"
#include "util.h"

// ---------------------------------------------------------------- games

static uint32_t *drawnIcon(uint32_t top, uint32_t bottom, const char *letters)
{
    // Drawn with the app's own renderer into a frame, then cut out.
    static uint32_t frame[GFX_FB_WIDTH * GFX_FB_HEIGHT];
    gfxSetTarget(frame, GFX_FB_WIDTH);
    gfxGradientV(0, 0, 171, 171, (Color)top, (Color)bottom);
    fontDrawCentered(FONT_BOLD, 64, 85, 85, letters, GFX_RGB(255, 255, 255));
    gfxSetTarget(NULL, 0);
    uint32_t *icon = malloc(256 * 256 * 4);
    for (int y = 0; y < 256; y++)
        memcpy(icon + y * 256, frame + y * GFX_FB_WIDTH, 256 * 4);
    return icon;
}

static void addGame(GameList *l, uint64_t id, const char *name, const char *version, bool s2, bool card, uint32_t top,
                    uint32_t bottom, const char *letters)
{
    Game *g = &l->items[l->count++];
    memset(g, 0, sizeof(*g));
    g->id = g->program_id = id;
    snprintf(g->folder, sizeof(g->folder), "%016llx", (unsigned long long)(id & ~0xFFFULL));
    strCopy(g->name, sizeof(g->name), name);
    strCopy(g->version, sizeof(g->version), version);
    g->has_base = true;
    g->switch2 = s2;
    g->on_card = card;
    g->icon = drawnIcon(top, bottom, letters);
}

void gamesLoad(GameList *list)
{
    memset(list, 0, sizeof(*list));
    list->items = calloc(GAMES_MAX, sizeof(Game));
    addGame(list, 0x0400F5802371E000ULL, "ELDEN RING Tarnished Edition", "1.0.1", true, false,
            GFX_RGB(122, 96, 52), GFX_RGB(32, 26, 18), "ER");
    addGame(list, 0x0400A2B0007DA000ULL, "Kart Racing Deluxe", "1.3.0", true, false, GFX_RGB(220, 60, 60),
            GFX_RGB(90, 20, 40), "KR");
    addGame(list, 0x0100B4C00ABCD000ULL, "Sky Islands Explorer", "2.0.1", false, false, GFX_RGB(60, 150, 220),
            GFX_RGB(20, 50, 110), "SI");
    addGame(list, 0x0100F2C0115B6000ULL, "The Legend of Zelda: Tears of the Kingdom", "1.0.0", false, true,
            GFX_RGB(60, 170, 120), GFX_RGB(16, 60, 48), "TK");
    strCopy(list->items[3].build_id, 65, "082CE09B06E33A123CB1E2770F5F9147709033DB");
    list->items[0].dlc_count = 1;  // Shadow of the Erdtree.
    list->items[0].has_update = list->items[2].has_update = true;
    list->items[1].dlc_count = 2;
    list->items[2].running = true;  // hbmenu opened by starting it holding R: its data can be dumped.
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

void gamesBuildId(Game *g)
{
    (void)g;
}

void gamesRemember(const Game *g)
{
    (void)g;
}

// ---------------------------------------------------------------- dumping

bool dumpGame(const GameList *games, const Game *g, int what, const DumpUi *ui, char *summary, size_t size)
{
    (void)games;
    char line[200];
    snprintf(line, sizeof(line), "%s  (%016llX, version %s)", g->name, (unsigned long long)g->program_id, g->version);
    ui->say(line, ui->user);
    snprintf(line, sizeof(line), "Output: sdmc:/kaihen-dump/%016llX/", (unsigned long long)g->program_id);
    ui->say(line, ui->user);
    if (what & DUMP_CODE) {
        ui->say("Code (ExeFS): opening it...", ui->user);
        ui->say("  Trying the base game (v0, cartridge)...", ui->user);
        ui->say("  Code: 52.1 MB to copy, 41200.4 MB free on the SD card.", ui->user);
        for (int i = 0; i <= 10; i++)
            ui->progress("main", i * 4800000LL, 48000000LL, ui->user);
        ui->say("  main: 48000000 bytes, checked.", ui->user);
        ui->say("  main: build ID 082CE09B06E33A123CB1E2770F5F9147709033DB, LZ4 compressed", ui->user);
    }
    if ((what & DUMP_DATA) && g->running) {
        // As the console makes it: the list of every data file, for this version.
        static const char *const LIST = "# size\tpath\n16384\t/System/Resource/ResourceSizeTable.Product.rsizetable.zs\n"
                                        "1048576\t/Pack/Actor/Zonai_Rocket.pack.zs\n2097152\t/Pack/Actor/Zonai_Fan.pack.zs\n"
                                        "524288\t/Pack/Actor/Player.pack.zs\n131072\t/Pack/Bootup.pack.zs\n"
                                        "4194304\t/Model/Zonai_Device.bfres.zs\n3145728\t/Model/Link.bfres.zs\n"
                                        "65536\t/Event/Opening.bfevfl.zs\n262144\t/UI/Font/Main.bfttf\n1024\t/version.txt\n";
        ui->say("Data (RomFS): listing every file...", ui->user);
        for (int i = 0; i <= 10; i++)
            ui->progress("Listing data files", i * 100, 1000, ui->user);
        static DumpInfo d;
        dumpInfoLoad(g->program_id, &d);
        strCopy(d.name, sizeof(d.name), g->name);
        strCopy(d.data_version, sizeof(d.data_version), g->version);
        d.data_files = 10;
        d.data_bytes = 11410432;
        dumpInfoSave(g->program_id, &d);
        char folder[KM_PATH_MAX], path[KM_PATH_MAX];
        dumpInfoFolder(g->program_id, folder, sizeof(folder));
        snprintf(path, sizeof(path), "%s/romfs_list.txt", folder);
        FILE *f = fopen(path, "w");
        if (f) {
            fputs(LIST, f);
            fclose(f);
        }
        ui->say("  10 files, 10.9 MB in total: romfs_list.txt", ui->user);
    } else if (what & DUMP_DATA) {
        ui->say("Data (RomFS): opening it...", ui->user);
        ui->say("  The data could not be opened from here. To include it, start this", ui->user);
        ui->say("  game while holding R, then open KaiMods and dump it again.", ui->user);
    }
    if (what & DUMP_SAVE) {
        ui->say("Saves: copying them (read only)...", ui->user);
        ui->say("  user-0123456789ABCDEF0123456789ABCDEF: 6 file(s), 4718592 bytes, all checked.", ui->user);
    }
    bool ok = !(what & DUMP_DATA) || g->running;  // The data opens only when it's running from hbmenu.
    snprintf(summary, size, "Finished%s. Everything is in sdmc:/kaihen-dump/%016llX/", ok ? "" : " with problems",
             (unsigned long long)g->program_id);
    ui->say(summary, ui->user);
    return ok;
}

bool dumpReadBuildId(const Game *g, char *out, size_t size)
{
    (void)g;
    (void)size;
    out[0] = '\0';
    return false;
}

int dumpCodeKind(const Game *g)
{
    return (g->program_id >> 56) == 0x04 ? 0 : 1;
}

void dumpFolder(const Game *g, char *out, size_t size)
{
    snprintf(out, size, "%skaihen-dump/%016llX", kmSdRoot(), (unsigned long long)g->program_id);
}

void dumpExit(void)
{
}

long long dumpFreeSpace(void)
{
    return 41200LL * 1024 * 1024;
}

// ---------------------------------------------------------------- gallery

int galleryRoots(char roots[][KM_PATH_MAX], int max, char *where, size_t where_size)
{
    snprintf(where, where_size, "Console memory and SD card");
    if (max < 1)
        return 0;
    kmSdPath(roots[0], KM_PATH_MAX, "Nintendo/Album");
    return 1;
}

void galleryUnmount(void)
{
}

// ---------------------------------------------------------------- USB drives and Connect to PC

static char g_usb_root[KM_PATH_MAX];
static bool g_pc_on;

void previewUsbSetup(const char *root)
{
    snprintf(g_usb_root, sizeof(g_usb_root), "%s", root);
}

void usbStart(void)
{
}

void usbStop(void)
{
}

bool usbPoll(void)
{
    return false;
}

int usbDrives(UsbDrive *out, int max)
{
    if (!g_usb_root[0] || max < 1)
        return 0;
    memset(out, 0, sizeof(*out));
    snprintf(out->name, sizeof(out->name), "SanDisk Ultra Fit");
    snprintf(out->root, sizeof(out->root), "%s", g_usb_root);
    snprintf(out->fs, sizeof(out->fs), "exFAT");
    out->writable = true;
    return 1;
}

void usbNote(char *out, size_t size)
{
    snprintf(out, size, "%s", g_usb_root[0] ? "Ready." : "Connect External Storage to your Switch 2 (FAT32, exFAT, NTFS, ext4)");
}

bool usbDriveOf(const char *path, UsbDrive *out)
{
    if (!g_usb_root[0] || strncmp(path, g_usb_root, strlen(g_usb_root) - 1) != 0)
        return false;
    if (out)
        usbDrives(out, 1);
    return true;
}

long long usbMaxFile(const char *path)
{
    (void)path;
    return 0;
}

bool pcStart(const PcStorage *storages, int count, char *error, size_t error_size)
{
    (void)storages;
    (void)count;
    (void)error;
    (void)error_size;
    g_pc_on = true;
    return true;
}

void pcStop(void)
{
    g_pc_on = false;
}

static char g_recv_path[512];
static int g_recv_state;  // 1..RECV_STEPS: the PC is sending g_recv_path (a step each time it's asked); 0: idle.
static unsigned g_pc_changes;
#define RECV_STEPS 12
#define RECV_SIZE (48LL << 20)  // As a 48 MB mod would show.

// The PC sends a file to path (it's made there now: only its name matters):
// "Receiving" for a few looks, its bytes going up, then done (in the transfer
// log, as mtp.c puts it there).
void previewPcReceive(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (f) {
        fputs("PK, a mod's archive", f);
        fclose(f);
    }
    snprintf(g_recv_path, sizeof(g_recv_path), "%s", path);
    g_recv_state = 1;
}

// A PC on the cable, doing nothing (or sending a file), for the preview.
void pcStatus(PcStatus *out)
{
    memset(out, 0, sizeof(*out));
    out->running = g_pc_on;
    if (!g_pc_on)
        return;
    out->connected = true;
    snprintf(out->speed, sizeof(out->speed), "USB 3");
    if (g_recv_state >= 1 && g_recv_state <= RECV_STEPS) {
        snprintf(out->verb, sizeof(out->verb), "Receiving");
        const char *slash = strrchr(g_recv_path, '/');
        snprintf(out->file, sizeof(out->file), "%s", slash ? slash + 1 : g_recv_path);
        snprintf(out->path, sizeof(out->path), "%s", g_recv_path);
        out->total = RECV_SIZE;
        out->done = RECV_SIZE * g_recv_state / (RECV_STEPS + 1);
        out->changes = g_pc_changes;
        g_recv_state++;
        return;
    }
    if (g_recv_state > RECV_STEPS) {  // Done: whole, under its name, and in the log.
        g_recv_state = 0;
        g_pc_changes++;
        xferLogAdd(XFER_RECEIVED, g_recv_path, NULL, RECV_SIZE);
    }
    out->changes = g_pc_changes;
}

// ---------------------------------------------------------------- fonts

int fontSystemLoad(FontBlob *out, int max)
{
    (void)out;
    (void)max;
    return 0;
}

void fontSystemUnload(void)
{
}

// ---------------------------------------------------------------- network

struct NetClient {
    int unused;
};

static const char *g_fixtures = "fixtures";
static const char *g_download;  // The archive every download gives.

void previewNetSetup(const char *fixtures, const char *download)
{
    g_fixtures = fixtures;
    g_download = download;
}

bool netInit(void)
{
    return true;
}

void netExit(void)
{
}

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

bool netFetchTextEx(NetClient *c, const char *url, const char *post_json, const char *headers, size_t max_bytes,
                    NetResponse *out)
{
    (void)c;
    (void)headers;
    memset(out, 0, sizeof(*out));
    char name[128] = "";
    int id = 0;
    const char *at;
    if (post_json) {
        // Nexus's GraphQL: told apart by what it asks for.
        if (strstr(post_json, "mod(modId: $m"))  // One mod's page (and its files).
            snprintf(name, sizeof(name), "nx_mod_3.json");
        else if (strstr(post_json, "modFiles("))  // The checker's batch.
            snprintf(name, sizeof(name), "nx_files.json");
        else if (strstr(post_json, "games("))
            snprintf(name, sizeof(name), "nx_games.json");
        else if (strstr(post_json, "facets"))  // The game's categories.
            snprintf(name, sizeof(name), "nx_cats.json");
        else if (strstr(post_json, "mods("))
            snprintf(name, sizeof(name), "nx_mods.json");
        else if (strstr(post_json, "mod(modId"))
            snprintf(name, sizeof(name), "nx_mod_3.json");
    } else if (strstr(url, "/Mod/Multi"))
        snprintf(name, sizeof(name), "gb_multi.json");
    else if (strstr(url, "_sModelName=Game") && strstr(url, "Kart"))
        snprintf(name, sizeof(name), "gb_games_kart.json");  // Made up: GameBanana has no such game.
    else if (strstr(url, "_sModelName=Game"))
        snprintf(name, sizeof(name), "gb_games.json");
    else if (strstr(url, "Util/Search"))
        snprintf(name, sizeof(name), "gb_search.json");
    else if (strstr(url, "Mod/Categories"))
        snprintf(name, sizeof(name), "gb_cats.json");
    else if (strstr(url, "Mod/Index"))
        snprintf(name, sizeof(name), "gb_list.json");
    else if ((at = strstr(url, "/File/")) && sscanf(at, "/File/%d", &id) == 1)
        snprintf(name, sizeof(name), "gb_file_%d.json", id);
    else if ((at = strstr(url, "/Mod/")) && sscanf(at, "/Mod/%d/ProfilePage", &id) == 1)
        snprintf(name, sizeof(name), "gb_mod_%d.json", id);
    char path[KM_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", g_fixtures, name);
    out->data = name[0] ? fileRead(path, max_bytes, &out->size) : NULL;
    if (!out->data && name[0] && (!strncmp(name, "gb_mod_", 7) || !strncmp(name, "gb_file_", 8))) {
        // A page or file not saved: a saved one stands in.
        snprintf(path, sizeof(path), "%s/%s", g_fixtures, name[3] == 'm' ? "gb_mod_443760.json" : "gb_file_1463517.json");
        out->data = fileRead(path, max_bytes, &out->size);
    }
    out->status = out->data ? 200 : 404;
    if (!out->data)
        snprintf(out->error, sizeof(out->error), "No answer (preview)");
    return out->data != NULL;
}

bool netFetchText(NetClient *c, const char *url, const char *post_json, size_t max_bytes, NetResponse *out)
{
    return netFetchTextEx(c, url, post_json, NULL, max_bytes, out);
}

void netResponseFree(NetResponse *r)
{
    free(r->data);
    r->data = NULL;
}

bool netDownload(NetClient *c, const char *url, const char *path, long long max_bytes, NetProgress progress,
                 void *user, char *error, size_t error_size)
{
    (void)c;
    (void)url;
    (void)max_bytes;
    long long size = fileSize(g_download);
    for (int i = 0; i <= 8; i++)
        if (progress && !progress(size * i / 8, size, user)) {
            snprintf(error, error_size, "Cancelled");
            return false;
        }
    bool ok = fileCopyChecked(g_download, path, NULL, NULL, error, error_size);
    return ok;
}

void netAddress(char *out, size_t size)
{
    snprintf(out, size, "192.168.1.20");
}
