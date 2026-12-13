// Runs KaiMods on the PC with made-up games and saved GameBanana/Nexus
// answers, pressing buttons from a script, and saves a picture of each step:
// the screens are checked here before they reach the console. The real mod
// library, converter, installer and undo flow run underneath.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app.h"
#include "dumpinfo.h"
#include "font.h"
#include "gfx.h"
#include "image.h"
#include "ini.h"
#include "log.h"
#include "mods.h"
#include "util.h"

void previewNetSetup(const char *fixtures, const char *download);
void previewUsbSetup(const char *root);
void previewPcReceive(const char *path);

#define ROOT "/tmp/kmprev"
#define TOTK_BID "082CE09B06E33A123CB1E2770F5F9147709033DB"

typedef struct {
    uint64_t keys;
    const char *shot;  // Save a picture (no buttons) when set.
    int touch;         // 1: a finger on the screen at (x, y) from this step on; 2: lifted;
                       // 3 (with shot): the picture taken while the page still moves.
    int x, y;
} Step;

#define SHOT(name) {0, name, 0, 0, 0}
#define KEY(k) {k, NULL, 0, 0, 0}
#define WAIT {0, NULL, 0, 0, 0}
#define FINGER(x, y) {0, NULL, 1, x, y}
#define LIFT {0, NULL, 2, 0, 0}
#define MIDSHOT(name) {0, name, 3, 0, 0}
#define PC_SENDS(path) {0, path, 4, 0, 0}  // The PC sends the file at path (it's there already).
#define TAP(x, y) FINGER(x, y), LIFT, WAIT
#define DOWN8 KEY(K_DOWN), KEY(K_DOWN), KEY(K_DOWN), KEY(K_DOWN), KEY(K_DOWN), KEY(K_DOWN), KEY(K_DOWN), KEY(K_DOWN)

static const Step SCRIPT[] = {
    // The first start: the tour, skipped (+) for now.
    SHOT("00-tour-first-start"), KEY(K_PLUS), WAIT, WAIT, WAIT, WAIT,
    SHOT("01-games"),
    // Your games' filter: Switch 2 games with DLC, then cleared.
    KEY(K_ZL), SHOT("01a-games-filter"), KEY(K_DOWN), KEY(K_A), KEY(K_DOWN), KEY(K_DOWN),
    SHOT("01a1-games-filter-list"), KEY(K_A), KEY(K_DOWN), KEY(K_A), KEY(K_DOWN), KEY(K_A),
    SHOT("01a2-games-filter-set"), KEY(K_B), WAIT, SHOT("01a3-games-filtered"),
    KEY(K_ZL), KEY(K_X), KEY(K_B), WAIT,
    // Dump (ZR): one menu. A Switch 2 game that isn't running: Quick dump says to start it first.
    KEY(K_ZR), SHOT("01b-dump-menu-not-running"), KEY(K_A), SHOT("01b2-dump-start-first"), KEY(K_A),
    // Tears of the Kingdom (not running): its code only.
    KEY(K_RIGHT), KEY(K_RIGHT), KEY(K_RIGHT), KEY(K_ZR), SHOT("01c-dump-menu-code-only"), KEY(K_B),
    // Sky Islands Explorer, running (hbmenu opened holding R on it): Pick files. No list yet: KaiMods
    // lists its files first, then shows them folder by folder. Model ticked whole (X); Pack, then
    // Actor opened, a file ticked (A); back up (B, B); names typed (Y: "zonai"); dumped (+).
    KEY(K_LEFT), KEY(K_ZR), SHOT("01d-dump-menu-running"), KEY(K_DOWN), KEY(K_DOWN), KEY(K_A), WAIT,
    SHOT("01e-pick-files"), KEY(K_DOWN), KEY(K_X), KEY(K_DOWN), KEY(K_A), KEY(K_A), KEY(K_DOWN), KEY(K_A),
    SHOT("01e2-pick-files-folder"), KEY(K_B), KEY(K_B), SHOT("01e3-pick-files-top"), KEY(K_Y),
    SHOT("01e4-pick-files-typed"), KEY(K_PLUS), WAIT, SHOT("01f-dump-picked-done"), KEY(K_A), WAIT,
    // Code of several games, from the same menu: a list to tick (this game first, as dumped);
    // X ticks every game not dumped yet. The Switch 2 games are skipped.
    KEY(K_ZR), KEY(K_DOWN), KEY(K_DOWN), KEY(K_DOWN), KEY(K_A), SHOT("01g-dump-code-games"), KEY(K_X),
    SHOT("01g2-dump-code-games-picked"), KEY(K_PLUS), WAIT, SHOT("01h-dump-code-done"), KEY(K_A), WAIT,
    KEY(K_RIGHT), KEY(K_A), SHOT("02-game-page"),
    // Deleting a mod: the question (cancelled).
    KEY(K_MINUS), SHOT("02b-delete-ask"), KEY(K_B), WAIT,
    KEY(K_X), SHOT("03-mod-details"), KEY(K_B),
    // Get mods: the catalog, a search, a mod's page, installing it.
    KEY(K_Y), WAIT, SHOT("05-get-mods"),
    // Verified's filter: its mods' categories, the most mods first.
    KEY(K_ZL), KEY(K_DOWN), KEY(K_DOWN), KEY(K_A), SHOT("05b-verified-categories"), KEY(K_B), KEY(K_B), WAIT,
    KEY(K_Y), WAIT, SHOT("06-search"),
    KEY(K_A), WAIT, SHOT("07-mod-page"),
    // Its page as a QR code for a phone (and short, to type on a PC).
    KEY(K_Y), SHOT("07a-mod-qr"), KEY(K_X), SHOT("07a2-mod-qr-send"), KEY(K_B), WAIT,
    // Its pictures, the whole screen each: the next one sliding in (halfway), then back.
    KEY(K_X), WAIT, WAIT, WAIT, WAIT, SHOT("07b-mod-pictures"),
    KEY(K_RIGHT), MIDSHOT("07c-mod-pictures-next"), WAIT, WAIT, WAIT, WAIT, SHOT("07d-mod-picture-2"),
    KEY(K_B), WAIT, WAIT, WAIT, WAIT,
    KEY(K_A), SHOT("08-parts"), KEY(K_PLUS), SHOT("09-installed"), KEY(K_A), WAIT, WAIT, SHOT("10-after-install"),
    KEY(K_Y), KEY(K_X), WAIT, SHOT("11-get-mods-installed"),
    KEY(K_ZR), SHOT("12-order-list"), KEY(K_DOWN), KEY(K_A), WAIT, SHOT("12-order"),
    // GameBanana and Nexus Mods: every mod sorted by what's inside it.
    KEY(K_R), WAIT, WAIT, WAIT, SHOT("12b-gamebanana"),
    // Get mods' filter (no version line: every version shows): everything shown, so the ones that won't
    // work are there too.
    KEY(K_ZL), SHOT("12b2-mods-filter"), KEY(K_A), KEY(K_DOWN), KEY(K_DOWN), SHOT("12b2b-mods-filter-list"), KEY(K_A),
    SHOT("12b3-mods-filter-all"),
    // Down to the end of the list, where the ones that won't work are.
    KEY(K_B), WAIT, DOWN8, DOWN8, DOWN8, DOWN8, DOWN8, DOWN8, DOWN8, DOWN8,
    WAIT, SHOT("12c-gamebanana-wont-work"),
    KEY(K_ZL), KEY(K_X), KEY(K_B), WAIT,
    // GameBanana's own categories for the game: Gameplay only (the site asked for that category).
    KEY(K_ZL), KEY(K_DOWN), KEY(K_DOWN), KEY(K_A), SHOT("12c2-category-list"),
    KEY(K_DOWN), KEY(K_DOWN), KEY(K_DOWN), KEY(K_A), SHOT("12c3-category-picked"), KEY(K_B), WAIT, WAIT,
    SHOT("12c4-gameplay-only"),
    KEY(K_ZL), KEY(K_X), KEY(K_B), WAIT, WAIT,
    KEY(K_R), WAIT, WAIT, WAIT, SHOT("12d-nexus"),
    KEY(K_A), WAIT, WAIT, SHOT("12e-nexus-mod-page"),
    KEY(K_Y), SHOT("12e2-nexus-qr"), KEY(K_X), SHOT("12e3-nexus-qr-send"), KEY(K_B), WAIT,
    KEY(K_A), SHOT("12f-nexus-needs-account"), KEY(K_A),
    KEY(K_B), WAIT, KEY(K_B), WAIT, KEY(K_B), WAIT,
    // Files: the places, a folder, a text file, a picture, the actions, copying to External Storage.
    // Then Settings, and Colours and background.
    KEY(K_R), WAIT, SHOT("16-files"),
    KEY(K_A), WAIT, SHOT("16b-sd-card"),
    KEY(K_A), WAIT, SHOT("16c-folder"),
    KEY(K_A), SHOT("16d-text"), KEY(K_B),
    KEY(K_DOWN), KEY(K_A), WAIT, SHOT("16e-picture"), KEY(K_B),
    KEY(K_DOWN), KEY(K_X), SHOT("16f-actions"),
    KEY(K_DOWN), KEY(K_A), WAIT, SHOT("16g-picked-up"),
    KEY(K_R), WAIT, SHOT("16g2-usb-side"),
    KEY(K_Y), WAIT, SHOT("16h-copied-to-usb"),
    KEY(K_B), WAIT,
    KEY(K_R), WAIT, SHOT("18-settings"),
    KEY(K_DOWN), KEY(K_DOWN), KEY(K_DOWN), KEY(K_A), WAIT, SHOT("18b-look"),
    KEY(K_DOWN), KEY(K_RIGHT), WAIT, SHOT("18c-light"), KEY(K_B), WAIT, SHOT("18c2-settings-light"),
    // The Games screen in light mode.
    KEY(K_R), WAIT, WAIT, SHOT("18d-games-light"), KEY(K_L), WAIT, KEY(K_A), WAIT,
    // Themes (no picture or dimming any more): reduced motion, then back to full and dark.
    KEY(K_DOWN), KEY(K_DOWN), KEY(K_RIGHT), WAIT, SHOT("18e-look-reduced-motion"), KEY(K_LEFT), KEY(K_UP),
    KEY(K_LEFT), WAIT, SHOT("18h-dark"),
    // The themes: Mario (dark), on Games too; Zelda (light), on Settings; Pokemon (dark), on a game's
    // page. Then the plain greys again.
    KEY(K_UP), KEY(K_RIGHT), WAIT, SHOT("18i-theme-mario"),
    KEY(K_B), WAIT, KEY(K_R), WAIT, WAIT, SHOT("18i2-games-mario"), KEY(K_L), WAIT, KEY(K_A), WAIT,
    KEY(K_RIGHT), KEY(K_DOWN), KEY(K_RIGHT), WAIT, SHOT("18j-theme-zelda-light"), KEY(K_B), WAIT,
    SHOT("18j2-settings-zelda-light"), KEY(K_A), WAIT,
    KEY(K_RIGHT), KEY(K_DOWN), KEY(K_LEFT), WAIT, SHOT("18k-theme-pokemon"),
    KEY(K_B), WAIT, KEY(K_R), WAIT, WAIT, KEY(K_A), WAIT, WAIT, WAIT, WAIT, SHOT("18k2-game-page-pokemon"),
    KEY(K_B), WAIT, WAIT, WAIT, WAIT, KEY(K_L), WAIT, KEY(K_A), WAIT, KEY(K_LEFT), KEY(K_LEFT), KEY(K_LEFT), WAIT,
    SHOT("18l-theme-plain-again"), KEY(K_B), WAIT,
    // Elden Ring (dumped for an older version): its page, Get mods, the restore flow.
    KEY(K_R), KEY(K_LEFT), KEY(K_LEFT), KEY(K_LEFT), KEY(K_A), WAIT, SHOT("19-elden-ring"),
    KEY(K_Y), WAIT, SHOT("20-er-get-mods"), KEY(K_B), WAIT,
    KEY(K_A), WAIT, WAIT, SHOT("21-er-on"),
    KEY(K_A), SHOT("22-er-restore-ask"), KEY(K_A), SHOT("23-er-restore-installed"), KEY(K_A), WAIT,
    SHOT("24-er-pending"),
    KEY(K_B), WAIT,
    // A game without a catalog: GameBanana's list, each mod's files checked.
    KEY(K_RIGHT), KEY(K_Y), WAIT, WAIT, SHOT("27-live-store"),
    KEY(K_A), WAIT, WAIT, SHOT("28-live-mod-page"), KEY(K_B), WAIT, KEY(K_B), WAIT,
    // Back to Tears of the Kingdom: 3x on, the old 5x folder taken over (kept off), then the clash.
    KEY(K_RIGHT), KEY(K_RIGHT), KEY(K_A), WAIT, KEY(K_A), WAIT, WAIT,
    KEY(K_DOWN), KEY(K_DOWN), KEY(K_DOWN), KEY(K_DOWN), KEY(K_A), SHOT("29-take-over-ask"),
    KEY(K_A), SHOT("30-taken-over"), KEY(K_A), WAIT,
    KEY(K_A), SHOT("31-code-clash"), KEY(K_B), WAIT,
    KEY(K_B), WAIT, SHOT("32-games-after"),
    // Touch, as on a phone: a tap presses what it's on at once, a drag scrolls.
    // The Games filter's pill, then a row: its choices drop down, a tap picks one. Then Done (B).
    TAP(1190, 109), SHOT("40-touch-filter"),
    TAP(975, 252), SHOT("40b-touch-filter-list"),
    TAP(700, 392), SHOT("40b2-touch-filter-picked"),
    // A row's list open again, then a tap outside the box: the list and the filter close.
    TAP(975, 252), SHOT("40b3-touch-filter-list-again"),
    TAP(100, 650), WAIT, SHOT("40c-touch-outside-closed"),
    KEY(K_ZL), KEY(K_X), KEY(K_B), WAIT,
    // A game opens with one tap (pressed look while the finger is on it).
    FINGER(740, 300), WAIT, SHOT("41-touch-pressed"), LIFT, WAIT, WAIT, SHOT("41b-touch-game-page"),
    // A mod's row opens its details; its switch turns it on or off.
    TAP(700, 171), SHOT("41c-touch-mod-details"), TAP(880, 608), WAIT,
    TAP(1200, 171), WAIT, WAIT, SHOT("41d-touch-switch"),
    TAP(1200, 171), WAIT, WAIT,
    // Get mods (the Y button on the page), and the list dragged up.
    TAP(200, 406), WAIT, WAIT, WAIT, SHOT("42-touch-get-mods"),
    FINGER(600, 600), WAIT, FINGER(600, 560), WAIT, FINGER(600, 500), WAIT, FINGER(600, 440), WAIT,
    FINGER(600, 400), WAIT, WAIT, WAIT, SHOT("42b-touch-dragged"), LIFT, WAIT, WAIT, SHOT("42c-touch-let-go"),
    // A site's tab.
    TAP(1140, 108), WAIT, WAIT, WAIT, SHOT("43-touch-nexus-tab"),
    // B Back in the bottom bar; then the dump card, which asks first: Cancel.
    TAP(1215, 696), WAIT, WAIT, SHOT("44-touch-back"),
    TAP(200, 480), WAIT, SHOT("45-touch-confirm"),
    TAP(905, 547), WAIT, SHOT("45b-touch-cancelled"), TAP(1215, 696), WAIT,
    // The Settings tab, Themes, Light and Reduced, then Full and Dark; the Zelda theme, then Plain.
    TAP(743, 37), WAIT, SHOT("46-touch-settings"),
    TAP(600, 361), WAIT, TAP(544, 231), WAIT, TAP(544, 295), WAIT, SHOT("46b-touch-light-reduced"),
    TAP(404, 295), WAIT, TAP(404, 231), WAIT, TAP(709, 167), WAIT, SHOT("46c-touch-theme-zelda"),
    TAP(409, 167), WAIT, TAP(1215, 696), WAIT, TAP(510, 37), WAIT, SHOT("47-touch-games-again"),
    // Pages slide as on a phone: a game's page coming in over Games.
    KEY(K_A), MIDSHOT("50-slide-open"), WAIT, WAIT, WAIT, WAIT, SHOT("50a-slide-opened"),
    // The page dragged right with a finger: Games shows under it. Let go past a
    // third of the way, it goes back.
    FINGER(400, 400), WAIT, FINGER(430, 400), WAIT, FINGER(650, 400), WAIT, FINGER(900, 400), WAIT,
    SHOT("50b-slide-drag-back"), LIFT, MIDSHOT("50c-slide-let-go"), WAIT, WAIT, WAIT, WAIT,
    SHOT("50d-slide-back-done"),
    // On the tabs, Files comes in beside Games as the finger moves left.
    FINGER(900, 400), WAIT, FINGER(870, 400), WAIT, FINGER(650, 400), WAIT, FINGER(400, 400), WAIT,
    SHOT("51-slide-tabs-drag"), LIFT, MIDSHOT("51b-slide-tabs-let-go"), WAIT, WAIT, WAIT, WAIT,
    SHOT("51c-slide-files"),
    // Not far enough: Games slides back.
    TAP(510, 37), WAIT, WAIT, WAIT, WAIT,
    FINGER(900, 400), WAIT, FINGER(870, 400), WAIT, FINGER(760, 400), WAIT, SHOT("51d-slide-tabs-short"),
    LIFT, WAIT, WAIT, WAIT, WAIT, SHOT("51e-slide-tabs-stayed"),
    // L and R at the top answer a tap on any page: from a game's page, R is Files; L, back to Games.
    KEY(K_A), WAIT, WAIT, WAIT, WAIT, SHOT("51f-game-page"),
    TAP(828, 37), WAIT, WAIT, WAIT, WAIT, SHOT("51g-top-r-from-game-page"),
    TAP(452, 37), WAIT, WAIT, WAIT, WAIT, SHOT("51h-top-l-to-games"),
    // A mod's file sent from the PC: the overlay while its data moves (and its log), then the
    // question: install it now, or later (later). The overlay goes once nothing moves.
    PC_SENDS(ROOT "/sd/Downloads/Zonai-Pack.zip"), WAIT, WAIT, WAIT, WAIT, WAIT, SHOT("52a-pc-overlay-receiving"),
    WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, SHOT("52-mod-arrived"), KEY(K_B), WAIT,
    WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, WAIT, WAIT,
    SHOT("52b-pc-overlay-gone"),
    // Files, Your phone: the code to scan, and what the phone can do there.
    KEY(K_R), WAIT, WAIT, WAIT, WAIT, TAP(600, 412), WAIT, WAIT, WAIT, WAIT, SHOT("53-phone"), KEY(K_B), WAIT,
    // Settings, Tour: the welcome tour or what's new. The welcome tour's pages, by the
    // buttons and by a swipe; done, back in Settings.
    KEY(K_R), WAIT, WAIT, WAIT, WAIT, SHOT("54-settings-tour-row"),
    TAP(600, 489), WAIT, SHOT("54-tour-choice"), KEY(K_A), WAIT, WAIT, WAIT, WAIT, SHOT("54a-tour-welcome"),
    KEY(K_RIGHT), MIDSHOT("54b-tour-sliding"), WAIT, WAIT, WAIT, WAIT, SHOT("54c-tour-mods"),
    KEY(K_A), WAIT, WAIT, WAIT, WAIT, SHOT("54d-tour-dump"),
    FINGER(1000, 400), FINGER(600, 400), LIFT, WAIT, WAIT, WAIT, WAIT, SHOT("54e-tour-phone"),
    KEY(K_A), WAIT, WAIT, WAIT, WAIT, SHOT("54g-tour-done"),
    // What's new, from Settings too; + skips it, back on the Tour row.
    KEY(K_A), WAIT, KEY(K_DOWN), KEY(K_A), WAIT, WAIT, WAIT, WAIT, SHOT("54h-tour-whats-new"),
    KEY(K_A), WAIT, WAIT, WAIT, WAIT, SHOT("54i-tour-whats-new-phone"), KEY(K_PLUS), WAIT, WAIT, WAIT, WAIT,
    // Settings, Remove all mods (the last row): asked first, then every mod goes; Elden Ring's stays
    // until the game has put its save back. Games after: no mods.
    KEY(K_DOWN), KEY(K_DOWN), SHOT("55-settings-remove-row"), KEY(K_A), SHOT("55a-remove-all-ask"), KEY(K_A), WAIT,
    SHOT("55b-remove-all-done"), KEY(K_A), WAIT, KEY(K_R), WAIT, WAIT, WAIT, WAIT, SHOT("55c-games-after-remove-all"),
    // A tap on the K at the top left closes KaiMods (back to the Homebrew Menu): this last
    // picture is never taken.
    TAP(57, 37), SHOT("99-not-reached-the-k-closes"),
};

static size_t g_step;
static bool g_finger;  // The script has a finger on the screen, at g_tx, g_ty.
static int g_tx, g_ty;
static uint32_t g_frame[GFX_FB_WIDTH * GFX_FB_HEIGHT];
static App *g_app;
static uint64_t g_fake_ns;
static const char *g_out = "preview_out";
static int g_shots;

static void render(App *app)
{
    gfxSetTarget(g_frame, GFX_FB_WIDTH);
    appDraw(app);
    gfxSetTarget(NULL, 0);
}

static void save(const char *name)
{
    char path[KM_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s.ppm", g_out, name);
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", GFX_FB_WIDTH, GFX_FB_HEIGHT);
    static unsigned char row[GFX_FB_WIDTH * 3];
    for (int y = 0; y < GFX_FB_HEIGHT; y++) {
        for (int x = 0; x < GFX_FB_WIDTH; x++) {
            uint32_t p = g_frame[y * GFX_FB_WIDTH + x];
            row[x * 3] = p & 0xFF;
            row[x * 3 + 1] = p >> 8 & 0xFF;
            row[x * 3 + 2] = p >> 16 & 0xFF;
        }
        fwrite(row, 1, sizeof(row), f);
    }
    fclose(f);
    g_shots++;
}

static void present(App *app)
{
    render(app);
}

static uint64_t nowNs(void)
{
    g_fake_ns += 40000000ULL;  // Time moves 40 ms per call: spinners turn, toasts stay.
    return g_fake_ns;
}

static uint64_t keys(void)
{
    while (g_step < sizeof(SCRIPT) / sizeof(SCRIPT[0])) {
        const Step *s = &SCRIPT[g_step++];
        if (s->touch == 1 || s->touch == 2) {
            g_finger = s->touch == 1;
            g_tx = s->x;
            g_ty = s->y;
        }
        if (s->touch == 4) {
            previewPcReceive(s->shot);
            continue;
        }
        if (s->shot) {
            if (s->touch != 3)
                appSettle(g_app);  // A still picture: no page halfway in.
            render(g_app);
            save(s->shot);
            printf("  %s\n", s->shot);
            continue;
        }
        return s->keys;
    }
    return K_QUIT;
}

static bool touch(int *x, int *y)
{
    if (!g_finger)
        return false;
    *x = g_tx;
    *y = g_ty;
    return true;
}

static bool keyboard(const char *title, const char *initial, char *out, size_t size)
{
    (void)title;
    (void)initial;
    snprintf(out, size, "zonai");
    return true;
}

static void put(const char *path, const char *text)
{
    mkdirsFor(path);
    FILE *f = fopen(path, "wb");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static void setup(void)
{
    if (system("rm -rf " ROOT " && mkdir -p " ROOT "/sd " ROOT "/src") != 0)
        exit(1);
    kmSetSdRoot(ROOT "/sd");
    // Sample mods on the SD card.
    if (system("mkdir -p " ROOT "/sd/kaihen/mods && cp -r fixtures/sdmods/. " ROOT "/sd/kaihen/mods/") != 0)
        exit(1);
    // KaiMods' real catalog once it's built, else the test one.
    appSetCatalogDir(fileExists("../romfs/catalog/0100f2c0115b6000.json") ? "../romfs/catalog" : "fixtures/catalog");
    appSetPhonePage("../romfs/phone.html");
    char error[200], path[KM_PATH_MAX];
    // As on the user's SD card: the jump mod copied by hand earlier.
    kmSdPath(path, sizeof(path), "kaihen/exefs_patches/totk-jump-higher/" TOTK_BID ".ips");
    fileCopyChecked("fixtures/sdmods/0100f2c0115b6000/totk-jump-higher/exefs_patches/" TOTK_BID ".ips", path, NULL,
                    NULL, error, sizeof(error));
    // The old 5x materials folder, left behind when 3x came: a patch at the
    // same addresses as 3x (here 3x's own bytes stand in for it).
    kmSdPath(path, sizeof(path), "kaihen/exefs_patches/totk-5x-materials/" TOTK_BID ".ips");
    fileCopyChecked("fixtures/sdmods/0100f2c0115b6000/totk-3x-materials/exefs_patches/" TOTK_BID ".ips", path, NULL,
                    NULL, error, sizeof(error));
    // A camera mod copied in by hand, which no mod knows.
    kmSdPath(path, sizeof(path), "kaihen/contents/0100f2c0115b6000/romfs/Pack/Actor/PlayerCamera.pack.zs");
    put(path, "camera");
    // KaiMods dumps: Tears of the Kingdom for the version it has, Elden Ring
    // for an older one (the game was updated since).
    kmSdPath(path, sizeof(path), "kaihen-dump/0100F2C0115B6000/romfs_list.txt");
    put(path, "# size\tpath\n100\t/Pack/Actor/SpObj_Rocket_A_01.pack.zs\n200\t/Pack/Actor/PlayerCamera.pack.zs\n"
              "300\t/System/Resource/ResourceSizeTable.Product.100.rsizetable.zs\n");
    DumpInfo dumped;
    memset(&dumped, 0, sizeof(dumped));
    strCopy(dumped.name, sizeof(dumped.name), "The Legend of Zelda: Tears of the Kingdom");
    strCopy(dumped.code_version, sizeof(dumped.code_version), "1.0.0");
    strCopy(dumped.build_id, sizeof(dumped.build_id), TOTK_BID);
    strCopy(dumped.data_version, sizeof(dumped.data_version), "1.0.0");
    dumped.code_readable = true;
    dumped.data_files = 24687;
    dumpInfoSave(0x0100F2C0115B6000ULL, &dumped);
    // Kart Racing Deluxe: a saved match to the wrong game on Nexus (as could happen with
    // Tears of the Kingdom and the Ocarina of Time remake): forgotten and looked up again.
    kmSdPath(path, sizeof(path), "kaihen/mods/0400a2b0007da000/game.ini");
    mkdirsFor(path);
    FILE *gi = fopen(path, "w");
    if (gi) {
        fputs("nexus_id=3333\nnexus_domain=legendofzeldatearsofthekingdom\n"
              "nexus_name=The Legend of Zelda: Tears of the Kingdom\n",
              gi);
        fclose(gi);
    }
    strCopy(dumped.name, sizeof(dumped.name), "ELDEN RING Tarnished Edition");
    strCopy(dumped.data_version, sizeof(dumped.data_version), "1.0.0");
    dumped.code_version[0] = dumped.build_id[0] = '\0';
    dumped.data_files = 113673;
    kmSdPath(path, sizeof(path), "kaihen-dump/0400F5802371E000/romfs_list.txt");
    put(path, "# size\tpath\n100\t/regulation.bin\n");
    dumpInfoSave(0x0400F5802371E000ULL, &dumped);
    kmSdPath(path, sizeof(path), "kaihen/layeredfs/status.txt");
    put(path, "LayeredFS: on\nlast launch: sdmc:/kaihen/contents/0100f2c0115b6000/ (1 loose RomFS files)\n");
    // What a GameBanana download of Zonai Devices Last Longer (v1.0.0) looks like.
    const char *variants[] = {"10x Rocket Duration", "Double Rocket Duration", "Ridiculous Rocket"};
    for (int i = 0; i < 3; i++) {
        snprintf(path, sizeof(path), ROOT "/src/zonai/%s/romfs/Pack/Actor/SpObj_Rocket_A_01.pack.zs", variants[i]);
        put(path, variants[i]);
    }
    for (int i = 0; i < 34; i++) {
        snprintf(path, sizeof(path), ROOT "/src/zonai/Zonai Devices Last Longer/romfs/Pack/Actor/SpObj_%02d.pack.zs",
                 i);
        put(path, "device");
    }
    if (system("cd " ROOT "/src/zonai && 7z a -bd -bso0 " ROOT "/zonai_devices_v100.7z . >/dev/null") != 0)
        exit(1);
    previewNetSetup("fixtures", ROOT "/zonai_devices_v100.7z");
    // The album: pictures made by tools.py.
    if (system("mkdir -p " ROOT "/sd/Nintendo/Album && python3 tools.py album " ROOT "/sd/Nintendo/Album") != 0)
        exit(1);
    // Files: a Downloads folder (a text file, a picture, a mod), and a USB drive.
    if (system("mkdir -p " ROOT "/sd/Downloads " ROOT "/usb/Backups && cp " ROOT "/zonai_devices_v100.7z '" ROOT
               "/sd/Downloads/Zonai Devices v100.7z' && cp \"$(find " ROOT "/sd/Nintendo/Album -name '*.png' | head -1)\" "
               ROOT "/sd/Downloads/wallpaper.png") != 0)
        exit(1);
    put(ROOT "/sd/Downloads/readme.txt",
        "Zonai Devices Last Longer\n\nMakes Zonai devices run longer before they shut off.\n\nInstall:\n"
        "1. In KaiMods' Files tab, open the archive.\n2. Choose Install as mod.\n3. Turn it on and start the game.\n");
    previewUsbSetup(ROOT "/usb/");
}

// KaiMods' icon (icon.jpg is made from this picture): 256 x 256.
static void drawIcon(const char *path)
{
    gfxSetTarget(g_frame, GFX_FB_WIDTH);
    gfxClear(GFX_RGB(0, 0, 0));
    // 256 framebuffer pixels are 170.67 layout units: drawn at 3x and shrunk.
    for (int y = 0; y < 512; y++) {
        unsigned t = (unsigned)y * 255 / 511;
        gfxFillRect(0, y, 512, 1, gfxMix(GFX_RGB(150, 118, 255), GFX_RGB(74, 46, 190), t));
    }
    gfxFillCircle(400, 110, 170, gfxMix(GFX_RGB(150, 118, 255), GFX_RGB(190, 170, 255), 90));
    gfxFillRoundRect(96, 96, 320, 320, 72, GFX_RGB(20, 18, 34));
    fontDrawCentered(FONT_BOLD, 220, 256, 242, "K", GFX_RGB(255, 255, 255));
    fontDrawCentered(FONT_BOLD, 46, 256, 368, "MODS", GFX_RGB(150, 118, 255));
    gfxSetTarget(NULL, 0);
    static uint32_t big[768 * 768];
    for (int y = 0; y < 768; y++)
        memcpy(big + y * 768, g_frame + y * GFX_FB_WIDTH, 768 * 4);
    Image icon;
    if (!imageFromPixels(big, 768, 768, 256, 256, 0, &icon))
        return;
    FILE *f = fopen(path, "wb");
    if (f) {
        fputs("P6 256 256 255 ", f);
        for (int i = 0; i < 256 * 256; i++) {
            unsigned char px[3] = {icon.pixels[i] & 0xFF, icon.pixels[i] >> 8 & 0xFF, icon.pixels[i] >> 16 & 0xFF};
            fwrite(px, 1, 3, f);
        }
        fclose(f);
    }
    imageFree(&icon);
}

int main(int argc, char **argv)
{
    if (argc > 2 && !strcmp(argv[1], "--icon")) {
        fontInit();
        drawIcon(argv[2]);
        fontExit();
        return 0;
    }
    if (argc > 1)
        g_out = argv[1];
    setup();
    logOpen();
    fontInit();
    Platform platform = {present, keys, nowNs, keyboard, NULL, touch};
    g_app = appCreate(&platform);
    while (g_app) {
        uint64_t k = keys();
        if (!appUpdate(g_app, k))
            break;
        if (appWantsDraw(g_app))
            render(g_app);
    }
    // Closed by the script's last step (the K tapped), not by running out of it.
    size_t steps = sizeof(SCRIPT) / sizeof(SCRIPT[0]);
    printf("closed at step %zu of %zu%s\n", g_step, steps,
           g_step < steps ? " (the K closed it before the last picture)" : "");
    appDestroy(g_app);
    // KaiMods opened a second time: the tour was the first start's only (Your games, not the tour).
    g_app = appCreate(&platform);
    if (g_app) {
        appSettle(g_app);
        render(g_app);
        save("00b-second-start");
        appDestroy(g_app);
    }
    // Updated from an older KaiMods (settings.ini news= an older version): what's new, once.
    static Ini ini;
    char ini_path[KM_PATH_MAX];
    kmSdPath(ini_path, sizeof(ini_path), "kaihen/mods/settings.ini");
    if (iniLoad(&ini, ini_path)) {
        iniSet(&ini, "news", "1.0.2");
        iniSave(&ini, ini_path);
    }
    g_app = appCreate(&platform);
    if (g_app) {
        static const char *const pages[] = {"00c-update-whats-new", "00d-whats-new-phone", "00e-whats-new-dump",
                                            "00f-whats-new-themes", "00g-whats-new-more"};
        for (int i = 0; i < 5; i++) {
            if (i)
                appUpdate(g_app, K_A);
            appSettle(g_app);
            render(g_app);
            save(pages[i]);
        }
        appUpdate(g_app, K_A);  // Done: Your games.
        appSettle(g_app);
        render(g_app);
        save("00h-after-whats-new");
        appDestroy(g_app);
    }
    // And the next start: not again.
    g_app = appCreate(&platform);
    if (g_app) {
        appSettle(g_app);
        render(g_app);
        save("00i-start-after-whats-new");
        appDestroy(g_app);
    }
    fontExit();
    // The log, to check what happened underneath.
    for (int i = 0; i < logCount(); i++)
        printf("log: %s\n", logGet(i));
    logClose();
    printf("%d pictures\n", g_shots);
    return g_shots ? 0 : 1;
}
