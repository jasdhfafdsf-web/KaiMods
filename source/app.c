#include "app.h"

#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "checker.h"
#include "compat.h"
#include "convert.h"
#include "db.h"
#include "dump.h"
#include "dumpinfo.h"
#include "gamefiles.h"
#include "font.h"
#include "files.h"
#include "ftpd.h"
#include "gallery.h"
#include "games.h"
#include "gfx.h"
#include "loader.h"
#include "image.h"
#include "ini.h"
#include "touch.h"
#include "log.h"
#include "mods.h"
#include "net.h"
#include "nexus.h"
#include "phone.h"
#include "places.h"
#include "qr.h"
#include "ui.h"
#include "unpack.h"
#include "util.h"
#include "xferlog.h"
#include "buildstamp.h"
#include "cores.h"

#ifndef KAIMODS_VERSION
#define KAIMODS_VERSION "dev"
#endif

#define TOP 92
#define BOTTOM 664
// A list's clip reaches this far past its first and last rows: a picked
// row's ring (uiRing, up to 4 px outside it) shows whole, not cut off.
#define RING_PAD 4
#define LEFT 40
#define RIGHT 1240
#define CONTENT_W (RIGHT - LEFT)
#define TASK_LOG 14
#define RESULTS_MAX 400
#define TEXT_LINES_MAX 400
#define DOWNLOAD_MAX (4LL * 1024 * 1024 * 1024)
#define TREE_CHECKS_MAX 8  // Files of one mod whose contents are checked (live GameBanana).
#define FTP_PORT 5000
#define GAME_COLS 6

typedef enum { TAB_GAMES, TAB_FILES, TAB_SETTINGS, TAB_COUNT } Tab;
typedef enum {
    VIEW_TABS,
    VIEW_GAME,
    VIEW_STORE,
    VIEW_MODPAGE,
    VIEW_VIEWER,
    VIEW_LOG,
    VIEW_FILES,  // A folder (Files: SD card, External Storage).
    VIEW_TEXT,   // Files: a text file.
    VIEW_LOOK,   // Settings: dark or light, and the picture behind everything.
    VIEW_PHONE,  // Files: the phone page's code.
    VIEW_TOUR,   // The tour: what KaiMods does, a page at a time (the first start, or Settings).
} View;
// Where a game's Get mods list comes from (L/R switches).
typedef enum {
    SRC_VERIFIED,    // KaiMods' catalog: GameBanana mods checked for this version on a PC.
    SRC_GAMEBANANA,  // GameBanana's lists, every mod checked against kaiHEN's rules as they come.
    SRC_NEXUS,       // Nexus Mods' lists, the same.
    SRC_COUNT,
} Source;

// A site's list for the game: pages of mods, as they come.
typedef struct {
    DbMod *results;
    int count, total, page;
    bool loaded, end, loading;
    char error[300];
    int sort;
    char query[100];
    DbCategory cats[DB_CATEGORIES_MAX];  // The site's categories for the game (asked with the first page).
    int cat_count;
    bool cats_known;
    int cat;         // The filter's category: 0 every one, else 1 + its index in cats.
    int cat_listed;  // The category the list was asked for.
} Feed;

// A line of the Get mods list: an area's heading, or a mod.
typedef enum { ROW_HEADER, ROW_MOD } RowKind;
typedef struct {
    RowKind kind;
    int index;        // Into the feed's results or the catalog order.
    CompatArea area;
    int count;        // Headings: mods in the area.
} StoreRow;

typedef enum {
    MODAL_NONE,
    MODAL_MESSAGE,
    MODAL_CONFIRM,
    MODAL_OPTIONS,
    MODAL_PICKER,
    MODAL_DETAILS,
    MODAL_MENU,    // A list of choices (items).
    MODAL_FILTER,  // Rows of choices, each picked from its drop-down list (filter).
    MODAL_QR,      // A mod page's address as a QR code (text: the address).
    MODAL_CHECKS,  // A list to tick, several at a time (check_row, check_keys).
} ModalKind;
#define MENU_MAX 10
#define FILTER_ROWS_MAX 8

// A row of a filter: its choices change the int at value; a row without
// choices is words typed with the keyboard (text).
typedef struct {
    const char *title;
    const char *const *options;
    int count;
    int *value;
    char *text;
    size_t text_size;
    int reset;  // What X puts back.
} FilterRow;

// A list scrolled by touch: px more than its top row, which is the row the
// buttons scroll by. Moving the top row any other way drops px (smoothBy).
typedef struct {
    int top, px;
} Smooth;

// ---- Pages that slide: what's on screen, and how it's moving.

// Where a page is in what's open. A change between two frames is animated:
// a deeper page opens over the one before (it slides in from the right), a
// less deep one is going back, and a tab or a site beside it slides sideways.
typedef struct {
    int view, tab, sub;  // sub: Get mods' site, the picture shown, the side (SD card, External) of a folder.
    int depth;
} PageKey;

enum { SLIDE_NONE, SLIDE_PAGER, SLIDE_PUSH, SLIDE_POP, SLIDE_FADE, SLIDE_SETTLE_TABS, SLIDE_SETTLE_BACK };
enum { FOLLOW_NONE, FOLLOW_TABS, FOLLOW_BACK };
// Snapshot slots (gfx.h): the frame on screen, the page leaving, pages under the one open.
enum { SNAP_LAST, SNAP_OLD, SNAP_UNDER };
#define UNDER_MAX (GFX_SNAPS - SNAP_UNDER)

typedef struct {
    int kind;          // SLIDE_*: the animation going on.
    int dir;           // SLIDE_PAGER: +1 the new page comes in from the right, -1 from the left.
    double t0;         // When it began (s).
    float from;        // Progress (0-1) it began at: where a finger left it.
    float dur;         // Seconds from there to the end.
    float slope;       // Its speed at the start, as the curve's slope (slideProgress): the finger's.
    int old_tab;       // SLIDE_PAGER between tabs: the tab leaving, drawn as it is (-1: SNAP_OLD).
    int settle_dx;     // SLIDE_SETTLE_*: where the finger left the page.
    int settle_tab;    // SLIDE_SETTLE_TABS: the tab beside it (-1: none).
    int follow;        // FOLLOW_*: a finger moving the page.
    int dx;            // How far the finger has moved it (layout px, right +).
    int follow_tab;    // FOLLOW_TABS: the tab coming in (-1: none, and the page resists).
    bool back_sent;    // FOLLOW_BACK let go far enough: B was pressed, going back_vx px/s.
    float back_vx;
    bool claimed;      // The next change of page is a finger's: its slide is on already.
    PageKey last;      // The page drawn last frame.
    bool has_last;
    PageKey under[UNDER_MAX];  // Pages under the one open (SNAP_UNDER + i), shown while going back.
    int under_count;
} Slide;

// MODAL_CHECKS: a row of the list, as drawn.
typedef struct {
    const char *label;
    char sub[120];
    int state;          // 0 not ticked, 1 ticked with the folder it's in, 2 ticked.
    Icon icon;
    const Game *game;   // A game's row: its icon instead.
    bool opens;         // A folder: A opens it.
} CheckRow;

typedef struct {
    ModalKind kind;
    char title[160];
    char text[1600];
    Icon icon;
    Color icon_color;
    const char *yes, *no, *extra, *extra2;  // Button labels (A, B, X, Y).
    int sel, top;  // top: MODAL_OPTIONS' and MODAL_PICKER's first row shown.
    Smooth smooth;
    ConvPlan *plan;
    Mod *mod;
    int result;  // 1 yes/A, 0 no/B, 2 extra/X
    bool done;
    const char *items[MENU_MAX];  // MODAL_MENU
    int item_count;
    FilterRow filter[FILTER_ROWS_MAX];  // MODAL_FILTER
    int filter_count;
    void (*changed)(App *app);          // MODAL_FILTER: after each change, so the list behind follows.
    int drop;                           // MODAL_FILTER: 1 + the row whose list is open (0: none).
    int drop_sel;                       // MODAL_FILTER: the choice picked out in that list.
    int outside;                        // MODAL_FILTER: a tap outside the box (it closes). Set by touch.
    const char *subs[MENU_MAX];         // MODAL_MENU: a line under each choice (NULL: none).
    int check_count;                                    // MODAL_CHECKS: its rows,
    void (*check_row)(App *app, int i, CheckRow *out);  // each as drawn,
    void (*check_keys)(App *app, uint64_t keys);        // and what A, X, Y, + and B do there.
    uint64_t check_box_key;             // MODAL_CHECKS: what a tap on a row's box presses.
    char status[120];                   // MODAL_CHECKS: what's ticked, in a line.
    const char *hints[10];              // MODAL_CHECKS: its buttons (pairs).
    int hint_count;
} Modal;

typedef struct {
    bool active, cancellable, cancelled;
    bool finished, ok;  // Done: the result stays on screen until B.
    char title[160];
    char line[220];
    char log[TASK_LOG][220];
    int log_count;
    long long done, total;
    uint64_t last_present;
    uint64_t rate_at;     // A download's speed: measured about once a second from here,
    long long rate_done;  // when this much was done,
    double rate;          // in bytes a second (0: not known yet).
} Task;

// An archive or a folder to install as a mod (Files, Install as mod).
typedef struct {
    char name[256];
    char path[KM_PATH_MAX];
    long long size;
    bool folder;
} LocalItem;

// Get mods' filter (ZL): which mods the list shows.
enum { SHOW_MAYBE, SHOW_WORKS, SHOW_ALL, SHOW_COUNT };  // Switch mods and not sure / Switch mods (checked) / everything.
enum { DLC_ANY, DLC_HIDE, DLC_ONLY, DLC_COUNT };        // Mods that speak of DLC: shown, hidden, only them.
// Your games' filter (ZL).
enum { SYS_ANY, SYS_1, SYS_2, SYS_COUNT };
enum { GDLC_ANY, GDLC_WITH, GDLC_WITHOUT, GDLC_COUNT };
enum { GDUMP_ANY, GDUMP_READY, GDUMP_AGAIN, GDUMP_NONE, GDUMP_COUNT };
enum { GVER_ANY, GVER_UPDATED, GVER_BASE, GVER_COUNT };
enum { GMODS_ANY, GMODS_SOME, GMODS_ON, GMODS_COUNT };
enum { GSORT_LIST, GSORT_NAME, GSORT_MODS, GSORT_COUNT };

static const char *const GB_SORTS[][2] = {
    {"Generic_MostDownloaded", "Most downloaded"},
    {"Generic_MostLiked", "Most liked"},
    {"Generic_LatestUpdated", "Recently updated"},
    {"Generic_Newest", "Newest"},
};
static const char *const CAT_SORTS[] = {"Most popular", "Recently updated", "A to Z"};

static char g_catalog_dir[KM_PATH_MAX] = "romfs:/catalog";
static char g_phone_page[KM_PATH_MAX] = "romfs:/phone.html";

void appSetCatalogDir(const char *dir)
{
    strCopy(g_catalog_dir, sizeof(g_catalog_dir), dir);
}

void appSetPhonePage(const char *path)
{
    strCopy(g_phone_page, sizeof(g_phone_page), path);
}

struct App {
    Platform plat;
    GameList games;
    Tab tab;
    View view;
    bool dirty;
    double t;
    uint64_t start_ns;

    // Games tab
    int game_sel;     // In shown.
    int game_scroll;  // First visible row.
    Smooth game_px;
    int *shown;       // The games the filter lets through (indexes into games), in the order shown.
    int shown_count;
    int gf_system, gf_dlc, gf_dump, gf_version, gf_mods, gf_sort;  // The filter (G*_ above).
    char gf_name[64];                                              // Words in the name ("": any).

    // A game's page
    Game *game;
    ModList mods;
    int mod_sel, mod_top;
    Smooth mod_px;
    Unmanaged unmanaged;
    UnmanagedPatches unmanaged_patches;
    char mods_of[MOD_FOLDER_MAX];  // The game whose mods those are ("": none).
    bool mods_loading;             // Being read again (modsLoadStart): shown as they were until then.

    // Get mods (for one game)
    Game *sgame;
    View store_back;      // Where B goes.
    Source src;
    bool has_catalog;     // KaiMods has a catalog for this game and version (the Verified tab).
    Catalog catalog;
    int *order;           // Catalog rows shown (search and order applied).
    int order_count;
    int cat_sort;
    char cat_query[100];
    ModList store_mods;   // The game's mods ("Installed").
    Feed feed[SITE_COUNT];  // GameBanana's and Nexus' lists.
    StoreRow *rows;       // What the list shows: areas and mods.
    int row_count, row_cap;
    int store_sel, store_top;  // In rows.
    Smooth store_px;
    unsigned rows_changes;     // checkerChanges() when the rows were made.
    Source rows_src;           // The list the rows were made for.
    int auto_pages;            // Pages fetched by themselves to find mods that work.
    int hidden_waiting;        // Of the mods hidden: still being checked (Switch mods only shows them once known).
    int gb_game_id;
    NxGame nx_game;            // Its game on Nexus (id 0: not known yet).
    unsigned job_gen;     // The newest background request.
    int sf_show, sf_dlc;       // The filter: SHOW_* and DLC_* (and each list's category).
    DbCategory vcats[DB_CATEGORIES_MAX];  // Verified: its mods' categories (the most mods first).
    int vcat_count;
    int vcat;                             // Verified's category: 0 every one, else 1 + its index.
    const char *cat_options[DB_CATEGORIES_MAX + 1];  // The filter's Category choices.
    char cat_labels[DB_CATEGORIES_MAX][64];
    int hidden;                // Mods the filter leaves out of the list now.

    // A mod's page
    DbProfile *profile;
    Source page_src;
    const CatMod *page_cat;
    int file_sel, file_top, text_scroll, text_count;
    Smooth file_px, text_px;
    char (*text_lines)[256];
    char profile_error[300];
    int files_hidden;  // A mod page's files left out: none of them loads on Switch (Get mods' filter).
    bool page_loading;      // Its files are being checked (live mods).
    bool page_text_loading; // The site's description is coming.

    // Nexus Mods account
    char nx_key[NX_KEY_MAX];
    char nx_user[64];
    bool nx_premium;
    int nx_key_state;  // 1 checked and good, 0 not checked yet, -1 refused.

    DumpInfo game_dump;  // What KaiMods dumped of the open game.

    // The picture viewer: a folder's pictures, a mod's pictures.
    Image viewer;
    int viewer_index;

    // Files
    int place_sel;
    UsbDrive usb[USB_DRIVES_MAX];
    int usb_count;
    char usb_note[160];
    char place_name[64];           // The place open in the folder view ("SD card").
    char place_root[KM_PATH_MAX];  // Its top: B there goes back to the places.
    bool place_read_only;
    char dir[KM_PATH_MAX];         // The folder open.
    char sd_dir[KM_PATH_MAX];      // The folder last open on each side (L/R switches between them).
    char usb_dir[KM_PATH_MAX];
    FileList flist;
    int files_sel, files_top;
    Smooth files_px;
    char clip[KM_PATH_MAX];        // Picked up to copy or move ("": nothing).
    bool clip_move;
    char (*view_lines)[200];       // A text file open.
    int view_count, view_scroll;
    Smooth view_px;
    char view_name[FILES_NAME_MAX];
    bool viewer_file;              // The picture viewer shows the folder's pictures (else the Album's).
    bool viewer_web;               // The picture viewer shows the mod's pictures (profile->images_big).
    // The PC connection (MTP), on from the start: a PC sees the SD card while KaiMods is open.
    PcStatus pc;
    bool pc_on;                    // Started.
    char pc_drive[16];             // The External Storage shown to the PC ("" none).
    bool pc_restart;               // Drives changed during a transfer: shown anew once it's over.
    // The FTP server, on from the start: ftp://<ftp_ip>:5000, any user name, no password.
    bool ftp_on;
    char ftp_ip[48];               // The console's address ("" while it has no network).
    double ftp_checked;            // When the address was last read.

    // Settings
    int set_sel;
    int look_sel;                       // Settings > Themes: the row picked.
    int tour_page;                      // The tour: the page on screen.
    int tour_tap;                       // A dot tapped: 1 + its page (0: none). Set by touch.
    int tour_set;                       // TOUR_WELCOME or TOUR_NEWS (what's new after an update).
    bool light;                         // Light mode (else dark).
    int palette;                        // The theme (UI_THEME_NAMES): 0 the plain greys.
    int theme_tap;                      // Themes: 1 + the theme tapped (set by touch).
    int tab_pick;                // A tab was tapped: 1 + its index (0: none). Set by touch.
    int top_pick;                // L or R at the top was tapped: 1 (L) or 2 (R) (0: none). Set by touch.
    int logo_pick;               // The K at the top left was tapped (back to the Homebrew Menu). Set by touch.
    int src_pick;                // A site's tab was tapped (Get mods): 1 + the site (0: none). Set by touch.
    bool calm;                   // Reduce motion: pages fade instead of sliding, lists don't glide on.
    Slide slide;                 // Pages moving (Pages that slide).
    LoaderStatus hen;
    int log_scroll;
    Smooth log_px;

    Modal modal;
    Task task;
    char toast[200];
    double toast_until;
    char arrived[KM_PATH_MAX];  // A mod file that just came (from the PC, FTP or a phone): asked about once idle.
    bool phone_on, phone_failed;  // The phone page's server (from the first visit to Files, Your phone).
    PhoneStatus phone;
    char phone_key[PHONE_KEY_LEN + 1];
    char phone_link[DB_URL_MAX];  // The mod page the phone page offers now.
    char phone_ip[48], phone_qr_key[PHONE_KEY_LEN + 1], phone_url[128];  // What the code was made from.
    char phone_code[PHONE_CODE_LEN + 1];  // Typed at the short address (a PC).
    uint8_t qr[QR_SIZE_MAX * QR_SIZE_MAX];
    int qr_size;
    uint8_t link_qr[QR_SIZE_MAX * QR_SIZE_MAX];  // A mod page's address (MODAL_QR).
    int link_qr_size;
    bool arrived_sent;  // The phone sent it while a mod's code was shown (Y on its page): it's that mod.
    char arrived_from[32];
    char dump_typed[256];       // What Choose files was given last (the keyboard starts with it).
    unsigned xfer_seen;         // The PC's transfer log, read up to this event.
    XferWatch xfer_watch;       // Whether data is moving over the cable now (the overlay).
    bool xfer_shown;
    unsigned ftp_stored;        // ftpdStored's count, seen.
    Ini *settings;
};

static void nexusKeyFile(char *key, size_t size);

// ---------------------------------------------------------------- lists scrolled by touch

// The lists a drag scrolls (touchScrollArea's ids).
enum {
    SCROLL_NONE,
    SCROLL_GAMES,    // Your games.
    SCROLL_MODS,     // A game's page: its mods.
    SCROLL_STORE,    // Get mods.
    SCROLL_FOLDER,   // Files: a folder.
    SCROLL_FILES,    // A mod's page: its files.
    SCROLL_ABOUT,    // A mod's page: about it.
    SCROLL_TEXT,     // Files: a text file.
    SCROLL_LOG,      // Settings: the log.
    SCROLL_OPTIONS,  // A question: a mod's parts.
    SCROLL_PICKER,   // A question: a game.
    SCROLL_CHECKS,   // A list to tick.
};

// A list of count rows pitch px apart (the gap after each row included) in
// view_h px (the last row's gap needn't show), scrolled by dy px: + when the
// finger moved down (earlier rows come into view), 0 to keep it inside the
// list. top is the first row shown, s->px how much more. Returns s->px.
static int smoothBy(int *top, Smooth *s, int dy, int count, int pitch, int gap, int view_h)
{
    if (s->top != *top) {  // The buttons moved the list: it starts at a row.
        s->top = *top;
        s->px = 0;
    }
    int max = count * pitch - gap - view_h;
    if (max < 0)
        max = 0;
    int pos = *top * pitch + s->px - dy;
    if (pos > max)
        pos = max;
    if (pos < 0)
        pos = 0;
    *top = s->top = pos / pitch;
    s->px = pos % pitch;
    return s->px;
}

// The buttons moved the selection to row: if it's the top row, half under the
// top edge, the list shows it whole.
static void smoothShow(Smooth *s, int top, int row)
{
    if (row == top && s->top == top)
        s->px = 0;
}

// After a drag, the row to select so it stays among the n rows from top (the
// top one only while most of it shows).
static int rowInView(int row, int top, int px, int pitch, int n)
{
    int first = px > pitch / 2 && n > 1 ? top + 1 : top, last = top + n - 1;
    return row < first ? first : row > last ? last : row;
}

// ---------------------------------------------------------------- small helpers

static double nowSeconds(App *app)
{
    return (double)(app->plat.now_ns() - app->start_ns) / 1e9;
}

__attribute__((format(printf, 2, 3))) static void toast(App *app, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(app->toast, sizeof(app->toast), format, args);
    va_end(args);
    app->toast_until = nowSeconds(app) + 3.5;
    app->dirty = true;
}

static void saveSettings(App *app)
{
    char path[KM_PATH_MAX];
    kmSdPath(path, sizeof(path), "kaihen/mods/settings.ini");
    iniSave(app->settings, path);
}

static const char *versionOf(const Game *g)
{
    return g && g->version[0] ? g->version : "?";
}

// A Switch 2 game (not a Switch 1 game, with or without its Switch 2 Edition).
static bool isSwitch2Game(const Game *g)
{
    return g && g->switch2;
}

static void drawTitle(const char *title, const char *subtitle)
{
    fontDraw(FONT_BOLD, UI_TITLE, LEFT, TOP, title, C_TEXT);
    if (subtitle && subtitle[0])
        fontDrawClipped(FONT_REGULAR, 16, LEFT, TOP + 40, CONTENT_W, subtitle, C_TEXT2);
}

// Games' icons, made to the size drawn, in a small table: icons are drawn every frame.
#define ICON_CACHE 24
static struct {
    const uint32_t *src;
    int size;
    Image img;
} g_icon_cache[ICON_CACHE];
static int g_icon_next;

// One made again or let go: the GPU forgets its copy first (a new picture
// may get the same memory, and must not show the old one).
static void iconCacheDrop(int i)
{
    if (g_icon_cache[i].img.pixels)
        gfxImageChanged(g_icon_cache[i].img.pixels);
    imageFree(&g_icon_cache[i].img);
    g_icon_cache[i].src = NULL;
    g_icon_cache[i].size = 0;
}

static void drawGameIcon(const Game *g, int x, int y, int size, int radius)
{
    if (g && g->icon) {
        int fb = gfxToFb(size);
        for (int i = 0; i < ICON_CACHE; i++) {
            if (g_icon_cache[i].src == g->icon && g_icon_cache[i].size == fb) {
                uiImage(x, y, &g_icon_cache[i].img);
                return;
            }
        }
        int i = g_icon_next++ % ICON_CACHE;
        iconCacheDrop(i);
        if (imageFromPixels(g->icon, 256, 256, fb, fb, gfxToFb(radius), &g_icon_cache[i].img)) {
            g_icon_cache[i].src = g->icon;
            g_icon_cache[i].size = fb;
            uiImage(x, y, &g_icon_cache[i].img);
            return;
        }
    }
    uiPlaceholder(x, y, size, size, radius, ICON_GAMES);
}

// ---------------------------------------------------------------- tasks

static void present(App *app)
{
    app->dirty = true;
    app->plat.present(app);
}

static void taskBegin(App *app, const char *title, bool cancellable)
{
    memset(&app->task, 0, sizeof(app->task));
    app->task.active = true;
    app->task.cancellable = cancellable;
    strCopy(app->task.title, sizeof(app->task.title), title);
    present(app);
}

static void taskEnd(App *app)
{
    app->task.active = false;
    app->dirty = true;
}

static uint64_t touchKeys(App *app);

// Checks the buttons: B (or a tap on Cancel) cancels a cancellable task.
static void taskPoll(App *app)
{
    if (!app->task.cancellable)
        return;
    if ((app->plat.cancel && app->plat.cancel()) || (touchKeys(app) & K_B))
        app->task.cancelled = true;
}

__attribute__((format(printf, 2, 3))) static void taskSay(App *app, const char *format, ...)
{
    Task *t = &app->task;
    char line[220];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (t->log_count == TASK_LOG) {
        memmove(t->log[0], t->log[1], sizeof(t->log[0]) * (TASK_LOG - 1));
        t->log_count--;
    }
    strCopy(t->log[t->log_count++], sizeof(t->log[0]), line);
    t->done = t->total = 0;
    t->rate_at = 0;
    t->rate = 0;
    t->line[0] = '\0';
    taskPoll(app);
    present(app);
    t->last_present = app->plat.now_ns();
}

// Progress of the current step; draws at most 30 times a second. False if cancelled.
static bool taskProgress(App *app, const char *what, long long done, long long total)
{
    Task *t = &app->task;
    uint64_t at = app->plat.now_ns();
    if (total > 0) {
        // The speed, smoothed: from the bytes of each second or so.
        if (!t->rate_at || done < t->rate_done) {
            t->rate_at = at;
            t->rate_done = done;
        } else if (at - t->rate_at >= 1000000000ULL) {
            double now_rate = (double)(done - t->rate_done) * 1e9 / (double)(at - t->rate_at);
            t->rate = t->rate > 0 ? t->rate * 0.6 + now_rate * 0.4 : now_rate;
            t->rate_at = at;
            t->rate_done = done;
        }
    }
    t->done = done;
    t->total = total;
    if (what)
        strCopy(t->line, sizeof(t->line), what);
    uint64_t now = app->plat.now_ns();
    if (now - t->last_present > 33000000ULL) {
        t->last_present = now;
        taskPoll(app);
        present(app);
    }
    return !t->cancelled;
}

// A slow step with no progress of its own (reading a game's file list,
// copying a mod's files) runs on its own thread, so the screen keeps moving
// instead of freezing. fn must not draw or ask anything.
typedef struct {
    void (*fn)(void *);
    void *arg;
    int done;
} Aside;

#ifndef KAIMODS_PREVIEW
static void *asideMain(void *p)
{
    coresMoveWorker();
    Aside *a = p;
    a->fn(a->arg);
    __atomic_store_n(&a->done, 1, __ATOMIC_RELEASE);
    return NULL;
}
#endif

static void taskAside(App *app, void (*fn)(void *), void *arg)
{
#ifndef KAIMODS_PREVIEW
    Aside a = {fn, arg, 0};
    pthread_t thread;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 512 * 1024);
    bool started = pthread_create(&thread, &attr, asideMain, &a) == 0;
    pthread_attr_destroy(&attr);
    if (started) {
        while (!__atomic_load_n(&a.done, __ATOMIC_ACQUIRE)) {
            uint64_t now = app->plat.now_ns();
            if (now - app->task.last_present > 16000000ULL) {
                app->task.last_present = now;
                present(app);
            } else {
                usleep(2000);
            }
        }
        pthread_join(thread, NULL);
        return;
    }
#endif
    (void)app;
    fn(arg);
}

// ---------------------------------------------------------------- modals

static void modalReset(App *app, ModalKind kind, const char *title, const char *text)
{
    Modal *m = &app->modal;
    memset(m, 0, sizeof(*m));
    m->kind = kind;
    strCopy(m->title, sizeof(m->title), title);
    strCopy(m->text, sizeof(m->text), text ? text : "");
    m->icon = ICON_INFO;
    m->icon_color = C_ACCENT;
}

static void handleModal(App *app, uint64_t keys);
static void phonePoll(App *app);
enum { TOUR_WELCOME, TOUR_NEWS };  // The tours (App's tour_set).
static void tourOpen(App *app, int set);

// Runs a modal until it's answered. Returns its result.
static int modalRun(App *app)
{
    Modal *m = &app->modal;
    bool task_was = app->task.active;
    app->task.active = false;
    present(app);
    while (!m->done) {
        uint64_t keys = app->plat.keys() | touchKeys(app);
        if (keys & K_QUIT) {
            m->result = 0;
            break;
        }
        if (keys)
            handleModal(app, keys);
        if (m->kind == MODAL_QR && !m->done) {
            // A mod's code: the phone may send the file now. Once it's in, the box closes and it installs.
            phonePoll(app);
            if (app->arrived[0]) {
                app->arrived_sent = true;
                m->result = 1;
                m->done = true;
            }
        }
        present(app);
    }
    int result = m->result;
    m->kind = MODAL_NONE;
    app->task.active = task_was;
    app->dirty = true;
    return result;
}

static void message(App *app, const char *title, const char *text, Icon icon, Color color)
{
    modalReset(app, MODAL_MESSAGE, title, text);
    app->modal.icon = icon;
    app->modal.icon_color = color;
    app->modal.yes = "OK";
    modalRun(app);
}

static bool confirm(App *app, const char *title, const char *text, const char *yes, const char *no, Icon icon,
                    Color color)
{
    modalReset(app, MODAL_CONFIRM, title, text);
    app->modal.icon = icon;
    app->modal.icon_color = color;
    app->modal.yes = yes;
    app->modal.no = no;
    return modalRun(app) == 1;
}

// ---------------------------------------------------------------- games and their mods

// How many mods a game has, and how many are on: from the folders alone
// (fast: every game is counted when KaiMods starts).
static void countMods(App *app, Game *g)
{
    (void)app;
    modsCount(g->folder, &g->mods_total, &g->mods_on);
}

static bool hasUnmanaged(App *app)
{
    return app->unmanaged.files || app->unmanaged_patches.count;
}

// The game page's rows: its mods, then "added by hand".
static int gameRows(App *app)
{
    return app->mods.count + (hasUnmanaged(app) ? 1 : 0);
}

// What was added by hand, for the take-over question.
static void unmanagedText(App *app, char *out, size_t size)
{
    int n = snprintf(out, size, "Found: ");
    if (app->unmanaged.files)
        n += snprintf(out + n, size - (size_t)n, "%d data file%s (like %s)%s", app->unmanaged.files,
                      app->unmanaged.files == 1 ? "" : "s", pathName(app->unmanaged.example),
                      app->unmanaged_patches.count ? ", and " : "");
    for (int i = 0; i < app->unmanaged_patches.count && n < (int)size; i++)
        n += snprintf(out + n, size - (size_t)n, "%s%s", i ? ", " : "the code patch folder ",
                      app->unmanaged_patches.names[i]);
    if (n < (int)size)
        snprintf(out + n, size - (size_t)n,
                 ".\n\nTake them over to turn them on and off here. Nothing is deleted. A patch that clashes with a "
                 "mod that's on is kept, turned off.");
}

// A game's mods, read on a thread of their own when Games opens its page
// (modsLoadStart): reading them takes a tenth of a second or more on the SD
// card with several mods, and the page slides in meanwhile instead of
// waiting. Until they're in, the page shows the ones it had (the same game
// again) or none. Anything a press does may use them: appUpdate waits for
// them first (modsLoadTake), so mods.c never runs on two threads at once.
typedef struct {
    char folder[MOD_FOLDER_MAX];
    char build_id[sizeof(((Game *)0)->build_id)];
    ModList mods;
    Unmanaged unmanaged;
    UnmanagedPatches patches;
    int total, on;
    pthread_t thread;
    bool running;  // A thread to join (the main thread's to know).
    int done;      // The thread finished (atomic).
} ModsLoad;

static ModsLoad g_mods_load;

static void modsLoadRun(ModsLoad *l)
{
    modsRetryRemovals(l->folder, NULL);  // A deleted mod's files the game was using.
    modsScan(l->folder, &l->mods);
    modsFindUnmanaged(l->folder, &l->unmanaged);
    modsFindUnmanagedPatches(l->folder, l->build_id, &l->patches);
    modsCount(l->folder, &l->total, &l->on);
}

#ifndef KAIMODS_PREVIEW
static void *modsLoadMain(void *arg)
{
    coresMoveWorker();
    modsLoadRun(arg);
    __atomic_store_n(&((ModsLoad *)arg)->done, 1, __ATOMIC_RELEASE);
    return NULL;
}
#endif

// They go on the page, if it's still that game's.
static void modsLoadApply(App *app, ModsLoad *l)
{
    app->mods_loading = false;
    Game *g = app->game;
    if (!g || strcmp(g->folder, l->folder)) {
        modListFree(&l->mods);
        return;
    }
    modListFree(&app->mods);
    app->mods = l->mods;
    l->mods = (ModList){0};
    app->unmanaged = l->unmanaged;
    app->unmanaged_patches = l->patches;
    strCopy(app->mods_of, sizeof(app->mods_of), l->folder);
    int rows = gameRows(app);
    app->mod_sel = app->mod_sel < rows ? app->mod_sel : rows ? rows - 1 : 0;
    g->mods_total = l->total;
    g->mods_on = l->on;
    app->dirty = true;
}

// Takes the mods read, if they're in (wait: waits for them). True if it did.
static bool modsLoadTake(App *app, bool wait)
{
    ModsLoad *l = &g_mods_load;
    if (!l->running || (!wait && !__atomic_load_n(&l->done, __ATOMIC_ACQUIRE)))
        return false;
    pthread_join(l->thread, NULL);
    l->running = false;
    modsLoadApply(app, l);
    return true;
}

static void modsLoadStart(App *app, Game *g)
{
    modsLoadTake(app, true);  // One at a time.
    ModsLoad *l = &g_mods_load;
    *l = (ModsLoad){0};
    strCopy(l->folder, sizeof(l->folder), g->folder);
    strCopy(l->build_id, sizeof(l->build_id), g->build_id);
    if (strcmp(app->mods_of, g->folder)) {
        // Another game's: they go now, so they don't show on this one's page.
        modListFree(&app->mods);
        memset(&app->unmanaged, 0, sizeof(app->unmanaged));
        memset(&app->unmanaged_patches, 0, sizeof(app->unmanaged_patches));
        app->mods_of[0] = '\0';
    }
    app->mods_loading = true;
#ifndef KAIMODS_PREVIEW
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 512 * 1024);
    l->running = pthread_create(&l->thread, &attr, modsLoadMain, l) == 0;
    pthread_attr_destroy(&attr);
    if (l->running)
        return;
    logLine("mods: no thread to read them on: read here instead");
#endif
    modsLoadRun(l);
    modsLoadApply(app, l);
}

static void loadMods(App *app)
{
    modsLoadTake(app, true);  // Any being read in the background: read again now.
    int keep = app->mod_sel;
    modListFree(&app->mods);
    app->mods_of[0] = '\0';
    if (!app->game)
        return;
    modsScan(app->game->folder, &app->mods);
    modsFindUnmanaged(app->game->folder, &app->unmanaged);
    modsFindUnmanagedPatches(app->game->folder, app->game->build_id, &app->unmanaged_patches);
    strCopy(app->mods_of, sizeof(app->mods_of), app->game->folder);
    int rows = gameRows(app);
    app->mod_sel = keep < rows ? keep : rows ? rows - 1 : 0;
    countMods(app, app->game);
}

// What a dump of a game is good for. READY: dumped cleanly for the version it
// has (its file list, and its code when the code can be read), so it's ready
// for modding and Get mods checks mods against it.
enum { DUMP_STATE_NONE, DUMP_STATE_OLD, DUMP_STATE_READY };

// Switch 2 games' code (and Switch 2 Editions', which run as 04...) can't be
// read on this console.
static bool codeReadable(const Game *g)
{
    return (g->program_id >> 56) != 0x04;
}

static int dumpStateOf(const Game *g, const DumpInfo *d)
{
    if (!d->found)
        return DUMP_STATE_NONE;
    bool list = d->data_version[0] && g->version[0] && !strcmp(d->data_version, g->version);
    bool code = !codeReadable(g) || (d->code_version[0] && !strcmp(d->code_version, g->version));
    return list && code ? DUMP_STATE_READY : DUMP_STATE_OLD;
}

static void readDumpState(Game *g)
{
    static DumpInfo d;
    dumpInfoLoad(g->program_id, &d);
    g->dump_state = dumpStateOf(g, &d);
}

// soon: its mods are read in the background (modsLoadStart), so the page
// opens at once; else they're read before this returns.
static void openGameAt(App *app, Game *g, bool soon)
{
    gamesBuildId(g);  // For its code patches (read once, then remembered).
    app->game = g;
    dumpInfoLoad(g->program_id, &app->game_dump);
    app->view = VIEW_GAME;
    app->mod_sel = app->mod_top = 0;
    if (soon) {
        modsLoadStart(app, g);
    } else {
        modsLoadTake(app, true);
        modsRetryRemovals(g->folder, NULL);  // A deleted mod's files the game was using.
        loadMods(app);
    }
    app->dirty = true;
}

static void openGame(App *app, Game *g)
{
    openGameAt(app, g, false);
}

// Selects a mod on the game page by its folder name.
static void selectMod(App *app, const char *slug)
{
    for (int i = 0; i < app->mods.count; i++)
        if (!strcmp(app->mods.items[i].slug, slug))
            app->mod_sel = i;
    if (app->mod_sel < app->mod_top)
        app->mod_top = app->mod_sel;
    if (app->mod_sel > app->mod_top + 6)
        app->mod_top = app->mod_sel - 6;
}

static bool copyProgress(const char *file, long long done, long long total, void *user)
{
    return taskProgress(user, file, done, total);
}

// Turns a mod on, after asking about what's in the way.
static void turnOff(App *app, Mod *m);

static void turnOn(App *app, Mod *m)
{
    char text[1400];
    if (m->state == MOD_PARTIAL) {
        // Some of its files went missing from kaiHEN's folder: put them back, or turn it off.
        snprintf(text, sizeof(text),
                 "Some of %s's files are missing, so only part of it loads. Repair puts them back.", m->name);
        modalReset(app, MODAL_CONFIRM, "Needs repair", text);
        app->modal.icon = ICON_WARN;
        app->modal.icon_color = C_WARN;
        app->modal.yes = "Repair";
        app->modal.no = "Cancel";
        app->modal.extra = "Turn off";
        int answer = modalRun(app);
        if (answer == 2) {
            turnOff(app, m);
            return;
        }
        if (answer != 1)
            return;
    }
    if ((m->restored || m->state == MOD_UNDO_PENDING) && m->after_undo[0] &&
        !confirm(app, "Turn it on again?", m->after_undo, "Turn on anyway", "Cancel", ICON_WARN, C_WARN))
        return;
    ModConflicts c;
    modFindConflicts(m, &c);
    if (c.count) {
        int n = c.shared_files ? snprintf(text, sizeof(text), "%s changes %d file%s that ", m->name, c.shared_files,
                                          c.shared_files == 1 ? "" : "s")
                               : snprintf(text, sizeof(text), "%s changes the same part of the game's code as ",
                                          m->name);
        for (int i = 0; i < c.count && n < (int)sizeof(text); i++)
            n += snprintf(text + n, sizeof(text) - (size_t)n, "%s%s", i ? (i == c.count - 1 ? " and " : ", ") : "",
                          c.names[i]);
        if (n < (int)sizeof(text)) {
            if (c.shared_files)
                snprintf(text + n, sizeof(text) - (size_t)n,
                         " also change%s (like %s).\n\nOnly one can be on. Turn %s off and this one on?",
                         c.count == 1 ? "s" : "", pathName(c.example), c.count == 1 ? "it" : "them");
            else
                snprintf(text + n, sizeof(text) - (size_t)n, ".\n\nOnly one can be on. Turn %s off and this one on?",
                         c.count == 1 ? "it" : "them");
        }
        if (!confirm(app, c.shared_files ? "These mods clash" : "These mods change the same code",
                     text, "Switch", "Cancel", ICON_WARN, C_WARN))
            return;
        for (int i = 0; i < c.count; i++) {
            for (int k = 0; k < app->mods.count; k++) {
                Mod *other = &app->mods.items[k];
                if (strcmp(other->slug, c.slugs[i]) != 0)
                    continue;
                char msg[600];
                // An undo file is never installed for a switch between mods.
                bool undo = other->has_undo;
                other->has_undo = false;
                bool off = modDisable(other, NULL, msg, sizeof(msg));
                other->has_undo = undo;
                if (!off) {
                    // The other one stays on: this one isn't turned on over it.
                    char why[900];
                    snprintf(why, sizeof(why), "%s couldn't be turned off, so %s wasn't turned on.\n\n%s", other->name,
                             m->name, msg);
                    message(app, "Couldn't switch", why, ICON_WARN, C_DANGER);
                    loadMods(app);
                    return;
                }
            }
        }
    }
    taskBegin(app, m->name, true);
    taskSay(app, "Copying %d file%s into kaiHEN's folder...", m->files, m->files == 1 ? "" : "s");
    ModOps ops = {copyProgress, app};
    char msg[300];
    bool ok = modEnable(m, &ops, msg, sizeof(msg));
    taskEnd(app);
    if (ok)
        toast(app, "On: %s. Start the game to play with it.", m->name);
    else
        message(app, "Couldn't turn it on", msg, ICON_WARN, C_DANGER);
    loadMods(app);
}

static void turnOff(App *app, Mod *m)
{
    char msg[300];
    if (m->state == MOD_UNDO_PENDING) {
        if (!confirm(app, "Finish restoring?",
                     "Did you do these steps?\n\n1. Start the game.\n2. Load your save.\n"
                     "3. Close the game.\n\nIf so, choose Finish.",
                     "Finish", "Not yet", ICON_CHECK, C_ON))
            return;
        if (modFinishUndo(m, msg, sizeof(msg)))
            toast(app, "Restored. %s is off.", m->name);
        else
            message(app, "Couldn't finish", msg, ICON_WARN, C_DANGER);
        loadMods(app);
        return;
    }
    if (m->has_undo &&
        !confirm(app, "Turn it off (restore)?",
                 m->undo_note[0] ? m->undo_note
                                 : "This mod stays in your save, so KaiMods puts in a restore file. You then play "
                                   "once to clean your save.",
                 "Turn off", "Cancel", ICON_INFO, C_INFO))
        return;
    ModOps ops = {copyProgress, app};
    taskBegin(app, m->name, false);
    taskSay(app, m->has_undo ? "Removing its files, installing the restore file..." : "Removing its files...");
    bool ok = modDisable(m, &ops, msg, sizeof(msg));
    taskEnd(app);
    if (!ok)
        message(app, "Couldn't turn it off", msg, ICON_WARN, C_DANGER);
    else if (m->state == MOD_UNDO_PENDING)
        message(app, "Restore file installed",
                "1. Start the game.\n2. Load your save.\n3. Close the game.\n"
                "4. Come back here and press A on this mod.",
                ICON_CHECK, C_ON);
    else if (msg[0])
        message(app, "Turned off", msg, ICON_INFO, C_INFO);
    else
        toast(app, "Off: %s", m->name);
    loadMods(app);
}

// ---------------------------------------------------------------- Get mods

static const char *const SOURCE_NAMES[SRC_COUNT] = {"Verified", "GameBanana", "Nexus Mods"};
static const char *const NX_SORT_LABELS[NX_SORT_COUNT] = {"Most endorsed", "Most downloaded", "Recently updated",
                                                          "Newest"};

static Site siteOf(Source s)
{
    return s == SRC_NEXUS ? SITE_NEXUS : SITE_GAMEBANANA;
}

// The list of a live site (NULL for Verified).
static Feed *feedOf(App *app)
{
    return app->src == SRC_VERIFIED ? NULL : &app->feed[siteOf(app->src)];
}

static char *queryOf(App *app)
{
    return app->src == SRC_VERIFIED ? app->cat_query : feedOf(app)->query;
}

// The library mod installed from a site's mod, if any.
static const Mod *installedFrom(const ModList *mods, Source src, int mod_id)
{
    char prefix[48];
    int n = snprintf(prefix, sizeof(prefix), "%s:%d:", src == SRC_NEXUS ? "nexus" : "gamebanana", mod_id);
    for (int i = 0; i < mods->count; i++)
        if (!strncmp(mods->items[i].source, prefix, (size_t)n))
            return &mods->items[i];
    return NULL;
}

static Catalog *g_sort_catalog;
static int g_sort_mode;

static int compareRows(const void *a, const void *b)
{
    const CatMod *x = &g_sort_catalog->mods[*(const int *)a], *y = &g_sort_catalog->mods[*(const int *)b];
    if (g_sort_mode == 0) {
        if (x->pick != y->pick)
            return x->pick ? -1 : 1;
        return x->mod.downloads > y->mod.downloads ? -1 : x->mod.downloads < y->mod.downloads ? 1 : 0;
    }
    if (g_sort_mode == 1)
        return x->updated > y->updated ? -1 : x->updated < y->updated ? 1 : 0;
    return strcasecmp(x->mod.name, y->mod.name);
}

// The catalog rows to show: the search applied, in the chosen order.
static void buildOrder(App *app)
{
    free(app->order);
    app->order = NULL;
    app->order_count = 0;
    if (!app->catalog.count)
        return;
    app->order = malloc(sizeof(int) * (size_t)app->catalog.count);
    if (!app->order)
        return;
    const char *q = app->cat_query;
    for (int i = 0; i < app->catalog.count; i++) {
        const CatMod *m = &app->catalog.mods[i];
        if (q[0] && !strFindCase(m->mod.name, q) && !strFindCase(m->mod.summary, q) && !strFindCase(m->mod.author, q))
            continue;
        app->order[app->order_count++] = i;
    }
    g_sort_catalog = &app->catalog;
    g_sort_mode = app->cat_sort % 3;
    qsort(app->order, (size_t)app->order_count, sizeof(int), compareRows);
}

static void feedClear(Feed *f)
{
    f->count = f->total = f->page = 0;
    f->loaded = f->end = f->loading = false;
    f->error[0] = '\0';
}

// What's installed (for the "Installed" chips).
static void loadStoreMods(App *app)
{
    modListFree(&app->store_mods);
    if (!app->sgame)
        return;
    modsScan(app->sgame->folder, &app->store_mods);
}

// ---- what each site calls the game, remembered in kaihen/mods/<folder>/game.ini

static Ini *gameIni(const Game *g, char *path, size_t size)
{
    static Ini ini;
    char rel[128];
    snprintf(rel, sizeof(rel), "kaihen/mods/%s/game.ini", g->folder);
    kmSdPath(path, size, rel);
    iniLoad(&ini, path);
    return &ini;
}

// GameBanana's game ID, when it's known without asking (0 if not). A game
// KaiMods found by itself is only kept if its name is this game's: KaiMods
// 2.0 could take another game (Tears of the Kingdom for the Ocarina of Time
// remake) and remember it. One chosen with - is always kept.
static int knownGameBananaId(const Game *g)
{
    int id = dbGameBananaId(g->folder);
    if (id)
        return id;
    char path[KM_PATH_MAX];
    Ini *ini = gameIni(g, path, sizeof(path));
    id = (int)iniGetInt(ini, "gamebanana_id", 0);
    if (id && strcmp(iniGet(ini, "gamebanana_by_hand"), "1") &&
        !gameNameMatches(iniGet(ini, "gamebanana_name"), g->name)) {
        logLine("store: %s: forgetting GameBanana game %d (\"%s\" isn't this game)", g->folder, id,
                iniGet(ini, "gamebanana_name"));
        return 0;
    }
    return id;
}

static void rememberGameBananaId(const Game *g, int id, const char *name, bool by_hand)
{
    char path[KM_PATH_MAX], value[16];
    Ini *ini = gameIni(g, path, sizeof(path));
    snprintf(value, sizeof(value), "%d", id);
    iniSet(ini, "gamebanana_id", value);
    iniSet(ini, "gamebanana_name", name ? name : "");
    iniSet(ini, "gamebanana_by_hand", by_hand ? "1" : "0");
    mkdirsFor(path);
    iniSave(ini, path);
}

static bool knownNexusGame(const Game *g, NxGame *out)
{
    memset(out, 0, sizeof(*out));
    char path[KM_PATH_MAX];
    Ini *ini = gameIni(g, path, sizeof(path));
    out->id = (int)iniGetInt(ini, "nexus_id", 0);
    strCopy(out->domain, sizeof(out->domain), iniGet(ini, "nexus_domain"));
    strCopy(out->name, sizeof(out->name), iniGet(ini, "nexus_name"));
    if (out->id > 0 && strcmp(iniGet(ini, "nexus_by_hand"), "1") && !gameNameMatches(out->name, g->name)) {
        // Found by itself, but not this game (see knownGameBananaId): look again.
        logLine("store: %s: forgetting Nexus game %s (\"%s\" isn't this game)", g->folder, out->domain, out->name);
        out->id = 0;
    }
    if (out->id <= 0 || !out->domain[0])
        memset(out, 0, sizeof(*out));
    return out->id > 0;
}

static void rememberNexusGame(const Game *g, const NxGame *x, bool by_hand)
{
    char path[KM_PATH_MAX], value[16];
    Ini *ini = gameIni(g, path, sizeof(path));
    snprintf(value, sizeof(value), "%d", x->id);
    iniSet(ini, "nexus_id", value);
    iniSet(ini, "nexus_domain", x->domain);
    iniSet(ini, "nexus_name", x->name);
    iniSet(ini, "nexus_by_hand", by_hand ? "1" : "0");
    mkdirsFor(path);
    iniSave(ini, path);
}

// What the checker needs to know about the game (and the Nexus account).
static void checkGameOf(App *app, CheckGame *cg)
{
    memset(cg, 0, sizeof(*cg));
    Game *g = app->sgame;
    strCopy(cg->folder, sizeof(cg->folder), g->folder);
    strCopy(cg->version, sizeof(cg->version), g->version);
    strCopy(cg->build_id, sizeof(cg->build_id), g->build_id);
    cg->nx_game_id = app->nx_game.id;
    strCopy(cg->nx_domain, sizeof(cg->nx_domain), app->nx_game.domain);
    if (app->nx_key_state >= 0)
        strCopy(cg->nx_key, sizeof(cg->nx_key), app->nx_key);
    // Dumped at this version: mods are checked against the game's own files.
    if (!dumpInfoListFor(g->program_id, g->version, cg->files_list, sizeof(cg->files_list)))
        cg->files_list[0] = '\0';
}

static void checkerTellGame(App *app)
{
    CheckGame cg;
    checkGameOf(app, &cg);
    checkerSetGame(SITE_GAMEBANANA, &cg);
    if (app->nx_game.id)
        checkerSetGame(SITE_NEXUS, &cg);
}

// ---- the list's rows: mods that work, then those being checked, then those that don't

static int rowModId(App *app, const StoreRow *r)
{
    if (r->kind != ROW_MOD)
        return 0;
    if (app->src == SRC_VERIFIED)
        return r->index < app->order_count ? app->catalog.mods[app->order[r->index]].mod.id : 0;
    const Feed *f = feedOf(app);
    return f->results && r->index < f->count ? f->results[r->index].id : 0;
}

// A live mod's verdict so far; done is false while it waits to be checked.
static Compat rowVerdict(App *app, const StoreRow *r, char *why, size_t why_size, bool *done)
{
    if (app->src == SRC_VERIFIED || r->kind != ROW_MOD) {
        if (why)
            why[0] = '\0';
        *done = true;
        return COMPAT_WORKS;
    }
    Compat v;
    *done = checkerGet(siteOf(app->src), rowModId(app, r), &v, why, why_size);
    return v;
}

static void addRow(App *app, RowKind kind, int index, CompatArea area, int count)
{
    if (app->row_count == app->row_cap) {
        int cap = app->row_cap ? app->row_cap * 2 : 128;
        StoreRow *grown = realloc(app->rows, sizeof(StoreRow) * (size_t)cap);
        if (!grown)
            return;
        app->rows = grown;
        app->row_cap = cap;
    }
    app->rows[app->row_count++] = (StoreRow){kind, index, area, count};
}

static int rowHeight(const StoreRow *r)
{
    return r->kind == ROW_HEADER ? 44 : 96;
}

#define LIST_Y (TOP + 100)

// Keeps the selected row on screen (rows have different heights).
static void storeScroll(App *app)
{
    if (app->store_sel < app->store_top) {
        app->store_top = app->store_sel;
        // Its area's heading shows with the first mod of an area.
        if (app->store_top > 0 && app->rows[app->store_top - 1].kind == ROW_HEADER)
            app->store_top--;
    }
    for (;;) {
        int h = 0;
        for (int i = app->store_top; i <= app->store_sel && i < app->row_count; i++)
            h += rowHeight(&app->rows[i]);
        if (h <= BOTTOM - LIST_Y || app->store_top >= app->store_sel)
            break;
        app->store_top++;
    }
}

// Moves the selection by delta mods (headings are passed over).
static void storeMove(App *app, int delta)
{
    int step = delta < 0 ? -1 : 1;
    for (int left = delta < 0 ? -delta : delta; left > 0; left--) {
        int s = app->store_sel + step;
        while (s >= 0 && s < app->row_count && app->rows[s].kind == ROW_HEADER)
            s += step;
        if (s < 0 || s >= app->row_count)
            break;
        app->store_sel = s;
    }
    storeScroll(app);
    smoothShow(&app->store_px, app->store_top, app->store_sel);
}

// The list's height on screen: a row's gap below needn't show.
#define STORE_VIEW_H (BOTTOM + 4 - LIST_Y)

// Get mods' list scrolled by dy px as smoothBy does (rows of different
// heights). It goes no further than the buttons take it: the last mod at the
// bottom. Returns the px past store_top.
static int storeSmoothBy(App *app, int dy)
{
    Smooth *s = &app->store_px;
    if (app->store_top >= app->row_count)
        app->store_top = 0;
    if (s->top != app->store_top) {
        s->top = app->store_top;
        s->px = 0;
    }
    int max_top = 0, h = 0;
    for (int i = app->row_count - 1; i >= 0; i--) {
        h += rowHeight(&app->rows[i]);
        if (h > BOTTOM - LIST_Y)
            break;
        max_top = i;
    }
    int at = 0, pos = 0, max = 0;
    for (int i = 0; i < app->row_count; i++) {
        if (i == app->store_top)
            pos = at;
        if (i == max_top)
            max = at;
        at += rowHeight(&app->rows[i]);
    }
    pos += s->px - dy;
    if (pos > max)
        pos = max;
    if (pos < 0)
        pos = 0;
    int top = 0;
    while (top < max_top && pos >= rowHeight(&app->rows[top])) {
        pos -= rowHeight(&app->rows[top]);
        top++;
    }
    app->store_top = s->top = top;
    s->px = pos;
    return pos;
}

// After a drag: the selection stays on a mod in view, where storeScroll
// leaves the list as it is (a mod mostly under the top edge isn't picked).
static void storeKeepSel(App *app)
{
    int first = -1, any = -1, last = -1, h = 0;
    for (int i = app->store_top; i < app->row_count; i++) {
        int rh = rowHeight(&app->rows[i]);
        if (h + rh > BOTTOM - LIST_Y)
            break;
        if (app->rows[i].kind == ROW_MOD) {
            if (any < 0)
                any = i;
            if (first < 0 && h - app->store_px.px >= -(rh / 2))
                first = i;
            last = i;
        }
        h += rh;
    }
    if (first < 0)
        first = any;
    if (first < 0)
        return;
    if (app->store_sel < first)
        app->store_sel = first;
    else if (app->store_sel > last)
        app->store_sel = last;
}

// ---- the filters (ZL): Your games' and Get mods'

static const char *const GF_SYSTEM[SYS_COUNT] = {"Every game", "Switch 1 games", "Switch 2 games"};
static const char *const GF_DLC[GDLC_COUNT] = {"With or without", "With DLC", "Without DLC"};
static const char *const GF_DUMP[GDUMP_COUNT] = {"Any", "Ready to mod", "Dump again", "Not dumped"};
static const char *const GF_VERSION[GVER_COUNT] = {"Any", "Updated", "Base version only"};
static const char *const GF_MODS[GMODS_COUNT] = {"Any", "Has mods", "Mods turned on"};
static const char *const GF_SORT[GSORT_COUNT] = {"Running first, A to Z", "A to Z", "Most mods"};
static const char *const SF_SHOW[SHOW_COUNT] = {"Switch mods and not sure", "Switch mods only", "Everything"};
static const char *const SF_DLC[DLC_COUNT] = {"Any", "Hide DLC mods", "Only DLC mods"};

static int clampChoice(long long v, int count, int fallback)
{
    return v >= 0 && v < count ? (int)v : fallback;
}

// settings.ini: games_filter=system,dlc,dump,version,mods,sort  games_name=...  mods_filter=0,show,dlc
// (mods_filter's first number was 1.0's version choice: every version is shown since 1.1).
static void loadFilters(App *app)
{
    int g[6] = {0, 0, 0, 0, 0, 0};
    sscanf(iniGet(app->settings, "games_filter"), "%d,%d,%d,%d,%d,%d", &g[0], &g[1], &g[2], &g[3], &g[4], &g[5]);
    app->gf_system = clampChoice(g[0], SYS_COUNT, SYS_ANY);
    app->gf_dlc = clampChoice(g[1], GDLC_COUNT, GDLC_ANY);
    app->gf_dump = clampChoice(g[2], GDUMP_COUNT, GDUMP_ANY);
    app->gf_version = clampChoice(g[3], GVER_COUNT, GVER_ANY);
    app->gf_mods = clampChoice(g[4], GMODS_COUNT, GMODS_ANY);
    app->gf_sort = clampChoice(g[5], GSORT_COUNT, GSORT_LIST);
    strCopy(app->gf_name, sizeof(app->gf_name), iniGet(app->settings, "games_name"));
    // Get mods: only mods checked to work on Switch, unless changed. (The first
    // number is the format: 0 was 1.0's, whose "show" now starts at Switch mods only.)
    int m[3] = {1, SHOW_WORKS, DLC_ANY};
    sscanf(iniGet(app->settings, "mods_filter"), "%d,%d,%d", &m[0], &m[1], &m[2]);
    app->sf_show = m[0] < 1 ? SHOW_WORKS : clampChoice(m[1], SHOW_COUNT, SHOW_WORKS);
    app->sf_dlc = clampChoice(m[2], DLC_COUNT, DLC_ANY);
}

static void saveFilters(App *app)
{
    char text[64];
    snprintf(text, sizeof(text), "%d,%d,%d,%d,%d,%d", app->gf_system, app->gf_dlc, app->gf_dump, app->gf_version,
             app->gf_mods, app->gf_sort);
    iniSet(app->settings, "games_filter", text);
    iniSet(app->settings, "games_name", app->gf_name);
    snprintf(text, sizeof(text), "1,%d,%d", app->sf_show, app->sf_dlc);
    iniSet(app->settings, "mods_filter", text);
    saveSettings(app);
}

// Whether Your games' filter lets a game through.
static bool gameKept(const App *app, const Game *g)
{
    if (app->gf_system == SYS_1 && g->switch2)
        return false;
    if (app->gf_system == SYS_2 && !g->switch2 && !g->s2_edition)
        return false;
    if (app->gf_dlc == GDLC_WITH && !g->dlc_count)
        return false;
    if (app->gf_dlc == GDLC_WITHOUT && g->dlc_count)
        return false;
    if (app->gf_dump == GDUMP_READY && g->dump_state != DUMP_STATE_READY)
        return false;
    if (app->gf_dump == GDUMP_AGAIN && g->dump_state != DUMP_STATE_OLD)
        return false;
    if (app->gf_dump == GDUMP_NONE && g->dump_state != DUMP_STATE_NONE)
        return false;
    if (app->gf_version == GVER_UPDATED && !g->has_update)
        return false;
    if (app->gf_version == GVER_BASE && g->has_update)
        return false;
    if (app->gf_mods == GMODS_SOME && !g->mods_total)
        return false;
    if (app->gf_mods == GMODS_ON && !g->mods_on)
        return false;
    if (app->gf_name[0] && !strFindCase(g->name, app->gf_name))
        return false;
    return true;
}

static bool gamesFiltered(const App *app)
{
    return app->gf_system || app->gf_dlc || app->gf_dump || app->gf_version || app->gf_mods || app->gf_name[0];
}

static const App *s_sort_app;  // For compareShown (qsort has no user pointer).

static int compareShown(const void *a, const void *b)
{
    int ia = *(const int *)a, ib = *(const int *)b;
    const Game *x = &s_sort_app->games.items[ia], *y = &s_sort_app->games.items[ib];
    if (s_sort_app->gf_sort == GSORT_MODS) {
        if (x->mods_on != y->mods_on)
            return y->mods_on - x->mods_on;
        if (x->mods_total != y->mods_total)
            return y->mods_total - x->mods_total;
    }
    int c = strcasecmp(x->name, y->name);
    return c ? c : ia - ib;
}

// The game picked on Your games, or NULL.
static Game *shownGame(App *app)
{
    if (app->game_sel < 0 || app->game_sel >= app->shown_count)
        return NULL;
    return &app->games.items[app->shown[app->game_sel]];
}

// The games the filter lets through, in its order; the same game stays picked.
static void buildShown(App *app)
{
    const Game *keep = shownGame(app);
    if (!app->shown)
        app->shown = calloc(GAMES_MAX + 1, sizeof(int));
    app->shown_count = 0;
    for (int i = 0; app->shown && i < app->games.count; i++)
        if (gameKept(app, &app->games.items[i]))
            app->shown[app->shown_count++] = i;
    if (app->gf_sort != GSORT_LIST && app->shown_count > 1) {
        s_sort_app = app;
        qsort(app->shown, (size_t)app->shown_count, sizeof(int), compareShown);
    }
    int sel = -1;
    for (int i = 0; keep && i < app->shown_count && sel < 0; i++)
        if (&app->games.items[app->shown[i]] == keep)
            sel = i;
    if (sel < 0)
        sel = app->game_sel < app->shown_count ? app->game_sel : app->shown_count - 1;
    app->game_sel = sel > 0 ? sel : 0;
    int row = app->game_sel / GAME_COLS, rows = (app->shown_count + GAME_COLS - 1) / GAME_COLS;
    if (app->game_scroll > row)
        app->game_scroll = row;
    if (row > app->game_scroll + 1)
        app->game_scroll = row - 1;
    if (app->game_scroll > 0 && app->game_scroll + 2 > rows)
        app->game_scroll = rows > 2 ? rows - 2 : 0;
}

static void filterRow(Modal *m, const char *title, const char *const *options, int count, int *value, int reset)
{
    if (m->filter_count == FILTER_ROWS_MAX)
        return;
    FilterRow *r = &m->filter[m->filter_count++];
    memset(r, 0, sizeof(*r));
    r->title = title;
    r->options = options;
    r->count = count;
    r->value = value;
    r->reset = reset;
}

static void filterTextRow(Modal *m, const char *title, char *text, size_t size)
{
    if (m->filter_count == FILTER_ROWS_MAX)
        return;
    FilterRow *r = &m->filter[m->filter_count++];
    memset(r, 0, sizeof(*r));
    r->title = title;
    r->text = text;
    r->text_size = size;
}

static void gamesFilter(App *app)
{
    modalReset(app, MODAL_FILTER, "Filter your games", "A opens a line's choices. X puts them all back.");
    Modal *m = &app->modal;
    filterTextRow(m, "Name has", app->gf_name, sizeof(app->gf_name));
    filterRow(m, "System", GF_SYSTEM, SYS_COUNT, &app->gf_system, SYS_ANY);
    filterRow(m, "DLC", GF_DLC, GDLC_COUNT, &app->gf_dlc, GDLC_ANY);
    filterRow(m, "Dumped", GF_DUMP, GDUMP_COUNT, &app->gf_dump, GDUMP_ANY);
    filterRow(m, "Version", GF_VERSION, GVER_COUNT, &app->gf_version, GVER_ANY);
    filterRow(m, "Mods", GF_MODS, GMODS_COUNT, &app->gf_mods, GMODS_ANY);
    filterRow(m, "Order", GF_SORT, GSORT_COUNT, &app->gf_sort, GSORT_LIST);
    m->changed = buildShown;
    modalRun(app);
    saveFilters(app);
    buildShown(app);
}

// A mod whose name, summary or category speaks of DLC (an expansion or other add-on content).
static bool mentionsDlc(const DbMod *m)
{
    static const char *const words[] = {"dlc", "expansion pass", "season pass", "add-on content", "addon content",
                                        "shadow of the erdtree", "expansion"};
    const char *fields[] = {m->name, m->summary, m->category};
    for (size_t f = 0; f < sizeof(fields) / sizeof(fields[0]); f++)
        for (size_t w = 0; w < sizeof(words) / sizeof(words[0]); w++)
            if (fields[f][0] && strFindCase(fields[f], words[w]))
                return true;
    return false;
}

// Where a verdict puts a mod in Get mods' lists. A mod made for another
// version isn't held against it (since 1.1): it's "not sure", and its chip
// still says Other version.
static CompatArea listArea(Compat v)
{
    return v == COMPAT_OTHER ? AREA_CHECKING : compatArea(v);
}

// The category Get mods' filter picked for the list on screen ("" for every one).
static const char *pickedCategory(const App *app)
{
    if (app->src == SRC_VERIFIED)
        return app->vcat > 0 && app->vcat <= app->vcat_count ? app->vcats[app->vcat - 1].name : "";
    const Feed *f = &app->feed[siteOf(app->src)];
    return f->cat > 0 && f->cat <= f->cat_count ? f->cats[f->cat - 1].name : "";
}

// Whether Get mods' filter lets a mod through (v: its verdict, done: known yet).
static bool filterKeeps(const App *app, const DbMod *m, Compat v, bool done)
{
    if (app->sf_dlc == DLC_HIDE && mentionsDlc(m))
        return false;
    if (app->sf_dlc == DLC_ONLY && !mentionsDlc(m))
        return false;
    // The category: the sites send only that category's mods (but a search on
    // GameBanana can't ask for one: those are left out here, by their category).
    const char *cat = pickedCategory(app);
    if (cat[0] && m->category[0] && strcasecmp(m->category, cat) != 0)
        return false;
    if (!done)
        return app->sf_show != SHOW_WORKS;  // Still being checked.
    CompatArea a = listArea(v);
    if (app->sf_show == SHOW_WORKS)
        return a == AREA_WORKS;
    if (app->sf_show == SHOW_MAYBE)
        return a != AREA_NO;
    return true;
}

static void buildRows(App *app)
{
    int keep_id = 0;
    if (app->rows_src == app->src && app->store_sel >= 0 && app->store_sel < app->row_count)
        keep_id = rowModId(app, &app->rows[app->store_sel]);
    int old_sel = app->store_sel;
    app->row_count = 0;
    app->hidden = 0;
    app->hidden_waiting = 0;
    app->rows_changes = checkerChanges();
    app->rows_src = app->src;
    if (app->src == SRC_VERIFIED) {
        for (int i = 0; i < app->order_count; i++) {
            if (filterKeeps(app, &app->catalog.mods[app->order[i]].mod, COMPAT_WORKS, true))
                addRow(app, ROW_MOD, i, AREA_WORKS, 0);
            else
                app->hidden++;
        }
    } else {
        Feed *f = feedOf(app);
        Site site = siteOf(app->src);
        CompatArea *area_of = f->count ? malloc(sizeof(CompatArea) * (size_t)f->count) : NULL;
        int counts[3] = {0, 0, 0};
        for (int i = 0; area_of && i < f->count; i++) {
            Compat v = COMPAT_UNCHECKED;
            bool done = checkerGet(site, f->results[i].id, &v, NULL, 0);
            area_of[i] = done ? listArea(v) : AREA_CHECKING;
            if (!filterKeeps(app, &f->results[i], v, done)) {
                area_of[i] = (CompatArea)-1;  // Left out.
                app->hidden++;
                app->hidden_waiting += !done;
                continue;
            }
            counts[area_of[i]]++;
        }
        static const CompatArea order[] = {AREA_WORKS, AREA_CHECKING, AREA_NO};
        for (int a = 0; a < 3 && area_of; a++) {
            if (!counts[order[a]])
                continue;
            addRow(app, ROW_HEADER, 0, order[a], counts[order[a]]);
            for (int i = 0; i < f->count; i++)
                if (area_of[i] == order[a])
                    addRow(app, ROW_MOD, i, order[a], 0);
        }
        free(area_of);
    }
    // The selection stays on the same mod.
    int sel = -1;
    for (int i = 0; i < app->row_count && sel < 0; i++) {
        if (keep_id && rowModId(app, &app->rows[i]) == keep_id)
            sel = i;
    }
    if (sel < 0)
        sel = old_sel < app->row_count ? (old_sel > 0 ? old_sel : 0) : app->row_count - 1;
    if (sel < 0)
        sel = 0;
    app->store_sel = sel;
    if (app->row_count && app->rows[sel].kind == ROW_HEADER) {
        storeMove(app, 1);
        if (app->rows[app->store_sel].kind == ROW_HEADER)
            storeMove(app, -1);
    }
    if (app->store_top >= app->row_count)
        app->store_top = 0;
    if (app->row_count)
        storeScroll(app);
}

static void restartList(App *app);

// A filter change: a new category asks the site for that category's mods;
// anything else sorts what's here again.
static void modsFilterChanged(App *app)
{
    Feed *f = feedOf(app);
    if (f && f->cat != f->cat_listed)
        restartList(app);
    else
        buildRows(app);
}

// The categories the filter offers for the list on screen: Verified's from its
// mods, a site's as it lists them for the game (with how many mods each has).
static int categoryChoices(App *app, int **value)
{
    Feed *f = feedOf(app);
    const DbCategory *cats = f ? f->cats : app->vcats;
    int n = f ? f->cat_count : app->vcat_count;
    *value = f ? &f->cat : &app->vcat;
    app->cat_options[0] = "Every category";
    for (int i = 0; i < n && i < DB_CATEGORIES_MAX; i++) {
        snprintf(app->cat_labels[i], sizeof(app->cat_labels[i]), "%s  (%d)", cats[i].name, cats[i].count);
        app->cat_options[i + 1] = app->cat_labels[i];
    }
    if (**value > n)
        **value = 0;
    return n;
}

static void modsFilter(App *app)
{
    char text[300];
    snprintf(text, sizeof(text), "Your version is %s%s. A opens a line's choices. X puts them back.",
             versionOf(app->sgame),
             app->sgame && app->sgame->dump_state == DUMP_STATE_READY ? ", and mods are checked against your dump" : "");
    modalReset(app, MODAL_FILTER, "Filter mods", text);
    Modal *m = &app->modal;
    filterRow(m, "Show", SF_SHOW, SHOW_COUNT, &app->sf_show, SHOW_WORKS);
    filterRow(m, "DLC", SF_DLC, DLC_COUNT, &app->sf_dlc, DLC_ANY);
    int *cat = NULL;
    int cats = categoryChoices(app, &cat);
    if (cats)  // The site's own categories (none known yet: no line).
        filterRow(m, "Category", app->cat_options, cats + 1, cat, 0);
    m->changed = modsFilterChanged;
    modalRun(app);
    saveFilters(app);
    buildRows(app);
}

// Verified's categories: its mods' (GameBanana's), the most mods first.
static void catalogCategories(App *app)
{
    app->vcat = app->vcat_count = 0;
    DbCategory all[64];
    int n = 0;
    for (int i = 0; i < app->catalog.count; i++) {
        const char *name = app->catalog.mods[i].mod.category;
        if (!name[0])
            continue;
        int k = 0;
        while (k < n && strcasecmp(all[k].name, name) != 0)
            k++;
        if (k < n) {
            all[k].count++;
        } else if (n < 64) {
            memset(&all[n], 0, sizeof(all[n]));
            strCopy(all[n].name, sizeof(all[n].name), name);
            all[n++].count = 1;
        }
    }
    dbSortCategories(all, n);
    for (int i = 0; i < n && app->vcat_count < DB_CATEGORIES_MAX; i++)
        app->vcats[app->vcat_count++] = all[i];
}

// ---------------------------------------------------------------- background requests
//
// The sites are asked on a thread of their own, so the screens never wait for
// the internet: lists and mod pages show what they have, with a spinner, and
// B always works. One request runs at a time; a new one cancels the one
// running. Each has a number, and an answer that isn't for the newest
// request is thrown away. (The PC previews run them in place, so their
// pictures are always the same.) Whether mods work with kaiHEN is checked
// on another thread (checker.h).

typedef enum { JOB_LIST, JOB_PAGE } JobKind;

typedef struct {
    JobKind kind;
    unsigned gen;
    Source src;
    // What to ask
    char folder[17], version[24], build_id[65], game_name[256];
    uint64_t program_id;
    int gb_game_id;
    NxGame nx_game;          // Its Nexus game, when known (id 0: look for it).
    char nx_key[NX_KEY_MAX];
    char query[100];
    int sort, page;
    int mod_id;
    bool check_files;  // A live mod's page: check what's inside its files.
    int cat_id;          // A list of one category: GameBanana's id,
    char cat_name[48];   // and its name (Nexus asks by name).
    bool want_cats;      // The site's categories for the game too.
    char files_list[KM_PATH_MAX];  // The game's own files (dumped at this version), or "".
    // The answer
    bool ok;
    char error[300];
    int found_game_id;
    char found_game_name[128];
    NxGame found_nx;
    DbMod *mods;
    int got, total;
    DbProfile *profile;
    DbCategory cats[DB_CATEGORIES_MAX];
    int cat_count;
    bool got_cats;
} Job;

#define JOB_LIST_MAX 60
#define PAGE_CHECKS 12  // Files of one mod whose contents are checked on its page.

static struct {
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t cond;
    bool started, quit, busy, has_pending, has_result;
    Job pending, result;
    volatile bool cancel;
} g_worker = {.lock = PTHREAD_MUTEX_INITIALIZER, .cond = PTHREAD_COND_INITIALIZER};

static void jobFree(Job *j)
{
    free(j->mods);
    free(j->profile);
    j->mods = NULL;
    j->profile = NULL;
}

static bool fetchFrom(NetClient *c, const char *who, const char *url, const char *body, const char *headers,
                      NetResponse *r, char *error, size_t error_size)
{
    memset(r, 0, sizeof(*r));
    bool ok = c && netFetchTextEx(c, url, body, headers, 16 << 20, r);
    if (!ok) {
        if (r->status >= 500)
            snprintf(error, error_size, "%s isn't answering right now (error %ld): try again in a moment.", who,
                     r->status);
        else
            snprintf(error, error_size, "%s", r->error[0] ? r->error : "No answer");
    }
    return ok;
}

static bool fetchInto(NetClient *c, const char *url, NetResponse *r, char *error, size_t error_size)
{
    return fetchFrom(c, "GameBanana", url, NULL, NULL, r, error, error_size);
}

// The worker's verdicts kept on the SD card (for the game it works for).
static CompatCache *workerCache(const char *folder)
{
    static CompatCache *cache;
    static char cache_folder[17];
    if (!cache || strcmp(cache_folder, folder)) {
        compatCacheClose(cache);
        cache = compatCacheOpen(folder);
        strCopy(cache_folder, sizeof(cache_folder), folder);
    }
    return cache;
}

// The game's dumped files, kept for the worker's thread.
static GameFilesKeep s_job_files;

static void convGameOfJob(const Job *j, ConvGame *cg)
{
    memset(cg, 0, sizeof(*cg));
    strCopy(cg->folder, sizeof(cg->folder), j->folder);
    strCopy(cg->version, sizeof(cg->version), j->version);
    strCopy(cg->build_id, sizeof(cg->build_id), j->build_id);
    cg->files = gameFilesKeep(&s_job_files, j->files_list, j->version);
}

static void compatFileOf(const DbFile *d, CompatFile *f)
{
    memset(f, 0, sizeof(*f));
    f->id = d->id;
    strCopy(f->name, sizeof(f->name), d->name);
    strCopy(f->description, sizeof(f->description), d->description);
    f->size = d->size;
}

static void setVerdict(DbFile *f, Compat v, const char *why)
{
    f->verdict = (int)v;
    f->usable = v == COMPAT_WORKS ? USE_OK : listArea(v) == AREA_NO ? USE_NO : USE_UNCHECKED;
    strCopy(f->why, sizeof(f->why), why);
}

// ---- GameBanana

static void runGbList(Job *j, NetClient *c)
{
    char url[DB_URL_MAX];
    NetResponse r;
    int id = j->gb_game_id;
    if (!id) {
        gbGameSearchUrl(url, sizeof(url), j->game_name);
        if (fetchInto(c, url, &r, j->error, sizeof(j->error))) {
            id = gbParseGameSearchFor(r.data, r.size, j->game_name, j->found_game_name, sizeof(j->found_game_name));
            netResponseFree(&r);
        }
        j->found_game_id = id;
        if (!id) {
            if (!strcmp(j->error, "Cancelled"))
                return;
            snprintf(j->error, sizeof(j->error),
                     "GameBanana has no game called \"%s\", or the console isn't connected to the internet. Press - "
                     "to look for it by another name.",
                     j->game_name);
            return;
        }
    }
    if (j->query[0])
        gbSearchUrl(url, sizeof(url), id, j->query, j->page);
    else
        gbListUrl(url, sizeof(url), id, GB_SORTS[j->sort % 4][0], j->page, 20, j->cat_id);
    if (!fetchInto(c, url, &r, j->error, sizeof(j->error)))
        return;
    j->mods = calloc(JOB_LIST_MAX, sizeof(DbMod));
    j->ok = j->mods && gbParseList(r.data, r.size, j->mods, JOB_LIST_MAX, &j->got, &j->total);
    if (!j->ok)
        snprintf(j->error, sizeof(j->error), "GameBanana's answer couldn't be read.");
    netResponseFree(&r);
    // The game's categories, for the filter (once: a failure only leaves the filter without them).
    if (j->ok && j->want_cats && !g_worker.cancel) {
        char error[100];
        gbCategoriesUrl(url, sizeof(url), id);
        if (fetchInto(c, url, &r, error, sizeof(error))) {
            j->got_cats = gbParseCategories(r.data, r.size, j->cats, DB_CATEGORIES_MAX, &j->cat_count);
            netResponseFree(&r);
        }
    }
}

static void runGbPage(Job *j, NetClient *c)
{
    char url[DB_URL_MAX];
    gbProfileUrl(url, sizeof(url), j->mod_id);
    NetResponse r;
    if (!fetchInto(c, url, &r, j->error, sizeof(j->error)))
        return;
    j->ok = gbParseProfile(r.data, r.size, j->version, j->profile);
    netResponseFree(&r);
    if (!j->ok) {
        snprintf(j->error, sizeof(j->error), "GameBanana's page for this mod couldn't be read.");
        return;
    }
    if (!j->check_files)
        return;
    ConvGame cg;
    convGameOfJob(j, &cg);
    CompatCache *cache = workerCache(j->folder);
    DbProfile *p = j->profile;
    for (int i = 0; i < p->file_count && !g_worker.cancel; i++) {
        char why[200];
        CompatFile f;
        compatFileOf(&p->files[i], &f);
        Compat v = COMPAT_UNCHECKED;
        if (i < PAGE_CHECKS)
            v = checkerGbFile(c, cache, &cg, &f, why, sizeof(why));
        else
            snprintf(why, sizeof(why), "Not looked into (it has many files): KaiMods checks it once downloaded.");
        setVerdict(&p->files[i], v, why);
    }
}

// ---- Nexus Mods

// Names to look for a game by on Nexus: its own, without ™ and accents, the
// part after a colon, then shorter and shorter ("ELDEN RING Tarnished
// Edition", "ELDEN RING Tarnished", "ELDEN RING").
static int nexusNames(const char *name, char out[][128], int max)
{
    char clean[128];
    size_t at = 0;
    for (const unsigned char *p = (const unsigned char *)name; *p && at + 1 < sizeof(clean); p++) {
        if (p[0] == 0xE2 && p[1] == 0x84 && p[2] == 0xA2) {  // ™
            p += 2;
            continue;
        }
        if (p[0] == 0xC2 && (p[1] == 0xAE || p[1] == 0xA9)) {  // ® ©
            p += 1;
            continue;
        }
        if (p[0] == 0xC3 && p[1] >= 0x80 && p[1] <= 0xBF) {  // é -> e (Latin-1 letters)
            static const char fold[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
            clean[at++] = fold[p[1] - 0x80];
            p += 1;
            continue;
        }
        if (*p < 0x80)
            clean[at++] = (char)*p;
    }
    clean[at] = '\0';
    strTrim(clean);
    int n = 0;
#define ADD(s)                                                                                                       \
    do {                                                                                                             \
        char t_[128];                                                                                                \
        strCopy(t_, sizeof(t_), s);                                                                                  \
        strTrim(t_);                                                                                                 \
        bool dup_ = !t_[0];                                                                                          \
        for (int k_ = 0; k_ < n && !dup_; k_++)                                                                      \
            dup_ = !strcasecmp(out[k_], t_);                                                                         \
        if (!dup_ && n < max)                                                                                        \
            strCopy(out[n++], 128, t_);                                                                              \
    } while (0)
    ADD(clean);
    const char *colon = strchr(clean, ':');
    if (colon) {
        ADD(colon + 1);
        char before[128];
        strCopy(before, sizeof(before), clean);
        before[colon - clean] = '\0';
        ADD(before);
    }
    char shorter[128];
    strCopy(shorter, sizeof(shorter), clean);
    for (;;) {
        char *space = strrchr(shorter, ' ');
        if (!space || space == shorter)
            break;
        *space = '\0';
        strTrim(shorter);
        if (!strchr(shorter, ' ') && strlen(shorter) < 4)
            break;  // One short word finds too much.
        ADD(shorter);
    }
#undef ADD
    return n;
}

// Finds the game on Nexus. found gets the best match (id 0 if none).
static bool nexusFindGame(NetClient *c, const char *name, NxGame *found, char *error, size_t error_size)
{
    memset(found, 0, sizeof(*found));
    char names[8][128];
    int n = nexusNames(name, names, 8);
    char headers[300];
    nxHeaders(headers, sizeof(headers), NULL);
    for (int i = 0; i < n && !found->id && !g_worker.cancel; i++) {
        char body[800];
        if (!nxGamesBody(body, sizeof(body), names[i]))
            continue;
        NetResponse r;
        if (!fetchFrom(c, "Nexus Mods", NX_GRAPHQL, body, headers, &r, error, error_size))
            return false;
        NxGame games[20];
        int count = 0;
        nxParseGames(r.data, r.size, games, 20, &count);
        netResponseFree(&r);
        // Only a game that is this one (a shorter name like "The Legend of
        // Zelda" finds other games too): the one named exactly that, or else
        // the one with the most mods.
        int best = -1;
        for (int k = 0; k < count; k++) {
            if (!gameNameMatches(games[k].name, name))
                continue;
            if (!strcasecmp(games[k].name, names[i])) {
                best = k;
                break;
            }
            if (best < 0 || games[k].mods > games[best].mods)
                best = k;
        }
        if (best >= 0)
            *found = games[best];
        if (found->id)
            logLine("store: Nexus game for \"%s\": %s (%s, %d mods)", name, found->name, found->domain, found->mods);
    }
    return true;
}

static void runNxList(Job *j, NetClient *c)
{
    NxGame game = j->nx_game;
    if (!game.id) {
        if (!nexusFindGame(c, j->game_name, &game, j->error, sizeof(j->error)))
            return;
        j->found_nx = game;
        if (!game.id) {
            snprintf(j->error, sizeof(j->error),
                     "Nexus Mods has no game called \"%s\". Press - to look for it by another name.", j->game_name);
            return;
        }
    }
    char body[4096], headers[300];
    nxHeaders(headers, sizeof(headers), NULL);
    if (!nxModsBody(body, sizeof(body), game.domain, j->query, j->sort, (j->page - 1) * 20, 20, false, j->cat_name)) {
        snprintf(j->error, sizeof(j->error), "The search is too long.");
        return;
    }
    NetResponse r;
    if (!fetchFrom(c, "Nexus Mods", NX_GRAPHQL, body, headers, &r, j->error, sizeof(j->error)))
        return;
    j->mods = calloc(JOB_LIST_MAX, sizeof(DbMod));
    j->ok = j->mods && nxParseMods(r.data, r.size, j->mods, JOB_LIST_MAX, &j->got, &j->total);
    if (!j->ok)
        snprintf(j->error, sizeof(j->error), "Nexus Mods' answer couldn't be read.");
    netResponseFree(&r);
    // The game's categories, for the filter (once).
    if (j->ok && j->want_cats && !g_worker.cancel && nxCategoriesBody(body, sizeof(body), game.domain)) {
        char error[100];
        if (fetchFrom(c, "Nexus Mods", NX_GRAPHQL, body, headers, &r, error, sizeof(error))) {
            j->got_cats = nxParseCategories(r.data, r.size, j->cats, DB_CATEGORIES_MAX, &j->cat_count);
            netResponseFree(&r);
        }
    }
}

static void runNxPage(Job *j, NetClient *c)
{
    char body[1024], headers[1000];
    nxHeaders(headers, sizeof(headers), NULL);
    nxModBody(body, sizeof(body), j->nx_game.id, j->mod_id);
    NetResponse r;
    if (!fetchFrom(c, "Nexus Mods", NX_GRAPHQL, body, headers, &r, j->error, sizeof(j->error)))
        return;
    j->ok = nxParseProfile(r.data, r.size, j->nx_game.domain, j->version, j->profile);
    netResponseFree(&r);
    if (!j->ok) {
        snprintf(j->error, sizeof(j->error), "Nexus Mods' page for this mod couldn't be read (it may be hidden).");
        return;
    }
    ConvGame cg;
    convGameOfJob(j, &cg);
    CompatCache *cache = workerCache(j->folder);
    // With an API key: each file's contents preview.
    NxPreview previews[48];
    int preview_count = 0;
    if (j->nx_key[0]) {
        char url[DB_URL_MAX];
        nxHeaders(headers, sizeof(headers), j->nx_key);
        nxFileListUrl(url, sizeof(url), j->nx_game.domain, j->mod_id);
        char error[100];
        if (fetchFrom(c, "Nexus Mods", url, NULL, headers, &r, error, sizeof(error))) {
            preview_count = nxParseFileList(r.data, r.size, previews, 48);
            netResponseFree(&r);
        }
    }
    DbProfile *p = j->profile;
    for (int i = 0; i < p->file_count && !g_worker.cancel; i++) {
        char why[200];
        CompatFile f;
        compatFileOf(&p->files[i], &f);
        const char *preview = "";
        for (int k = 0; k < preview_count && i < PAGE_CHECKS; k++)
            if (previews[k].file_id == f.id)
                preview = previews[k].preview;
        Compat v = checkerNxFile(c, cache, &cg, preview, &f, p->text, why, sizeof(why));
        setVerdict(&p->files[i], v, why);
    }
}

static void runJob(Job *j, NetClient *c)
{
    if (j->kind == JOB_LIST) {
        if (j->src == SRC_NEXUS)
            runNxList(j, c);
        else
            runGbList(j, c);
        return;
    }
    j->profile = calloc(1, sizeof(DbProfile));
    if (!j->profile) {
        snprintf(j->error, sizeof(j->error), "Out of memory");
        return;
    }
    if (j->src == SRC_NEXUS)
        runNxPage(j, c);
    else
        runGbPage(j, c);
}

#ifndef KAIMODS_PREVIEW
static void *workerMain(void *arg)
{
    (void)arg;
    NetClient *c = netClientOpen();
    netClientSetCancel(c, &g_worker.cancel);
    pthread_mutex_lock(&g_worker.lock);
    for (;;) {
        while (!g_worker.has_pending && !g_worker.quit)
            pthread_cond_wait(&g_worker.cond, &g_worker.lock);
        if (g_worker.quit)
            break;
        Job job = g_worker.pending;
        g_worker.has_pending = false;
        g_worker.busy = true;
        g_worker.cancel = false;
        pthread_mutex_unlock(&g_worker.lock);
        runJob(&job, c);
        pthread_mutex_lock(&g_worker.lock);
        g_worker.busy = false;
        if (g_worker.has_result)
            jobFree(&g_worker.result);  // Nobody took it: a newer one is coming.
        g_worker.result = job;
        g_worker.has_result = true;
    }
    pthread_mutex_unlock(&g_worker.lock);
    netClientClose(c);
    return NULL;
}
#endif

static void jobStart(App *app, Job *j)
{
    j->gen = ++app->job_gen;
#ifdef KAIMODS_PREVIEW
    NetClient *c = netClientOpen();
    runJob(j, c);
    netClientClose(c);
    if (g_worker.has_result)
        jobFree(&g_worker.result);
    g_worker.result = *j;
    g_worker.has_result = true;
#else
    pthread_mutex_lock(&g_worker.lock);
    if (!g_worker.started) {
        // curl and TLS run on it: libounce's default 128 KB stack is too tight.
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 512 * 1024);
        g_worker.started = pthread_create(&g_worker.thread, &attr, workerMain, NULL) == 0;
        pthread_attr_destroy(&attr);
        if (!g_worker.started)
            logLine("store: the background thread couldn't start");
    }
    g_worker.pending = *j;
    g_worker.has_pending = true;
    if (g_worker.busy)
        g_worker.cancel = true;  // The newest request wins.
    pthread_cond_signal(&g_worker.cond);
    pthread_mutex_unlock(&g_worker.lock);
    if (!g_worker.started) {
        // No thread: done here, as before.
        pthread_mutex_lock(&g_worker.lock);
        g_worker.has_pending = false;
        pthread_mutex_unlock(&g_worker.lock);
        NetClient *c = netClientOpen();
        runJob(j, c);
        netClientClose(c);
        pthread_mutex_lock(&g_worker.lock);
        if (g_worker.has_result)
            jobFree(&g_worker.result);
        g_worker.result = *j;
        g_worker.has_result = true;
        pthread_mutex_unlock(&g_worker.lock);
    }
#endif
}

static void workerStop(void)
{
#ifndef KAIMODS_PREVIEW
    pthread_mutex_lock(&g_worker.lock);
    bool started = g_worker.started;
    g_worker.quit = true;
    g_worker.cancel = true;
    pthread_cond_signal(&g_worker.cond);
    pthread_mutex_unlock(&g_worker.lock);
    if (started)
        pthread_join(g_worker.thread, NULL);
    g_worker.started = false;
#endif
    if (g_worker.has_result)
        jobFree(&g_worker.result);
    g_worker.has_result = g_worker.has_pending = false;
}

// Stops the request running, if any (nobody waits for it any more).
static void jobCancelRunning(void)
{
    pthread_mutex_lock(&g_worker.lock);
    if (g_worker.busy)
        g_worker.cancel = true;
    pthread_mutex_unlock(&g_worker.lock);
}

// Any request in flight is forgotten (the list changes).
static void forgetRequests(App *app)
{
    app->job_gen++;
    for (int s = 0; s < SITE_COUNT; s++)
        app->feed[s].loading = false;
    app->page_loading = app->page_text_loading = false;
}

static void jobForGame(App *app, Job *j, JobKind kind)
{
    memset(j, 0, sizeof(*j));
    j->kind = kind;
    j->src = app->src;
    Game *g = app->sgame;
    strCopy(j->folder, sizeof(j->folder), g->folder);
    strCopy(j->version, sizeof(j->version), g->version);
    strCopy(j->build_id, sizeof(j->build_id), g->build_id);
    strCopy(j->game_name, sizeof(j->game_name), g->name);
    j->program_id = g->program_id;
    j->gb_game_id = app->gb_game_id;
    j->nx_game = app->nx_game;
    if (app->nx_key_state >= 0)
        strCopy(j->nx_key, sizeof(j->nx_key), app->nx_key);
    if (!dumpInfoListFor(g->program_id, g->version, j->files_list, sizeof(j->files_list)))
        j->files_list[0] = '\0';
}

// Asks for the next page of the site's list (in the background).
static void requestMore(App *app)
{
    Feed *f = feedOf(app);
    if (!app->sgame || !f || f->end || f->loading)
        return;
    Job j;
    jobForGame(app, &j, JOB_LIST);
    strCopy(j.query, sizeof(j.query), f->query);
    j.sort = f->sort;
    j.page = f->page + 1;
    if (f->cat > 0 && f->cat <= f->cat_count) {
        j.cat_id = f->cats[f->cat - 1].id;
        strCopy(j.cat_name, sizeof(j.cat_name), f->cats[f->cat - 1].name);
    }
    f->cat_listed = f->cat;
    j.want_cats = !f->cats_known && j.page == 1;
    f->loading = true;
    f->error[0] = '\0';
    jobStart(app, &j);
}

static void wrapProfileText(App *app)
{
    if (!app->text_lines)
        app->text_lines = malloc(sizeof(char[256]) * TEXT_LINES_MAX);
    app->text_count = 0;
    app->text_scroll = 0;
    if (app->text_lines && app->profile)
        app->text_count = uiWrap(FONT_REGULAR, 16, app->profile->text[0] ? app->profile->text
                                                                         : app->profile->mod.summary,
                                 520, app->text_lines, TEXT_LINES_MAX);
}

static void applyList(App *app, Job *r)
{
    Feed *f = &app->feed[siteOf(r->src)];
    f->loading = false;
    if (r->src == SRC_GAMEBANANA && r->found_game_id && r->found_game_id != app->gb_game_id) {
        app->gb_game_id = r->found_game_id;
        rememberGameBananaId(app->sgame, app->gb_game_id, r->found_game_name, false);
    }
    if (r->src == SRC_NEXUS && r->found_nx.id) {
        app->nx_game = r->found_nx;
        rememberNexusGame(app->sgame, &app->nx_game, false);
        checkerTellGame(app);
    }
    if (r->got_cats) {
        memcpy(f->cats, r->cats, sizeof(f->cats));
        f->cat_count = r->cat_count;
        f->cats_known = true;
    }
    if (r->ok) {
        if (!f->results)
            f->results = calloc(RESULTS_MAX, sizeof(DbMod));
        int room = f->results ? RESULTS_MAX - f->count : 0;
        int got = r->got < room ? r->got : room;
        int ids[JOB_LIST_MAX], n = 0;
        for (int i = 0; i < got; i++) {
            // A mod already in the list (its site's order changed meanwhile) isn't shown twice.
            bool dup = false;
            for (int k = 0; k < f->count && !dup; k++)
                dup = f->results[k].id == r->mods[i].id;
            if (dup)
                continue;
            f->results[f->count++] = r->mods[i];
            ids[n++] = r->mods[i].id;
        }
        f->total = r->total;
        f->page++;
        f->end = r->got == 0 || f->count >= r->total || f->count >= RESULTS_MAX;
        checkerAsk(siteOf(r->src), ids, n);
    } else {
        f->end = true;
        snprintf(f->error, sizeof(f->error), "%s", r->error);
    }
    f->loaded = true;
    if (app->src == r->src)
        buildRows(app);
}

static void applyPage(App *app, Job *r)
{
    DbProfile *p = app->profile;
    if (app->view != VIEW_MODPAGE || !p || p->mod.id != r->mod_id)
        return;
    if (r->check_files) {
        if (r->ok) {
            DbMod row = p->mod;
            *p = *r->profile;
            p->mod.downloads = row.downloads ? row.downloads : p->mod.downloads;
            if (!p->mod.thumb_url[0])
                strCopy(p->mod.thumb_url, sizeof(p->mod.thumb_url), row.thumb_url);
            // Files that can't load on Switch (Wii U, PC, nothing kaiHEN loads) aren't
            // listed, unless the filter shows everything.
            app->files_hidden = 0;
            if (app->sf_show != SHOW_ALL) {
                int kept = 0;
                for (int i = 0; i < p->file_count; i++) {
                    if (compatArea((Compat)p->files[i].verdict) == AREA_NO)
                        app->files_hidden++;
                    else
                        p->files[kept++] = p->files[i];
                }
                p->file_count = kept;
            }
            // The first file that works, else the best fit.
            app->file_sel = -1;
            for (int i = 0; i < p->file_count && app->file_sel < 0; i++)
                if (p->files[i].verdict == COMPAT_WORKS)
                    app->file_sel = i;
            if (app->file_sel < 0) {
                int best = dbBestFile(p);
                app->file_sel = best >= 0 ? best : 0;
            }
        } else {
            snprintf(app->profile_error, sizeof(app->profile_error), "%s", r->error);
        }
        app->page_loading = false;
    } else if (r->ok) {
        // A catalog mod: GameBanana's description and pictures; the files stay the catalog's.
        if (r->profile->text[0])
            strCopy(p->text, sizeof(p->text), r->profile->text);
        if (r->profile->image_count) {
            memcpy(p->images, r->profile->images, sizeof(p->images));
            memcpy(p->images_big, r->profile->images_big, sizeof(p->images_big));
            p->image_count = r->profile->image_count;
        }
        strCopy(p->page_url, sizeof(p->page_url), r->profile->page_url);
        p->mod.likes = r->profile->mod.likes;
    }
    app->page_text_loading = false;
    int keep = app->text_scroll;
    wrapProfileText(app);
    app->text_scroll = keep < app->text_count ? keep : 0;
}

// Takes a finished request's answer, if there is one. True if the screen changed.
static bool jobPoll(App *app)
{
    pthread_mutex_lock(&g_worker.lock);
    bool have = g_worker.has_result;
    Job r;
    if (have) {
        r = g_worker.result;
        g_worker.has_result = false;
    }
    pthread_mutex_unlock(&g_worker.lock);
    if (!have)
        return false;
    bool used = r.gen == app->job_gen;
    if (used) {
        if (r.kind == JOB_LIST)
            applyList(app, &r);
        else
            applyPage(app, &r);
    }
    jobFree(&r);
    return used;
}

// Switches the list to another source (and starts its list if it has none).
static void setSource(App *app, Source src)
{
    app->src = src;
    app->store_sel = app->store_top = 0;
    app->auto_pages = 0;
    Feed *f = feedOf(app);
    if (f && !f->loaded && !f->loading)
        requestMore(app);
    buildRows(app);
    app->dirty = true;
}

static void openStore(App *app, Game *g, View back)
{
    if (!g)
        return;
    if (g != app->sgame) {
        app->sgame = g;
        gamesBuildId(g);
        dbCatalogFree(&app->catalog);
        app->has_catalog = dbCatalogLoad(g_catalog_dir, g->folder, g->version, &app->catalog);
        app->gb_game_id = knownGameBananaId(g);
        knownNexusGame(g, &app->nx_game);
        app->cat_sort = 0;
        app->cat_query[0] = '\0';
        forgetRequests(app);
        for (int s = 0; s < SITE_COUNT; s++) {
            Feed *f = &app->feed[s];
            feedClear(f);
            f->sort = 0;
            f->query[0] = '\0';
            f->cat_count = f->cat = f->cat_listed = 0;  // Another game: its own categories.
            f->cats_known = false;
        }
        catalogCategories(app);
        buildOrder(app);
        checkerTellGame(app);
        app->src = app->has_catalog && app->catalog.count ? SRC_VERIFIED : SRC_GAMEBANANA;
        app->store_sel = app->store_top = 0;
        app->auto_pages = 0;
        logLine("store: %s: %s (%d catalog mods)", g->folder, SOURCE_NAMES[app->src], app->catalog.count);
    }
    checkerRetry();  // Mods that couldn't be checked before (offline) are tried again.
    loadStoreMods(app);
    app->store_back = back;
    app->view = VIEW_STORE;
    app->dirty = true;
    Feed *f = feedOf(app);
    if (f && !f->loaded && !f->loading)
        requestMore(app);
    buildRows(app);
}

static void startPageJob(App *app, int mod_id, bool check_files)
{
    Job j;
    jobForGame(app, &j, JOB_PAGE);
    j.src = app->page_src;
    j.mod_id = mod_id;
    j.check_files = check_files;
    for (int s = 0; s < SITE_COUNT; s++)
        app->feed[s].loading = false;  // A list request in flight is given up for this.
    jobStart(app, &j);
}

static bool pageReset(App *app)
{
    if (!app->profile)
        app->profile = calloc(1, sizeof(DbProfile));
    if (!app->profile)
        return false;
    memset(app->profile, 0, sizeof(DbProfile));
    app->profile_error[0] = '\0';
    app->files_hidden = 0;
    app->file_sel = app->file_top = 0;
    return true;
}

// A catalog mod's page: shown at once from the catalog (its checked files can
// be installed right away); GameBanana's description and pictures come in the
// background.
static void openCatalogMod(App *app, const CatMod *cm)
{
    if (!pageReset(app))
        return;
    DbProfile *p = app->profile;
    app->page_src = SRC_VERIFIED;
    app->page_cat = cm;
    p->mod = cm->mod;
    strCopy(p->text, sizeof(p->text), cm->mod.summary);
    if (cm->image[0]) {
        strCopy(p->images[0], DB_URL_MAX, cm->image);
        strCopy(p->images_big[0], DB_URL_MAX, cm->image);
        p->image_count = 1;
    }
    dbCatalogFiles(cm, versionOf(app->sgame), p);
    for (int i = 0; i < p->file_count; i++)
        p->files[i].verdict = COMPAT_WORKS;
    wrapProfileText(app);
    app->view = VIEW_MODPAGE;
    app->page_loading = false;
    app->page_text_loading = true;
    app->dirty = true;
    startPageJob(app, cm->mod.id, false);
}

// A live mod's page (GameBanana or Nexus): shown at once from the list; its
// files are checked in the background. Every file is offered: those kaiHEN
// can't use say why, and can still be tried.
static void openLiveMod(App *app, const DbMod *mod)
{
    if (!pageReset(app))
        return;
    DbProfile *p = app->profile;
    app->page_src = app->src;
    app->page_cat = NULL;
    p->mod = *mod;
    strCopy(p->text, sizeof(p->text), mod->summary);
    if (mod->thumb_url[0]) {
        strCopy(p->images[0], DB_URL_MAX, mod->thumb_url);
        strCopy(p->images_big[0], DB_URL_MAX, mod->thumb_url);
        p->image_count = 1;
    }
    if (app->src == SRC_NEXUS)
        nxModPageUrl(p->page_url, sizeof(p->page_url), app->nx_game.domain, mod->id);
    wrapProfileText(app);
    app->view = VIEW_MODPAGE;
    app->page_loading = true;
    app->page_text_loading = true;
    app->dirty = true;
    startPageJob(app, mod->id, true);
}

// ---------------------------------------------------------------- installing

static bool downloadProgress(long long done, long long total, void *user)
{
    return taskProgress(user, NULL, done, total);
}

static bool unpackProgress(const char *entry, long long done, void *user)
{
    return taskProgress(user, entry, done, 0);
}

// True if the mod's folders name this game's title ID (a mod made for it).
static bool planNamesGame(const ConvPlan *plan, const Game *g)
{
    for (int i = -1; i < plan->option_count; i++) {
        const char *hint = i < 0 ? plan->title_hint : plan->options[i].title_hint;
        uint64_t id = 0;
        if (hint[0] && parseHex64(hint, &id) &&
            ((id & ~0xFFFULL) == (g->program_id & ~0xFFFULL) || (id & ~0xFFFULL) == (g->id & ~0xFFFULL)))
            return true;
    }
    return false;
}

// installTree's slow steps, each run aside (taskAside) while the screen moves.
typedef struct {
    Game *g;
    ConvGame *cg;
    const char *root;
    ConvPlan *plan;
    char list[KM_PATH_MAX];  // The game's file list (stepFit).
    ConvFit fit;
    const ConvInfo *info;    // stepBuild:
    char *slug, *notes, *msg;
    size_t slug_size, notes_size, msg_size;
    bool ok;
} InstallStep;

// The game's build ID (code patches need it), then what's in the mod.
static void stepAnalyze(void *p)
{
    InstallStep *s = p;
    gamesBuildId(s->g);
    strCopy(s->cg->build_id, sizeof(s->cg->build_id), s->g->build_id);
    s->ok = convAnalyze(s->root, s->cg, s->plan);
}

// The mod's files against the game's own (a big list for some games).
static void stepFit(void *p)
{
    InstallStep *s = p;
    static GameFiles gf;
    s->ok = gameFilesLoad(s->list, s->g->version, &gf);
    if (s->ok) {
        convCheckFiles(s->plan, s->cg, &gf, &s->fit);
        gameFilesFree(&gf);
    }
}

// The library mod written (its files copied).
static void stepBuild(void *p)
{
    InstallStep *s = p;
    s->ok = convBuild(s->root, s->plan, s->cg, s->info, s->slug, s->slug_size, s->notes, s->notes_size, s->msg,
                      s->msg_size);
}

// Analyzes root (an unpacked archive or a folder), lets the user choose its
// parts, builds the library mod and offers to turn it on. Returns the new
// mod's folder name in slug (when it worked).
static bool installTree(App *app, Game *g, const char *root, const ConvInfo *base_info, const char *parts,
                        bool from_files, char *slug, size_t slug_size)
{
    ConvGame cg;
    memset(&cg, 0, sizeof(cg));
    strCopy(cg.folder, sizeof(cg.folder), g->folder);
    strCopy(cg.version, sizeof(cg.version), g->version);
    taskSay(app, "Checking what's inside...");
    static ConvPlan plan;
    InstallStep step = {.g = g, .cg = &cg, .root = root, .plan = &plan};
    taskAside(app, stepAnalyze, &step);
    if (!step.ok) {
        taskEnd(app);
        message(app, "Couldn't read the mod", "There wasn't enough memory to read its files.", ICON_WARN, C_DANGER);
        return false;
    }
    if (parts && parts[0])
        convPickParts(&plan, parts);
    char why[200], skipped[700];
    convSkippedText(&plan, skipped, sizeof(skipped));
    bool choose = false;  // The parts list is shown even for one part.
    if (!convUsable(&plan, why, sizeof(why))) {
        char text[1200];
        if (!plan.option_count) {
            convPlanFree(&plan);
            taskEnd(app);
            compatSentence(COMPAT_NO, why, text, sizeof(text));
            if (skipped[0])
                snprintf(text + strlen(text), sizeof(text) - strlen(text), "\n\n%s", skipped);
            message(app, "This mod won't work", text, ICON_WARN, C_WARN);
            return false;
        }
        // Parts made for another version: the player may still choose them.
        snprintf(text, sizeof(text),
                 "It's made for another version of the game. You can still pick a part, but it may do nothing or "
                 "crash the game. Turning it off undoes it.");
        if (!confirm(app, "Made for another version", text, "Choose parts", "Cancel", ICON_WARN, C_WARN)) {
            convPlanFree(&plan);
            taskEnd(app);
            return false;
        }
        choose = true;
    }
    if (from_files && isSwitch2Game(g) && !planNamesGame(&plan, g)) {
        char text[800];
        snprintf(text, sizeof(text),
                 "It doesn't name %s in its folders, so it may be a PC mod. PC mods don't work on Switch 2.\n\n"
                 "Install it anyway? Turning it off undoes it.",
                 g->name);
        if (!confirm(app, "Made for this game?", text, "Install anyway", "Cancel", ICON_WARN, C_WARN)) {
            convPlanFree(&plan);
            taskEnd(app);
            return false;
        }
    }
    if (plan.option_count > 1 || choose) {
        modalReset(app, MODAL_OPTIONS, base_info->name,
                   "Pick the parts you want. Parts that change the same file can't both be picked.");
        app->modal.plan = &plan;
        app->modal.yes = "Install";
        app->modal.no = "Cancel";
        if (modalRun(app) != 1) {
            convPlanFree(&plan);
            taskEnd(app);
            return false;
        }
    }
    bool any = false;
    for (int i = 0; i < plan.option_count; i++)
        any |= plan.options[i].selected;
    if (!any) {
        convPlanFree(&plan);
        taskEnd(app);
        message(app, "Nothing chosen", "No part was chosen, so nothing was installed.", ICON_INFO, C_INFO);
        return false;
    }
    // Checked against the game's own files, when a dump listed them for this version.
    if (dumpInfoListFor(g->program_id, g->version, step.list, sizeof(step.list))) {
        taskSay(app, "Checking it against your game's files...");
        taskAside(app, stepFit, &step);
        if (step.ok) {
            ConvFit fit = step.fit;
            logLine("install: %d files: %d replace the game's, %d new, %d elsewhere", fit.files, fit.replaces,
                    fit.adds, fit.unknown);
            if (fit.unknown) {
                char text[900];
                snprintf(text, sizeof(text),
                         "%d of its %d files don't match your game (%s), like %s. It's probably for another "
                         "version, so those files would do nothing.",
                         fit.unknown, fit.files, g->version, fit.example);
                if (!confirm(app, fit.unknown * 2 > fit.files ? "This doesn't fit your game" : "Some files don't fit",
                             text, "Install anyway", "Cancel", ICON_WARN, C_WARN)) {
                    convPlanFree(&plan);
                    taskEnd(app);
                    return false;
                }
            }
        }
    }
    taskSay(app, "Converting it for kaiHEN...");
    char notes[CONV_NOTES_MAX], msg[300];
    step.info = base_info;
    step.slug = slug;
    step.slug_size = slug_size;
    step.notes = notes;
    step.notes_size = sizeof(notes);
    step.msg = msg;
    step.msg_size = sizeof(msg);
    taskAside(app, stepBuild, &step);
    bool ok = step.ok;
    convPlanFree(&plan);
    taskEnd(app);
    if (!ok) {
        message(app, "Couldn't install it", msg, ICON_WARN, C_DANGER);
        return false;
    }
    char text[1500];
    snprintf(text, sizeof(text), "%s is ready for %s.%s%s\n\nTurn it on now?", base_info->name, g->name,
             notes[0] ? "\n\n" : "", notes);
    Game *keep = app->game;
    app->game = g;
    loadMods(app);
    bool on = confirm(app, "Installed", text, "Turn on", "Later", ICON_CHECK, C_ON);
    if (on) {
        for (int i = 0; i < app->mods.count; i++)
            if (!strcmp(app->mods.items[i].slug, slug))
                turnOn(app, &app->mods.items[i]);
    }
    countMods(app, g);
    app->game = keep;
    loadMods(app);
    return true;
}

static void workDir(char *out, size_t size, const char *name)
{
    char rel[KM_PATH_MAX];
    snprintf(rel, sizeof(rel), "kaihen/mods/.work/%s", name);
    kmSdPath(out, size, rel);
}

// How to install a mod without downloading it here.
static void localHint(App *app, const char *page_url, char *out, size_t size)
{
    char ftp[96] = "";
    if (app->ftp_on && app->ftp_ip[0])
        snprintf(ftp, sizeof(ftp), " (or send it over FTP to ftp://%s:%d/sd)", app->ftp_ip, FTP_PORT);
    // The page without "https://www.", so it reads like something to type.
    if (!strncmp(page_url, "https://", 8))
        page_url += 8;
    if (!strncmp(page_url, "www.", 4))
        page_url += 4;
    snprintf(out, size,
             "Or download it yourself, with your phone: in Files, open Your phone and scan the code. Its page links "
             "to this mod: download the file there, then send it from the same page, and KaiMods asks to install "
             "it.\n\nOr with a PC: open %s, download the file, and copy it to the SD card over the USB cable%s. "
             "Then in Files open it and choose Install as mod.",
             page_url, ftp);
}

// How to get a Nexus personal API key and give it to KaiMods (steps 1 to 5).
#define NX_KEY_STEPS                                                                                                  \
    "On your phone or PC:\n1. Log in at nexusmods.com.\n2. Go to nexusmods.com/users/myaccount?tab=api\n"           \
    "3. Under Personal API Key, press Request an API Key, then copy the key.\n"                                       \
    "4. Paste the key into a new text file named nexus_apikey.txt.\n5. Copy that file to kaihen/mods on the SD card.\n"

// A Nexus file's download address, asked with the player's API key. False
// (with the reason on screen) when Nexus doesn't give one.
static bool nexusDownloadUrl(App *app, const DbFile *file, char *url, size_t url_size)
{
    char domain[96] = "";
    int mod = 0, fid = 0;
    if (sscanf(file->url, "nexus:%95[^:]:%d:%d", domain, &mod, &fid) != 3) {
        message(app, "Couldn't download it", "Nexus' page for this file couldn't be read.", ICON_WARN, C_DANGER);
        return false;
    }
    char page[DB_URL_MAX], hint[600], text[1400];
    nxModPageUrl(page, sizeof(page), domain, mod);
    localHint(app, page, hint, sizeof(hint));
    if (!app->nx_key[0])
        nexusKeyFile(app->nx_key, sizeof(app->nx_key));     // Put on the SD card since KaiMods started.
    if (!app->nx_key[0]) {
        message(app, "Add your Nexus Mods key",
                "Nexus lets only Premium members download in apps, using your key.\n\n" NX_KEY_STEPS
                "\nOn the Switch:\n6. Press A on this file again.\n\n"
                "No Premium? Download the file on nexusmods.com, copy it to the SD card over the USB cable or FTP, then "
                "in Files open it and choose Install as mod.",
                ICON_INFO, C_INFO);
        return false;
    }
    char api[DB_URL_MAX], headers[1000];
    nxDownloadLinkUrl(api, sizeof(api), domain, mod, fid);
    nxHeaders(headers, sizeof(headers), app->nx_key);
    taskBegin(app, "Nexus Mods", false);
    taskSay(app, "Asking Nexus for the download...");
    NetClient *c = netClientOpen();
    NetResponse r;
    memset(&r, 0, sizeof(r));
    bool ok = c && netFetchTextEx(c, api, NULL, headers, 1 << 20, &r);
    netClientClose(c);
    taskEnd(app);
    if (ok) {
        ok = nxParseDownloadLink(r.data, r.size, url, url_size);
        netResponseFree(&r);
        if (ok)
            return true;
    }
    if (r.status == 403) {
        snprintf(text, sizeof(text),
                 "Nexus only lets Premium members download in apps. You can still browse and check mods here.\n\n%s",
                 hint);
        message(app, "Nexus Premium needed", text, ICON_INFO, C_INFO);
    } else if (r.status == 401) {
        app->nx_key_state = -1;
        message(app, "Your API key wasn't accepted",
                "Nexus said no to your key. Get it again at nexusmods.com/users/myaccount?tab=api (Personal API "
                "Key), put it in kaihen/mods/nexus_apikey.txt, then press A on Settings, Nexus Mods account.",
                ICON_WARN, C_WARN);
    } else if (r.status == 429) {
        snprintf(text, sizeof(text),
                 "You've hit Nexus' daily limit. Try again tomorrow.\n\n%s",
                 hint);
        message(app, "Nexus' limit for today", text, ICON_WARN, C_WARN);
    } else {
        snprintf(text, sizeof(text), "%s\n\n%s", r.error[0] ? r.error : "Nexus didn't answer.", hint);
        message(app, "Couldn't get the download", text, ICON_WARN, C_DANGER);
    }
    return false;
}

static void installFile(App *app, const DbFile *file)
{
    Game *g = app->sgame;
    if (!g)
        return;
    // Anything can be tried, once KaiMods has said what it found.
    Compat v = (Compat)file->verdict;
    if (app->page_src != SRC_VERIFIED && listArea(v) == AREA_NO) {
        char text[700], said[300];
        compatSentence(v, file->why, said, sizeof(said));
        snprintf(text, sizeof(text),
                 "%s\n\nKaiMods can still download it and install any parts that work. Try it?", said);
        if (!confirm(app, v == COMPAT_OTHER ? "Made for another version" : "This probably won't work", text,
                     "Try anyway", "Cancel", ICON_WARN, C_WARN))
            return;
    }
    if (installedFrom(&app->store_mods, app->page_src, app->profile->mod.id)) {
        char text[400];
        snprintf(text, sizeof(text), "You already have %s for %s. Install it again?",
                 app->profile->mod.name, g->name);
        if (!confirm(app, "Already installed", text, "Install again", "Cancel", ICON_INFO, C_INFO))
            return;
    }
    char url[DB_URL_MAX * 2];
    if (app->page_src == SRC_NEXUS) {
        if (!nexusDownloadUrl(app, file, url, sizeof(url)))
            return;
    } else {
        strCopy(url, sizeof(url), file->url);
    }
    char name[200];
    snprintf(name, sizeof(name), "%s", app->profile->mod.name);
    taskBegin(app, name, true);
    // Its name as a file name the SD card takes.
    char safe[160];
    strCopy(safe, sizeof(safe), file->name);
    for (char *p = safe; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr(".-_ ", *p)))
            *p = '_';
    char dl_path[KM_PATH_MAX], rel[KM_PATH_MAX], error[200];
    snprintf(rel, sizeof(rel), "kaihen/mods/.downloads/%d-%s", file->id, safe);
    kmSdPath(dl_path, sizeof(dl_path), rel);
    char size_text[32];
    strBytes(size_text, sizeof(size_text), file->size);
    taskSay(app, "Downloading %s (%s)...", file->name, size_text);
    NetClient *c = netClientOpen();
    bool ok = c && netDownload(c, url, dl_path, DOWNLOAD_MAX, downloadProgress, app, error, sizeof(error));
    netClientClose(c);
    if (!ok) {
        taskEnd(app);
        if (!app->task.cancelled) {
            char text[400];
            snprintf(text, sizeof(text), "%s.\n\nCheck the internet connection and try again.",
                     c ? error : "The network couldn't be started");
            message(app, "Download failed", text, ICON_WARN, C_DANGER);
        }
        return;
    }
    char work[KM_PATH_MAX], work_name[64];
    snprintf(work_name, sizeof(work_name), "%d", file->id);
    workDir(work, sizeof(work), work_name);
    removeTree(work);
    taskSay(app, "Unpacking...");
    ArchiveStats stats;
    char msg[300];
    ok = archiveExtract(dl_path, work, unpackProgress, app, &stats, msg, sizeof(msg));
    if (!ok) {
        removeTree(work);
        remove(dl_path);
        taskEnd(app);
        if (!app->task.cancelled)
            message(app, "Couldn't unpack it", msg, ICON_WARN, C_DANGER);
        return;
    }
    char source[96], summary[600];
    snprintf(source, sizeof(source), "%s:%d:%d", app->page_src == SRC_NEXUS ? "nexus" : "gamebanana",
             app->profile->mod.id, file->id);
    strCopy(summary, sizeof(summary), app->page_cat ? app->page_cat->mod.summary : app->profile->mod.summary);
    ConvInfo info = {name,
                     app->profile->mod.author,
                     app->profile->mod.version,
                     summary,
                     source,
                     file->made_for,
                     file->skip[0] ? file->skip : NULL,
                     file->skip_why[0] ? file->skip_why : NULL};
    char slug[MOD_SLUG_MAX] = "";
    ok = installTree(app, g, work, &info, file->parts, false, slug, sizeof(slug));
    removeTree(work);
    remove(dl_path);
    taskEnd(app);
    if (ok) {
        // To the game's page, where the new mod is.
        openGame(app, g);
        selectMod(app, slug);
        loadStoreMods(app);
    }
}

static Game *pickGame(App *app, const char *title, Game *preselect)
{
    if (!app->games.count) {
        message(app, "No games", "KaiMods found no games on this console.", ICON_WARN, C_WARN);
        return NULL;
    }
    modalReset(app, MODAL_PICKER, title, "");
    for (int i = 0; i < app->games.count; i++)
        if (&app->games.items[i] == preselect)
            app->modal.sel = i;
    app->modal.yes = "Choose";
    app->modal.no = "Cancel";
    if (modalRun(app) != 1)
        return NULL;
    return &app->games.items[app->modal.sel];
}

// Installs an archive or a folder from Files (it's left where it is).
static void installItem(App *app, LocalItem *it)
{
    // Which game: a title ID in its paths, if it has one, preselects it.
    Game *guess = app->game;
    char work[KM_PATH_MAX];
    const char *root = it->path;
    taskBegin(app, it->name, true);
    if (!it->folder) {
        workDir(work, sizeof(work), "local");
        removeTree(work);
        taskSay(app, "Unpacking %s...", it->name);
        ArchiveStats stats;
        char msg[300];
        if (!archiveExtract(it->path, work, unpackProgress, app, &stats, msg, sizeof(msg))) {
            removeTree(work);
            taskEnd(app);
            if (!app->task.cancelled) {
                char text[500];
                snprintf(text, sizeof(text), "%s\n\nThe file may be damaged or only partly copied: copy it again.",
                         msg);
                message(app, "Couldn't unpack it", text, ICON_WARN, C_DANGER);
            }
            return;
        }
        root = work;
    }
    ConvGame probe;
    memset(&probe, 0, sizeof(probe));
    static ConvPlan plan;
    if (convAnalyze(root, &probe, &plan)) {
        if (plan.title_hint[0]) {
            uint64_t id = 0;
            if (parseHex64(plan.title_hint, &id)) {
                for (int i = 0; i < app->games.count; i++) {
                    Game *g = &app->games.items[i];
                    if ((g->id & ~0xFFFULL) == (id & ~0xFFFULL) || (g->program_id & ~0xFFFULL) == (id & ~0xFFFULL))
                        guess = g;
                }
            }
        }
        convPlanFree(&plan);
    }
    taskEnd(app);
    Game *g = pickGame(app, "Which game is this mod for?", guess);
    if (!g) {
        if (!it->folder)
            removeTree(work);
        return;
    }
    char name[200];
    strCopy(name, sizeof(name), it->name);
    if (!it->folder) {
        // "Cool_Mod_v1.2.zip" -> "Cool Mod v1.2"
        char *dot = strrchr(name, '.');
        if (dot && dot != name)
            *dot = '\0';
        if (strEndsWithCase(name, ".tar"))
            name[strlen(name) - 4] = '\0';
    }
    for (char *c = name; *c; c++)
        if (*c == '_')
            *c = ' ';
    char source[300];
    snprintf(source, sizeof(source), "files:%s", it->name);
    char made_for[16] = "";
    convFindVersion(it->name, made_for, sizeof(made_for));
    ConvInfo info = {name, "", "", "", source, made_for, NULL, NULL};
    taskBegin(app, name, true);
    char slug[MOD_SLUG_MAX];
    bool ok = installTree(app, g, root, &info, NULL, true, slug, sizeof(slug));
    taskEnd(app);
    if (!it->folder)
        removeTree(work);
    if (ok)
        countMods(app, g);
}

// ---------------------------------------------------------------- Files

static void moveSel(int *sel, int count, int delta);

enum { PLACE_SD, PLACE_USB, PLACE_PHONE, PLACE_COUNT };
#define FOLDER_ROWS 7
#define TEXT_ROWS 24
#define VIEW_LINES_MAX 4000

static void refreshUsb(App *app)
{
    app->usb_count = usbDrives(app->usb, USB_DRIVES_MAX);
    usbNote(app->usb_note, sizeof(app->usb_note));
    app->dirty = true;
}

// "Couldn't copy it: not enough space" -> "Not enough space."
static void sentence(const char *in, char *out, size_t size)
{
    snprintf(out, size, "%s", in);
    if (out[0])
        out[0] = (char)toupper((unsigned char)out[0]);
    size_t n = strlen(out);
    if (n && n + 1 < size && out[n - 1] != '.')
        strcat(out, ".");
}

static void loadFolder(App *app)
{
    filesListFree(&app->flist);
    if (!filesList(app->dir, &app->flist))
        logLine("files: can't list %s", app->dir);
    if (app->files_sel >= app->flist.count)
        app->files_sel = app->flist.count ? app->flist.count - 1 : 0;
    if (app->files_top > app->files_sel)
        app->files_top = app->files_sel;
    app->dirty = true;
}

static void openPlace(App *app, const char *name, const char *root, bool read_only)
{
    strCopy(app->place_name, sizeof(app->place_name), name);
    strCopy(app->place_root, sizeof(app->place_root), root);
    strCopy(app->dir, sizeof(app->dir), root);
    app->place_read_only = read_only;
    app->files_sel = app->files_top = 0;
    loadFolder(app);
    app->view = VIEW_FILES;
}

// a and b are the same folder ("/a/b/" and "/a/b" too).
static bool samePath(const char *a, const char *b)
{
    size_t na = strlen(a), nb = strlen(b);
    while (na > 1 && a[na - 1] == '/' && a[na - 2] != ':')
        na--;
    while (nb > 1 && b[nb - 1] == '/' && b[nb - 2] != ':')
        nb--;
    return na == nb && !strncmp(a, b, na);
}

static bool atPlaceTop(const App *app)
{
    return samePath(app->dir, app->place_root);
}

static bool onSdCard(const App *app)
{
    return samePath(app->place_root, kmSdRoot());
}

// L/R in a folder: the SD card and External Storage, each where it was left.
static void switchDrive(App *app)
{
    bool to_usb = onSdCard(app);
    if (to_usb && !app->usb_count) {
        refreshUsb(app);
        if (!app->usb_count) {
            toast(app, "No External Storage. Plug a drive into the dock.");
            return;
        }
    }
    strCopy(to_usb ? app->sd_dir : app->usb_dir, KM_PATH_MAX, app->dir);
    char back[KM_PATH_MAX];
    strCopy(back, sizeof(back), to_usb ? app->usb_dir : app->sd_dir);
    if (to_usb)
        openPlace(app, "External Storage", app->usb[0].root, !app->usb[0].writable);
    else
        openPlace(app, "SD card", kmSdRoot(), false);
    app->place_sel = to_usb ? PLACE_USB : PLACE_SD;
    if (back[0] && filesInside(back, app->place_root) && dirExists(back) && !samePath(back, app->place_root)) {
        strCopy(app->dir, sizeof(app->dir), back);
        loadFolder(app);
    }
}

// The selected entry and its full path (NULL if the folder is empty).
static const FileEntry *selectedEntry(App *app, char *path, size_t size)
{
    if (app->files_sel < 0 || app->files_sel >= app->flist.count)
        return NULL;
    const FileEntry *e = &app->flist.items[app->files_sel];
    return pathJoin(path, size, app->dir, e->name) ? e : NULL;
}

static void selectName(App *app, const char *name)
{
    for (int i = 0; i < app->flist.count; i++)
        if (!strcmp(app->flist.items[i].name, name)) {
            app->files_sel = i;
            if (app->files_sel < app->files_top || app->files_sel >= app->files_top + FOLDER_ROWS)
                app->files_top = app->files_sel > 2 ? app->files_sel - 2 : 0;
            return;
        }
}

// Up a folder; from a place's top, back to the places.
static void folderUp(App *app)
{
    char *slash = strrchr(app->dir, '/');
    if (atPlaceTop(app) || !slash) {
        app->view = VIEW_TABS;
        app->dirty = true;
        return;
    }
    char name[FILES_NAME_MAX];
    strCopy(name, sizeof(name), pathName(app->dir));
    slash[slash > app->dir && slash[-1] == ':' ? 1 : 0] = '\0';  // "sdmc:/a" -> "sdmc:/"
    if (samePath(app->dir, app->place_root) || !filesInside(app->dir, app->place_root))
        strCopy(app->dir, sizeof(app->dir), app->place_root);
    app->files_sel = app->files_top = 0;
    loadFolder(app);
    selectName(app, name);
}

// ---- pictures and text

// The whole picture, as large as fits the screen.
static void openPictureFile(App *app, int index)
{
    imageFree(&app->viewer);
    app->viewer_file = true;
    app->viewer_web = false;
    app->viewer_index = index;
    char path[KM_PATH_MAX];
    if (index >= 0 && index < app->flist.count && pathJoin(path, sizeof(path), app->dir, app->flist.items[index].name)) {
        size_t size = 0;
        uint8_t *data = (uint8_t *)fileRead(path, 48u << 20, &size);
        if (data) {
            imageDecodeFit(data, size, GFX_FB_WIDTH, GFX_FB_HEIGHT, &app->viewer);
            free(data);
        }
    }
    app->view = VIEW_VIEWER;
    app->dirty = true;
}

// The next picture in the folder (step +1 or -1), or -1.
static int nextPicture(const App *app, int from, int step)
{
    for (int i = from + step; i >= 0 && i < app->flist.count; i += step)
        if (app->flist.items[i].kind == FILE_PICTURE)
            return i;
    return -1;
}

static void openText(App *app, const char *path, const char *name)
{
    size_t size = 0;
    char *text = fileRead(path, 512 * 1024, &size);
    if (!app->view_lines)
        app->view_lines = malloc(sizeof(*app->view_lines) * VIEW_LINES_MAX);
    if (!text || !app->view_lines) {
        free(text);
        message(app, "Can't open it", "KaiMods couldn't read this file.", ICON_WARN, C_WARN);
        return;
    }
    // Lines as they are; long ones wrap at 110 characters.
    app->view_count = 0;
    const char *p = text;
    while (app->view_count < VIEW_LINES_MAX) {
        const char *end = strchr(p, '\n');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        do {
            size_t take = n > 110 ? 110 : n;
            char *line = app->view_lines[app->view_count++];
            size_t k = 0;
            for (size_t i = 0; i < take && k + 1 < sizeof(*app->view_lines); i++) {
                unsigned char c = (unsigned char)p[i];
                if (c == '\r')
                    continue;
                line[k++] = c == '\t' ? ' ' : c < 0x20 ? '?' : (char)c;
            }
            line[k] = '\0';
            p += take;
            n -= take;
        } while (n && app->view_count < VIEW_LINES_MAX);
        if (!end)
            break;
        p = end + 1;
    }
    free(text);
    strCopy(app->view_name, sizeof(app->view_name), name);
    app->view_scroll = 0;
    app->view = VIEW_TEXT;
    app->dirty = true;
}

static void updateText(App *app, uint64_t keys)
{
    int max = app->view_count > TEXT_ROWS ? app->view_count - TEXT_ROWS : 0;
    if (keys & K_UP)
        app->view_scroll--;
    if (keys & K_DOWN)
        app->view_scroll++;
    if (keys & K_RUP)  // The right stick: a few lines at a time (it repeats while held).
        app->view_scroll -= 3;
    if (keys & K_RDOWN)
        app->view_scroll += 3;
    if (keys & K_L)
        app->view_scroll -= TEXT_ROWS;
    if (keys & K_R)
        app->view_scroll += TEXT_ROWS;
    if (app->view_scroll > max)
        app->view_scroll = max;
    if (app->view_scroll < 0)
        app->view_scroll = 0;
    if (keys & K_B)
        app->view = VIEW_FILES;
}

// ---- file work

static bool filesTaskProgress(const FilesProgress *p, void *user)
{
    return taskProgress(user, p->name, p->done, p->total);
}

static void installFromFiles(App *app, const char *path, const FileEntry *e)
{
    LocalItem it;
    memset(&it, 0, sizeof(it));
    strCopy(it.name, sizeof(it.name), e->name);
    strCopy(it.path, sizeof(it.path), path);
    it.folder = e->kind == FILE_FOLDER;
    it.size = e->size > 0 ? e->size : 0;
    installItem(app, &it);
    loadFolder(app);
}

static void pasteHere(App *app)
{
    if (!app->clip[0])
        return;
    if (app->place_read_only) {
        message(app, "Can't put files here", "KaiMods only reads this drive (NTFS and ext4 drives are read only).",
                ICON_WARN, C_WARN);
        return;
    }
    char name[FILES_NAME_MAX];
    strCopy(name, sizeof(name), pathName(app->clip));
    bool move = app->clip_move;
    taskBegin(app, move ? "Moving" : "Copying", true);
    taskSay(app, "%s %s...", move ? "Moving" : "Copying", name);
    char out[KM_PATH_MAX] = "", error[300] = "";
    bool ok = move ? filesMove(app->clip, app->dir, out, sizeof(out), filesTaskProgress, app, error, sizeof(error))
                   : filesCopy(app->clip, app->dir, out, sizeof(out), filesTaskProgress, app, error, sizeof(error));
    bool cancelled = app->task.cancelled;
    taskEnd(app);
    loadFolder(app);
    if (ok) {
        app->clip[0] = '\0';
        selectName(app, pathName(out));
        toast(app, "%s %s", move ? "Moved" : "Copied", pathName(out));
    } else if (cancelled) {
        toast(app, "Stopped. Nothing was left half-copied.");
    } else {
        char text[340];
        sentence(error, text, sizeof(text));
        message(app, move ? "Couldn't move it" : "Couldn't copy it", text, ICON_WARN, C_DANGER);
    }
}

static void deleteEntry(App *app, const char *path, const FileEntry *e)
{
    char name[FILES_NAME_MAX], text[400];
    strCopy(name, sizeof(name), e->name);
    const char *why = filesProtected(path);
    if (why) {
        snprintf(text, sizeof(text), "KaiMods keeps %s: %s.", name, why);
        message(app, "Can't delete it", text, ICON_WARN, C_WARN);
        return;
    }
    if (e->kind == FILE_FOLDER) {
        int files = 0;
        filesTreeSize(path, &files);
        snprintf(text, sizeof(text), "%s and the %d file%s in it will be gone for good.", name, files,
                 files == 1 ? "" : "s");
    } else {
        snprintf(text, sizeof(text), "%s will be gone for good.", name);
    }
    if (!confirm(app, "Delete it?", text, "Delete", "Cancel", ICON_WARN, C_DANGER))
        return;
    taskBegin(app, "Deleting", false);
    taskSay(app, "Deleting %s...", name);
    char error[300] = "";
    bool ok = filesDelete(path, error, sizeof(error));
    taskEnd(app);
    if (ok && app->clip[0] && filesInside(app->clip, path))
        app->clip[0] = '\0';
    loadFolder(app);
    if (ok) {
        toast(app, "Deleted %s", name);
    } else {
        sentence(error, text, sizeof(text));
        message(app, "Couldn't delete it", text, ICON_WARN, C_DANGER);
    }
}

static void renameEntry(App *app, const char *path, const FileEntry *e)
{
    char name[FILES_NAME_MAX], out[FILES_NAME_MAX], error[300] = "", text[340];
    strCopy(name, sizeof(name), e->name);
    if (!app->plat.keyboard || !app->plat.keyboard("New name", name, out, sizeof(out)))
        return;
    strTrim(out);
    if (!out[0] || !strcmp(out, name))
        return;
    if (filesRename(path, out, error, sizeof(error))) {
        loadFolder(app);
        selectName(app, out);
        toast(app, "Renamed to %s", out);
    } else {
        sentence(error, text, sizeof(text));
        message(app, "Couldn't rename it", text, ICON_WARN, C_DANGER);
    }
}

static void newFolder(App *app)
{
    char out[FILES_NAME_MAX], error[300] = "", text[340];
    if (!app->plat.keyboard || !app->plat.keyboard("Folder name", "New folder", out, sizeof(out)))
        return;
    strTrim(out);
    if (!out[0])
        return;
    if (filesMakeFolder(app->dir, out, error, sizeof(error))) {
        loadFolder(app);
        selectName(app, out);
    } else {
        sentence(error, text, sizeof(text));
        message(app, "Couldn't make the folder", text, ICON_WARN, C_DANGER);
    }
}

static void pickUp(App *app, const char *path, bool move)
{
    strCopy(app->clip, sizeof(app->clip), path);
    app->clip_move = move;  // The bar above the buttons says what to do next.
    app->dirty = true;
}

// A list of choices with the one at sel picked out: the one chosen, or -1.
static int menuPick(App *app, const char *title, const char *const *items, int count, int sel)
{
    modalReset(app, MODAL_MENU, title, "");
    app->modal.item_count = count < MENU_MAX ? count : MENU_MAX;
    for (int i = 0; i < app->modal.item_count; i++)
        app->modal.items[i] = items[i];
    app->modal.sel = sel >= 0 && sel < app->modal.item_count ? sel : 0;
    app->modal.yes = "Choose";
    app->modal.no = "Cancel";
    return modalRun(app) == 1 ? app->modal.sel : -1;
}

static int menuRun(App *app, const char *title, const char *const *items, int count)
{
    return menuPick(app, title, items, count, 0);
}

// ---------------------------------------------------------------- the look: dark or light, and motion

// Where 1.0 kept the picture behind everything (gone in 1.1).
#define OLD_WALLPAPER_FILE "kaihen/mods/wallpaper"

static void applyLook(App *app)
{
    uiThemeSet(app->palette, app->light);
}

// settings.ini's names for the themes (colors=...).
static const char *const PALETTE_KEYS[UI_THEMES] = {"plain", "mario", "zelda", "pokemon"};

// Writes the look to settings.ini: colors=plain|mario|zelda|pokemon, theme=dark|light, motion=full|reduced.
static void saveLook(App *app)
{
    iniSet(app->settings, "colors", PALETTE_KEYS[app->palette]);
    iniSet(app->settings, "theme", app->light ? "light" : "dark");
    // Colours from earlier versions (a colour for each part, or the background's) are gone,
    // and so are 1.0's picture behind everything and its dimming.
    static const char *const old_keys[] = {
        "color_background", "color_boxes", "color_picked", "color_games",  "color_tabs",
        "color_text",       "color_small_text", "color_highlight", "color_on", "color_buttons",
        "color_warn",       "color_danger", "color_info", "bg_hue", "bg_sat", "bg_val",
        "wallpaper",        "wall_dim",
    };
    for (size_t i = 0; i < sizeof(old_keys) / sizeof(old_keys[0]); i++)
        if (iniGet(app->settings, old_keys[i])[0])
            iniSet(app->settings, old_keys[i], "");
    iniSet(app->settings, "motion", app->calm ? "reduced" : "full");
    saveSettings(app);
}

static void loadLook(App *app)
{
    app->light = !strcmp(iniGet(app->settings, "theme"), "light");
    app->calm = !strcmp(iniGet(app->settings, "motion"), "reduced");
    app->palette = 0;
    for (int i = 0; i < UI_THEMES; i++)
        if (!strcmp(iniGet(app->settings, "colors"), PALETTE_KEYS[i]))
            app->palette = i;
    applyLook(app);
    // 1.0's picture behind everything: its copy deleted, its settings cleared.
    if (iniGet(app->settings, "wallpaper")[0] || iniGet(app->settings, "wall_dim")[0]) {
        char path[KM_PATH_MAX];
        kmSdPath(path, sizeof(path), OLD_WALLPAPER_FILE);
        remove(path);
        saveLook(app);
    }
}

enum { ACT_OPEN, ACT_INSTALL, ACT_COPY, ACT_MOVE, ACT_RENAME, ACT_DELETE, ACT_NEW_FOLDER, ACT_PASTE, ACT_COUNT };

static void openEntry(App *app);

// X: what can be done with the selected entry, or in this folder.
static void fileActions(App *app)
{
    static const char *const names[ACT_COUNT] = {"Open",   "Install as mod", "Copy",       "Move",
                                                 "Rename", "Delete",         "New folder", ""};
    char path[KM_PATH_MAX];
    const FileEntry *e = selectedEntry(app, path, sizeof(path));
    int codes[ACT_COUNT], n = 0;
    if (e && (e->kind == FILE_FOLDER || e->kind == FILE_PICTURE || e->kind == FILE_TEXT))
        codes[n++] = ACT_OPEN;
    if (e && (e->kind == FILE_ARCHIVE || e->kind == FILE_FOLDER))
        codes[n++] = ACT_INSTALL;
    if (e)
        codes[n++] = ACT_COPY;
    if (e && !app->place_read_only) {
        codes[n++] = ACT_MOVE;
        codes[n++] = ACT_RENAME;
        codes[n++] = ACT_DELETE;
    }
    if (!app->place_read_only)
        codes[n++] = ACT_NEW_FOLDER;
    if (app->clip[0] && !app->place_read_only)
        codes[n++] = ACT_PASTE;
    if (!n)
        return;
    static char paste[300];
    snprintf(paste, sizeof(paste), "%s %s here", app->clip_move ? "Move" : "Copy", pathName(app->clip));
    const char *labels[ACT_COUNT];
    for (int i = 0; i < n; i++)
        labels[i] = codes[i] == ACT_PASTE ? paste : names[codes[i]];
    int pick = menuRun(app, e ? e->name : (atPlaceTop(app) ? app->place_name : pathName(app->dir)), labels, n);
    if (pick < 0)
        return;
    switch (codes[pick]) {
    case ACT_OPEN: openEntry(app); break;
    case ACT_INSTALL: installFromFiles(app, path, e); break;
    case ACT_COPY: pickUp(app, path, false); break;
    case ACT_MOVE: pickUp(app, path, true); break;
    case ACT_RENAME: renameEntry(app, path, e); break;
    case ACT_DELETE: deleteEntry(app, path, e); break;
    case ACT_NEW_FOLDER: newFolder(app); break;
    case ACT_PASTE: pasteHere(app); break;
    default: break;
    }
}

// A: into a folder, a picture or text on screen, an archive installed.
static void openEntry(App *app)
{
    char path[KM_PATH_MAX];
    const FileEntry *e = selectedEntry(app, path, sizeof(path));
    if (!e)
        return;
    switch (e->kind) {
    case FILE_FOLDER:
        strCopy(app->dir, sizeof(app->dir), path);
        app->files_sel = app->files_top = 0;
        loadFolder(app);
        break;
    case FILE_PICTURE: openPictureFile(app, app->files_sel); break;
    case FILE_TEXT: openText(app, path, e->name); break;
    case FILE_ARCHIVE: installFromFiles(app, path, e); break;
    case FILE_VIDEO: message(app, "A video", "KaiMods shows pictures. Play videos in KaiVideo.", ICON_PLAY, C_INFO); break;
    default: fileActions(app); break;
    }
}

static void updateFolder(App *app, uint64_t keys)
{
    int n = app->flist.count;
    if (keys & K_UP)
        moveSel(&app->files_sel, n, -1);
    if (keys & K_DOWN)
        moveSel(&app->files_sel, n, 1);
    if (keys & (K_L | K_R)) {
        switchDrive(app);
        return;
    }
    if (keys & K_RUP)  // The right stick: a page at a time.
        moveSel(&app->files_sel, n, -FOLDER_ROWS);
    if (keys & K_RDOWN)
        moveSel(&app->files_sel, n, FOLDER_ROWS);
    if (app->files_sel < app->files_top)
        app->files_top = app->files_sel;
    if (app->files_sel >= app->files_top + FOLDER_ROWS)
        app->files_top = app->files_sel - FOLDER_ROWS + 1;
    if (keys & (K_UP | K_DOWN | K_RSTICK))
        smoothShow(&app->files_px, app->files_top, app->files_sel);
    if (keys & K_A)
        openEntry(app);
    else if (keys & K_X)
        fileActions(app);
    else if ((keys & K_Y) && app->clip[0])
        pasteHere(app);
    else if ((keys & K_MINUS) && app->clip[0]) {
        app->clip[0] = '\0';
        toast(app, "Nothing picked up");
    } else if (keys & K_B)
        folderUp(app);
}

// ---- the PC connection: on while KaiMods is open

// Shows the SD card, kaiHEN's mods folder and External Storage (when a drive
// is plugged in) to a PC on the USB cable, like a phone. Nothing to turn on.
static void pcOn(App *app)
{
    PcStorage s[PC_STORAGES_MAX];
    memset(s, 0, sizeof(s));
    int n = 0;
    strCopy(s[n].name, sizeof(s[n].name), "SD card");
    strCopy(s[n].path, sizeof(s[n].path), kmSdRoot());
    n++;
    strCopy(s[n].name, sizeof(s[n].name), "kaiHEN mods");
    kmSdPath(s[n].path, sizeof(s[n].path), "kaihen/contents");
    mkdirs(s[n].path);
    n++;
    app->pc_drive[0] = '\0';
    if (app->usb_count) {
        strCopy(s[n].name, sizeof(s[n].name), "External Storage");
        strCopy(s[n].path, sizeof(s[n].path), app->usb[0].root);
        s[n].read_only = !app->usb[0].writable;
        strCopy(app->pc_drive, sizeof(app->pc_drive), app->usb[0].root);
        n++;
    }
    char error[160] = "";
    app->pc_on = pcStart(s, n, error, sizeof(error));
    if (!app->pc_on)
        logLine("pc: the PC connection didn't start: %s", error);
    pcStatus(&app->pc);
    app->pc_restart = false;
}

// A drive plugged in or out: the PC is shown the new set, once no file is on its way.
static void pcDrivesChanged(App *app)
{
    const char *now = app->usb_count ? app->usb[0].root : "";
    if (!strcmp(now, app->pc_drive) && app->pc_on) {
        app->pc_restart = false;
        return;
    }
    if (app->pc_on && app->pc.verb[0]) {
        app->pc_restart = true;
        return;
    }
    pcStop();
    pcOn(app);
}

// A file came in whole: a mod's archive is offered for install (once nothing
// else is going on), anything else just shown.
static void fileArrived(App *app, const char *path, const char *from)
{
    const char *name = pathName(path);
    if (filesKind(name, false) != FILE_ARCHIVE) {
        toast(app, "From %s: %s", from, name);
        return;
    }
    strCopy(app->arrived, sizeof(app->arrived), path);  // A later one wins: one question.
    strCopy(app->arrived_from, sizeof(app->arrived_from), from);
    app->dirty = true;
}

// A file the phone sent while a mod's code was shown (Y on its page): it's that
// mod, for that game, so it installs as a download from the page would, with
// nothing to ask first. The file stays in Downloads.
static void installSent(App *app, const char *path)
{
    Game *g = app->sgame;
    const DbProfile *p = app->profile;
    char name[200], work[KM_PATH_MAX], msg[300];
    strCopy(name, sizeof(name), p->mod.name);
    taskBegin(app, name, true);
    workDir(work, sizeof(work), "sent");
    removeTree(work);
    taskSay(app, "Unpacking %s...", pathName(path));
    ArchiveStats stats;
    if (!archiveExtract(path, work, unpackProgress, app, &stats, msg, sizeof(msg))) {
        removeTree(work);
        taskEnd(app);
        if (!app->task.cancelled) {
            char text[500];
            snprintf(text, sizeof(text), "%s\n\nThe file may be damaged or only partly sent: send it again.", msg);
            message(app, "Couldn't unpack it", text, ICON_WARN, C_DANGER);
        }
        return;
    }
    char source[96], summary[600], made_for[16] = "";
    snprintf(source, sizeof(source), "%s:%d:0", app->page_src == SRC_NEXUS ? "nexus" : "gamebanana", p->mod.id);
    strCopy(summary, sizeof(summary), app->page_cat ? app->page_cat->mod.summary : p->mod.summary);
    convFindVersion(pathName(path), made_for, sizeof(made_for));
    ConvInfo info = {name, p->mod.author, p->mod.version, summary, source, made_for, NULL, NULL};
    char slug[MOD_SLUG_MAX] = "";
    bool ok = installTree(app, g, work, &info, NULL, false, slug, sizeof(slug));
    removeTree(work);
    taskEnd(app);
    if (ok) {
        openGame(app, g);
        selectMod(app, slug);
        loadStoreMods(app);
    }
}

// The question for a mod file that came in: install it now, or later (from Files).
static void offerArrived(App *app)
{
    char path[KM_PATH_MAX], text[KM_PATH_MAX + 300];
    strCopy(path, sizeof(path), app->arrived);
    app->arrived[0] = '\0';
    bool sent = app->arrived_sent;
    app->arrived_sent = false;
    long long size = fileSize(path);
    if (size <= 0)
        return;  // Gone already (or empty).
    if (sent && app->view == VIEW_MODPAGE && app->profile && app->sgame) {
        installSent(app, path);
        return;
    }
    // Where it is, as Files shows it: on the SD card, the path from its top.
    const char *sd = kmSdRoot();
    size_t n = strlen(sd);
    if (n && sd[n - 1] == '/')
        n--;
    bool on_sd = !strncmp(path, sd, n) && path[n] == '/';
    snprintf(text, sizeof(text),
             "%s came from %s. Install it now? KaiMods unpacks it and asks which game it's for.\n\nIt stays %s%s "
             "either way.",
             pathName(path), app->arrived_from, on_sd ? "on the SD card in " : "in ", on_sd ? path + n : path);
    if (!confirm(app, "A mod arrived", text, "Install now", "Later", ICON_DOWNLOAD, C_ACCENT))
        return;
    LocalItem it;
    memset(&it, 0, sizeof(it));
    strCopy(it.name, sizeof(it.name), pathName(path));
    strCopy(it.path, sizeof(it.path), path);
    it.size = size;
    installItem(app, &it);
    if (app->view == VIEW_FILES)
        loadFolder(app);
}

// ---- the phone page (phone.c): its server, from the first visit on

static void phoneOn(App *app)
{
    if (app->phone_on)
        return;
    app->phone_failed = false;
#ifdef KAIMODS_PREVIEW
    app->phone_on = true;  // The previews only show it.
    strCopy(app->phone_key, sizeof(app->phone_key), "5f0c2a9be1d47a38c6e2");
    strCopy(app->phone_code, sizeof(app->phone_code), "418207");
#else
    size_t size = 0;
    char *page = (char *)fileRead(g_phone_page, 1 << 20, &size);
    // The same key every time (settings.ini): a phone that saved the page keeps working.
    phoneUseKey(iniGet(app->settings, "phone_key"));
    app->phone_on = page && phoneStart(PHONE_PORT, page, size);
    free(page);
    if (!app->phone_on) {
        app->phone_failed = true;
        logLine("phone: the page didn't start (port %d, %s)", PHONE_PORT, g_phone_page);
        return;
    }
    phoneKey(app->phone_key, sizeof(app->phone_key));
    phoneCode(app->phone_code, sizeof(app->phone_code));
    if (strcmp(iniGet(app->settings, "phone_key"), app->phone_key) != 0) {
        iniSet(app->settings, "phone_key", app->phone_key);
        saveSettings(app);
    }
    logLine("phone: the page is on (port %d)", PHONE_PORT);
#endif
    // Files from the phone go to Downloads; the Album's folders are read.
    PhonePlaces places;
    memset(&places, 0, sizeof(places));
    const char *sd = kmSdRoot();
    size_t n = strlen(sd);
    snprintf(places.downloads, sizeof(places.downloads), "%s%sDownloads", sd, n && sd[n - 1] == '/' ? "" : "/");
    char roots[PHONE_ALBUMS_MAX][KM_PATH_MAX], where[64];
    places.album_count = galleryRoots(roots, PHONE_ALBUMS_MAX, where, sizeof(where));
    for (int i = 0; i < places.album_count; i++)
        strCopy(places.albums[i], PHONE_PATH_MAX, roots[i]);
    phoneSetPlaces(&places);
    app->phone_link[0] = '\0';
    phoneSetLink("", "");
}

// The phone page's QR code (app->qr, of its keyed address): made again when
// the console's address or the key changes. qr_size 0: no network yet.
static void phoneQr(App *app)
{
    if (strcmp(app->phone_ip, app->ftp_ip) != 0 || strcmp(app->phone_qr_key, app->phone_key) != 0) {
        strCopy(app->phone_ip, sizeof(app->phone_ip), app->ftp_ip);
        strCopy(app->phone_qr_key, sizeof(app->phone_qr_key), app->phone_key);
        snprintf(app->phone_url, sizeof(app->phone_url), "http://%s:%d/k/%s/", app->phone_ip, PHONE_PORT,
                 app->phone_key);
        app->qr_size = app->phone_ip[0] && app->phone_key[0] ? qrEncode(app->phone_url, app->qr) : 0;
    }
}

// Every frame: the mod page the phone page offers, a file the phone sent, how it's going.
static void phonePoll(App *app)
{
    if (!app->phone_on)
        return;
    // A mod's page open here (GameBanana or Nexus Mods): the phone can open it
    // and download the file there (on Nexus, a free account can), then send it.
    bool page = app->view == VIEW_MODPAGE || (app->view == VIEW_VIEWER && app->viewer_web);
    const char *link = page && app->profile && !strncmp(app->profile->page_url, "https://", 8)
                           ? app->profile->page_url
                           : "";
    if (strcmp(link, app->phone_link) != 0) {
        strCopy(app->phone_link, sizeof(app->phone_link), link);
        phoneSetLink(link, link[0] ? app->profile->mod.name : "");
    }
#ifndef KAIMODS_PREVIEW
    PhoneStatus s;
    phoneStatus(&s);
    bool arrived = s.stored != app->phone.stored && s.stored_path[0];
    if (memcmp(&s, &app->phone, sizeof(s)) != 0 && (app->view == VIEW_PHONE || app->view == VIEW_TABS))
        app->dirty = true;
    app->phone = s;
    if (arrived) {
        if (app->view == VIEW_FILES)
            loadFolder(app);
        fileArrived(app, s.stored_path, "your phone");
    }
#endif
}

// A file FTP finished writing.
static void ftpPoll(App *app)
{
    if (!app->ftp_on)
        return;
    char path[KM_PATH_MAX];
    unsigned n = ftpdStored(path, sizeof(path));
    if (n == app->ftp_stored)
        return;
    app->ftp_stored = n;
    if (app->view == VIEW_FILES)
        loadFolder(app);
    fileArrived(app, path, "FTP");
}

// What the PC is doing (every frame): files it changed show at once.
static void pcPoll(App *app)
{
    if (!app->pc_on)
        return;
    // Files the PC finished sending, from its transfer log: each one, however
    // fast or close together they came, and while KaiMods was asking something.
    XferEvent ev[8];
    int got;
    while ((got = xferLogSince(app->xfer_seen, ev, 8)) > 0) {
        for (int i = 0; i < got; i++) {
            app->xfer_seen = ev[i].seq;
            // A mod's archive is offered to install; the rest show in the overlay's list.
            if (ev[i].kind == XFER_RECEIVED && filesKind(pathName(ev[i].path), false) == FILE_ARCHIVE)
                fileArrived(app, ev[i].path, "your PC");
        }
        app->dirty = true;
    }
    PcStatus s;
    pcStatus(&s);
    if (!memcmp(&s, &app->pc, sizeof(s)))
        return;
    unsigned before = app->pc.changes;
    app->pc = s;
    app->dirty = true;
    if (s.changes != before) {
        if (app->view == VIEW_FILES)
            loadFolder(app);
        else if (app->view == VIEW_GAME && app->game)
            loadMods(app);
    }
    if (app->pc_restart && !s.verb[0])
        pcDrivesChanged(app);
}

// ---- FTP: on while KaiMods is open

static pthread_mutex_t s_ftp_lock = PTHREAD_MUTEX_INITIALIZER;
static FtpdMount s_ftp_mounts[FTPD_MOUNTS_MAX];
static size_t s_ftp_count;

// What FTP serves (called from the server's threads): a copy kept under a lock.
static size_t ftpMounts(FtpdMount *out, size_t max)
{
    pthread_mutex_lock(&s_ftp_lock);
    size_t n = s_ftp_count < max ? s_ftp_count : max;
    memcpy(out, s_ftp_mounts, n * sizeof(FtpdMount));
    pthread_mutex_unlock(&s_ftp_lock);
    return n;
}

// /sd (the SD card), /usb (External Storage, when a drive is plugged in) and /album (read only).
static void ftpSetMounts(App *app)
{
    FtpdMount m[FTPD_MOUNTS_MAX];
    memset(m, 0, sizeof(m));
    size_t n = 0;
    snprintf(m[n].name, sizeof(m[n].name), "sd");
    snprintf(m[n].local, sizeof(m[n].local), "%s", kmSdRoot());
    m[n].writable = true;
    n++;
    if (app->usb_count) {
        snprintf(m[n].name, sizeof(m[n].name), "usb");
        snprintf(m[n].local, sizeof(m[n].local), "%s", app->usb[0].root);
        m[n].writable = app->usb[0].writable;
        n++;
    }
#ifdef __SWITCH__
    // The Album's screenshots and videos, read only: /album (console memory), /album-sd (the SD card).
    char roots[2][KM_PATH_MAX], where[64];
    int albums = galleryRoots(roots, 2, where, sizeof(where));  // Opens them the first time.
    for (int i = 0; i < albums && n < FTPD_MOUNTS_MAX; i++) {
        snprintf(m[n].name, sizeof(m[n].name), "%s", strcmp(roots[i], "album:/") ? "album-sd" : "album");
        snprintf(m[n].local, sizeof(m[n].local), "%s", roots[i]);
        n++;
    }
#endif
    pthread_mutex_lock(&s_ftp_lock);
    memcpy(s_ftp_mounts, m, sizeof(m));
    s_ftp_count = n;
    pthread_mutex_unlock(&s_ftp_lock);
}

// The console's address now: true if it changed.
static bool ftpReadAddress(App *app)
{
    char ip[48];
    netAddress(ip, sizeof(ip));
    app->ftp_checked = nowSeconds(app);
    if (!strcmp(ip, app->ftp_ip))
        return false;
    strCopy(app->ftp_ip, sizeof(app->ftp_ip), ip);
    logLine("ftp: %s", ip[0] ? ip : "no network yet");
    return true;
}

static void ftpOn(App *app)
{
    ftpSetMounts(app);
#ifdef KAIMODS_PREVIEW
    (void)ftpMounts;
    app->ftp_on = true;  // The previews only show it.
#else
    app->ftp_on = ftpdStart(FTP_PORT, ftpMounts);
#endif
    if (!app->ftp_on)
        logLine("ftp: the server didn't start (port %d)", FTP_PORT);
    ftpReadAddress(app);
}

// ---- the places

static void updateFiles(App *app, uint64_t keys)
{
    if (keys & K_UP)
        moveSel(&app->place_sel, PLACE_COUNT, -1);
    if (keys & K_DOWN)
        moveSel(&app->place_sel, PLACE_COUNT, 1);
    if ((keys & K_MINUS) && app->clip[0]) {
        app->clip[0] = '\0';
        toast(app, "Nothing picked up");
    }
    if (!(keys & K_A))
        return;
    switch (app->place_sel) {
    case PLACE_SD: openPlace(app, "SD card", kmSdRoot(), false); break;
    case PLACE_USB:
        refreshUsb(app);
        if (app->usb_count)
            openPlace(app, "External Storage", app->usb[0].root, !app->usb[0].writable);
        else
            message(app, "No External Storage", app->usb_note, ICON_INFO, C_INFO);
        break;
    case PLACE_PHONE:
        phoneOn(app);
        app->view = VIEW_PHONE;
        break;
    default: break;
    }
}

static void updatePhone(App *app, uint64_t keys)
{
    if ((keys & K_Y) && app->phone_on) {
        // A new key: the address the code had stops working (on phones that saved it too).
        phoneStop();
        app->phone_on = false;
        iniSet(app->settings, "phone_key", "");
        phoneOn(app);
        if (app->phone_on)
            toast(app, "A new code: the old address doesn't work any more");
    }
    if (keys & K_B)
        app->view = VIEW_TABS;
}

// ---------------------------------------------------------------- create

App *appCreate(const Platform *platform)
{
    App *app = calloc(1, sizeof(App));
    if (!app)
        return NULL;
    app->plat = *platform;
    app->start_ns = platform->now_ns();
    app->settings = calloc(1, sizeof(Ini));
    char path[KM_PATH_MAX];
    kmSdPath(path, sizeof(path), "kaihen/mods/settings.ini");
    if (app->settings)
        iniLoad(app->settings, path);
    logLine("KaiMods " KAIMODS_VERSION " (built %s) starting", kmBuildStamp());
    modsRecoverTurnOns();           // A turn-on the console stopped partway through: undone.
    modsRetryRemovals(NULL, NULL);  // Deleted mods' files a game was still using then.
    modsReleaseOrphans(NULL);       // Records whose mod folder is gone: their files become "added by hand".
    // The look: dark or light, and motion.
    loadLook(app);
    gamesLoad(&app->games);
    for (int i = 0; i < app->games.count; i++) {
        countMods(app, &app->games.items[i]);
        readDumpState(&app->games.items[i]);
    }
    // The Nexus account: from settings, or a key file put on the SD card.
    if (app->settings) {
        strCopy(app->nx_key, sizeof(app->nx_key), iniGet(app->settings, "nexus_key"));
        strCopy(app->nx_user, sizeof(app->nx_user), iniGet(app->settings, "nexus_user"));
        app->nx_premium = !strcmp(iniGet(app->settings, "nexus_premium"), "1");
        app->nx_key_state = app->nx_key[0] && app->nx_user[0] ? 1 : 0;
    }
    if (!app->nx_key[0])
        nexusKeyFile(app->nx_key, sizeof(app->nx_key));
    loaderRead(&app->hen);
    loadFilters(app);
    buildShown(app);
    for (int i = 0; i < app->shown_count; i++)
        if (app->games.items[app->shown[i]].running)
            app->game_sel = i;
    buildShown(app);
    usbStart();
    refreshUsb(app);
    pcOn(app);   // A PC on the USB cable sees the SD card while KaiMods is open.
    ftpOn(app);  // And FTP, over the network.
    phoneOn(app);  // And the phone page, at once: a phone that saved it finds the Switch.
    imageWebStart();
    if (strcmp(iniGet(app->settings, "tour"), "done") != 0) {
        // The very first start: the tour, this once. Kept as seen at once, so it never
        // comes back by itself, even if KaiMods is closed halfway (Settings, Tour shows it).
        // What's new isn't for a first start: it's kept as seen too.
        tourOpen(app, TOUR_WELCOME);
        iniSet(app->settings, "tour", "done");
        iniSet(app->settings, "news", KAIMODS_VERSION);
        saveSettings(app);
        logLine("tour: shown (the first start)");
    } else if (strcmp(iniGet(app->settings, "news"), KAIMODS_VERSION) != 0) {
        // Updated from an older KaiMods: what's new, this once.
        tourOpen(app, TOUR_NEWS);
        logLine("tour: what's new in " KAIMODS_VERSION " shown (after %s)",
                iniGet(app->settings, "news")[0] ? iniGet(app->settings, "news") : "an older version");
        iniSet(app->settings, "news", KAIMODS_VERSION);
        saveSettings(app);
    }
    app->dirty = true;
    return app;
}

void appDestroy(App *app)
{
    if (!app)
        return;
    workerStop();
    modsLoadTake(app, true);
    checkerStop();
    imageWebStop();
    if (ftpdRunning())
        ftpdStop();
    phoneStop();
    pcStop();
    usbStop();
    filesListFree(&app->flist);
    free(app->view_lines);
    modListFree(&app->mods);
    modListFree(&app->store_mods);
    dbCatalogFree(&app->catalog);
    for (int i = 0; i < ICON_CACHE; i++)
        iconCacheDrop(i);  // Made from the games' icons, which go now.
    g_icon_next = 0;
    gamesFree(&app->games);
    imageFree(&app->viewer);
    free(app->order);
    for (int s = 0; s < SITE_COUNT; s++)
        free(app->feed[s].results);
    free(app->rows);
    free(app->profile);
    free(app->text_lines);
    free(app->shown);
    free(app->settings);
    free(app);
}

// ---------------------------------------------------------------- input

static void moveSel(int *sel, int count, int delta)
{
    if (!count)
        return;
    int s = *sel + delta;
    if (s < 0)
        s = 0;
    if (s >= count)
        s = count - 1;
    *sel = s;
}

// MODAL_OPTIONS', MODAL_PICKER's and MODAL_CHECKS' lists show up to this many rows, this far apart.
#define MODAL_ROWS 7
#define OPTION_PITCH 58
#define PICKER_PITCH 60
#define CHECK_PITCH 58

// Their selection stays among the n rows shown.
static void modalFollow(Modal *m, int n, uint64_t keys)
{
    if (m->sel < m->top)
        m->top = m->sel;
    if (m->sel >= m->top + n)
        m->top = m->sel - n + 1;
    if (keys & (K_UP | K_DOWN | K_RSTICK))
        smoothShow(&m->smooth, m->top, m->sel);
}

static void handleModal(App *app, uint64_t keys)
{
    Modal *m = &app->modal;
    switch (m->kind) {
    case MODAL_MESSAGE:
        if (keys & (K_A | K_B)) {
            m->result = 1;
            m->done = true;
        }
        break;
    case MODAL_CONFIRM:
        if (keys & K_A) {
            m->result = 1;
            m->done = true;
        } else if (keys & K_B) {
            m->result = 0;
            m->done = true;
        } else if ((keys & K_X) && m->extra) {
            m->result = 2;
            m->done = true;
        } else if ((keys & K_Y) && m->extra2) {
            m->result = 3;
            m->done = true;
        }
        break;
    case MODAL_OPTIONS: {
        ConvPlan *plan = m->plan;
        if (keys & K_UP)
            moveSel(&m->sel, plan->option_count, -1);
        if (keys & K_DOWN)
            moveSel(&m->sel, plan->option_count, 1);
        if (keys & K_RSTICK)  // The right stick: a page at a time.
            moveSel(&m->sel, plan->option_count, (keys & K_RUP) ? -MODAL_ROWS : MODAL_ROWS);
        modalFollow(m, plan->option_count < MODAL_ROWS ? plan->option_count : MODAL_ROWS, keys);
        if (keys & K_A) {
            ConvOption *o = &plan->options[m->sel];
            o->selected = !o->selected;
            if (o->selected)  // Parts that replace the same files go off.
                for (int k = 0; k < plan->option_count; k++)
                    if (k != m->sel && plan->options[k].selected && convOptionsOverlap(plan, m->sel, k))
                        plan->options[k].selected = false;
        }
        if (keys & K_PLUS) {
            m->result = 1;
            m->done = true;
        }
        if (keys & K_B) {
            m->result = 0;
            m->done = true;
        }
        break;
    }
    case MODAL_PICKER:
        if (keys & K_UP)
            moveSel(&m->sel, app->games.count, -1);
        if (keys & K_DOWN)
            moveSel(&m->sel, app->games.count, 1);
        if (keys & K_RSTICK)
            moveSel(&m->sel, app->games.count, (keys & K_RUP) ? -MODAL_ROWS : MODAL_ROWS);
        modalFollow(m, app->games.count < MODAL_ROWS ? app->games.count : MODAL_ROWS, keys);
        if (keys & K_A) {
            m->result = 1;
            m->done = true;
        }
        if (keys & K_B) {
            m->result = 0;
            m->done = true;
        }
        break;
    case MODAL_CHECKS: {
        int n = m->check_count;
        if (keys & K_UP)
            moveSel(&m->sel, n, -1);
        if (keys & K_DOWN)
            moveSel(&m->sel, n, 1);
        if (keys & K_RSTICK)
            moveSel(&m->sel, n, (keys & K_RUP) ? -MODAL_ROWS : MODAL_ROWS);
        modalFollow(m, n < MODAL_ROWS ? n : MODAL_ROWS, keys);
        if (keys & (K_A | K_B | K_X | K_Y | K_PLUS))
            m->check_keys(app, keys);
        break;
    }
    case MODAL_MENU:
        if (keys & K_UP)
            moveSel(&m->sel, m->item_count, -1);
        if (keys & K_DOWN)
            moveSel(&m->sel, m->item_count, 1);
        if (keys & K_A) {
            m->result = 1;
            m->done = true;
        }
        if (keys & K_B) {
            m->result = 0;
            m->done = true;
        }
        break;
    case MODAL_FILTER: {
        if (m->outside) {  // A tap outside the box: done, as B (an open list closes with it).
            m->outside = 0;
            m->drop = 0;
            m->result = 1;
            m->done = true;
            break;
        }
        if (m->drop) {  // A row's list is open: up and down, A (or a tap) picks, B closes it.
            FilterRow *r = &m->filter[m->drop - 1];
            if (keys & K_UP)
                moveSel(&m->drop_sel, r->count, -1);
            if (keys & K_DOWN)
                moveSel(&m->drop_sel, r->count, 1);
            if (keys & K_A) {
                bool picked = *r->value != m->drop_sel;
                *r->value = m->drop_sel;
                m->drop = 0;
                if (picked && m->changed)
                    m->changed(app);  // The list behind follows at once.
            } else if (keys & (K_B | K_PLUS | K_ZL)) {
                m->drop = 0;
            }
            break;
        }
        if (keys & K_UP)
            moveSel(&m->sel, m->filter_count, -1);
        if (keys & K_DOWN)
            moveSel(&m->sel, m->filter_count, 1);
        FilterRow *r = m->sel >= 0 && m->sel < m->filter_count ? &m->filter[m->sel] : NULL;
        bool changed = false;
        if (r && r->options && (keys & K_A)) {
            m->drop = m->sel + 1;
            m->drop_sel = *r->value;
        }
        if (r && r->text && (keys & K_A) && app->plat.keyboard) {
            char out[128];
            if (app->plat.keyboard(r->title, r->text, out, sizeof(out))) {
                strTrim(out);
                strCopy(r->text, r->text_size, out);
                changed = true;
            }
        }
        if (keys & K_X) {
            for (int i = 0; i < m->filter_count; i++) {
                if (m->filter[i].options)
                    *m->filter[i].value = m->filter[i].reset;
                else if (m->filter[i].text)
                    m->filter[i].text[0] = '\0';
            }
            changed = true;
        }
        if (changed && m->changed)
            m->changed(app);  // The list behind follows at once.
        if (keys & (K_B | K_PLUS | K_ZL)) {
            m->result = 1;
            m->done = true;
        }
        break;
    }
    case MODAL_QR:  // sel: 0 the mod's page (get it), 1 the phone page (send it here).
        if (keys & (K_X | K_LEFT | K_RIGHT))
            m->sel = !m->sel;
        else if (keys & (K_A | K_B)) {
            m->result = 1;
            m->done = true;
        }
        break;
    case MODAL_DETAILS:
        if (keys & K_A) {
            m->result = 1;
            m->done = true;
        } else if (keys & K_X) {
            m->result = 2;
            m->done = true;
        } else if (keys & K_B) {
            m->result = 0;
            m->done = true;
        }
        break;
    default:
        m->done = true;
        break;
    }
}

static void deleteMod(App *app, Mod *m);

static void modDetails(App *app, Mod *m)
{
    modalReset(app, MODAL_DETAILS, m->name, "");
    app->modal.mod = m;
    int result = modalRun(app);
    if (result == 1) {
        if (m->state == MOD_OFF)
            turnOn(app, m);
        else
            turnOff(app, m);
    } else if (result == 2) {
        deleteMod(app, m);
    }
}

// - on the game page, or Delete in a mod's details.
static void deleteMod(App *app, Mod *m)
{
    char text[600], msg[400], name[128], slug[MOD_SLUG_MAX];
    strCopy(name, sizeof(name), m->name);
    strCopy(slug, sizeof(slug), m->slug);
    if (m->state == MOD_UNDO_PENDING) {
        message(app, "Not yet",
                "This mod is still cleaning your save. Play the game once, then press A on the mod to finish. "
                "Then you can delete it.",
                ICON_INFO, C_INFO);
        return;
    }
    snprintf(text, sizeof(text), "%s will be %sdeleted from the SD card. You can download it again.", name,
             m->state == MOD_OFF ? "" : "turned off and ");
    if (!confirm(app, "Delete this mod?", text, "Delete", "Cancel", ICON_WARN, C_DANGER))
        return;
    {
        taskBegin(app, name, false);
        taskSay(app, "Deleting it...");
        int left = 0;
        bool ok = modDelete(m, &left, msg, sizeof(msg));
        taskEnd(app);
        if (ok && left)
            message(app, "Deleted", msg, ICON_INFO, C_INFO);
        else if (ok)
            toast(app, "Deleted %s", name);
        else
            message(app, "Couldn't delete it", msg, ICON_WARN, C_DANGER);
        loadMods(app);
    }
}

// ---------------------------------------------------------------- dumping for modding

static void dumpSay(const char *line, void *user)
{
    taskSay((App *)user, "%s", line);
}

static bool dumpProgress(const char *what, long long done, long long total, void *user)
{
    return taskProgress((App *)user, what, done, total);
}

// A game's code was dumped for the version it has now.
static bool codeDumped(const Game *g)
{
    static DumpInfo d;
    return dumpInfoLoad(g->program_id, &d) && d.code_readable && d.build_id[0] && !strcmp(d.code_version, g->version);
}

// Dumps what (DUMP_*) of a game, the task on screen (title, or "Dumping <name>").
// tell: the result in a message after; else only a stop or a problem is told.
// Returns true when it's dumped.
static bool runDump(App *app, Game *g, int what, const char *title_text, bool tell)
{
    char text[900], id[17], title[300], summary[400] = "";
    snprintf(id, sizeof(id), "%016llX", (unsigned long long)g->program_id);
    if (title_text)
        strCopy(title, sizeof(title), title_text);
    else
        snprintf(title, sizeof(title), "Dumping %s", g->name);
    logLine("dump: %s (%s) what=%d", g->folder, id, what);
    taskBegin(app, title, true);
    DumpUi ui = {dumpSay, dumpProgress, app};
    bool ok = dumpGame(&app->games, g, what, &ui, summary, sizeof(summary));
    bool stopped = app->task.cancelled;
    taskEnd(app);
    logLine("dump: %s", summary);
    readDumpState(g);
    if (app->game == g)
        dumpInfoLoad(g->program_id, &app->game_dump);
    if (stopped) {
        message(app, "Dump stopped",
                (what & DUMP_ALLDATA) ? "To finish it later, press ZR, then Every game file. Files already copied "
                                        "are kept."
                                      : "Press ZR to finish it later.",
                ICON_INFO, C_INFO);
        return false;
    }
    bool ready = g->dump_state == DUMP_STATE_READY;
    if (!tell && (ok || ready))
        return true;
    static DumpInfo after;
    dumpInfoLoad(g->program_id, &after);
    if (ok || ready)
        snprintf(text, sizeof(text), "Saved to /kaihen-dump/%s/\n\nOpen AI-README.md there to start making mods.%s", id,
                 !ready ? "\n\nFor the file list too, start the game while holding R and dump it again."
                 : !after.data_all ? "\n\nTo copy every game file too, press ZR again and pick Every game file."
                                   : "");
    else
        snprintf(text, sizeof(text), "%s", summary);
    message(app, ready ? "Ready to mod" : ok ? "Dumped" : "Dumped, with problems", text,
            ready ? ICON_CHECK : ok ? ICON_INFO : ICON_WARN, ready ? C_ON : ok ? C_INFO : C_WARN);
    return ok || ready;
}

static void startGameFirst(App *app, const Game *g)
{
    char text[400];
    snprintf(text, sizeof(text),
             "Its files can be read only while it runs. Start %s while holding R, then open KaiMods and dump it here.",
             g->name);
    message(app, "Start the game first", text, ICON_INFO, C_INFO);
}

// ---- Pick files (the dump menu, while the game runs): its data files from
// the list its dump made, folder by folder. A opens a folder or ticks a file,
// X ticks a whole folder, Y adds typed names. The picks go into the dump's
// want.txt (the dumper copies what it matches).

#define PICK_ENTRIES_MAX 8192

typedef struct {
    char *list;            // romfs_list.txt
    SelectEntry *entries;  // What's in the folder open.
    int count, total;
    char folder[SELECT_PATTERN_SIZE];
    WantList want;
} FilePick;
static FilePick s_pick;

static void pickPath(int i, char *out, size_t size)
{
    const SelectEntry *e = &s_pick.entries[i];
    snprintf(out, size, "%s%s%s", s_pick.folder, e->name, e->folder ? "/" : "");
}

static void pickStatus(App *app)
{
    long long bytes = 0;
    int n = s_pick.want.count ? selectCountList(&s_pick.want, s_pick.list, &bytes) : 0;
    char b[24];
    strBytes(b, sizeof(b), bytes);
    if (!s_pick.want.count)
        snprintf(app->modal.status, sizeof(app->modal.status), "Nothing picked yet");
    else
        snprintf(app->modal.status, sizeof(app->modal.status), "%d file%s picked  ·  %s", n, n == 1 ? "" : "s", b);
}

// Shows a folder ("/Pack/"), with the row named select picked out (if there).
static void pickOpen(App *app, const char *folder, const char *select)
{
    Modal *m = &app->modal;
    strCopy(s_pick.folder, sizeof(s_pick.folder), folder);
    s_pick.count = selectListFolder(s_pick.list, folder, s_pick.entries, PICK_ENTRIES_MAX, &s_pick.total);
    m->check_count = s_pick.count;
    m->sel = m->top = 0;
    memset(&m->smooth, 0, sizeof(m->smooth));
    for (int i = 0; select && i < s_pick.count; i++)
        if (!strcmp(s_pick.entries[i].name, select))
            m->sel = i;
    if (s_pick.total > s_pick.count)
        snprintf(m->text, sizeof(m->text), "In %s  (the first %d of %d)", folder, s_pick.count, s_pick.total);
    else
        snprintf(m->text, sizeof(m->text), "In %s", folder);
    app->dirty = true;
}

static void pickRow(App *app, int i, CheckRow *r)
{
    (void)app;
    const SelectEntry *e = &s_pick.entries[i];
    char path[SELECT_PATTERN_SIZE], b[24];
    pickPath(i, path, sizeof(path));
    r->label = e->name;
    r->state = selectPicked(&s_pick.want, path);
    r->icon = e->folder ? ICON_FOLDER : ICON_LOG;
    r->game = NULL;
    r->opens = e->folder;
    strBytes(b, sizeof(b), e->bytes);
    if (e->folder)
        snprintf(r->sub, sizeof(r->sub), "Folder  ·  %d file%s  ·  %s", e->files, e->files == 1 ? "" : "s", b);
    else
        snprintf(r->sub, sizeof(r->sub), "%s", b);
}

static void pickKeys(App *app, uint64_t keys)
{
    Modal *m = &app->modal;
    if ((keys & (K_A | K_X)) && s_pick.count) {
        char path[SELECT_PATTERN_SIZE];
        pickPath(m->sel, path, sizeof(path));
        if ((keys & K_A) && s_pick.entries[m->sel].folder) {
            pickOpen(app, path, NULL);
            return;
        }
        int before = selectPicked(&s_pick.want, path);
        if (before == 1) {
            snprintf(m->status, sizeof(m->status), "Picked already: its folder is");
            return;
        }
        selectToggle(&s_pick.want, path);
        if (!before && !selectPicked(&s_pick.want, path)) {
            snprintf(m->status, sizeof(m->status), "No room for more: pick whole folders");
            return;
        }
        pickStatus(app);
        return;
    }
    if (keys & K_Y) {  // Names typed: the files they match anywhere.
        char typed[sizeof(app->dump_typed)];
        if (app->plat.keyboard &&
            app->plat.keyboard("Files to pick: names or paths (a comma between)", app->dump_typed, typed,
                               sizeof(typed)) &&
            selectFromInput(typed, &s_pick.want)) {
            strCopy(app->dump_typed, sizeof(app->dump_typed), typed);
            pickStatus(app);
        }
        return;
    }
    if (keys & K_PLUS) {
        if (!s_pick.want.count) {
            snprintf(m->status, sizeof(m->status), "Pick a file or a folder first (X)");
            return;
        }
        m->result = 1;
        m->done = true;
        return;
    }
    if (keys & K_B) {
        if (strcmp(s_pick.folder, "/")) {  // Up a folder, on the one it was in.
            char up[SELECT_PATTERN_SIZE], name[SELECT_NAME_SIZE];
            strCopy(up, sizeof(up), s_pick.folder);
            up[strlen(up) - 1] = '\0';
            char *slash = strrchr(up, '/');
            strCopy(name, sizeof(name), slash + 1);
            slash[1] = '\0';
            pickOpen(app, up, name);
            return;
        }
        m->result = 0;
        m->done = true;
    }
}

static void pickDumpFiles(App *app, Game *g, bool code)
{
    char list[KM_PATH_MAX], title[160];
    int code_too = code && !codeDumped(g) ? DUMP_CODE : 0;
    if (!dumpInfoListFor(g->program_id, g->version, list, sizeof(list))) {
        // The list first: a quick dump lists every file (and copies a few key ones).
        snprintf(title, sizeof(title), "Listing %s's files first", g->name);
        if (!runDump(app, g, DUMP_DATA | code_too, title, false))
            return;
        code_too = 0;
        if (!dumpInfoListFor(g->program_id, g->version, list, sizeof(list))) {
            message(app, "No list of its files",
                    "KaiMods couldn't list the game's files. kaimods-dump-log.txt in its dump folder says why.",
                    ICON_WARN, C_DANGER);
            return;
        }
    }
    s_pick.list = fileRead(list, 64 << 20, NULL);
    s_pick.entries = malloc(PICK_ENTRIES_MAX * sizeof(SelectEntry));
    s_pick.want.count = 0;
    if (!s_pick.list || !s_pick.entries) {
        free(s_pick.list);
        free(s_pick.entries);
        s_pick.list = NULL;
        s_pick.entries = NULL;
        message(app, "Couldn't read the list", "romfs_list.txt in its dump folder couldn't be read.", ICON_WARN,
                C_DANGER);
        return;
    }
    snprintf(title, sizeof(title), "Pick files: %s", g->name);
    modalReset(app, MODAL_CHECKS, title, "");
    Modal *m = &app->modal;
    m->check_row = pickRow;
    m->check_keys = pickKeys;
    m->check_box_key = K_X;
    static const char *const hints[] = {"A", "Open / Pick", "X", "Pick", "Y", "Type names", "+", "Dump", "B", "Back"};
    for (int i = 0; i < 10; i++)
        m->hints[i] = hints[i];
    m->hint_count = 5;
    pickOpen(app, "/", NULL);
    pickStatus(app);
    int answer = modalRun(app);
    free(s_pick.list);
    free(s_pick.entries);
    s_pick.list = NULL;
    s_pick.entries = NULL;
    if (answer != 1)
        return;
    int added = 0;
    if (!dumpWantAdd(g->program_id, &s_pick.want, &added)) {
        message(app, "Couldn't save the list", "want.txt couldn't be written next to the dump on the SD card.",
                ICON_WARN, C_DANGER);
        return;
    }
    logLine("dump: %016llX: %d picked (%d new in want.txt)", (unsigned long long)g->program_id, s_pick.want.count,
            added);
    runDump(app, g, DUMP_DATA | code_too, NULL, true);
}

// ---- Code of several games (the dump menu): games ticked in a list, their
// code dumped one after another (code needs no game running).

typedef struct {
    bool *on;
    bool *done;  // Its code dumped for the version it has.
    char (*sub)[120];
    int count;
} GamePick;
static GamePick s_gpick;

// What X ticks: every game whose code isn't dumped for its version (every game if all are).
static bool gpickWanted(int i)
{
    for (int k = 0; k < s_gpick.count; k++)
        if (!s_gpick.done[k])
            return !s_gpick.done[i];
    return true;
}

// Those are all ticked already (X then clears the list).
static bool gpickAllOn(void)
{
    for (int i = 0; i < s_gpick.count; i++)
        if (gpickWanted(i) && !s_gpick.on[i])
            return false;
    return s_gpick.count > 0;
}

static void gpickStatus(App *app)
{
    Modal *m = &app->modal;
    int n = 0;
    for (int i = 0; i < s_gpick.count; i++)
        n += s_gpick.on[i];
    snprintf(m->status, sizeof(m->status), "%d game%s picked", n, n == 1 ? "" : "s");
    m->hints[3] = gpickAllOn() ? "None" : "All";
}

static void gpickRow(App *app, int i, CheckRow *r)
{
    r->label = app->games.items[i].name;
    r->game = &app->games.items[i];
    r->state = s_gpick.on[i] ? 2 : 0;
    r->icon = ICON_GAMES;
    r->opens = false;
    strCopy(r->sub, sizeof(r->sub), s_gpick.sub[i]);
}

static void gpickKeys(App *app, uint64_t keys)
{
    Modal *m = &app->modal;
    if ((keys & K_A) && s_gpick.count) {
        s_gpick.on[m->sel] = !s_gpick.on[m->sel];
        gpickStatus(app);
    }
    if (keys & K_X) {  // All the games not dumped for their version (all of them if none), or none.
        bool clear = gpickAllOn();
        for (int i = 0; i < s_gpick.count; i++)
            s_gpick.on[i] = clear ? false : s_gpick.on[i] || gpickWanted(i);
        gpickStatus(app);
    }
    if (keys & K_PLUS) {
        bool any = false;
        for (int i = 0; i < s_gpick.count; i++)
            any |= s_gpick.on[i];
        if (!any) {
            snprintf(m->status, sizeof(m->status), "Pick a game first (A)");
            return;
        }
        m->result = 1;
        m->done = true;
    }
    if (keys & K_B) {
        m->result = 0;
        m->done = true;
    }
}

static void dumpSeveralCode(App *app, const Game *pre)
{
    int count = app->games.count;
    s_gpick.on = calloc((size_t)(count ? count : 1), sizeof(bool));
    s_gpick.done = calloc((size_t)(count ? count : 1), sizeof(bool));
    s_gpick.sub = calloc((size_t)(count ? count : 1), sizeof(*s_gpick.sub));
    s_gpick.count = count;
    if (!s_gpick.on || !s_gpick.done || !s_gpick.sub) {
        free(s_gpick.on);
        free(s_gpick.done);
        free(s_gpick.sub);
        s_gpick.on = s_gpick.done = NULL;
        s_gpick.sub = NULL;
        return;
    }
    static DumpInfo d;
    for (int i = 0; i < count; i++) {
        Game *g = &app->games.items[i];
        bool found = dumpInfoLoad(g->program_id, &d) && d.code_readable && d.build_id[0];
        if (found && !strcmp(d.code_version, g->version))
            snprintf(s_gpick.sub[i], sizeof(s_gpick.sub[i]), "Code dumped for %s (its version)", g->version);
        else if (found)
            snprintf(s_gpick.sub[i], sizeof(s_gpick.sub[i]), "Code dumped for %s: it's %s now", d.code_version,
                     versionOf(g));
        else
            snprintf(s_gpick.sub[i], sizeof(s_gpick.sub[i]), "Code not dumped%s",
                     codeReadable(g) ? "" : "  ·  Switch 2: skipped if it can't be read");
        s_gpick.done[i] = found && !strcmp(d.code_version, g->version);
        s_gpick.on[i] = g == pre && !s_gpick.done[i];
    }
    modalReset(app, MODAL_CHECKS, "Dump the code of several games",
               "Only their code is dumped here. A game's other files need it running: start it holding R and "
               "dump it on its own.");
    Modal *m = &app->modal;
    m->check_count = count;
    m->check_row = gpickRow;
    m->check_keys = gpickKeys;
    m->check_box_key = K_A;
    static const char *const hints[] = {"A", "Pick", "X", "All", "+", "Dump", "B", "Cancel"};
    for (int i = 0; i < 8; i++)
        m->hints[i] = hints[i];
    m->hint_count = 4;
    for (int i = 0; i < count; i++)
        if (&app->games.items[i] == pre)
            m->sel = i;
    gpickStatus(app);
    int answer = modalRun(app);
    int todo = 0;
    for (int i = 0; i < count; i++)
        todo += s_gpick.on[i];
    free(s_gpick.done);
    s_gpick.done = NULL;
    if (answer != 1 || !todo) {
        free(s_gpick.on);
        free(s_gpick.sub);
        s_gpick.on = NULL;
        s_gpick.sub = NULL;
        return;
    }
    char text[900];
    taskBegin(app, "Dumping the games' code", true);
    DumpUi ui = {dumpSay, dumpProgress, app};
    int n = 0, dumped = 0, failed = 0, skipped = 0;
    char failed_names[300] = "";
    for (int i = 0; i < count && !app->task.cancelled; i++) {
        if (!s_gpick.on[i])
            continue;
        Game *g = &app->games.items[i];
        taskSay(app, "(%d of %d) %s", ++n, todo, g->name);
        int kind = codeReadable(g) ? 1 : dumpCodeKind(g);
        if (kind != 1) {
            skipped++;
            taskSay(app, kind == 0 ? "  Switch 2 code: skipped." : "  Its code couldn't be opened: skipped.");
            continue;
        }
        char summary[400] = "";
        bool ok = dumpGame(&app->games, g, DUMP_CODE, &ui, summary, sizeof(summary));
        logLine("dump code: %s: %s", g->folder, summary);
        readDumpState(g);
        if (app->task.cancelled)
            break;
        if (ok) {
            dumped++;
        } else {
            failed++;
            size_t at = strlen(failed_names);
            snprintf(failed_names + at, sizeof(failed_names) - at, "%s%s", at ? ", " : "", g->name);
        }
    }
    free(s_gpick.on);
    free(s_gpick.sub);
    s_gpick.on = NULL;
    s_gpick.sub = NULL;
    bool stopped = app->task.cancelled;
    taskEnd(app);
    buildShown(app);
    if (app->game)
        dumpInfoLoad(app->game->program_id, &app->game_dump);
    snprintf(text, sizeof(text), "%d %s code dumped to /kaihen-dump/.", dumped, dumped == 1 ? "game's" : "games'");
    size_t at = strlen(text);
    if (skipped)
        at += (size_t)snprintf(text + at, sizeof(text) - at, " %d skipped (Switch 2 code can't be read).", skipped);
    if (failed)
        at += (size_t)snprintf(text + at, sizeof(text) - at,
                               "\n\nWith problems: %s. Their kaimods-dump-log.txt says what happened.", failed_names);
    if (stopped)
        snprintf(text + at, sizeof(text) - at, "\n\nStopped: pick the rest again to dump them.");
    message(app, stopped ? "Dump stopped" : failed ? "Dumped, with problems" : "Code dumped", text,
            failed ? ICON_WARN : stopped ? ICON_INFO : ICON_CHECK, failed ? C_WARN : stopped ? C_INFO : C_ON);
}

// ZR: the dump menu. Each dump goes to sdmc:/kaihen-dump/<ID>/ with what making
// mods for the game needs: its code (Switch 1 games), the list of its data
// files and the key ones or the ones picked (when it's running: hbmenu opened
// by starting it holding R), and AI-README.md. It only reads the game.
static void dumpMenu(App *app, Game *g)
{
    char text[300], free_text[48] = "", title[160], every[96], quick[96];
    // A 04 program's code is checked: a Switch 1 game's Switch 2 update can still hold Switch 1 code.
    int kind = codeReadable(g) ? 1 : dumpCodeKind(g);
    logLine("dump: %016llX code: %s", (unsigned long long)g->program_id,
            kind == 1 ? "readable" : kind == 0 ? "Switch 2 (ZBIC)" : "could not be opened");
    bool code = kind == 1, data = g->running;
    long long free_bytes = dumpFreeSpace();
    if (free_bytes >= 0) {
        char b[24];
        strBytes(b, sizeof(b), free_bytes);
        snprintf(free_text, sizeof(free_text), "%s free on the SD card. ", b);
    }
    snprintf(text, sizeof(text), "%sA dump is for making mods: it's not a copy of the game and can't be played.",
             free_text);
    static const char *const START = "Start the game holding R first";
    if (data)
        snprintf(quick, sizeof(quick), "%s", code ? "Its code, the list of its files, key files and a guide"
                                                  : "The list of its files, key files and a guide");
    else
        snprintf(quick, sizeof(quick), "%s", code ? "Its code and a guide (its files need the game running)" : START);
    static DumpInfo last;
    if (!data)
        snprintf(every, sizeof(every), "%s", START);
    else if (dumpInfoLoad(g->program_id, &last) && last.data_bytes > 0) {
        char b[24];
        strBytes(b, sizeof(b), last.data_bytes);
        snprintf(every, sizeof(every), "The quick dump, plus every game file (%s)", b);
    } else
        snprintf(every, sizeof(every), "The quick dump, plus every game file");
    snprintf(title, sizeof(title), "Dump %s", g->name);
    modalReset(app, MODAL_MENU, title, text);
    Modal *m = &app->modal;
    static const char *const items[] = {"Quick dump", "Every game file", "Pick files", "Code of several games"};
    m->item_count = 4;
    for (int i = 0; i < 4; i++)
        m->items[i] = items[i];
    m->subs[0] = quick;
    m->subs[1] = every;
    m->subs[2] = data ? "Choose folders and files from a list" : START;
    m->subs[3] = "Pick games, and dump their code one after another";
    m->yes = "Choose";
    m->no = "Cancel";
    if (modalRun(app) != 1)
        return;
    switch (m->sel) {
    case 0:
        if (!data && !code)
            startGameFirst(app, g);
        else
            runDump(app, g, (code ? DUMP_CODE : 0) | (data ? DUMP_DATA : 0), NULL, true);
        break;
    case 1:
        if (!data)
            startGameFirst(app, g);
        else
            runDump(app, g, (code ? DUMP_CODE : 0) | DUMP_DATA | DUMP_ALLDATA, NULL, true);
        break;
    case 2:
        if (!data)
            startGameFirst(app, g);
        else
            pickDumpFiles(app, g, code);
        break;
    case 3: dumpSeveralCode(app, g); break;
    }
}

static void updateGames(App *app, uint64_t keys)
{
    buildShown(app);  // Mods turned on, dumps made: the filter and order follow.
    int n = app->shown_count;
    if (keys & K_LEFT)
        moveSel(&app->game_sel, n, -1);
    if (keys & K_RIGHT)
        moveSel(&app->game_sel, n, 1);
    if (keys & K_UP)
        moveSel(&app->game_sel, n, -GAME_COLS);
    if (keys & K_DOWN)
        moveSel(&app->game_sel, n, GAME_COLS);
    if (keys & K_RUP)  // The right stick: two rows (what fits) at a time.
        moveSel(&app->game_sel, n, -2 * GAME_COLS);
    if (keys & K_RDOWN)
        moveSel(&app->game_sel, n, 2 * GAME_COLS);
    int row = app->game_sel / GAME_COLS;
    if (row < app->game_scroll)
        app->game_scroll = row;
    if (row > app->game_scroll + 1)
        app->game_scroll = row - 1;
    if (keys & (K_UP | K_DOWN | K_LEFT | K_RIGHT | K_RSTICK))
        smoothShow(&app->game_px, app->game_scroll, row);
    if ((keys & K_ZL) && app->games.count) {
        gamesFilter(app);
        return;
    }
    Game *g = shownGame(app);
    if (!g)
        return;
    if (keys & K_A)
        openGameAt(app, g, true);
    else if (keys & K_Y)
        openStore(app, g, VIEW_TABS);
    else if (keys & K_ZR)
        dumpMenu(app, g);
}

static void updateGame(App *app, uint64_t keys)
{
    int rows = gameRows(app);
    if (keys & K_UP)
        moveSel(&app->mod_sel, rows, -1);
    if (keys & K_DOWN)
        moveSel(&app->mod_sel, rows, 1);
    if (keys & K_RUP)  // The right stick: a page (7 rows) at a time.
        moveSel(&app->mod_sel, rows, -7);
    if (keys & K_RDOWN)
        moveSel(&app->mod_sel, rows, 7);
    if (app->mod_sel < app->mod_top)
        app->mod_top = app->mod_sel;
    if (app->mod_sel > app->mod_top + 6)
        app->mod_top = app->mod_sel - 6;
    if (keys & (K_UP | K_DOWN | K_RSTICK))
        smoothShow(&app->mod_px, app->mod_top, app->mod_sel);
    bool on_unmanaged = hasUnmanaged(app) && app->mod_sel == app->mods.count;
    if (keys & K_A) {
        if (on_unmanaged) {
            char text[900];
            unmanagedText(app, text, sizeof(text));
            if (confirm(app, "Added by hand", text, "Take over", "Cancel", ICON_FOLDER, C_INFO)) {
                char msg[300] = "", msg2[600] = "";
                taskBegin(app, "Taking over files", false);
                bool ok = true;
                int kept_off = 0;
                if (app->unmanaged.files)
                    ok = modsAdoptUnmanaged(app->game->folder, msg, sizeof(msg));
                if (ok && app->unmanaged_patches.count)
                    ok = modsAdoptUnmanagedPatches(app->game->folder, app->game->build_id, &kept_off, msg2,
                                                   sizeof(msg2));
                taskEnd(app);
                if (ok && kept_off)
                    message(app, "Taken over", msg2, ICON_INFO, C_INFO);
                else if (ok)
                    toast(app, "%s", msg2[0] ? msg2 : msg);
                else
                    message(app, "Couldn't take them over", msg2[0] ? msg2 : msg, ICON_WARN, C_DANGER);
                loadMods(app);
            }
        } else if (app->mods.count) {
            Mod *m = &app->mods.items[app->mod_sel];
            if (m->state == MOD_OFF)
                turnOn(app, m);
            else
                turnOff(app, m);
        }
    }
    if ((keys & K_X) && app->mod_sel < app->mods.count)
        modDetails(app, &app->mods.items[app->mod_sel]);
    if ((keys & K_MINUS) && app->mod_sel < app->mods.count)
        deleteMod(app, &app->mods.items[app->mod_sel]);
    if (keys & K_Y)
        openStore(app, app->game, VIEW_GAME);
    if (keys & K_ZR)
        dumpMenu(app, app->game);
    if (keys & K_B) {
        app->view = VIEW_TABS;
        countMods(app, app->game);
    }
}

// A new list (search, order or game changed, or try again).
static void restartList(App *app)
{
    Feed *f = feedOf(app);
    app->store_sel = app->store_top = 0;
    app->auto_pages = 0;
    if (!f) {
        buildOrder(app);
        buildRows(app);
        return;
    }
    forgetRequests(app);
    feedClear(f);
    requestMore(app);
    buildRows(app);
}

static void search(App *app)
{
    char out[100];
    char *q = queryOf(app);
    char title[64];
    snprintf(title, sizeof(title), "Search %s", app->src == SRC_VERIFIED ? "checked mods" : SOURCE_NAMES[app->src]);
    if (!app->plat.keyboard || !app->plat.keyboard(title, q, out, sizeof(out)))
        return;
    strTrim(out);
    strCopy(q, 100, out);
    restartList(app);
}

// Looks for the game on the site under another name (- on a site's list):
// a console game's name isn't always the site's ("ELDEN RING Tarnished Edition").
static void changeSiteGame(App *app)
{
    if (app->src == SRC_VERIFIED || !app->plat.keyboard)
        return;
    char title[80], out[120];
    snprintf(title, sizeof(title), "The game's name on %s", SOURCE_NAMES[app->src]);
    const char *now = app->src == SRC_NEXUS && app->nx_game.id ? app->nx_game.name : app->sgame->name;
    if (!app->plat.keyboard(title, now, out, sizeof(out)))
        return;
    strTrim(out);
    if (!out[0])
        return;
    taskBegin(app, SOURCE_NAMES[app->src], false);
    taskSay(app, "Looking for \"%s\"...", out);
    NetClient *c = netClientOpen();
    char error[300] = "", found_name[200] = "";
    bool found = false;
    if (app->src == SRC_NEXUS) {
        NxGame game;
        if (c && nexusFindGame(c, out, &game, error, sizeof(error)) && game.id) {
            app->nx_game = game;
            rememberNexusGame(app->sgame, &game, true);
            strCopy(found_name, sizeof(found_name), game.name);
            found = true;
        }
    } else {
        char url[DB_URL_MAX];
        NetResponse r;
        gbGameSearchUrl(url, sizeof(url), out);
        if (c && fetchInto(c, url, &r, error, sizeof(error))) {
            int id = gbParseGameSearch(r.data, r.size, found_name, sizeof(found_name));
            netResponseFree(&r);
            if (id) {
                app->gb_game_id = id;
                rememberGameBananaId(app->sgame, id, found_name, true);
                found = true;
            }
        }
    }
    netClientClose(c);
    taskEnd(app);
    if (!found) {
        char text[500];
        snprintf(text, sizeof(text), "%s", error[0] ? error : "No game by that name. Try a shorter part of it.");
        message(app, "Not found", text, ICON_SEARCH, C_WARN);
        return;
    }
    checkerTellGame(app);
    toast(app, "%s: %s", SOURCE_NAMES[app->src], found_name);
    restartList(app);
}

// Fetches more pages by themselves while few mods that work have turned up.
static void autoMore(App *app)
{
    Feed *f = feedOf(app);
    // Switch mods only: more pages, as on some sites most of a game's mods are for another system.
    int most = app->sf_show == SHOW_WORKS ? 8 : 4;
    if (!f || !f->loaded || f->loading || f->end || app->auto_pages >= most)
        return;
    // Counted from the whole list, so mods the filter hides still count as waiting.
    int works = 0, waiting = 0;
    Site site = siteOf(app->src);
    for (int i = 0; i < f->count; i++) {
        Compat v = COMPAT_UNCHECKED;
        if (!checkerGet(site, f->results[i].id, &v, NULL, 0))
            waiting++;
        else if (listArea(v) == AREA_WORKS && filterKeeps(app, &f->results[i], v, true))
            works++;
    }
    if (!waiting && works < 12) {
        app->auto_pages++;
        requestMore(app);
    }
}

static void updateStore(App *app, uint64_t keys)
{
    if (!app->sgame)
        return;
    if (app->src_pick) {  // A site's tab was tapped.
        Source s = (Source)(app->src_pick - 1);
        app->src_pick = 0;
        if (s != app->src)
            setSource(app, s);
        return;
    }
    Feed *f = feedOf(app);
    if (f && !f->loaded && !f->loading && !f->error[0])
        requestMore(app);
    if (app->rows_changes != checkerChanges())
        buildRows(app);
    if (keys & K_UP)
        storeMove(app, -1);
    if (keys & K_DOWN)
        storeMove(app, 1);
    if (keys & K_LEFT)
        storeMove(app, -4);
    if (keys & K_RIGHT)
        storeMove(app, 4);
    if (keys & K_RUP)  // The right stick: four at a time, as left and right.
        storeMove(app, -4);
    if (keys & K_RDOWN)
        storeMove(app, 4);
    // The next page, before the end is reached.
    if (f && f->loaded && !f->end && !f->loading && app->row_count && app->store_sel >= app->row_count - 5)
        requestMore(app);
    if (keys & (K_L | K_R)) {
        int dir = (keys & K_R) ? 1 : -1, s = (int)app->src;
        for (int i = 0; i < SRC_COUNT; i++) {
            s = (s + dir + SRC_COUNT) % SRC_COUNT;
            if (s != SRC_VERIFIED || app->has_catalog)
                break;
        }
        if (s != (int)app->src)
            setSource(app, (Source)s);
        return;
    }
    bool can_sort = app->src == SRC_VERIFIED ? app->catalog.count > 1 : !queryOf(app)[0];
    if ((keys & K_ZR) && can_sort) {
        const char *orders[NX_SORT_COUNT > 4 ? NX_SORT_COUNT : 4];
        int n = app->src == SRC_VERIFIED ? 3 : app->src == SRC_NEXUS ? NX_SORT_COUNT : 4;
        int now = app->src == SRC_VERIFIED ? app->cat_sort % 3 : f->sort % n;
        for (int i = 0; i < n; i++)
            orders[i] = app->src == SRC_VERIFIED ? CAT_SORTS[i] : app->src == SRC_NEXUS ? NX_SORT_LABELS[i] : GB_SORTS[i][1];
        int pick = menuPick(app, "Order", orders, n, now);
        if (pick >= 0 && pick != now) {
            if (app->src == SRC_VERIFIED)
                app->cat_sort = pick;
            else
                f->sort = pick;
            restartList(app);
        }
    }
    if (keys & K_ZL) {
        modsFilter(app);
        return;
    }
    if (keys & K_Y)
        search(app);
    if ((keys & K_X) && queryOf(app)[0]) {  // Clear the search.
        queryOf(app)[0] = '\0';
        restartList(app);
    }
    if ((keys & K_MINUS) && f)
        changeSiteGame(app);
    if ((keys & K_A) && f && f->error[0] && !f->count && !f->loading) {
        restartList(app);  // Try again.
        return;
    }
    if ((keys & K_A) && app->row_count) {
        const StoreRow *r = &app->rows[app->store_sel];
        if (r->kind == ROW_MOD) {
            if (app->src == SRC_VERIFIED)
                openCatalogMod(app, &app->catalog.mods[app->order[r->index]]);
            else
                openLiveMod(app, &f->results[r->index]);
        }
        return;
    }
    if (keys & K_B) {
        app->view = app->store_back;
        if (app->view == VIEW_GAME)
            loadMods(app);
    }
}

// A mod's page: its files' list under the picture and the name, and the
// lines about it on the right.
#define MP_FILES_Y (TOP + 360)
#define MP_FILE_H 62
#define MP_FILE_GAP 8
#define MP_FILE_ROWS ((BOTTOM - MP_FILES_Y + MP_FILE_GAP) / (MP_FILE_H + MP_FILE_GAP))
#define MP_ABOUT_Y (TOP + 160)
#define MP_LINE_H 23

static int aboutRows(const App *app)
{
    int bottom = app->profile && app->profile->page_url[0] ? BOTTOM - 30 : BOTTOM;
    return (bottom - MP_ABOUT_Y) / MP_LINE_H;
}

// Y on a mod's page: two QR codes in one box, X switches. "Get the mod": the
// mod's own page (Nexus Mods or GameBanana), to download the file on the
// phone. "Send to Switch": the phone page (its keyed address, so nothing is
// typed), to send that file here; once it's in, the box closes and it
// installs as this mod (installSent).
static void modQr(App *app)
{
    const DbProfile *p = app->profile;
    if (!p || strncmp(p->page_url, "https://", 8) != 0)
        return;
    phoneOn(app);
    if (app->phone_on) {
        phoneQr(app);
        if (strcmp(app->phone_link, p->page_url) != 0) {
            strCopy(app->phone_link, sizeof(app->phone_link), p->page_url);
            phoneSetLink(p->page_url, p->mod.name);  // Now, not once this box is closed.
        }
    }
    app->link_qr_size = qrEncode(p->page_url, app->link_qr);
    if (!app->link_qr_size) {
        message(app, "No code for this one", "Its address is too long for a code. Open it on a PC or phone instead.",
                ICON_INFO, C_INFO);
        return;
    }
    modalReset(app, MODAL_QR, p->mod.name, p->page_url);
    modalRun(app);
}

static void updateModPage(App *app, uint64_t keys)
{
    DbProfile *p = app->profile;
    if (keys & K_UP)
        moveSel(&app->file_sel, p->file_count, -1);
    if (keys & K_DOWN)
        moveSel(&app->file_sel, p->file_count, 1);
    if (app->file_sel < app->file_top)
        app->file_top = app->file_sel;
    if (app->file_sel >= app->file_top + MP_FILE_ROWS)
        app->file_top = app->file_sel - MP_FILE_ROWS + 1;
    if (keys & (K_UP | K_DOWN))
        smoothShow(&app->file_px, app->file_top, app->file_sel);
    if (keys & K_RDOWN)  // The right stick scrolls what the mod's page says (it repeats while held).
        app->text_scroll = app->text_scroll + 2 < app->text_count ? app->text_scroll + 2 : app->text_scroll;
    if (keys & K_RUP)
        app->text_scroll = app->text_scroll > 2 ? app->text_scroll - 2 : 0;
    if ((keys & K_A) && p->file_count && !app->page_loading) {
        installFile(app, &p->files[app->file_sel]);
        return;
    }
    if (keys & K_Y) {
        modQr(app);
        return;
    }
    if ((keys & K_X) && p->image_count) {
        // Its pictures, the whole screen each: left and right (or a swipe) between them.
        imageFree(&app->viewer);
        app->viewer_web = true;
        app->viewer_file = false;
        app->viewer_index = 0;
        app->view = VIEW_VIEWER;
        return;
    }
    if (keys & K_B) {
        app->page_loading = app->page_text_loading = false;  // Its answer, if it comes, is thrown away.
        app->job_gen++;
        jobCancelRunning();
        loadStoreMods(app);
        app->view = VIEW_STORE;
        buildRows(app);
    }
}

static void updateViewer(App *app, uint64_t keys)
{
    if (app->viewer_web) {  // A mod's pictures.
        int n = app->profile ? app->profile->image_count : 0;
        if ((keys & (K_RIGHT | K_R)) && app->viewer_index + 1 < n)
            app->viewer_index++;
        if ((keys & (K_LEFT | K_L)) && app->viewer_index > 0)
            app->viewer_index--;
        if ((keys & K_B) || !n) {
            app->viewer_web = false;
            app->view = VIEW_MODPAGE;
            imageWebDropLarge(gfxImageChanged);  // A few of those fill a lot of memory.
        }
        return;
    }
    if (app->viewer_file) {  // A folder's pictures.
        int next = -1;
        if (keys & (K_RIGHT | K_R))
            next = nextPicture(app, app->viewer_index, 1);
        if (keys & (K_LEFT | K_L))
            next = nextPicture(app, app->viewer_index, -1);
        if (next >= 0)
            openPictureFile(app, next);
        if (keys & K_B) {
            app->files_sel = app->viewer_index;
            imageFree(&app->viewer);
            app->view = VIEW_FILES;
        }
        return;
    }
    if (keys & K_B) {
        imageFree(&app->viewer);
        app->view = VIEW_TABS;
    }
}

enum { SET_MODS, SET_NEXUS, SET_HEN, SET_LOOK, SET_LOG, SET_TOUR, SET_ABOUT, SET_REMOVE, SET_COUNT };

static void about(App *app)
{
    message(app, "KaiMods " KAIMODS_VERSION,
            "Mods for kaiHEN on Switch 2: KaiMods gets them from GameBanana and Nexus Mods, sorts out the ones "
            "kaiHEN can load, converts any layout and turns them on and off in kaiHEN's folders. Games dumped for "
            "modding (Games, ZR) get every mod checked against their own files. The games themselves are never changed: "
            "kaiHEN lays the mods over them when they start.\n\n"
            "Built on KaiPlayer's renderer, Noto Sans (OFL), libcurl, mbed TLS, libarchive, libwebp, zlib and "
            "stb. External Storage: libusbhsfs (GPLv2+, with ntfs-3g and lwext4) as KaiVideo USB uses it, so KaiMods "
            "is GPLv2+ too. PC connection: ounce-mtp by asuasu (MIT). FTP: KaiVideo USB's server. Mods belong to "
            "their authors: KaiMods downloads them for your own use.",
            ICON_INFO, C_INFO);
}

#define NX_KEY_FILE "kaihen/mods/nexus_apikey.txt"

// Asks Nexus who the key belongs to. True (and kept) if it's accepted.
static bool nexusValidate(App *app, const char *key)
{
    char url[DB_URL_MAX], headers[1000];
    nxValidateUrl(url, sizeof(url));
    nxHeaders(headers, sizeof(headers), key);
    taskBegin(app, "Nexus Mods", false);
    taskSay(app, "Checking your API key with Nexus...");
    NetClient *c = netClientOpen();
    NetResponse r;
    memset(&r, 0, sizeof(r));
    bool ok = c && netFetchTextEx(c, url, NULL, headers, 1 << 20, &r);
    netClientClose(c);
    taskEnd(app);
    char user[64] = "";
    bool premium = false;
    if (ok) {
        ok = nxParseUser(r.data, r.size, user, sizeof(user), &premium);
        netResponseFree(&r);
    }
    if (!ok) {
        if (r.status == 401 || r.status == 403)
            message(app, "Key not accepted",
                    "Nexus didn't accept this key. Copy your Personal API Key again from "
                    "nexusmods.com/users/myaccount?tab=api, all of it, into kaihen/mods/nexus_apikey.txt.",
                    ICON_WARN, C_WARN);
        else
            message(app, "Couldn't reach Nexus Mods", r.error[0] ? r.error : "No answer: is the console online?",
                    ICON_WARN, C_DANGER);
        return false;
    }
    strCopy(app->nx_key, sizeof(app->nx_key), key);
    strCopy(app->nx_user, sizeof(app->nx_user), user);
    app->nx_premium = premium;
    app->nx_key_state = 1;
    iniSet(app->settings, "nexus_key", key);
    iniSet(app->settings, "nexus_user", user);
    iniSet(app->settings, "nexus_premium", premium ? "1" : "0");
    saveSettings(app);
    if (app->sgame)
        checkerTellGame(app);
    return true;
}

// The key in nexus_apikey.txt on the SD card, or "".
static void nexusKeyFile(char *key, size_t size)
{
    char path[KM_PATH_MAX];
    kmSdPath(path, sizeof(path), NX_KEY_FILE);
    size_t n = 0;
    char *text = fileRead(path, 4096, &n);
    key[0] = '\0';
    if (text) {
        strCopy(key, size, text);
        strTrim(key);
        free(text);
    }
}

static void nexusAccount(App *app)
{
    char file_key[NX_KEY_MAX];
    nexusKeyFile(file_key, sizeof(file_key));
    if (app->nx_key[0]) {
        char text[700];
        snprintf(text, sizeof(text), "%s%s%s\n\nTo change the key, replace it in %s and choose Check again.",
                 app->nx_key_state < 0 ? "Nexus said no to the key last time." : "Signed in as ",
                 app->nx_key_state < 0 ? "" : (app->nx_user[0] ? app->nx_user : "(not checked yet)"),
                 app->nx_key_state < 0       ? ""
                 : app->nx_premium            ? " (Premium). You can download Nexus mods here."
                                              : ". Free accounts can browse here, but only Premium can download.",
                 NX_KEY_FILE);
        modalReset(app, MODAL_CONFIRM, "Nexus Mods account", text);
        app->modal.icon = ICON_INFO;
        app->modal.icon_color = C_INFO;
        app->modal.yes = "Check again";
        app->modal.no = "Close";
        app->modal.extra = "Remove";
        int answer = modalRun(app);
        if (answer == 1) {
            char key[NX_KEY_MAX];
            strCopy(key, sizeof(key), file_key[0] ? file_key : app->nx_key);
            nexusValidate(app, key);
        } else if (answer == 2) {
            app->nx_key[0] = app->nx_user[0] = '\0';
            app->nx_premium = false;
            app->nx_key_state = 0;
            iniSet(app->settings, "nexus_key", "");
            iniSet(app->settings, "nexus_user", "");
            saveSettings(app);
            if (app->sgame)
                checkerTellGame(app);
            toast(app, "Nexus key removed from KaiMods (the file on the SD card stays)");
        }
        return;
    }
    char key[NX_KEY_MAX];
    strCopy(key, sizeof(key), file_key);
    if (!key[0]) {
        if (!confirm(app, "Nexus Mods account",
                     "Your key lets KaiMods look inside Nexus mods, and download them if you have Premium.\n\n"
                     NX_KEY_STEPS "\nOn the Switch:\n6. Press A on Nexus Mods account again.\n\n"
                     "Or choose Type it in to type the key with the Switch keyboard.",
                     "Type it in", "Cancel", ICON_INFO, C_INFO))
            return;
        char out[NX_KEY_MAX];
        if (!app->plat.keyboard || !app->plat.keyboard("Nexus Mods API key", "", out, sizeof(out)))
            return;
        strCopy(key, sizeof(key), out);
        strTrim(key);
        if (!key[0])
            return;
    }
    if (nexusValidate(app, key)) {
        char text[500];
        snprintf(text, sizeof(text), "Signed in as %s. %s", app->nx_user,
                 app->nx_premium ? "Premium: you can download Nexus mods here."
                                 : "Free account: download on nexusmods.com, copy the file to the SD card over "
                                   "the USB cable, then in Files open it and choose Install as mod.");
        message(app, "Nexus Mods account added", text, ICON_CHECK, C_ON);
    }
}

// Settings, Remove all mods: every mod of every game turned off and deleted,
// with the folders they used (modsRemoveAll). Asked first.
static void removeAllMods(App *app)
{
    int total = 0, games = 0;
    char dir[KM_PATH_MAX], text[700];
    kmSdPath(dir, sizeof(dir), "kaihen/mods");
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        int t = 0, on = 0;
        if (strlen(e->d_name) != 16 || e->d_name[0] == '.')
            continue;
        modsCount(e->d_name, &t, &on);
        total += t;
        games += t > 0;
    }
    if (d)
        closedir(d);
    if (!total) {
        message(app, "No mods", "There are no mods to remove.", ICON_INFO, C_INFO);
        return;
    }
    snprintf(text, sizeof(text),
             "All %d mod%s (for %d game%s) will be turned off and deleted from the SD card, with the folders they "
             "used. Files you added by hand stay.\n\nThis can't be undone. You can download mods again.",
             total, total == 1 ? "" : "s", games, games == 1 ? "" : "s");
    if (!confirm(app, "Remove all mods?", text, "Remove all", "Cancel", ICON_WARN, C_DANGER))
        return;
    taskBegin(app, "Removing all mods", false);
    taskSay(app, "Turning them off and deleting them...");
    ModsRemoved r;
    modsRemoveAll(&r);
    taskEnd(app);
    for (int i = 0; i < app->games.count; i++)
        countMods(app, &app->games.items[i]);
    if (app->game)
        loadMods(app);
    int at = snprintf(text, sizeof(text), "%d mod%s deleted, with the folders %s used.", r.deleted,
                      r.deleted == 1 ? "" : "s", r.deleted == 1 ? "it" : "they");
    if (r.kept)
        at += snprintf(text + at, sizeof(text) - (size_t)at,
                       "\n\n%d kept for now: %s still putting a save back. Play that game once, press A on the mod "
                       "to finish, then remove %s.",
                       r.kept, r.kept == 1 ? "it's" : "they're", r.kept == 1 ? "it" : "them");
    if (r.in_use && at < (int)sizeof(text))
        at += snprintf(text + at, sizeof(text) - (size_t)at,
                       "\n\n%d file%s the running game is using go%s the next time KaiMods starts.", r.in_use,
                       r.in_use == 1 ? "" : "s", r.in_use == 1 ? "es" : "");
    if (r.failed && at < (int)sizeof(text))
        snprintf(text + at, sizeof(text) - (size_t)at, "\n\n%d couldn't be deleted: the log says why.", r.failed);
    message(app, r.failed ? "Removed, with problems" : "All mods removed", text, r.failed ? ICON_WARN : ICON_CHECK,
            r.failed ? C_WARN : C_ON);
}

static void updateSettings(App *app, uint64_t keys)
{
    if (keys & K_UP)
        moveSel(&app->set_sel, SET_COUNT, -1);
    if (keys & K_DOWN)
        moveSel(&app->set_sel, SET_COUNT, 1);
    if (!(keys & K_A))
        return;
    switch (app->set_sel) {
    case SET_MODS: {
        bool off = !app->hen.disabled_file;
        if (off && !confirm(app, "Turn every mod off?",
                            "No game loads mods after you restart the console. Your mods stay installed. Turn "
                            "this back on to use them again.",
                            "Turn off", "Cancel", ICON_WARN, C_WARN))
            break;
        if (!loaderSetAllModsOff(off)) {
            message(app, "Couldn't change it", "kaiHEN's settings file couldn't be saved.",
                    ICON_WARN, C_DANGER);
            break;
        }
        loaderRead(&app->hen);
        toast(app, app->hen.restart_needed ? "Saved: restart the console for kaiHEN to read it"
                                           : off ? "Mods off for all games" : "Mods on for all games");
        break;
    }
    case SET_NEXUS: nexusAccount(app); break;
    case SET_HEN:
        loaderRead(&app->hen);
        toast(app, "kaiHEN's status read again");
        break;
    case SET_LOOK:
        app->view = VIEW_LOOK;
        app->look_sel = 0;
        break;
    case SET_LOG:
        app->view = VIEW_LOG;
        app->log_scroll = logCount() > 18 ? logCount() - 18 : 0;
        break;
    case SET_TOUR: {
        modalReset(app, MODAL_MENU, "Tour", "");
        Modal *m = &app->modal;
        static const char *const items[] = {"Welcome tour", "What's new in " KAIMODS_VERSION};
        m->item_count = 2;
        m->items[0] = items[0];
        m->items[1] = items[1];
        m->subs[0] = "What KaiMods does, a page at a time";
        m->subs[1] = "The phone's QR code, one dump button, themes and more";
        m->yes = "Choose";
        m->no = "Cancel";
        if (modalRun(app) == 1)
            tourOpen(app, m->sel == 1 ? TOUR_NEWS : TOUR_WELCOME);
        break;
    }
    case SET_ABOUT: about(app); break;
    case SET_REMOVE: removeAllMods(app); break;
    }
}

// The tab on screen, and what changing to it loads.
static void setTab(App *app, Tab t)
{
    app->tab = t;
    if (app->tab == TAB_SETTINGS)
        loaderRead(&app->hen);
    if (app->tab == TAB_FILES)
        refreshUsb(app);
}

// ---- Touch (touch.h), as on a phone

// Where the lists are on screen (the drawing and the dragging both use these).
#define GAME_CW 188
#define GAME_CH 236
#define GAME_GAP 14
#define GAME_PITCH (GAME_CH + GAME_GAP)
#define GAME_Y (TOP + 58)
#define GAME_VIEW_H (2 * GAME_CH + GAME_GAP)  // Two rows of games.
#define MOD_Y (TOP + 44)
#define MOD_RH 70
#define MOD_GAP 8
#define MOD_PITCH (MOD_RH + MOD_GAP)
#define MOD_ROWS 7
#define MOD_VIEW_H (MOD_ROWS * MOD_PITCH - MOD_GAP)
#define FOLDER_Y (TOP + 80)
#define FOLDER_RH 56
#define FOLDER_GAP 6
#define FOLDER_PITCH (FOLDER_RH + FOLDER_GAP)
#define FOLDER_VIEW_H (FOLDER_ROWS * FOLDER_PITCH - FOLDER_GAP)
#define TEXT_Y (TOP + 88)
#define TEXT_LINE 19
#define LOG_Y (TOP + 84)
#define LOG_LINE 26
#define LOG_ROWS 18

// A button's name on screen ("A", "ZL", "+", "Left") as its key; 0 if none.
static uint64_t buttonKey(const char *name, size_t n)
{
    static const struct {
        const char *name;
        uint64_t key;
    } KEYS[] = {
        {"A", K_A},   {"B", K_B},       {"X", K_X},       {"Y", K_Y},           {"L", K_L},
        {"R", K_R},   {"ZL", K_ZL},     {"ZR", K_ZR},     {"+", K_PLUS},        {"-", K_MINUS},
        {"Up", K_UP}, {"Down", K_DOWN}, {"Left", K_LEFT}, {"Right", K_RIGHT},
    };
    for (size_t i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); i++)
        if (strlen(KEYS[i].name) == n && !strncmp(KEYS[i].name, name, n))
            return KEYS[i].key;
    return 0;
}

// Every button hint drawn (ui.c) can be tapped: it presses its button, with
// room around it for a finger. One for two ("L/R", "Left/Right"): the left
// half presses the first, the right half the second.
static void hintTap(int x, int y, int w, int h, const char *button)
{
    int x0 = x - 8, y0 = y - 10, tw = w + 16, th = h + 20;
    const char *slash = strchr(button, '/');
    if (!slash) {
        uint64_t key = buttonKey(button, strlen(button));
        if (key)
            touchAdd(x0, y0, tw, th, NULL, 0, key);
        return;
    }
    uint64_t first = buttonKey(button, (size_t)(slash - button));
    uint64_t second = buttonKey(slash + 1, strlen(slash + 1));
    int half = tw / 2;
    if (first)
        touchAdd(x0, y0, half, th, NULL, 0, first);
    if (second)
        touchAdd(x0 + half, y0, tw - half, th, NULL, 0, second);
}

static int lastOf(int sel, int count)
{
    return sel < count ? sel : count - 1;
}

// A drag (or the glide after a flick) moved the list in area by dy px. The
// selection stays in view, so the buttons carry on from what's on screen.
static void touchScroll(App *app, int area, int dy)
{
    bool plain = app->modal.kind == MODAL_NONE && !app->task.active;  // No question or task over it.
    Modal *m = &app->modal;
    switch (area) {
    case SCROLL_GAMES:
        if (plain && app->view == VIEW_TABS && app->tab == TAB_GAMES && app->shown_count) {
            int rows = (app->shown_count + GAME_COLS - 1) / GAME_COLS;
            int px = smoothBy(&app->game_scroll, &app->game_px, dy, rows, GAME_PITCH, GAME_GAP, GAME_VIEW_H);
            int row = rowInView(app->game_sel / GAME_COLS, app->game_scroll, px, GAME_PITCH, 2);
            app->game_sel = lastOf(row * GAME_COLS + app->game_sel % GAME_COLS, app->shown_count);
        }
        break;
    case SCROLL_MODS:
        if (plain && app->view == VIEW_GAME && gameRows(app)) {
            int px = smoothBy(&app->mod_top, &app->mod_px, dy, gameRows(app), MOD_PITCH, MOD_GAP, MOD_VIEW_H);
            app->mod_sel = lastOf(rowInView(app->mod_sel, app->mod_top, px, MOD_PITCH, MOD_ROWS), gameRows(app));
        }
        break;
    case SCROLL_STORE:
        if (plain && app->view == VIEW_STORE && app->row_count) {
            storeSmoothBy(app, dy);
            storeKeepSel(app);
        }
        break;
    case SCROLL_FOLDER:
        if (plain && app->view == VIEW_FILES && app->flist.count) {
            int n = app->flist.count;
            int px = smoothBy(&app->files_top, &app->files_px, dy, n, FOLDER_PITCH, FOLDER_GAP, FOLDER_VIEW_H);
            app->files_sel = lastOf(rowInView(app->files_sel, app->files_top, px, FOLDER_PITCH, FOLDER_ROWS), n);
        }
        break;
    case SCROLL_FILES:
        if (plain && app->view == VIEW_MODPAGE && app->profile && app->profile->file_count && !app->page_loading) {
            int n = app->profile->file_count, pitch = MP_FILE_H + MP_FILE_GAP;
            int px = smoothBy(&app->file_top, &app->file_px, dy, n, pitch, MP_FILE_GAP, MP_FILE_ROWS * pitch - MP_FILE_GAP);
            app->file_sel = lastOf(rowInView(app->file_sel, app->file_top, px, pitch, MP_FILE_ROWS), n);
        }
        break;
    case SCROLL_ABOUT:
        if (plain && app->view == VIEW_MODPAGE)
            smoothBy(&app->text_scroll, &app->text_px, dy, app->text_count, MP_LINE_H, 0, aboutRows(app) * MP_LINE_H);
        break;
    case SCROLL_TEXT:
        if (plain && app->view == VIEW_TEXT)
            smoothBy(&app->view_scroll, &app->view_px, dy, app->view_count, TEXT_LINE, 0, TEXT_ROWS * TEXT_LINE);
        break;
    case SCROLL_LOG:
        if (plain && app->view == VIEW_LOG)
            smoothBy(&app->log_scroll, &app->log_px, dy, logCount(), LOG_LINE, 0, LOG_ROWS * LOG_LINE);
        break;
    case SCROLL_OPTIONS:
        if (m->kind == MODAL_OPTIONS && m->plan && m->plan->option_count) {
            int n = m->plan->option_count, rows = n < MODAL_ROWS ? n : MODAL_ROWS;
            int px = smoothBy(&m->top, &m->smooth, dy, n, OPTION_PITCH, 6, rows * OPTION_PITCH - 6);
            m->sel = lastOf(rowInView(m->sel, m->top, px, OPTION_PITCH, rows), n);
        }
        break;
    case SCROLL_CHECKS:
        if (m->kind == MODAL_CHECKS && m->check_count) {
            int n = m->check_count, rows = n < MODAL_ROWS ? n : MODAL_ROWS;
            int px = smoothBy(&m->top, &m->smooth, dy, n, CHECK_PITCH, 6, rows * CHECK_PITCH - 6);
            m->sel = lastOf(rowInView(m->sel, m->top, px, CHECK_PITCH, rows), n);
        }
        break;
    case SCROLL_PICKER:
        if (m->kind == MODAL_PICKER && app->games.count) {
            int n = app->games.count, rows = n < MODAL_ROWS ? n : MODAL_ROWS;
            int px = smoothBy(&m->top, &m->smooth, dy, n, PICKER_PITCH, 6, rows * PICKER_PITCH - 6);
            m->sel = lastOf(rowInView(m->sel, m->top, px, PICKER_PITCH, rows), n);
        }
        break;
    default: break;
    }
    app->dirty = true;
}

static TouchState s_touch;

// ---- Pages that slide: following a finger

#define EDGE 48    // A pan that starts this close to the left edge goes back, on any page.
#define PAGE_Y 64  // Pages slide below the tabs (the picture viewer: the whole screen).

// True if a pan setting off right from x = sx goes back on this page: from
// anywhere where sideways means nothing else, from the left edge elsewhere.
static bool backBySwipe(const App *app, int sx)
{
    switch (app->view) {
    case VIEW_TABS:
    case VIEW_VIEWER:
    case VIEW_TOUR: return false;
    case VIEW_STORE: return sx < EDGE;  // Elsewhere, a swipe changes the site.
    default: return true;
    }
}

// Seconds to finish a slide with remaining px to go, let go moving v px/s
// toward its end, and in *slope that speed as where the curve starts. Like a
// phone's pages: the page carries on at the finger's speed and slows evenly to
// a stop (never faster than the finger, no overshoot, no spring); let go still,
// it eases off and glides in.
static float slideDur(float remaining, float v, float *slope)
{
    float d = 0.2f + 0.22f * remaining / GFX_WIDTH;
    if (v > 0 && remaining > 1.0f && 2.0f * remaining / v < d)
        d = 2.0f * remaining / v;  // Flicked: slowing evenly from the finger's speed.
    if (d < 0.16f)
        d = 0.16f;
    float s = v > 0 && remaining > 1.0f ? v * d / remaining : 0.0f;
    *slope = s > 2.0f ? 2.0f : s;
    return d;
}

#define SLIDE_BUTTON_S 0.3f      // A page a button changed: this long,
#define SLIDE_BUTTON_SLOPE 2.4f  // moving at once, then a long, gentle stop.

static void slideStart(App *app, int kind, float from, float dur, float slope)
{
    Slide *s = &app->slide;
    s->kind = kind;
    s->from = from < 0 ? 0 : from > 1 ? 1 : from;
    s->dur = dur;
    s->slope = slope;
    s->t0 = nowSeconds(app) - 1.0 / 120;  // A frame's head start: the first frame drawn already moves.
    app->dirty = true;
}

// A sideways drag (touch.h's pan): the page follows the finger. On the tabs,
// the tab beside it comes in; let go past a third of the way (or flicked) it
// turns, else it slides back. Elsewhere, dragged right, the page shows the
// one under it, and let go far enough it goes back (B). Reduce motion: no
// following, but a long or quick drag right still goes back. Returns keys.
static uint64_t slidePan(App *app, const TouchEvents *ev)
{
    Slide *s = &app->slide;
    bool plain = app->modal.kind == MODAL_NONE && !app->task.active;
    int W = GFX_WIDTH;
    if (!ev->pan_end) {
        if (s->follow == FOLLOW_NONE) {
            if (!plain || app->calm)
                return 0;
            if (app->view == VIEW_TABS)
                s->follow = FOLLOW_TABS;
            else if (ev->pan_total > 0 && backBySwipe(app, ev->pan_sx))
                s->follow = FOLLOW_BACK;
            else
                return 0;
            s->kind = SLIDE_NONE;  // An animation still going ends where it would.
            s->back_sent = false;
            s->dx = 0;
            s->follow_tab = -1;
            gfxSnapCopy(SNAP_OLD, SNAP_LAST);  // The page as it is now, for going back.
        }
        if (!plain) {
            s->follow = FOLLOW_NONE;  // A question came up.
            return 0;
        }
        int dx = ev->pan_dx;
        if (s->follow == FOLLOW_TABS) {
            int next = (int)app->tab + (dx < 0 ? 1 : -1);
            s->follow_tab = next >= 0 && next < TAB_COUNT ? next : -1;
            if (s->follow_tab < 0)
                dx = dx / 6;  // Nothing there: the page barely gives.
            dx = dx > W ? W : dx < -W ? -W : dx;
        } else {
            dx = dx < 0 ? 0 : dx > W ? W : dx;
        }
        s->dx = dx;
        app->dirty = true;
        return 0;
    }
    // Let go.
    if (s->follow == FOLLOW_NONE) {
        if (plain && app->calm && backBySwipe(app, ev->pan_sx) && (ev->pan_total > W / 3 || ev->swipe > 0))
            return K_B;
        return 0;
    }
    uint64_t keys = 0;
    int dx = s->dx;
    float v = ev->pan_vx;
    if (s->follow == FOLLOW_TABS) {
        bool back_flick = fabsf(v) > 300.0f && (v < 0) != (dx < 0);
        bool flick = fabsf(v) > 500.0f && (v < 0) == (dx < 0);
        float slope;
        if (s->follow_tab >= 0 && dx != 0 && ((abs(dx) > W / 3 && !back_flick) || flick)) {
            s->old_tab = (int)app->tab;
            s->dir = dx < 0 ? 1 : -1;
            setTab(app, (Tab)s->follow_tab);
            s->claimed = true;
            float dur = slideDur((float)(W - abs(dx)), dx < 0 ? -v : v, &slope);
            slideStart(app, SLIDE_PAGER, (float)abs(dx) / W, dur, slope);
        } else {
            s->settle_dx = dx;
            s->settle_tab = s->follow_tab;
            float dur = slideDur((float)abs(dx), dx < 0 ? v : -v, &slope);
            slideStart(app, SLIDE_SETTLE_TABS, 0, dur, slope);
        }
    } else {
        if ((dx > W / 3 && v > -300.0f) || v > 500.0f) {
            keys |= K_B;  // What B does on this page; slideDetect then slides it away (or back).
            s->back_sent = true;
            s->back_vx = v;
            s->from = (float)dx / W;
            s->settle_dx = dx;
        } else {
            s->settle_dx = dx;
            float slope, dur = slideDur((float)dx, -v, &slope);
            slideStart(app, SLIDE_SETTLE_BACK, 0, dur, slope);
        }
    }
    s->follow = FOLLOW_NONE;
    return keys;
}

// Touch, as keys: a tap on a drawn place sets its selection (var) and presses
// its key at once, a drag scrolls the list under the finger (never a tap),
// and a quick sideways swipe turns to the next tab (or picture).
static uint64_t touchKeys(App *app)
{
    int x = 0, y = 0;
    bool was = touchActive(&s_touch);
    bool down = app->plat.touch && app->plat.touch(&x, &y);
    s_touch.calm = app->calm;
    TouchEvents ev = touchFrame(&s_touch, down, x, y, app->plat.now_ns());
    if (was || touchActive(&s_touch))
        app->dirty = true;  // The pressed look follows the finger.
    uint64_t keys = 0;
    if (ev.tap) {
        if (ev.hit.var)
            *ev.hit.var = ev.hit.value;
        keys |= ev.hit.key;
        app->dirty = true;
    }
    if (ev.scroll)
        touchScroll(app, ev.area, ev.scroll);
    bool followed = app->slide.follow != FOLLOW_NONE;  // The page followed the finger: no swipe as well.
    if (ev.pan || ev.pan_end)
        keys |= slidePan(app, &ev);
    if (ev.swipe && !followed && app->modal.kind == MODAL_NONE && !app->task.active) {
        if (app->view == VIEW_TABS)
            keys |= ev.swipe > 0 ? K_L : K_R;
        else if (app->view == VIEW_VIEWER || app->view == VIEW_TOUR)
            keys |= ev.swipe > 0 ? K_LEFT : K_RIGHT;
        else if (app->view == VIEW_STORE && ev.pan_sx >= EDGE)
            keys |= ev.swipe > 0 ? K_L : K_R;  // The site beside it.
    }
    return keys;
}

// ---- Settings > Themes

enum { LOOK_THEME, LOOK_MODE, LOOK_MOTION, LOOK_COUNT };

static void updateLook(App *app, uint64_t keys)
{
    if (keys & K_UP)
        moveSel(&app->look_sel, LOOK_COUNT, -1);
    if (keys & K_DOWN)
        moveSel(&app->look_sel, LOOK_COUNT, 1);
    int step = (keys & K_RIGHT) ? 1 : (keys & K_LEFT) ? -1 : 0;
    bool changed = false;
    if (app->theme_tap) {  // A theme tapped: that one.
        app->look_sel = LOOK_THEME;
        changed = app->palette != app->theme_tap - 1;
        app->palette = app->theme_tap - 1;
        app->theme_tap = 0;
        keys &= ~(uint64_t)K_A;
    }
    if (step) {
        switch (app->look_sel) {
        case LOOK_THEME: {  // Left and right go through them (and stop at the ends).
            int to = app->palette + step;
            if (to >= 0 && to < UI_THEMES) {
                app->palette = to;
                changed = true;
            }
            break;
        }
        case LOOK_MODE:
            changed = app->light != (step > 0);
            app->light = step > 0;  // Left dark, right light.
            break;
        case LOOK_MOTION:
            changed = app->calm != (step > 0);
            app->calm = step > 0;  // Left full, right reduced.
            break;
        default: break;
        }
    }
    if (keys & K_A) {
        switch (app->look_sel) {
        case LOOK_THEME:
            app->palette = (app->palette + 1) % UI_THEMES;
            changed = true;
            break;
        case LOOK_MODE:
            app->light = !app->light;
            changed = true;
            break;
        case LOOK_MOTION:
            app->calm = !app->calm;
            changed = true;
            break;
        default: break;
        }
    }
    if (changed) {
        applyLook(app);
        saveLook(app);
    }
    if (keys & K_B)
        app->view = VIEW_TABS;
}

// ---- The tour: what KaiMods does, a page at a time

#define TOUR_PAGES_MAX 5
#define TOUR_POINTS 5
#define TOUR_LOGO ((Icon)-1)  // A page's picture: the K instead of an icon.

// A point starting "1. " is a step: drawn with its number in a circle.
typedef struct {
    Icon icon;
    const char *title, *lead, *points[TOUR_POINTS];
} TourPage;

typedef struct {
    const TourPage *pages;
    int count;
    const char *last;  // The last page's A.
} Tour;

// The first start's.
static const TourPage WELCOME[] = {
    {TOUR_LOGO,
     "Welcome to KaiMods",
     "Find mods for your games, install them, and turn them on or off. All on your Switch.",
     {"Games: pick a game to see its mods and get new ones.",
      "Files: your SD card, a USB drive, your screenshots, and your phone.",
      "Settings: your Nexus Mods account, themes, and more."}},
    {ICON_GAMES,
     "Getting mods",
     "Mods are added when the game starts. Your game itself is never changed.",
     {"1. Pick a game, then press Y for Get mods.",
      "2. Green means the mod works. Red tells you why it won't.",
      "3. Press A to install it.",
      "You can turn a mod off or delete it any time."}},
    {ICON_DUMP,
     "Dumping a game",
     "Dumping saves a list of your game's files, so KaiMods can check that each mod fits your version. "
     "It does not copy the game.",
     {"1. Hold R and start the game. The homebrew menu opens.",
      "2. Open KaiMods, pick the game, press ZR and pick Quick dump.",
      "3. When the game says Ready to mod, you're done.",
      "If the game updates, it says Dump again. Do the same steps."}},
    {ICON_PHONE,
     "Mods from your phone",
     "No typing and no SD card: a QR code connects your phone. It needs the same Wi-Fi as your Switch.",
     {"1. Open a mod in Get mods and press Y. A QR code shows up.",
      "2. Scan it with your phone's camera. Tap Open and download the file.",
      "3. Tap Send. The mod installs on your Switch by itself.",
      "Works with Nexus Mods too, without Premium (a free account).",
      "From a PC: plug in a USB cable, or use the FTP address at the top left."}},
};

// Once after an update (settings.ini news= the version last shown): what changed.
static const TourPage NEWS[] = {
    {TOUR_LOGO,
     "What's new in " KAIMODS_VERSION,
     "KaiMods was updated. Here's what changed, in a few pages.",
     {"Mods from your phone with a QR code: no typing.",
      "One dump button, with a menu and file picking.",
      "Themes: Mario, Zelda and Pok\u00e9mon colours.",
      "The right stick scrolls, and other small changes."}},
    {ICON_PHONE,
     "Mods from your phone",
     "A QR code connects your phone: no typing, no SD card. It needs the same Wi-Fi as your Switch.",
     {"1. Open a mod in Get mods and press Y.",
      "2. Scan the code with your phone. Tap Open and download the file.",
      "3. Tap Send. The mod installs on your Switch by itself.",
      "Nexus Mods works too, with a free account (no Premium)."}},
    {ICON_DUMP,
     "One dump button",
     "Press ZR on a game: every way to dump it is in one menu.",
     {"Quick dump: what making mods needs, and a guide.",
      "Every game file, or Pick files: tick folders and files from a list.",
      "Code of several games: tick them, and they're dumped one after another.",
      "A game's files need it running: start it holding R."}},
    {ICON_GALLERY,
     "Themes",
     "Settings, Themes: pick your colours. Each one has a dark and a light mode.",
     {"Plain: black, white and gray.",
      "Mario: red, blue and coin yellow.",
      "Zelda: Hylian gold and forest green.",
      "Pok\u00e9mon: yellow, blue and red."}},
    {ICON_TOOLS,
     "And a few more",
     "Small things that make KaiMods easier to use.",
     {"The right stick scrolls lists, pages and text (ZL and ZR no longer do).",
      "Settings, Remove all mods: deletes every mod at once (it asks first).",
      "The phone page keeps working after the Switch sleeps or the Wi-Fi drops.",
      "The version is now by the name, at the top left."}},
};

static const Tour TOURS[2] = {
    {WELCOME, (int)(sizeof(WELCOME) / sizeof(WELCOME[0])), "Start"},
    {NEWS, (int)(sizeof(NEWS) / sizeof(NEWS[0])), "Done"},
};

static const Tour *tourNow(const App *app)
{
    return &TOURS[app->tour_set == TOUR_NEWS ? TOUR_NEWS : TOUR_WELCOME];
}

static void tourOpen(App *app, int set)
{
    app->tour_set = set;
    app->tour_page = 0;
    app->view = VIEW_TOUR;
}

// Finished or skipped: back to the tabs (it was kept as seen when it first showed).
static void tourDone(App *app)
{
    app->view = VIEW_TABS;
}

static void updateTour(App *app, uint64_t keys)
{
    int last = tourNow(app)->count - 1;
    if (app->tour_tap) {  // A dot was tapped: its page.
        app->tour_page = app->tour_tap - 1;
        app->tour_tap = 0;
    }
    if (app->tour_page < 0 || app->tour_page > last)
        app->tour_page = 0;
    if ((keys & K_PLUS) || ((keys & K_A) && app->tour_page == last)) {
        tourDone(app);
        return;
    }
    if ((keys & (K_A | K_RIGHT)) && app->tour_page < last)
        app->tour_page++;
    else if ((keys & (K_B | K_LEFT)) && app->tour_page > 0)
        app->tour_page--;
}

// Leaves whatever page is open for the tabs, tidied as B would leave it
// (a mod's page's requests dropped, a game's count of mods brought up to date).
static void leavePage(App *app)
{
    if (app->view == VIEW_VIEWER) {
        if (app->viewer_web) {
            app->viewer_web = false;
            imageWebDropLarge(gfxImageChanged);
            app->view = VIEW_MODPAGE;
        } else {
            imageFree(&app->viewer);
            app->viewer_file = false;
        }
    }
    if (app->view == VIEW_MODPAGE) {
        app->page_loading = app->page_text_loading = false;  // Its answer, if it comes, is thrown away.
        app->job_gen++;
        jobCancelRunning();
        app->view = VIEW_STORE;
    }
    if (app->view == VIEW_STORE)
        app->view = app->store_back;
    if (app->view == VIEW_GAME && app->game)
        countMods(app, app->game);
    app->view = VIEW_TABS;
}

bool appUpdate(App *app, uint64_t keys)
{
    app->t = nowSeconds(app);
    keys |= touchKeys(app);
    if (keys && g_mods_load.running)
        modsLoadTake(app, true);  // What a press does may use the game's mods: they're read first.
    // A mod file that came in, once nothing else is asked or going on (and no page is moving).
    if (app->arrived[0] && app->modal.kind == MODAL_NONE && !app->task.active && app->slide.kind == SLIDE_NONE &&
        app->slide.follow == FOLLOW_NONE && !app->pc.verb[0] && !app->phone.verb[0]) {
        offerArrived(app);
        return true;
    }
    if (app->logo_pick) {  // The K at the top left: back to the Homebrew Menu, as + on the tabs.
        app->logo_pick = 0;
        logLine("the K was tapped: closing");
        return false;
    }
    if (app->tab_pick || app->top_pick) {
        // A tab, or L or R at the top, tapped: that tab (or the one beside), from any page.
        int t = app->tab_pick ? app->tab_pick - 1
                              : ((int)app->tab + (app->top_pick == 2 ? 1 : -1) + TAB_COUNT) % TAB_COUNT;
        app->tab_pick = app->top_pick = 0;
        leavePage(app);
        setTab(app, (Tab)t);
        app->dirty = true;
        return true;
    }
    if (keys & K_QUIT)
        return false;
    if (keys)
        app->dirty = true;
    if (app->view == VIEW_TABS && (keys & K_PLUS))
        return false;
    if (app->view == VIEW_TABS && (keys & (K_L | K_R))) {
        int t = (int)app->tab + ((keys & K_R) ? 1 : -1);
        setTab(app, (Tab)((t + TAB_COUNT) % TAB_COUNT));
        return true;
    }
    switch (app->view) {
    case VIEW_GAME: updateGame(app, keys); break;
    case VIEW_STORE: updateStore(app, keys); break;
    case VIEW_MODPAGE: updateModPage(app, keys); break;
    case VIEW_VIEWER: updateViewer(app, keys); break;
    case VIEW_FILES: updateFolder(app, keys); break;
    case VIEW_TEXT: updateText(app, keys); break;
    case VIEW_LOOK: updateLook(app, keys); break;
    case VIEW_PHONE: updatePhone(app, keys); break;
    case VIEW_TOUR: updateTour(app, keys); break;
    case VIEW_LOG:
        if (keys & K_UP && app->log_scroll > 0)
            app->log_scroll--;
        if (keys & K_DOWN && app->log_scroll + 18 < logCount())
            app->log_scroll++;
        if (keys & K_RUP)  // The right stick: a few lines at a time.
            app->log_scroll = app->log_scroll > 3 ? app->log_scroll - 3 : 0;
        if (keys & K_RDOWN)
            app->log_scroll = app->log_scroll + 3 + 18 < logCount() ? app->log_scroll + 3
                              : logCount() > 18                     ? logCount() - 18
                                                                    : 0;
        if (keys & K_B)
            app->view = VIEW_TABS;
        break;
    default:
        switch (app->tab) {
        case TAB_GAMES: updateGames(app, keys); break;
        case TAB_FILES: updateFiles(app, keys); break;
        case TAB_SETTINGS: updateSettings(app, keys); break;
        default: break;
        }
    }
    return true;
}

bool appWantsDraw(App *app)
{
    app->t = nowSeconds(app);
    if (imageWebPoll())
        app->dirty = true;
    modsLoadTake(app, false);  // A game's mods, read in the background, go on its page.
    if (jobPoll(app))
        app->dirty = true;
    // Get mods: verdicts coming in move mods between the areas, and more
    // pages come by themselves while few mods that work have turned up.
    if (app->view == VIEW_STORE) {
        if (app->rows_changes != checkerChanges()) {
            buildRows(app);
            app->dirty = true;
        }
        autoMore(app);
        Feed *f = feedOf(app);
        bool checking = false;
        for (int i = 0; i < app->row_count && !checking; i++)
            checking = app->rows[i].kind == ROW_HEADER && app->rows[i].area == AREA_CHECKING;
        if ((f && f->loading) || checking)
            app->dirty = true;  // Spinners turn.
    }
    if (app->view == VIEW_MODPAGE && (app->page_loading || app->page_text_loading))
        app->dirty = true;
    if (app->toast[0] && app->t > app->toast_until) {
        app->toast[0] = '\0';
        app->dirty = true;
    }
    if (app->task.active)
        app->dirty = true;
    // External Storage coming and going.
    if (usbPoll()) {
        int before = app->usb_count;
        refreshUsb(app);
        bool on_usb = !strncmp(app->place_root, "ums", 3);
        bool here = app->view == VIEW_FILES || app->view == VIEW_TEXT || (app->view == VIEW_VIEWER && app->viewer_file);
        if (on_usb && here && !usbDriveOf(app->place_root, NULL)) {
            imageFree(&app->viewer);
            app->view = VIEW_TABS;
            toast(app, "External Storage was unplugged");
        } else if (app->usb_count > before) {
            toast(app, "External Storage ready: %s", app->usb[0].name);
        }
        pcDrivesChanged(app);
        ftpSetMounts(app);
    }
    pcPoll(app);
    // The transfer overlay: while data moves over the cable, and a moment after.
    bool shown = app->pc_on && app->pc.connected &&
                 xferWatch(&app->xfer_watch, app->pc.verb, app->pc.file, app->pc.done, app->t);
    if (shown != app->xfer_shown) {
        app->xfer_shown = shown;
        app->dirty = true;
    }
    ftpPoll(app);
    phonePoll(app);
    // The network can come and go (or come late): the address at the top follows
    // it, and when it's back, FTP and the phone page listen on new sockets (after
    // sleep or a Wi-Fi drop the old ones can be dead).
    if (app->ftp_on && app->t - app->ftp_checked > 2.0 && ftpReadAddress(app)) {
        app->dirty = true;
        if (app->ftp_ip[0]) {
            ftpdRelisten();
            phoneRelisten();
        }
    }
    return app->dirty;
}

// ---------------------------------------------------------------- drawing

static const char *const TAB_NAMES[TAB_COUNT] = {"Games", "Files", "Settings"};
static const Icon TAB_ICONS[TAB_COUNT] = {ICON_GAMES, ICON_FOLDER, ICON_TOOLS};

// The bar at the top. tab_pos: where the picked tab's highlight is (a tab's
// index, or between two while the pages slide).
static void drawTopBarAt(App *app, float tab_pos)
{
    // The logo: a tile with a K. A tap on it closes KaiMods (back to the Homebrew Menu).
    gfxFillRoundRect(LEFT, 20, 34, 34, 10, C_ACCENT);
    fontDrawCentered(FONT_BOLD, 22, LEFT + 17, 37, "K", C_ON_ACCENT);
    touchAdd(LEFT - 8, 12, 50, 50, &app->logo_pick, 1, 0);
    // The name and its version ("KaiMods v1.0.3"); when it was built is in
    // Settings, About and the log.
    fontDrawMiddle(FONT_BOLD, 24, LEFT + 46, 37, KAIMODS_NAME, C_TEXT);
    int title_end = LEFT + 46 + fontTextWidth(FONT_BOLD, 24, KAIMODS_NAME) + 8;
    static const char version[] = "v" KAIMODS_VERSION;
    fontDrawMiddle(FONT_REGULAR, 15, title_end, 40, version, C_TEXT3);
    title_end += fontTextWidth(FONT_REGULAR, 15, version);
    // FTP's address, by the name.
    if (app->ftp_on) {
        char ftp[80];
        if (app->ftp_ip[0])
            snprintf(ftp, sizeof(ftp), "FTP %s:%d", app->ftp_ip, FTP_PORT);
        else
            snprintf(ftp, sizeof(ftp), "FTP: no network");
        int fx = title_end + 22;
        gfxFillCircle(fx, 37, 4, app->ftp_ip[0] ? (ftpdClients() > 0 ? C_ACCENT : C_ON) : C_TEXT3);
        fontDrawMiddle(FONT_REGULAR, 14, fx + 10, 37, ftp, C_TEXT2);
    }
    // Tabs, centered.
    int widths[TAB_COUNT], xs[TAB_COUNT], total = 0;
    for (int i = 0; i < TAB_COUNT; i++) {
        widths[i] = fontTextWidth(FONT_BOLD, 16, TAB_NAMES[i]) + 58;
        total += widths[i];
    }
    int x = (GFX_WIDTH - total) / 2;
    for (int i = 0; i < TAB_COUNT; i++)
        xs[i] = i ? xs[i - 1] + widths[i - 1] : x;
    bool tabs = app->view == VIEW_TABS;
    gfxFillRoundRect(x - 44, 17, total + 88, 40, 20, C_TOP_BAR);
    uiSetHintTap(NULL);  // Their taps are the pill's ends, below (the buttons mean other things on some pages).
    uiHint(x - 38, 25, "L", "");
    uiHint(x + total + 12, 25, "R", "");
    uiSetHintTap(hintTap);
    // L and R, and the tabs' names, answer a tap on every page: the tab beside, or that tab.
    touchAdd(x - 50, 10, 50, 54, &app->top_pick, 1, 0);
    touchAdd(x + total, 10, 50, 54, &app->top_pick, 2, 0);
    tab_pos = tab_pos < 0 ? 0 : tab_pos > TAB_COUNT - 1 ? (float)(TAB_COUNT - 1) : tab_pos;
    int t0 = (int)tab_pos, t1 = t0 + 1 < TAB_COUNT ? t0 + 1 : t0;
    float f = tab_pos - (float)t0;
    int hx = xs[t0] + (int)lroundf((float)(xs[t1] - xs[t0]) * f);
    int hw = widths[t0] + (int)lroundf((float)(widths[t1] - widths[t0]) * f);
    gfxFillRoundRect(hx + 2, 21, hw - 4, 32, 16, tabs ? C_ACCENT : C_SURFACE2);
    for (int i = 0; i < TAB_COUNT; i++) {
        touchAdd(xs[i], 10, widths[i], 54, &app->tab_pick, i + 1, 0);
        // The icon and the name each take the pill's ink while the pill is under them.
        int label_w = fontTextWidth(FONT_BOLD, 16, TAB_NAMES[i]);
        bool icon_on = xs[i] + 24 >= hx && xs[i] + 24 < hx + hw;
        bool name_on = xs[i] + 40 + label_w / 2 >= hx && xs[i] + 40 + label_w / 2 < hx + hw;
        uiIcon(TAB_ICONS[i], (float)xs[i] + 24, 37, 16, icon_on ? (tabs ? C_ON_ACCENT : C_TEXT) : C_TEXT2);
        fontDrawMiddle(FONT_BOLD, 16, xs[i] + 40, 37, TAB_NAMES[i], name_on ? (tabs ? C_ON_ACCENT : C_TEXT) : C_TEXT2);
    }
    // The PC, right, while one is connected: what it's copying.
    if (app->pc.connected) {
        char pc[80];
        if (app->pc.verb[0] && app->pc.total > 0)
            snprintf(pc, sizeof(pc), "PC: %s %d%%", app->pc.verb,
                     (int)(app->pc.done * 100 / app->pc.total));
        else if (app->pc.verb[0])
            snprintf(pc, sizeof(pc), "PC: %s", app->pc.verb);
        else
            snprintf(pc, sizeof(pc), "PC connected");
        int w = fontTextWidth(FONT_REGULAR, 14, pc);
        int fx = RIGHT - w;
        gfxFillCircle(fx - 12, 37, 5, app->pc.verb[0] ? C_ACCENT : C_ON);
        fontDrawMiddle(FONT_REGULAR, 14, fx, 37, pc, C_TEXT2);
    }
}

static void drawTopBar(App *app)
{
    drawTopBarAt(app, (float)app->tab);
}

static void drawBottomStatus(App *app)
{
    gfxFillRect(0, GFX_HEIGHT - 48, GFX_WIDTH, 1, C_OUTLINE);
    char text[160];
    snprintf(text, sizeof(text), "kaiHEN mod loader: %s", app->hen.loader);
    gfxFillCircle(LEFT + 5, GFX_HEIGHT - 24, 5, app->hen.loader_ok ? C_ON : app->hen.disabled_file ? C_WARN : C_TEXT3);
    fontDrawMiddle(FONT_REGULAR, 14, LEFT + 18, GFX_HEIGHT - 24, text, C_TEXT2);
}

static void drawEmpty(int y, Icon icon, const char *title, const char *text)
{
    uiIcon(icon, GFX_WIDTH / 2, (float)y, 56, C_TEXT3);
    int w = fontTextWidth(FONT_BOLD, UI_H2, title);
    fontDraw(FONT_BOLD, UI_H2, (GFX_WIDTH - w) / 2, y + 48, title, C_TEXT);
    // Each line centered.
    static char lines[8][256];
    int n = uiWrap(FONT_REGULAR, 16, text, 640, lines, 8);
    for (int i = 0; i < n; i++) {
        int lw = fontTextWidth(FONT_REGULAR, 16, lines[i]);
        fontDraw(FONT_REGULAR, 16, (GFX_WIDTH - lw) / 2, y + 88 + i * 24, lines[i], C_TEXT2);
    }
}

// A pill with a button glyph, right-aligned at right; returns its left edge.
static int drawPill(int right, int y, const char *button, const char *label, bool strong)
{
    int w = uiHintWidth(button, label) + 28;
    int x = right - w;
    gfxFillRoundRect(x, y, w, 38, 19, strong ? C_ACCENT_DIM : C_SURFACE);
    touchAdd(x, y - 4, w, 46, NULL, 0, buttonKey(button, strlen(button)));  // The whole pill presses it.
    uiHint(x + 14, y + 7, button, label);
    return x;
}

// The dumped mark on a game's box: the strongest shade when it's ready for
// modding, a softer grey when it needs dumping again.
static void drawDumpMark(int x, int y, bool ready)
{
    const char *mark = ready ? "Ready to mod" : "Dump again";
    Color fill = ready ? C_ON : C_WARN;
    Color ink = ready ? C_ON_INK : uiInkOn(C_WARN);
    int mw = fontTextWidth(FONT_BOLD, 13, mark) + 40;
    gfxFillRoundRect(x, y, mw, 26, 13, fill);
    uiIcon(ready ? ICON_CHECK : ICON_DUMP, (float)x + 14, (float)y + 13, 13, ink);
    fontDrawMiddle(FONT_BOLD, 13, x + 26, (float)y + 13, mark, ink);
}

static void drawGames(App *app)
{
    drawTitle("Your games", NULL);
    if (!app->games.count) {
        drawEmpty(320, ICON_GAMES, "No games found",
                  "KaiMods lists the games installed on the console and the SD card, and the cartridge in the slot.");
        return;
    }
    // The filter (ZL), top right: what it lets through.
    {
        bool on = gamesFiltered(app);
        char label[64];
        if (on)
            snprintf(label, sizeof(label), "Filter  ·  %d of %d", app->shown_count, app->games.count);
        else
            snprintf(label, sizeof(label), "Filter");
        int px = drawPill(RIGHT, TOP - 2, "ZL", label, on);
        char what[200] = "";
        size_t at = 0;
        const char *parts[7] = {app->gf_name[0] ? app->gf_name : NULL,
                                app->gf_system ? GF_SYSTEM[app->gf_system] : NULL,
                                app->gf_dlc ? GF_DLC[app->gf_dlc] : NULL,
                                app->gf_dump ? GF_DUMP[app->gf_dump] : NULL,
                                app->gf_version ? GF_VERSION[app->gf_version] : NULL,
                                app->gf_mods ? GF_MODS[app->gf_mods] : NULL,
                                app->gf_sort ? GF_SORT[app->gf_sort] : NULL};
        for (int i = 0; i < 7; i++)
            if (parts[i] && at < sizeof(what))
                at += (size_t)snprintf(what + at, sizeof(what) - at, i == 0 ? "%s\"%s\"" : "%s%s",
                                       at ? "  ·  " : "", parts[i]);
        int tx = LEFT + fontTextWidth(FONT_BOLD, UI_TITLE, "Your games") + 24;
        if (what[0] && px - 16 > tx)
            fontDrawClipped(FONT_REGULAR, 15, tx, TOP + 8, px - 16 - tx, what, C_TEXT2);
    }
    if (!app->shown_count) {
        drawEmpty(320, ICON_SEARCH, "No games match the filter",
                  "Press ZL to change it, then X there to clear it.");
        const char *hints[] = {"ZL", "Filter", "+", "Exit"};
        uiHints(hints, 2);
        return;
    }
    int cw = GAME_CW, ch = GAME_CH, gap = GAME_GAP;
    int y0 = GAME_Y;
    int rows = (app->shown_count + GAME_COLS - 1) / GAME_COLS;
    int px = smoothBy(&app->game_scroll, &app->game_px, 0, rows, GAME_PITCH, GAME_GAP, GAME_VIEW_H);
    // Two rows, and a third partly while a drag has the list between rows.
    touchScrollArea(0, y0, GFX_WIDTH, GAME_VIEW_H, SCROLL_GAMES);
    gfxSetClip(0, y0 - RING_PAD, GFX_WIDTH, GAME_VIEW_H + 2 * RING_PAD);
    touchClip(0, y0, GFX_WIDTH, GAME_VIEW_H);
    for (int i = app->game_scroll * GAME_COLS; i < app->shown_count && i < (app->game_scroll + 3) * GAME_COLS; i++) {
        Game *g = &app->games.items[app->shown[i]];
        int col = i % GAME_COLS, row = i / GAME_COLS - app->game_scroll;
        int x = LEFT + col * (cw + gap), y = y0 + row * (ch + gap) - px;
        if (y >= y0 + GAME_VIEW_H)
            break;
        bool sel = i == app->game_sel;
        uiCardColored(x, y, cw, ch, sel, C_GAME_BOX, C_GAME_BOX_SEL);
        touchAdd(x, y, cw, ch, &app->game_sel, i, K_A);
        drawGameIcon(g, x + 12, y + 12, 164, 12);
        if (g->dlc_count)  // DLC, on the icon's corner.
            uiChip(x + cw - 18 - uiChipWidth("DLC"), y + 146, "DLC", C_INFO, C_INFO_DIM);
        if (g->dump_state != DUMP_STATE_NONE)
            drawDumpMark(x + 18, y + 18, g->dump_state == DUMP_STATE_READY);
        fontDrawClipped(FONT_BOLD, 16, x + 12, y + 184, cw - 24, g->name, C_TEXT);
        int cx = x + 12;
        if (g->mods_on) {
            char chip[32];
            snprintf(chip, sizeof(chip), "%d on", g->mods_on);
            cx += uiChip(cx, y + 204, chip, C_ON, C_ON_DIM) + 6;
        } else if (g->mods_total) {
            char chip[32];
            snprintf(chip, sizeof(chip), "%d mod%s", g->mods_total, g->mods_total == 1 ? "" : "s");
            cx += uiChip(cx, y + 204, chip, C_TEXT2, C_SURFACE2) + 6;
        }
        if (g->running)
            uiChip(cx, y + 204, "Running", C_ACCENT, C_ACCENT_DIM);
        else if (g->version[0])
            fontDrawMiddle(FONT_REGULAR, 13, cx + 2, (float)y + 216, g->version, C_TEXT3);
    }
    gfxResetClip();
    touchClipOff();
    if (rows > 2) {
        // A scroll mark on the right.
        int track = 2 * ch + gap;
        int h = track * 2 / rows;
        int top = y0 + (track - h) * (app->game_scroll * GAME_PITCH + px) / ((rows - 2) * GAME_PITCH);
        gfxFillRoundRect(RIGHT + 10, top, 4, h, 2, C_OUTLINE);
    }
    const char *hints[] = {"A", "Open", "Y", "Get mods", "ZR", "Dump", "ZL", "Filter", "+", "Exit"};
    uiHints(hints, 5);
}

// One of the game page's buttons: an icon, a label and the button that does it.
static void actionButton(int x, int y, int w, Icon icon, const char *label, const char *button)
{
    gfxFillRoundRect(x, y, w, 52, 14, C_SURFACE);
    touchAdd(x, y, w, 52, NULL, 0, buttonKey(button, strlen(button)));  // Tapped anywhere, it does it.
    gfxFillRoundRect(x + 10, y + 8, 36, 36, 10, C_ACCENT_DIM);
    uiIcon(icon, (float)x + 28, (float)y + 26, 18, C_ACCENT);
    fontDrawMiddle(FONT_BOLD, 17, x + 58, (float)y + 26, label, C_TEXT);
    int hw = uiHintWidth(button, "");
    uiHint(x + w - 14 - hw, y + 11, button, "");
}

// What the game's dump says about it: whether Get mods checks mods against
// the player's own files.
static void dumpCard(int x, int y, int w, const Game *g, const DumpInfo *d)
{
    Icon icon = ICON_DUMP;
    Color color = C_TEXT2, dim = C_SURFACE2;
    char title[80], sub[160];
    if (d->data_version[0] && !strcmp(d->data_version, g->version)) {
        icon = ICON_CHECK;
        color = C_ON;
        dim = C_ON_DIM;
        snprintf(title, sizeof(title), dumpStateOf(g, d) == DUMP_STATE_READY ? "Ready to mod" : "Checked against your game");
        char count[24];
        uiCount(count, sizeof(count), d->data_files);
        snprintf(sub, sizeof(sub), "Mods are checked against your %s files (%s)", g->version, count);
    } else if (d->data_version[0]) {
        icon = ICON_WARN;
        color = C_WARN;
        dim = C_WARN_DIM;
        snprintf(title, sizeof(title), "Dumped for version %s", d->data_version);
        snprintf(sub, sizeof(sub), "Updated to %s: press ZR to dump it again", versionOf(g));
    } else {
        snprintf(title, sizeof(title), "Not dumped yet");
        snprintf(sub, sizeof(sub), "Press ZR to dump it for modding");
    }
    gfxFillRoundRect(x, y, w, 74, 14, C_SURFACE);
    touchAdd(x, y, w, 74, NULL, 0, K_ZR);  // A tap dumps it (ZR).
    gfxFillRoundRect(x + 10, y + 10, 36, 36, 10, dim);
    uiIcon(icon, (float)x + 28, (float)y + 28, 18, color);
    fontDrawClipped(FONT_BOLD, 16, x + 58, y + 12, w - 70, title, C_TEXT);
    uiText(FONT_REGULAR, 13, x + 58, y + 34, w - 70, 17, 2, sub, C_TEXT3);
}

static void drawGamePage(App *app)
{
    Game *g = app->game;
    // Left: the game and what can be done with it.
    int lw = 330;
    drawGameIcon(g, LEFT, TOP, 176, 20);
    int n = uiText(FONT_BOLD, 22, LEFT, TOP + 190, lw, 28, 2, g->name, C_TEXT);
    int y = TOP + 190 + n * 28 + 8;
    char line[200];
    char dlc[32] = "";
    if (g->dlc_count)
        snprintf(dlc, sizeof(dlc), "  ·  %d DLC", g->dlc_count);
    snprintf(line, sizeof(line), "Version %s  ·  %s%s%s", versionOf(g),
             g->switch2 ? "Switch 2" : g->s2_edition ? "Switch 1 + S2 Edition" : "Switch 1", dlc,
             g->on_card ? "  ·  cartridge" : "");
    fontDrawClipped(FONT_REGULAR, 15, LEFT, y, lw, line, C_TEXT2);
    y += 34;
    actionButton(LEFT, y, lw, ICON_DOWNLOAD, "Get mods", "Y");
    y += 62;
    dumpCard(LEFT, y, lw, g, &app->game_dump);
    y += 84;
    bool last = app->hen.last_folder[0] && !strcasecmp(app->hen.last_folder, g->folder);
    if (g->running) {
        gfxFillRoundRect(LEFT, y - 6, lw, 52, 12, C_INFO_DIM);
        uiIcon(ICON_PLAY, LEFT + 18, (float)y + 20, 14, C_INFO);
        uiText(FONT_REGULAR, 13, LEFT + 34, y, lw - 44, 18, 2,
               "Running now: changes to its mods apply the next time you start it.", C_TEXT);
        y += 58;
    }
    if (!app->hen.loader_ok) {
        uiIcon(ICON_WARN, LEFT + 9, (float)y + 10, 16, C_WARN);
        uiText(FONT_REGULAR, 14, LEFT + 26, y, lw - 26, 20, 2, "kaiHEN's mod loader isn't ready: see Settings.",
               C_WARN);
    } else if (last && app->hen.last_applied) {
        uiIcon(ICON_CHECK, LEFT + 9, (float)y + 10, 16, C_ON);
        uiText(FONT_REGULAR, 14, LEFT + 26, y, lw - 26, 20, 2, "kaiHEN applied mods at its last launch.", C_TEXT2);
    }
    snprintf(line, sizeof(line), "Mod folder  %s", g->folder);
    fontDrawClipped(FONT_REGULAR, 13, LEFT, BOTTOM - 16, lw, line, C_TEXT3);

    // Right: its mods.
    int x0 = 410, w = RIGHT - x0;
    int on = 0;
    for (int i = 0; i < app->mods.count; i++)
        on += app->mods.items[i].state == MOD_ON || app->mods.items[i].state == MOD_PARTIAL;
    fontDraw(FONT_BOLD, UI_H2, x0, TOP, "Mods", C_TEXT);
    if (app->mods.count) {
        char head[64];
        snprintf(head, sizeof(head), "%d of %d on", on, app->mods.count);
        fontDrawMiddle(FONT_REGULAR, 15, x0 + 70, TOP + 15, head, C_TEXT3);
    }
    int rows = gameRows(app);
    if (!rows && !app->mods_loading) {
        gfxFillRoundRect(x0, TOP + 44, w, 200, 18, C_SURFACE);
        uiIcon(ICON_DOWNLOAD, (float)x0 + w / 2, (float)TOP + 100, 40, C_TEXT3);
        const char *t = "No mods yet";
        fontDraw(FONT_BOLD, 20, x0 + (w - fontTextWidth(FONT_BOLD, 20, t)) / 2, TOP + 134, t, C_TEXT);
        const char *s = "Press Y to find mods for this game.";
        fontDraw(FONT_REGULAR, 16, x0 + (w - fontTextWidth(FONT_REGULAR, 16, s)) / 2, TOP + 170, s, C_TEXT2);
    }
    int rh = MOD_RH, gap = MOD_GAP;
    int px = smoothBy(&app->mod_top, &app->mod_px, 0, rows, MOD_PITCH, MOD_GAP, MOD_VIEW_H);
    int ry = MOD_Y - px;
    touchScrollArea(x0, MOD_Y, w + 20, MOD_VIEW_H, SCROLL_MODS);
    gfxSetClip(0, MOD_Y - RING_PAD, GFX_WIDTH, MOD_VIEW_H + 2 * RING_PAD);
    touchClip(0, MOD_Y, GFX_WIDTH, MOD_VIEW_H);
    for (int i = app->mod_top; i < rows && ry < MOD_Y + MOD_VIEW_H; i++) {
        bool sel = i == app->mod_sel;
        uiCard(x0, ry, w, rh, sel);
        // A tap on a mod opens its details; on its switch (or Finish), turns
        // it on or off. Files added by hand: taken over.
        touchAdd(x0, ry, w, rh, &app->mod_sel, i, i == app->mods.count ? K_A : K_X);
        if (i < app->mods.count)
            touchAdd(RIGHT - 120, ry, 120, rh, &app->mod_sel, i, K_A);
        if (i == app->mods.count) {
            uiIcon(ICON_FOLDER, (float)x0 + 32, (float)ry + rh / 2, 22, C_INFO);
            char t[160];
            int files = app->unmanaged.files, patches = app->unmanaged_patches.count;
            if (files && patches)
                snprintf(t, sizeof(t), "%d file%s and %d code patch%s added by hand", files, files == 1 ? "" : "s",
                         patches, patches == 1 ? "" : "es");
            else if (patches)
                snprintf(t, sizeof(t), "%d code patch%s added by hand", patches, patches == 1 ? "" : "es");
            else
                snprintf(t, sizeof(t), "%d file%s added by hand", files, files == 1 ? "" : "s");
            fontDraw(FONT_BOLD, 17, x0 + 60, ry + 12, t, C_TEXT);
            fontDrawClipped(FONT_REGULAR, 14, x0 + 60, ry + 40, w - 84,
                            "In kaiHEN's folders but in no mod. A: let KaiMods manage them.", C_TEXT2);
        } else {
            Mod *m = &app->mods.items[i];
            bool active = m->state == MOD_ON || m->state == MOD_PARTIAL;
            if (active)
                gfxFillRoundRect(x0 + 8, ry + 14, 4, rh - 28, 2, C_ON);
            int tw = w - 130;
            int nx = x0 + 24;
            fontDrawClipped(FONT_BOLD, 17, nx, ry + 12, tw, m->name, C_TEXT);
            int name_w = fontTextWidth(FONT_BOLD, 17, m->name);
            int cx = nx + (name_w < tw ? name_w : tw) + 10;
            if (m->state == MOD_PARTIAL && cx < x0 + w - 220)
                uiChip(cx, ry + 10, "Needs repair", C_WARN, C_WARN_DIM);
            else if (m->pending > 0 && cx < x0 + w - 260)
                uiChip(cx, ry + 10, "Leaves when the game closes", C_INFO, C_INFO_DIM);
            const char *sub = m->state == MOD_UNDO_PENDING ? "Restore installed: play once, then press A to Finish."
                              : m->state == MOD_PARTIAL     ? "Some of its files are missing: press A to repair it."
                              : m->pending > 0              ? "Off. The running game still holds some of its files: they "
                                                              "go when you close it and open KaiMods again."
                              : m->summary[0]               ? m->summary
                                                            : m->notes;
            Color sub_color = m->state == MOD_UNDO_PENDING || m->state == MOD_PARTIAL ? C_WARN
                              : m->pending > 0                                     ? C_INFO
                                                                                   : C_TEXT2;
            fontDrawClipped(FONT_REGULAR, 14, nx, ry + 40, tw, sub, sub_color);
            if (m->state == MOD_UNDO_PENDING)
                uiChip(RIGHT - 96, ry + 22, "Finish", C_WARN, C_WARN_DIM);
            else
                uiToggle(RIGHT - 76, ry + 20, active, false);
        }
        ry += rh + gap;
    }
    gfxResetClip();
    touchClipOff();
    if (rows > MOD_ROWS) {
        int track = MOD_VIEW_H, h = track * MOD_ROWS / rows;
        int top = MOD_Y + (track - h) * (app->mod_top * MOD_PITCH + px) / ((rows - MOD_ROWS) * MOD_PITCH);
        gfxFillRoundRect(RIGHT + 10, top, 4, h, 2, C_OUTLINE);
    }
    if (app->mods.count) {
        const char *hints[] = {"A", "On / Off", "X", "Details", "-", "Delete", "Y", "Get mods", "ZR", "Dump",
                               "B", "Back"};
        uiHints(hints, 6);
    } else {
        const char *hints[] = {"Y", "Get mods", "ZR", "Dump", "B", "Back"};
        uiHints(hints, 3);
    }
}

// A verdict's color.
static Color compatColor(Compat c)
{
    switch (c) {
    case COMPAT_WORKS: return C_ON;
    case COMPAT_LIKELY: return C_INFO;
    case COMPAT_OTHER:
    case COMPAT_UNLIKELY: return C_WARN;
    case COMPAT_NO: return C_DANGER;
    default: return C_TEXT3;
    }
}

static Color compatDim(Compat c)
{
    switch (c) {
    case COMPAT_WORKS: return C_ON_DIM;
    case COMPAT_LIKELY: return C_INFO_DIM;
    case COMPAT_OTHER:
    case COMPAT_UNLIKELY: return C_WARN_DIM;
    case COMPAT_NO: return C_DANGER_DIM;
    default: return C_SURFACE2;
    }
}

// The sources, as tabs switched with L and R; returns the left edge.
static int drawSourceTabs(App *app, int right, int y)
{
    int widths[SRC_COUNT], total = 0;
    for (int i = 0; i < SRC_COUNT; i++) {
        widths[i] = i == SRC_VERIFIED && !app->has_catalog ? 0 : fontTextWidth(FONT_BOLD, 15, SOURCE_NAMES[i]) + 36;
        total += widths[i];
    }
    int lw = uiHintWidth("L", ""), rw = uiHintWidth("R", "");
    int w = total + lw + rw + 32, x = right - w;
    gfxFillRoundRect(x, y, w, 40, 20, C_TOP_BAR);
    uiHint(x + 8, y + 8, "L", "");
    int tx = x + 14 + lw;
    for (int i = 0; i < SRC_COUNT; i++) {
        if (!widths[i])
            continue;
        bool on = app->src == (Source)i;
        if (on)
            gfxFillRoundRect(tx + 2, y + 4, widths[i] - 4, 32, 16, C_ACCENT);
        touchAdd(tx, y - 4, widths[i], 48, &app->src_pick, i + 1, 0);
        fontDrawMiddle(FONT_BOLD, 15, tx + 18, (float)y + 20, SOURCE_NAMES[i], on ? C_ON_ACCENT : C_TEXT2);
        tx += widths[i];
    }
    uiHint(tx + 4, y + 8, "R", "");
    return x;
}

static void drawAreaHeader(App *app, const StoreRow *r, int y)
{
    Icon icon = ICON_CHECK;
    Color color = C_ON;
    const char *title = "Works", *sub = "";
    char subtext[200];
    if (r->area == AREA_WORKS) {
        sub = app->src == SRC_NEXUS && (!app->nx_key[0] || app->nx_key_state < 0)
                  ? "Going by what each mod says. Add a Nexus key to look inside."
                  : "Checked for your version";
    } else if (r->area == AREA_NO) {
        icon = ICON_WARN;
        color = C_DANGER;
        title = "Won't work";
        sub = "Open one to see why, or try it anyway";
    } else {
        // Waiting, or couldn't be told.
        bool waiting = false;
        for (int i = 0; i < app->row_count && !waiting; i++) {
            const StoreRow *m = &app->rows[i];
            Compat v;
            waiting = m->kind == ROW_MOD && m->area == AREA_CHECKING &&
                      !checkerGet(siteOf(app->src), rowModId(app, m), &v, NULL, 0);
        }
        color = C_TEXT2;
        title = waiting ? "Checking" : "Not sure";
        snprintf(subtext, sizeof(subtext), "%s",
                 waiting ? "Looking inside..." : "Checked after you download");
        sub = subtext;
        if (waiting)
            uiSpinner((float)LEFT + 12, (float)y + 20, 8, app->t, C_ACCENT);
        else
            uiIcon(ICON_INFO, (float)LEFT + 12, (float)y + 20, 18, color);
    }
    if (r->area != AREA_CHECKING)
        uiIcon(icon, (float)LEFT + 12, (float)y + 20, 18, color);
    fontDrawMiddle(FONT_BOLD, 18, LEFT + 32, (float)y + 20, title, color);
    int x = LEFT + 32 + fontTextWidth(FONT_BOLD, 18, title) + 10;
    char count[16];
    snprintf(count, sizeof(count), "%d", r->count);
    x += uiChip(x, y + 8, count, color, compatDim(r->area == AREA_WORKS ? COMPAT_WORKS
                                                  : r->area == AREA_NO ? COMPAT_NO
                                                                       : COMPAT_UNCHECKED)) +
         14;
    fontDrawClipped(FONT_REGULAR, 14, x, y + 12, RIGHT - x, sub, C_TEXT3);
}

static void drawStoreRow(App *app, const StoreRow *r, int y, bool sel)
{
    int h = 86;
    uiCard(LEFT, y, CONTENT_W, h, sel);
    int tx = LEFT + 150, tw = CONTENT_W - 150 - 180;
    const char *chip = NULL;
    Color chip_fg = C_ACCENT, chip_bg = C_ACCENT_DIM;
    {
        const DbMod *m;
        bool pick = false;
        if (app->src == SRC_VERIFIED) {
            const CatMod *c = &app->catalog.mods[app->order[r->index]];
            m = &c->mod;
            pick = c->pick;
        } else {
            m = &feedOf(app)->results[r->index];
        }
        const Image *img = m->thumb_url[0] ? imageWebGet(m->thumb_url, gfxToFb(126), gfxToFb(70), gfxToFb(10)) : NULL;
        if (img)
            uiImage(LEFT + 8, y + 8, img);
        else
            uiPlaceholder(LEFT + 8, y + 8, 126, 70, 10, ICON_GALLERY);
        fontDrawClipped(FONT_BOLD, 18, tx, y + 9, tw, m->name, C_TEXT);
        char by[220], likes[32], dl[32];
        uiCount(likes, sizeof(likes), m->likes);
        uiCount(dl, sizeof(dl), m->downloads);
        const char *liked = app->src == SRC_NEXUS ? "endorsements" : "likes";
        const char *counted = app->src == SRC_GAMEBANANA ? "views" : "downloads";
        snprintf(by, sizeof(by), "%s  ·  %s %s  ·  %s %s", m->author[0] ? m->author : SOURCE_NAMES[app->src], likes,
                 liked, dl, counted);
        fontDrawClipped(FONT_REGULAR, 14, tx, y + 35, tw, by, C_TEXT3);
        // What KaiMods found.
        char why[200];
        bool done;
        Compat v = rowVerdict(app, r, why, sizeof(why), &done);
        int vy = y + 63;
        if (!done) {
            uiSpinner((float)tx + 6, (float)vy, 6, app->t, C_TEXT3);
            fontDrawMiddle(FONT_REGULAR, 14, tx + 20, (float)vy, "Checking what's inside...", C_TEXT3);
        } else {
            const char *label = app->src == SRC_VERIFIED ? "Checked by KaiMods for your version" : compatLabel(v);
            gfxFillCircle(tx + 5, vy, 5, compatColor(v));
            fontDrawMiddle(FONT_BOLD, 14, tx + 16, (float)vy, label, compatColor(v));
            int lx = tx + 16 + fontTextWidth(FONT_BOLD, 14, label) + 10;
            if (why[0] && lx < tx + tw) {
                char said[220];
                snprintf(said, sizeof(said), "·  %s", why);
                fontDrawClipped(FONT_REGULAR, 14, lx, vy - 9, tx + tw - lx + 150, said, C_TEXT2);
            }
        }
        const Mod *have = installedFrom(&app->store_mods, app->src == SRC_NEXUS ? SRC_NEXUS : SRC_GAMEBANANA, m->id);
        if (have) {
            bool on = have->state == MOD_ON || have->state == MOD_PARTIAL;
            chip = on ? "On" : "Installed";
            if (on) {
                chip_fg = C_ON;
                chip_bg = C_ON_DIM;
            }
        } else if (pick) {
            chip = "KaiMods pick";
        }
    }
    if (chip) {
        int cw = uiChipWidth(chip);
        uiChip(RIGHT - cw - 14, y + 12, chip, chip_fg, chip_bg);
    }
}

static void drawStore(App *app)
{
    Game *g = app->sgame;
    Feed *f = feedOf(app);
    drawGameIcon(g, LEFT, TOP - 4, 44, 10);
    fontDraw(FONT_BOLD, 26, LEFT + 58, TOP - 6, "Get mods", C_TEXT);
    char gl[300];
    snprintf(gl, sizeof(gl), "%s  ·  version %s%s", g->name, versionOf(g),
             g->dump_state == DUMP_STATE_READY ? "  ·  checked against your dump" : "");
    int tabs_x = drawSourceTabs(app, RIGHT, TOP - 4);
    fontDrawClipped(FONT_REGULAR, 15, LEFT + 58, TOP + 26, tabs_x - LEFT - 70, gl, C_TEXT2);

    // What this list is (left), its order, search and game (right).
    int py = TOP + 46, px = RIGHT;
    char *q = queryOf(app);
    bool can_sort = app->src == SRC_VERIFIED ? app->catalog.count > 1 : !q[0];
    if (f)
        px = drawPill(px, py, "-", app->src == SRC_NEXUS && app->nx_game.id ? "Game" : "Game", false) - 8;
    if (can_sort) {
        const char *order = app->src == SRC_VERIFIED  ? CAT_SORTS[app->cat_sort % 3]
                            : app->src == SRC_NEXUS   ? NX_SORT_LABELS[f->sort % NX_SORT_COUNT]
                                                      : GB_SORTS[f->sort % 4][1];
        px = drawPill(px, py, "ZR", order, false) - 8;
    }
    if (q[0]) {
        char text[140];
        snprintf(text, sizeof(text), "\"%s\"", q);
        px = drawPill(px, py, "X", text, true) - 8;
    } else {
        px = drawPill(px, py, "Y", "Search", false) - 8;
    }
    bool filtered = app->sf_show != SHOW_WORKS || app->sf_dlc != DLC_ANY || pickedCategory(app)[0];
    px = drawPill(px, py, "ZL", "Filter", filtered) - 8;
    char sub[300];
    if (app->src == SRC_VERIFIED && app->catalog.count)
        snprintf(sub, sizeof(sub), "%d mod%s checked on a PC by KaiMods to work on version %s", app->catalog.count,
                 app->catalog.count == 1 ? "" : "s", versionOf(g));
    else if (app->src == SRC_VERIFIED)
        snprintf(sub, sizeof(sub), "Made for your version by KaiMods");
    else if (app->src == SRC_NEXUS && app->nx_game.id)
        snprintf(sub, sizeof(sub), "%s on Nexus Mods  ·  %d mods%s", app->nx_game.name, f->total ? f->total : app->nx_game.mods,
                 app->nx_key[0] && app->nx_key_state >= 0 ? (app->nx_premium ? "  ·  Premium" : "  ·  signed in")
                                                          : "");
    else if (app->src == SRC_NEXUS)
        snprintf(sub, sizeof(sub), "Nexus Mods");
    else
        snprintf(sub, sizeof(sub), "GameBanana  ·  %d mod%s", f->total, f->total == 1 ? "" : "s");
    if (app->hidden)
        snprintf(sub + strlen(sub), sizeof(sub) - strlen(sub), "  ·  %d hidden by the filter", app->hidden);
    fontDrawClipped(FONT_REGULAR, 15, LEFT, py + 10, px - LEFT - 10, sub, C_TEXT3);

    // The list: areas and mods.
    int rows = app->row_count;
    if (!rows) {
        if (app->hidden && (app->hidden_waiting || (f && f->loading))) {
            // Switch mods only: a mod shows once it's known to load on Switch.
            uiSpinner(GFX_WIDTH / 2, 350, 22, app->t, C_ACCENT);
            const char *t = "Checking which mods are for Switch...";
            fontDraw(FONT_REGULAR, 17, (GFX_WIDTH - fontTextWidth(FONT_REGULAR, 17, t)) / 2, 392, t, C_TEXT2);
        } else if (app->hidden) {
            char t[220];
            if (app->sf_show == SHOW_WORKS)
                snprintf(t, sizeof(t),
                         "None of these %d mod%s loads on Switch: most are for Wii U (Cemu) or PC. ZL: Filter, "
                         "Show: Everything lists them.",
                         app->hidden, app->hidden == 1 ? "" : "s");
            else
                snprintf(t, sizeof(t), "%d mod%s %s hidden by the filter. Press ZL to change it.", app->hidden,
                         app->hidden == 1 ? "" : "s", app->hidden == 1 ? "is" : "are");
            drawEmpty(330, ICON_SEARCH, app->sf_show == SHOW_WORKS ? "No Switch mods here yet" : "Nothing left to show",
                      t);
        } else if (app->src == SRC_VERIFIED && app->catalog.note[0] && !q[0])
            drawEmpty(330, ICON_INFO, "No downloads for this game", app->catalog.note);
        else if (q[0] && (!f || (f->loaded && !f->loading)))
            drawEmpty(330, ICON_SEARCH, "Nothing found", "Nothing matches your search. X clears it.");
        else if (f && f->loading) {
            uiSpinner(GFX_WIDTH / 2, 350, 22, app->t, C_ACCENT);
            char t[80];
            snprintf(t, sizeof(t), "Getting mods from %s...", SOURCE_NAMES[app->src]);
            fontDraw(FONT_REGULAR, 17, (GFX_WIDTH - fontTextWidth(FONT_REGULAR, 17, t)) / 2, 392, t, C_TEXT2);
        } else if (f && f->error[0]) {
            char t[80];
            snprintf(t, sizeof(t), "Couldn't get %s' list", SOURCE_NAMES[app->src]);
            drawEmpty(330, ICON_WARN, t, f->error);
        } else if (!f || f->loaded) {
            char t[120];
            snprintf(t, sizeof(t), "%s has no mods for this game yet.",
                     app->src == SRC_VERIFIED ? "KaiMods" : SOURCE_NAMES[app->src]);
            drawEmpty(330, ICON_DISCOVER, "No mods yet", t);
        }
    }
    int list_px = storeSmoothBy(app, 0);
    int y = LIST_Y - list_px;
    touchScrollArea(0, LIST_Y, GFX_WIDTH, STORE_VIEW_H, SCROLL_STORE);
    gfxSetClip(0, LIST_Y - RING_PAD, GFX_WIDTH, STORE_VIEW_H + 2 * RING_PAD);
    touchClip(0, LIST_Y, GFX_WIDTH, STORE_VIEW_H);
    for (int i = app->store_top; i < rows && y < LIST_Y + STORE_VIEW_H; i++) {
        const StoreRow *r = &app->rows[i];
        if (r->kind == ROW_HEADER)
            drawAreaHeader(app, r, y);
        else {
            touchAdd(LEFT, y, CONTENT_W, 86, &app->store_sel, i, K_A);
            drawStoreRow(app, r, y, i == app->store_sel);
        }
        y += rowHeight(r);
    }
    gfxResetClip();
    touchClipOff();
    if (rows > 1 && (app->store_top > 0 || list_px > 0 || y + list_px + 96 > BOTTOM)) {
        // Where in the list: a mark on the right.
        int track = BOTTOM - LIST_Y, hh = track * 5 / (rows > 5 ? rows : 5);
        if (hh < 24)
            hh = 24;
        int top = LIST_Y + (track - hh) * app->store_sel / (rows - 1);
        gfxFillRoundRect(RIGHT + 10, top, 4, hh, 2, C_OUTLINE);
    }
    if (rows && f && f->loading) {
        const char *t = "Loading more...";
        int w = fontTextWidth(FONT_REGULAR, 15, t) + 64;
        int x = (GFX_WIDTH - w) / 2, yy = BOTTOM - 30;
        gfxFillRoundRect(x, yy, w, 34, 17, C_SURFACE2);
        uiSpinner((float)x + 24, (float)yy + 17, 8, app->t, C_ACCENT);
        fontDrawMiddle(FONT_REGULAR, 15, x + 44, (float)yy + 17, t, C_TEXT2);
    }
    if (!rows && f && f->error[0] && !f->loading) {
        const char *hints[] = {"A", "Try again", "-", "Game", "B", "Back"};
        uiHints(hints, 3);
    } else {
        const char *hints[] = {"A", "Open", "L/R", "Site", "B", "Back"};
        uiHints(hints, rows ? 3 : 2);
    }
}

static void drawModPage(App *app)
{
    DbProfile *p = app->profile;
    int lx = LEFT, lw = 600;
    const Image *img = p->image_count ? imageWebGet(p->images[0], gfxToFb(lw), gfxToFb(280), gfxToFb(16)) : NULL;
    if (img)
        uiImage(lx, TOP, img);
    else
        uiPlaceholder(lx, TOP, lw, 280, 16, ICON_GALLERY);
    if (p->image_count) {
        // A tap (or X) shows its pictures, the whole screen each.
        touchAdd(lx, TOP, lw, 280, NULL, 0, K_X);
        char count[32];
        snprintf(count, sizeof(count), p->image_count == 1 ? "1 picture" : "%d pictures", p->image_count);
        uiChip(lx + lw - uiChipWidth(count) - 12, TOP + 280 - 38, count, C_TEXT, C_SURFACE);
    }
    int y = TOP + 294;
    fontDrawClipped(FONT_BOLD, 24, lx, y, lw, p->mod.name, C_TEXT);
    y += 34;
    char by[220], likes[32];
    uiCount(likes, sizeof(likes), p->mod.likes);
    snprintf(by, sizeof(by), "by %s  ·  %s %s  ·  %s", p->mod.author[0] ? p->mod.author : "?", likes,
             app->page_src == SRC_NEXUS ? "endorsements" : "likes",
             app->page_src == SRC_NEXUS ? "Nexus Mods" : app->page_src == SRC_VERIFIED ? "checked by KaiMods" : "GameBanana");
    fontDrawClipped(FONT_REGULAR, 15, lx, y, lw, by, C_TEXT3);
    y += 32;
    // Its files: every one, each with what KaiMods found.
    if (app->page_loading) {
        gfxFillRoundRect(lx, y, lw, 64, 16, C_SURFACE);
        uiSpinner((float)lx + 32, (float)y + 32, 12, app->t, C_ACCENT);
        fontDrawMiddle(FONT_REGULAR, 16, lx + 60, (float)y + 32, "Looking at what's inside its files...", C_TEXT2);
    } else if (!p->file_count) {
        gfxFillRoundRect(lx, y, lw, 110, 16, C_SURFACE);
        uiIcon(ICON_WARN, lx + 30, (float)y + 30, 20, C_WARN);
        char text[500];
        if (app->profile_error[0])
            snprintf(text, sizeof(text), "This mod's page couldn't be read: %s", app->profile_error);
        else if (app->files_hidden)
            snprintf(text, sizeof(text),
                     "None of its %d file%s is for Switch (made for Wii U, PC or a PC tool). Filter (ZL on Get "
                     "mods), Show: Everything lists them anyway.",
                     app->files_hidden, app->files_hidden == 1 ? "" : "s");
        else
            snprintf(text, sizeof(text), "This mod has no files to download here.%s%s",
                     p->page_url[0] ? " Its page: " : "", p->page_url);
        uiText(FONT_REGULAR, 16, lx + 56, y + 18, lw - 80, 23, 4, text, C_TEXT2);
    } else {
        int fh = MP_FILE_H, fgap = MP_FILE_GAP, pitch = fh + fgap, view_h = MP_FILE_ROWS * pitch - fgap;
        int fpx = smoothBy(&app->file_top, &app->file_px, 0, p->file_count, pitch, fgap, view_h);
        const Mod *have = installedFrom(&app->store_mods, app->page_src, p->mod.id);
        y = MP_FILES_Y - fpx;
        touchScrollArea(lx, MP_FILES_Y, lw, view_h, SCROLL_FILES);
        gfxSetClip(0, MP_FILES_Y - RING_PAD, lx + lw + 20, view_h + 2 * RING_PAD);
        touchClip(lx, MP_FILES_Y, lw, view_h);
        for (int i = app->file_top; i < p->file_count && y < MP_FILES_Y + view_h; i++) {
            DbFile *f = &p->files[i];
            bool sel = i == app->file_sel;
            Compat v = (Compat)f->verdict;
            uiCard(lx, y, lw, fh, sel);
            touchAdd(lx, y, lw, fh, &app->file_sel, i, K_A);
            gfxFillRoundRect(lx + 12, y + 11, 40, 40, 12, sel ? C_ACCENT : compatDim(v));
            uiIcon(ICON_DOWNLOAD, (float)lx + 32, (float)y + 31, 18, sel ? C_ON_ACCENT : compatColor(v));
            const char *label = f->description[0] ? f->description : f->name;
            int tw = lw - 66 - 190;
            fontDrawClipped(FONT_BOLD, 16, lx + 66, y + 9, tw, label, C_TEXT);
            char info[300], size[32];
            strBytes(size, sizeof(size), f->size);
            if (v != COMPAT_WORKS && f->why[0])
                snprintf(info, sizeof(info), "%s%s%s", f->tag[0] ? f->tag : "", f->tag[0] ? "  ·  " : "", f->why);
            else
                snprintf(info, sizeof(info), "%s%s%s  ·  %s", f->tag[0] ? f->tag : "", f->tag[0] ? "  ·  " : "",
                         f->name, size);
            fontDrawClipped(FONT_REGULAR, 13, lx + 66, y + 35, tw, info,
                            v == COMPAT_WORKS || !f->why[0] ? C_TEXT3 : C_TEXT2);
            const char *chip = have                                       ? "Installed"
                               : app->page_src == SRC_VERIFIED            ? "Checked by KaiMods"
                               : v == COMPAT_WORKS && f->fit == FIT_EXACT ? "Works on your version"
                               : v == COMPAT_UNCHECKED                    ? "Checked when downloaded"
                                                                          : compatLabel(v);
            Color fg = have ? C_ACCENT : app->page_src == SRC_VERIFIED ? C_ON : compatColor(v);
            Color bg = have ? C_ACCENT_DIM : app->page_src == SRC_VERIFIED ? C_ON_DIM : compatDim(v);
            int cw = uiChipWidth(chip);
            uiChip(lx + lw - cw - 14, y + 19, chip, fg, bg);
            y += fh + fgap;
        }
        gfxResetClip();
        touchClipOff();
    }
    // Right: about the mod, scrolled with ZL/ZR (or a drag).
    int rx = 680, rw = RIGHT - rx;
    // How to install here (a mod's own text often explains a PC install), and
    // the way with a phone (Y, its QR code), told where people look for it.
    bool phone_way = !strncmp(p->page_url, "https://", 8);
    gfxFillRoundRect(rx, TOP, rw, phone_way ? 98 : 70, 14, C_ACCENT_DIM);
    fontDraw(FONT_BOLD, 16, rx + 18, TOP + 10, "How to install", C_TEXT);
    fontDrawClipped(FONT_REGULAR, 15, rx + 18, TOP + 38, rw - 36,
                    "1. Pick a file (green works)   2. Press A   3. Turn it on   4. Start the game", C_TEXT2);
    if (phone_way) {
        static const char lead[] = "Or with your phone:";
        int lw2 = fontTextWidth(FONT_BOLD, 15, lead);
        fontDraw(FONT_BOLD, 15, rx + 18, TOP + 64, lead, C_ACCENT);
        fontDrawClipped(FONT_REGULAR, 15, rx + 18 + lw2 + 8, TOP + 64, rw - 44 - lw2,
                        "press Y, scan the QR code, download it, tap Send", C_TEXT2);
        touchAdd(rx, TOP + 58, rw, 40, NULL, 0, K_Y);  // A tap: the code.
    }
    int about_y = TOP + 116;
    fontDraw(FONT_BOLD, UI_H2, rx, about_y, "About this mod", C_TEXT);
    if (app->page_text_loading)
        uiSpinner((float)rx + fontTextWidth(FONT_BOLD, UI_H2, "About this mod") + 22, (float)about_y + 14, 8, app->t,
                  C_ACCENT);
    int ty = MP_ABOUT_Y, visible = aboutRows(app);
    int tpx = smoothBy(&app->text_scroll, &app->text_px, 0, app->text_count, MP_LINE_H, 0, visible * MP_LINE_H);
    touchScrollArea(rx, ty, rw + 20, visible * MP_LINE_H, SCROLL_ABOUT);
    gfxSetClip(rx - 4, ty, rw + 8, visible * MP_LINE_H);
    for (int i = 0; i <= visible && app->text_scroll + i < app->text_count; i++)
        fontDraw(FONT_REGULAR, 16, rx, ty + i * MP_LINE_H - tpx, app->text_lines[app->text_scroll + i], C_TEXT2);
    gfxResetClip();
    if (app->text_count > visible) {
        int track = visible * MP_LINE_H, h = track * visible / app->text_count;
        int top = ty + (track - h) * (app->text_scroll * MP_LINE_H + tpx) / ((app->text_count - visible) * MP_LINE_H);
        gfxFillRoundRect(rx + rw + 10, top, 4, h, 2, C_OUTLINE);
    }
    if (p->page_url[0]) {
        const char *url = p->page_url;
        if (!strncmp(url, "https://", 8))
            url += 8;
        if (!strncmp(url, "www.", 4))
            url += 4;
        char line[DB_URL_MAX + 64];
        if (app->files_hidden)
            snprintf(line, sizeof(line), "%d file%s not for Switch hidden  ·  Page: %s", app->files_hidden,
                     app->files_hidden == 1 ? "" : "s", url);
        else
            snprintf(line, sizeof(line), "Page: %s", url);
        fontDrawClipped(FONT_REGULAR, 14, rx, BOTTOM - 18, rw, line, C_TEXT3);
    }
    bool can_install = p->file_count && !app->page_loading;
    const char *install = can_install && listArea((Compat)p->files[app->file_sel].verdict) == AREA_NO &&
                                  app->page_src != SRC_VERIFIED
                              ? "Try anyway"
                              : "Install";
    const char *hints[8];
    int n = 0;
    if (can_install) {
        hints[n++] = "A";
        hints[n++] = install;
    }
    if (p->image_count) {
        hints[n++] = "X";
        hints[n++] = "Pictures";
    }
    if (!strncmp(p->page_url, "https://", 8)) {
        hints[n++] = "Y";
        hints[n++] = "QR code";
    }
    if (can_install && app->text_count > visible) {
        hints[n++] = "RS";
        hints[n++] = "Scroll";
    }
    hints[n++] = "B";
    hints[n++] = "Back";
    uiHints(hints, n / 2);
}

// One of a mod's pictures, as large as fits: the page's size first (it's
// there already), then the site's largest once it comes.
static void drawWebPicture(App *app)
{
    const DbProfile *p = app->profile;
    int i = app->viewer_index;
    gfxFillRect(0, 0, GFX_WIDTH, GFX_HEIGHT, GFX_RGB(0, 0, 0));
    if (!p || i < 0 || i >= p->image_count)
        return;
    const Image *img = imageWebGet(p->images_big[i], GFX_FB_WIDTH, GFX_FB_HEIGHT, -1);
    bool big = img != NULL;
    if (!img && strcmp(p->images_big[i], p->images[i]))
        img = imageWebGet(p->images[i], GFX_FB_WIDTH, GFX_FB_HEIGHT, -1);
    if (img)
        gfxDrawImageFb((GFX_FB_WIDTH - img->w) / 2, (GFX_FB_HEIGHT - img->h) / 2, img->w, img->h, img->pixels);
    else
        uiPlaceholder(440, 260, 400, 200, 16, ICON_GALLERY);
    if (!big)
        uiSpinner(GFX_WIDTH - 40, 40, 12, app->t, C_TEXT);  // The large one is on its way.
    gfxBlendRect(0, GFX_HEIGHT - 52, GFX_WIDTH, 52, GFX_RGB(0, 0, 0), 150);
    char line[300];
    snprintf(line, sizeof(line), "%s   %d / %d", p->mod.name, i + 1, p->image_count);
    fontDrawClipped(FONT_REGULAR, 15, LEFT, GFX_HEIGHT - 36, 760, line, C_TEXT);
    // A dot for each picture, the one shown bright.
    int n = p->image_count, dx = 18, x0 = GFX_WIDTH / 2 - (n - 1) * dx / 2;
    for (int k = 0; n > 1 && k < n; k++)
        gfxFillCircle(x0 + k * dx, GFX_HEIGHT - 64, k == i ? 5 : 4, k == i ? GFX_RGB(255, 255, 255) : GFX_RGB(120, 120, 120));
    const char *hints[] = {"L/R", "Previous / next", "B", "Back"};
    uiHints(hints, 2);
}

static void drawViewer(App *app)
{
    if (app->viewer_web) {
        drawWebPicture(app);
        return;
    }
    gfxClear(GFX_RGB(0, 0, 0));
    if (app->viewer.pixels)
        gfxDrawImageFb((GFX_FB_WIDTH - app->viewer.w) / 2, (GFX_FB_HEIGHT - app->viewer.h) / 2, app->viewer.w,
                       app->viewer.h, app->viewer.pixels);
    else
        uiPlaceholder(440, 260, 400, 200, 16, ICON_GALLERY);
    gfxBlendRect(0, GFX_HEIGHT - 52, GFX_WIDTH, 52, GFX_RGB(0, 0, 0), 150);
    if (app->viewer_file) {
        const char *name = app->viewer_index < app->flist.count ? app->flist.items[app->viewer_index].name : "";
        fontDrawMiddle(FONT_REGULAR, 15, LEFT, GFX_HEIGHT - 26, name, C_TEXT);
        const char *hints[] = {"L/R", "Previous / next", "B", "Back"};
        uiHints(hints, 2);
        return;
    }
    const char *hints[] = {"B", "Back"};
    uiHints(hints, 1);
}

// A Settings row: an icon tile, a title and a line, with something on the right.
#define SET_ROW_H 64
#define SET_STEP 72

// Settings' rows are a little shorter than Files' places: eight fit.
#define SETTING_H 58
#define SETTING_STEP 64

static void settingRowColored(App *app, int index, int y, Icon icon, const char *title, const char *text, Color c,
                              Color dim_c)
{
    uiCard(LEFT, y, CONTENT_W, SETTING_H, app->set_sel == index);
    touchAdd(LEFT, y, CONTENT_W, SETTING_H, &app->set_sel, index, K_A);
    gfxFillRoundRect(LEFT + 14, y + 9, 40, 40, 12, dim_c);
    uiIcon(icon, (float)LEFT + 34, (float)y + 29, 18, c);
    fontDraw(FONT_BOLD, 17, LEFT + 70, y + 7, title, C_TEXT);
    fontDrawClipped(FONT_REGULAR, 14, LEFT + 70, y + 33, CONTENT_W - 300, text, C_TEXT2);
}

static void settingRow(App *app, int index, int y, Icon icon, const char *title, const char *text)
{
    settingRowColored(app, index, y, icon, title, text, C_ACCENT, C_ACCENT_DIM);
}

// ---- Files

static void placeRow(App *app, int index, int y, Icon icon, const char *title, const char *text)
{
    uiCard(LEFT, y, CONTENT_W, SET_ROW_H, app->place_sel == index);
    touchAdd(LEFT, y, CONTENT_W, SET_ROW_H, &app->place_sel, index, K_A);
    gfxFillRoundRect(LEFT + 14, y + 12, 40, 40, 12, C_ACCENT_DIM);
    uiIcon(icon, (float)LEFT + 34, (float)y + 32, 18, C_ACCENT);
    fontDraw(FONT_BOLD, 17, LEFT + 70, y + 9, title, C_TEXT);
    fontDrawClipped(FONT_REGULAR, 14, LEFT + 70, y + 36, CONTENT_W - 120, text, C_TEXT2);
}

// What's picked up to copy or move, above the buttons.
static void drawClip(const App *app)
{
    if (!app->clip[0])
        return;
    char text[400];
    snprintf(text, sizeof(text), "%s %s: open a folder (L/R: SD card or External Storage) and press Y to put it there. Press - to cancel.",
             app->clip_move ? "Moving" : "Copying", pathName(app->clip));
    gfxFillRoundRect(LEFT, BOTTOM - 46, CONTENT_W, 40, 12, C_ACCENT_DIM);
    uiIcon(ICON_FOLDER, (float)LEFT + 24, (float)BOTTOM - 26, 16, C_ACCENT);
    fontDrawClipped(FONT_REGULAR, 15, LEFT + 46, BOTTOM - 36, CONTENT_W - 60, text, C_TEXT);
}

static void drawFiles(App *app)
{
    char pc[200];
    if (app->pc.connected)
        snprintf(pc, sizeof(pc), "Your PC is connected%s%s%s: it sees the SD card%s while KaiMods is open.",
                 app->pc.speed[0] ? " (" : "", app->pc.speed, app->pc.speed[0] ? ")" : "",
                 app->pc_drive[0] ? " and External Storage" : "");
    else if (app->pc_on)
        snprintf(pc, sizeof(pc), "Plug the Switch into a PC with a USB cable: the PC sees the SD card (as Nintendo "
                                 "Switch 2) while KaiMods is open.");
    else
        pc[0] = '\0';
    drawTitle("Files", pc);
    int y = TOP + 72, step = SET_STEP;
    char text[300], size[32];
    long long sd_free = filesFreeSpace(kmSdRoot());
    strBytes(size, sizeof(size), sd_free);
    snprintf(text, sizeof(text), sd_free >= 0 ? "%s free  ·  copy, move, rename and delete files" : "Your files",
             size);
    placeRow(app, PLACE_SD, y, ICON_FOLDER, "SD card", text);
    y += step;
    if (app->usb_count) {
        const UsbDrive *d = &app->usb[0];
        long long free_bytes = filesFreeSpace(d->root);
        strBytes(size, sizeof(size), free_bytes);
        snprintf(text, sizeof(text), "%s  ·  %s  ·  %s free%s", d->name, d->fs, size,
                 d->writable ? "" : "  ·  read only");
    } else {
        snprintf(text, sizeof(text), "%s", app->usb_note);
    }
    placeRow(app, PLACE_USB, y, ICON_DUMP, "External Storage", text);
    if (app->usb_count)
        uiChip(RIGHT - uiChipWidth("Ready") - 20, y + 20, "Ready", C_ON, C_ON_DIM);
    y += step;
    placeRow(app, PLACE_PHONE, y, ICON_PHONE, "Your phone",
             "Send mods from your phone, and save screenshots to it (on the same Wi-Fi)");
    if (app->phone.asked)
        uiChip(RIGHT - uiChipWidth("Connected") - 20, y + 20, "Connected", C_ON, C_ON_DIM);
    drawClip(app);
    const char *hints[] = {"A", "Open", "+", "Exit"};
    uiHints(hints, 2);
}

static Icon kindIcon(FileKind k)
{
    switch (k) {
    case FILE_FOLDER: return ICON_FOLDER;
    case FILE_PICTURE: return ICON_GALLERY;
    case FILE_TEXT: return ICON_LOG;
    case FILE_ARCHIVE: return ICON_INBOX;
    case FILE_VIDEO: return ICON_PLAY;
    default: return ICON_CODE;
    }
}

static void drawFolder(App *app)
{
    char sub[KM_PATH_MAX + 120];
    size_t root_len = strlen(app->place_root);
    const char *inside = strlen(app->dir) >= root_len ? app->dir + root_len : "";
    while (*inside == '/')
        inside++;
    snprintf(sub, sizeof(sub), "%s  ·  /%s%s%s", app->place_name, inside,
             app->place_read_only ? "  ·  read only (NTFS and ext4 drives are)" : "",
             app->flist.more ? "  ·  only the first 4000 shown" : "");
    drawTitle(atPlaceTop(app) ? app->place_name : pathName(app->dir), sub);
    // The SD card / External Storage switch (L/R), top right.
    {
        static const char *const sides[2] = {"SD card", "External Storage"};
        int on = onSdCard(app) ? 0 : 1, pw = 170, sx = RIGHT - 2 * pw - 8, sy = TOP;
        gfxFillRoundRect(sx, sy, 2 * pw + 8, 40, 20, C_TOP_BAR);
        for (int i = 0; i < 2; i++) {
            int px = sx + 4 + i * pw;
            if (i == on)
                gfxFillRoundRect(px, sy + 4, pw, 32, 16, C_ACCENT);
            else
                touchAdd(px, sy - 4, pw, 48, NULL, 0, K_R);  // The other side: switch to it.
            bool usable = i == 0 || app->usb_count;
            fontDrawCentered(FONT_BOLD, 15, px + pw / 2, sy + 20, sides[i],
                             i == on ? C_ON_ACCENT : usable ? C_TEXT2 : C_TEXT3);
        }
    }
    if (!app->flist.count)
        drawEmpty(300, ICON_FOLDER, "This folder is empty",
                  app->place_read_only ? "" : "Press X to make a folder here.");
    int rh = FOLDER_RH, gap = FOLDER_GAP;
    int px = smoothBy(&app->files_top, &app->files_px, 0, app->flist.count, FOLDER_PITCH, FOLDER_GAP, FOLDER_VIEW_H);
    int y = FOLDER_Y - px;
    touchScrollArea(0, FOLDER_Y, GFX_WIDTH, FOLDER_VIEW_H, SCROLL_FOLDER);
    gfxSetClip(0, FOLDER_Y - RING_PAD, GFX_WIDTH, FOLDER_VIEW_H + 2 * RING_PAD);
    touchClip(0, FOLDER_Y, GFX_WIDTH, FOLDER_VIEW_H);
    for (int i = app->files_top; i < app->flist.count && y < FOLDER_Y + FOLDER_VIEW_H; i++) {
        const FileEntry *e = &app->flist.items[i];
        bool sel = i == app->files_sel;
        uiCard(LEFT, y, CONTENT_W, rh, sel);
        touchAdd(LEFT, y, CONTENT_W, rh, &app->files_sel, i, K_A);
        uiIcon(kindIcon(e->kind), LEFT + 30, (float)y + rh / 2, 20,
               e->kind == FILE_FOLDER ? C_INFO : e->kind == FILE_ARCHIVE ? C_ACCENT : C_TEXT2);
        fontDrawClipped(FONT_BOLD, 16, LEFT + 58, y + 17, CONTENT_W - 260, e->name, C_TEXT);
        char size[32];
        if (e->kind == FILE_FOLDER)
            snprintf(size, sizeof(size), "Folder");
        else
            strBytes(size, sizeof(size), e->size);
        int w = fontTextWidth(FONT_REGULAR, 14, size);
        fontDraw(FONT_REGULAR, 14, RIGHT - 24 - w, y + 19, size, C_TEXT3);
        y += rh + gap;
    }
    gfxResetClip();
    touchClipOff();
    if (app->flist.count > FOLDER_ROWS) {
        char pos[48];
        snprintf(pos, sizeof(pos), "%d of %d", app->files_sel + 1, app->flist.count);
        int w = fontTextWidth(FONT_REGULAR, 14, pos);
        fontDraw(FONT_REGULAR, 14, RIGHT - w, TOP + 50, pos, C_TEXT3);
    }
    drawClip(app);
    const char *open = "Open";
    if (app->flist.count) {
        FileKind k = app->flist.items[app->files_sel].kind;
        open = k == FILE_ARCHIVE ? "Install" : k == FILE_PICTURE || k == FILE_TEXT ? "View" : "Open";
    }
    if (app->clip[0]) {
        const char *hints[] = {"A", open, "X", "Actions", "Y", "Put here", "L/R", "SD / External", "B", "Back"};
        uiHints(hints, 5);
    } else {
        const char *hints[] = {"A", open, "X", "Actions", "L/R", "SD / External", "B", "Back"};
        uiHints(hints, 4);
    }
}

static void drawText(App *app)
{
    char sub[80];
    snprintf(sub, sizeof(sub), "%d line%s", app->view_count, app->view_count == 1 ? "" : "s");
    drawTitle(app->view_name, sub);
    gfxFillRoundRect(LEFT, TOP + 76, CONTENT_W, BOTTOM - TOP - 82, 14, C_SURFACE);
    int view_h = TEXT_ROWS * TEXT_LINE;
    int px = smoothBy(&app->view_scroll, &app->view_px, 0, app->view_count, TEXT_LINE, 0, view_h);
    int y = TEXT_Y - px;
    touchScrollArea(LEFT, TOP + 76, CONTENT_W, BOTTOM - TOP - 82, SCROLL_TEXT);
    gfxSetClip(LEFT, TEXT_Y, CONTENT_W, view_h);
    for (int i = app->view_scroll; i < app->view_count && i <= app->view_scroll + TEXT_ROWS; i++) {
        fontDrawClipped(FONT_REGULAR, 14, LEFT + 18, y, CONTENT_W - 36, app->view_lines[i], C_TEXT2);
        y += TEXT_LINE;
    }
    gfxResetClip();
    const char *hints[] = {"RS", "Scroll", "L/R", "Page", "B", "Back"};
    uiHints(hints, 3);
}

static void drawSettings(App *app)
{
    drawTitle("Settings", NULL);
    int y = TOP + 48, step = SETTING_STEP;
    char text[300];
    // Every mod on/off
    settingRow(app, SET_MODS, y, ICON_CHECK, "Mods for every game",
               app->hen.restart_needed  ? "Restart the console to apply."
               : app->hen.disabled_file ? "Off: no game loads mods."
                                        : "On. Turn off to play every game without mods.");
    if (app->hen.restart_needed)
        uiChip(RIGHT - 76 - uiChipWidth("Restart to apply") - 14, y + 17, "Restart to apply", C_WARN, C_WARN_DIM);
    uiToggle(RIGHT - 76, y + 14, !app->hen.disabled_file, false);
    y += step;
    // Nexus Mods account
    if (app->nx_key[0] && app->nx_key_state < 0)
        snprintf(text, sizeof(text), "Nexus said no to your key. Press A to check again.");
    else if (app->nx_key[0] && app->nx_user[0])
        snprintf(text, sizeof(text), "%s  ·  %s", app->nx_user,
                 app->nx_premium ? "Premium: downloads work" : "Free: browse only (Premium downloads)");
    else if (app->nx_key[0])
        snprintf(text, sizeof(text), "Key found. Press A to check it.");
    else
        snprintf(text, sizeof(text), "Not signed in. Press A to add your key.");
    settingRow(app, SET_NEXUS, y, ICON_DISCOVER, "Nexus Mods account", text);
    {
        bool good = app->nx_key[0] && app->nx_key_state > 0;
        const char *chip = good                                  ? (app->nx_premium ? "Premium" : "Signed in")
                           : app->nx_key[0] && app->nx_key_state < 0 ? "Check"
                           : app->nx_key[0]                          ? "Not checked"
                                                                     : "Not set";
        uiChip(RIGHT - uiChipWidth(chip) - 20, y + 17, chip, good ? C_ON : C_TEXT2, good ? C_ON_DIM : C_SURFACE2);
    }
    y += step;
    // kaiHEN
    snprintf(text, sizeof(text), "LayeredFS: %s  ·  last game launch: %s", app->hen.loader, app->hen.last_launch);
    settingRow(app, SET_HEN, y, ICON_GAMES, "kaiHEN mod loader", text);
    const char *state = app->hen.loader_ok ? "Ready" : "Check";
    uiChip(RIGHT - uiChipWidth(state) - 20, y + 17, state, app->hen.loader_ok ? C_ON : C_WARN,
           app->hen.loader_ok ? C_ON_DIM : C_WARN_DIM);
    y += step;
    settingRow(app, SET_LOOK, y, ICON_GALLERY, "Themes",
               "Plain, Mario, Zelda or Pok\u00e9mon colours, dark or light, and how pages move");
    y += step;
    settingRow(app, SET_LOG, y, ICON_LOG, "Log", "What KaiMods did, also saved in /kaihen/mods/kaimods.log");
    y += step;
    settingRow(app, SET_TOUR, y, ICON_DISCOVER, "Tour", "The welcome tour, and what's new in " KAIMODS_VERSION);
    y += step;
    snprintf(text, sizeof(text), "Version %s, built %s  ·  for kaiHEN on Switch 2", KAIMODS_VERSION, kmBuildStamp());
    settingRow(app, SET_ABOUT, y, ICON_INFO, "About KaiMods", text);
    y += step;
    settingRowColored(app, SET_REMOVE, y, ICON_WARN, "Remove all mods",
                      "Turn off and delete every mod, with the folders they used (asks first)", C_DANGER,
                      C_DANGER_DIM);
    const char *hints[] = {"A", "Select", "+", "Exit"};
    uiHints(hints, 2);
}

static void drawLog(App *app)
{
    drawTitle("Log", "Also saved as /kaihen/mods/kaimods.log (and kaimods.old.log for the run before).");
    gfxFillRoundRect(LEFT, TOP + 70, CONTENT_W, BOTTOM - TOP - 70, 16, C_SURFACE);
    int view_h = LOG_ROWS * LOG_LINE;
    int px = smoothBy(&app->log_scroll, &app->log_px, 0, logCount(), LOG_LINE, 0, view_h);
    touchScrollArea(LEFT, TOP + 70, CONTENT_W, BOTTOM - TOP - 70, SCROLL_LOG);
    gfxSetClip(LEFT, LOG_Y, CONTENT_W, view_h);
    for (int i = 0; i <= LOG_ROWS && app->log_scroll + i < logCount(); i++)
        fontDrawClipped(FONT_REGULAR, 14, LEFT + 18, LOG_Y + i * LOG_LINE - px, CONTENT_W - 36,
                        logGet(app->log_scroll + i), C_TEXT2);
    gfxResetClip();
    const char *hints[] = {"B", "Back"};
    uiHints(hints, 1);
}

// ---------------------------------------------------------------- overlays

static void dim(void)
{
    gfxBlendRect(0, 0, GFX_WIDTH, GFX_HEIGHT, GFX_RGB(5, 6, 10), 170);
}

static void panel(int w, int h, int *x, int *y)
{
    *x = (GFX_WIDTH - w) / 2;
    *y = (GFX_HEIGHT - h) / 2;
    uiRing(*x, *y, w, h, 22, 1, C_OUTLINE);
    gfxFillRoundRect(*x, *y, w, h, 22, C_SURFACE);
}

static void drawTask(App *app)
{
    Task *t = &app->task;
    touchClear();  // Over the screen: only its Cancel can be tapped.
    dim();
    int x, y, w = 760, h = 470;
    panel(w, h, &x, &y);
    if (t->finished)
        uiIcon(t->ok ? ICON_CHECK : ICON_WARN, (float)x + 44, (float)y + 46, 26, t->ok ? C_ON : C_WARN);
    else
        uiSpinner((float)x + 44, (float)y + 46, 16, app->t, C_ACCENT);
    fontDrawClipped(FONT_BOLD, UI_H2, x + 76, y + 30, w - 100, t->title, C_TEXT);
    int ly = y + 84;
    int first = t->log_count > 11 ? t->log_count - 11 : 0;
    for (int i = first; i < t->log_count; i++) {
        fontDrawClipped(FONT_REGULAR, 15, x + 32, ly, w - 64, t->log[i], i == t->log_count - 1 ? C_TEXT : C_TEXT3);
        ly += 25;
    }
    if (t->line[0] || t->total) {
        char amount[120];
        if (t->total > 0) {
            char a[24], b[24];
            strBytes(a, sizeof(a), t->done);
            strBytes(b, sizeof(b), t->total);
            if (t->rate > 0 && t->done < t->total) {
                // How fast, and about how long is left: a slow site isn't a frozen KaiMods.
                char speed[24];
                strBytes(speed, sizeof(speed), (long long)t->rate);
                long long left = (long long)((double)(t->total - t->done) / t->rate) + 1;
                char when[32];
                if (left >= 120)
                    snprintf(when, sizeof(when), "about %lld min left", (left + 30) / 60);
                else
                    snprintf(when, sizeof(when), "about %lld s left", left);
                snprintf(amount, sizeof(amount), "%s / %s  ·  %s/s  ·  %s", a, b, speed, when);
            } else {
                snprintf(amount, sizeof(amount), "%s / %s", a, b);
            }
        } else if (t->done > 1024) {
            strBytes(amount, sizeof(amount), t->done);
        } else {
            amount[0] = '\0';
        }
        int aw = fontTextWidth(FONT_REGULAR, 14, amount);
        fontDraw(FONT_REGULAR, 14, x + w - 32 - aw, y + h - 92, amount, C_TEXT2);
        fontDrawClipped(FONT_REGULAR, 14, x + 32, y + h - 92, w - 64 - aw - 16, t->line, C_TEXT2);
        double f = t->total > 0 ? (double)t->done / (double)t->total : fmod(app->t * 0.6, 1.0);
        uiProgress(x + 32, y + h - 62, w - 64, 10, f, C_ACCENT);
    }
    if (t->finished)
        uiHint(x + w - 32 - uiHintWidth("B", "Back"), y + h - 40, "B", "Back");
    else if (t->cancellable)
        uiHint(x + w - 32 - uiHintWidth("B", "Cancel"), y + h - 40, "B", "Cancel");
}

// A question's buttons, right-aligned: each can be tapped (hintTap).
static void drawModalButtons4(int x, int y, int w, const char *a, const char *b, const char *xb, const char *yb)
{
    int bx = x + w - 32;
    const char *pairs[4][2] = {{"A", a}, {"B", b}, {"X", xb}, {"Y", yb}};
    for (int i = 3; i >= 0; i--) {
        if (!pairs[i][1])
            continue;
        bx -= uiHintWidth(pairs[i][0], pairs[i][1]);
        uiHint(bx, y, pairs[i][0], pairs[i][1]);
        bx -= 24;
    }
}

static void drawModalButtons(int x, int y, int w, const char *a, const char *b, const char *xb)
{
    drawModalButtons4(x, y, w, a, b, xb, NULL);
}

static void drawHintRow(int x, int y, int w, const char *const *hints, int count)
{
    int bx = x + w - 32;
    for (int i = count - 1; i >= 0; i--) {
        bx -= uiHintWidth(hints[i * 2], hints[i * 2 + 1]);
        uiHint(bx, y, hints[i * 2], hints[i * 2 + 1]);
        bx -= 24;
    }
}

static Color dimOf(Color c)
{
    return c == C_DANGER ? C_DANGER_DIM : c == C_WARN ? C_WARN_DIM : c == C_ON ? C_ON_DIM : C_INFO_DIM;
}

// MODAL_FILTER: where a row's value box is, and its drop-down list's rows.
#define FILTER_BOX_X(x) ((x) + 240)
#define FILTER_BOX_W(w) ((w) - 48 - 216 - 8)
#define FILTER_ITEM_H 44

static void drawModal(App *app)
{
    Modal *m = &app->modal;
    touchClear();  // A modal is over the screen: only its own buttons can be tapped.
    dim();
    int x, y;
    if (m->kind == MODAL_MESSAGE || m->kind == MODAL_CONFIRM) {
        static char lines[40][256];
        int n = uiWrap(FONT_REGULAR, 17, m->text, 600, lines, 40);
        int h = 150 + n * 26;
        panel(680, h, &x, &y);
        gfxFillRoundRect(x + 32, y + 30, 44, 44, 22, dimOf(m->icon_color));
        uiIcon(m->icon, (float)x + 54, (float)y + 52, 22, m->icon_color);
        fontDrawClipped(FONT_BOLD, UI_H2, x + 92, y + 38, 560, m->title, C_TEXT);
        for (int i = 0; i < n; i++)
            fontDraw(FONT_REGULAR, 17, x + 40, y + 94 + i * 26, lines[i], C_TEXT2);
        drawModalButtons4(x, y + h - 44, 680, m->yes, m->kind == MODAL_CONFIRM ? m->no : NULL,
                          m->kind == MODAL_CONFIRM ? m->extra : NULL, m->kind == MODAL_CONFIRM ? m->extra2 : NULL);
        return;
    }
    if (m->kind == MODAL_OPTIONS) {
        ConvPlan *plan = m->plan;
        int rows = plan->option_count < MODAL_ROWS ? plan->option_count : MODAL_ROWS;
        int h = 190 + rows * OPTION_PITCH;
        panel(780, h, &x, &y);
        fontDrawClipped(FONT_BOLD, UI_H2, x + 32, y + 28, 716, m->title, C_TEXT);
        uiText(FONT_REGULAR, 15, x + 32, y + 64, 716, 21, 3, m->text, C_TEXT2);
        int list_y = y + 122, view_h = rows * OPTION_PITCH - 6;
        modalFollow(m, rows, 0);
        int px = smoothBy(&m->top, &m->smooth, 0, plan->option_count, OPTION_PITCH, 6, view_h);
        int ry = list_y - px;
        touchScrollArea(x, list_y, 780, view_h, SCROLL_OPTIONS);
        gfxSetClip(x, list_y, 780, view_h);
        touchClip(x, list_y, 780, view_h);
        for (int i = m->top; i < plan->option_count && ry < list_y + view_h; i++) {
            ConvOption *o = &plan->options[i];
            bool sel = i == m->sel;
            touchAdd(x + 24, ry, 732, 52, &m->sel, i, K_A);  // A tap ticks it (or unticks it).
            gfxFillRoundRect(x + 24, ry, 732, 52, 12, sel ? C_SURFACE2 : C_SURFACE);
            if (sel)
                gfxFillRoundRect(x + 24, ry + 10, 4, 32, 2, C_ACCENT);
            gfxFillRoundRect(x + 40, ry + 14, 24, 24, 6, o->selected ? C_ACCENT : C_OUTLINE);
            if (o->selected)
                uiIcon(ICON_CHECK, (float)x + 52, (float)ry + 26, 14, C_ON_ACCENT);
            fontDrawClipped(FONT_BOLD, 16, x + 78, ry + 8, 440, o->name, C_TEXT);
            char info[120], size[24];
            strBytes(size, sizeof(size), o->bytes);
            snprintf(info, sizeof(info), "%d file%s%s%s%s%s", o->files, o->files == 1 ? "" : "s", o->bytes ? ", " : "",
                     o->bytes ? size : "", o->kinds & MOD_KIND_IPS ? "  ·  code patch" : "",
                     o->kinds & MOD_KIND_ROMFS ? "  ·  data" : "");
            fontDrawClipped(FONT_REGULAR, 13, x + 78, ry + 30, 440, info, C_TEXT3);
            if (o->version_hint[0]) {
                char v[48];
                snprintf(v, sizeof(v), o->matches_version ? "For %s (yours)" : "For %s", o->version_hint);
                int cw = uiChipWidth(v);
                uiChip(x + 740 - cw, ry + 14, v, o->matches_version ? C_ON : C_WARN,
                       o->matches_version ? C_ON_DIM : C_WARN_DIM);
            }
            ry += OPTION_PITCH;
        }
        gfxResetClip();
        touchClipOff();
        const char *hints[] = {"A", "Choose", "+", m->yes, "B", m->no};
        drawHintRow(x, y + h - 44, 780, hints, 3);
        return;
    }
    if (m->kind == MODAL_PICKER) {
        int rows = app->games.count < MODAL_ROWS ? app->games.count : MODAL_ROWS;
        int h = 130 + rows * PICKER_PITCH;
        panel(640, h, &x, &y);
        fontDrawClipped(FONT_BOLD, UI_H2, x + 32, y + 28, 576, m->title, C_TEXT);
        int list_y = y + 74, view_h = rows * PICKER_PITCH - 6;
        modalFollow(m, rows, 0);
        int px = smoothBy(&m->top, &m->smooth, 0, app->games.count, PICKER_PITCH, 6, view_h);
        int ry = list_y - px;
        touchScrollArea(x, list_y, 640, view_h, SCROLL_PICKER);
        gfxSetClip(x, list_y, 640, view_h);
        touchClip(x, list_y, 640, view_h);
        for (int i = m->top; i < app->games.count && ry < list_y + view_h; i++) {
            Game *g = &app->games.items[i];
            bool sel = i == m->sel;
            touchAdd(x + 24, ry, 592, 54, &m->sel, i, K_A);  // A tap picks it.
            gfxFillRoundRect(x + 24, ry, 592, 54, 12, sel ? C_SURFACE2 : C_SURFACE);
            if (sel)
                gfxFillRoundRect(x + 24, ry + 11, 4, 32, 2, C_ACCENT);
            drawGameIcon(g, x + 38, ry + 7, 40, 8);
            fontDrawClipped(FONT_BOLD, 16, x + 92, ry + 8, 500, g->name, C_TEXT);
            char v[64];
            snprintf(v, sizeof(v), "Version %s", versionOf(g));
            fontDraw(FONT_REGULAR, 13, x + 92, ry + 31, v, C_TEXT3);
            ry += PICKER_PITCH;
        }
        gfxResetClip();
        touchClipOff();
        drawModalButtons(x, y + h - 44, 640, m->yes, m->no, NULL);
        return;
    }
    if (m->kind == MODAL_FILTER) {
        int rows = m->filter_count, w = 760;
        int h = 170 + rows * 58;
        panel(w, h, &x, &y);
        // A tap outside the box closes it, as B does; one in it, between its rows, does nothing.
        touchAdd(0, 0, GFX_WIDTH, GFX_HEIGHT, &m->outside, 1, K_B);
        touchAdd(x, y, w, h, NULL, 0, 0);
        fontDrawClipped(FONT_BOLD, UI_H2, x + 32, y + 28, w - 64, m->title, C_TEXT);
        fontDrawClipped(FONT_REGULAR, 15, x + 32, y + 62, w - 64, m->text, C_TEXT2);
        int ry = y + 96;
        for (int i = 0; i < rows; i++) {
            const FilterRow *r = &m->filter[i];
            bool sel = i == m->sel;
            touchAdd(x + 24, ry, w - 48, 52, &m->sel, i, K_A);
            gfxFillRoundRect(x + 24, ry, w - 48, 52, 12, sel ? C_SURFACE2 : C_SURFACE);
            if (sel)
                gfxFillRoundRect(x + 24, ry + 10, 4, 32, 2, C_ACCENT);
            fontDrawMiddle(FONT_BOLD, 16, x + 44, (float)ry + 26, r->title, C_TEXT);
            char value[160];
            bool changed;
            if (r->options) {
                snprintf(value, sizeof(value), "%s", r->options[*r->value]);
                changed = *r->value != r->reset;
            } else {
                if (r->text[0])
                    snprintf(value, sizeof(value), "\"%s\"", r->text);
                else
                    snprintf(value, sizeof(value), "Any  (A to type)");
                changed = r->text[0] != '\0';
            }
            // The value in a box, with a drop-down arrow; in the highlight when it isn't the usual one.
            gfxFillRoundRect(FILTER_BOX_X(x), ry + 7, FILTER_BOX_W(w), 38, 10, sel ? C_SURFACE : C_SURFACE2);
            fontDrawClipped(FONT_BOLD, 16, FILTER_BOX_X(x) + 16, ry + 17, FILTER_BOX_W(w) - 60, value,
                            changed ? C_ACCENT : C_TEXT2);
            if (r->options) {
                float cx = (float)(FILTER_BOX_X(x) + FILTER_BOX_W(w) - 24), cy = (float)ry + 26;
                gfxLine(cx - 6, cy - 3, cx, cy + 3, 2.2f, sel ? C_TEXT : C_TEXT3);
                gfxLine(cx, cy + 3, cx + 6, cy - 3, 2.2f, sel ? C_TEXT : C_TEXT3);
            }
            ry += 58;
        }
        if (m->drop) {
            // The open row's choices, under its box (above it when there's no room below).
            const FilterRow *r = &m->filter[m->drop - 1];
            int row_y = y + 96 + (m->drop - 1) * 58, lx = FILTER_BOX_X(x), lw = FILTER_BOX_W(w);
            int lh = r->count * FILTER_ITEM_H + 12, ly = row_y + 50;
            if (ly + lh > GFX_HEIGHT - 12)
                ly = row_y + 4 - lh;
            if (ly < 12)  // Too long for either side (a site's categories): as low as it fits.
                ly = GFX_HEIGHT - 12 - lh < 12 ? 12 : GFX_HEIGHT - 12 - lh;
            touchAdd(x, y, w, h, NULL, 0, K_B);  // A tap anywhere else in the box closes the list.
            touchAdd(lx, ly, lw, lh, NULL, 0, K_B);  // So does one on its edge (it may hang below the box).
            uiRing(lx, ly, lw, lh, 14, 1, C_OUTLINE);
            gfxFillRoundRect(lx, ly, lw, lh, 14, C_SURFACE2);
            for (int j = 0; j < r->count; j++) {
                int iy = ly + 6 + j * FILTER_ITEM_H;
                bool hi = j == m->drop_sel;
                touchAdd(lx + 6, iy, lw - 12, FILTER_ITEM_H, &m->drop_sel, j, K_A);
                if (hi)
                    gfxFillRoundRect(lx + 6, iy, lw - 12, FILTER_ITEM_H, 10, C_ACCENT_DIM);
                if (j == *r->value)
                    uiIcon(ICON_CHECK, (float)lx + 28, (float)iy + FILTER_ITEM_H / 2, 14, C_ACCENT);
                fontDrawMiddle(FONT_BOLD, 16, lx + 50, (float)iy + FILTER_ITEM_H / 2, r->options[j],
                               hi ? C_TEXT : C_TEXT2);
            }
            const char *hints[] = {"A", "Pick", "B", "Close"};
            drawHintRow(x, y + h - 44, w, hints, 2);
            return;
        }
        const char *hints[] = {"A", "Choose", "X", "Reset", "B", "Done"};
        drawHintRow(x, y + h - 44, w, hints, 3);
        return;
    }
    if (m->kind == MODAL_QR) {
        // One code: the phone page (its keyed address, so nothing is typed), made
        // for this mod. On the phone: Open on the site, download, Send. The file
        // installs here as this mod. X: the mod's page alone (sel 1), as before.
        int w = 900, h = 480;
        panel(w, h, &x, &y);
        fontDrawClipped(FONT_BOLD, UI_H2, x + 32, y + 28, w - 64, m->title, C_TEXT);
        const char *url = m->text;
        if (!strncmp(url, "https://", 8))
            url += 8;
        if (!strncmp(url, "www.", 4))
            url += 4;
        bool nexus = strstr(url, "nexusmods.com") != NULL;
        const char *site = nexus ? "Nexus Mods" : "GameBanana";
        bool phone = app->phone_on && app->qr_size;
        bool page_only = m->sel == 1 || !phone;
        const uint8_t *modules = page_only ? app->link_qr : app->qr;
        int size = page_only ? app->link_qr_size : app->qr_size;
        int qx = x + 32, qy = y + 80, box = 330;
        int quiet = 4, mod = box / (size + 2 * quiet);
        mod = mod < 3 ? 3 : mod;
        int side = (size + 2 * quiet) * mod;
        gfxFillRoundRect(qx, qy, side, side, 14, GFX_RGB(255, 255, 255));
        for (int r = 0; r < size; r++)
            for (int c = 0; c < size; c++)
                if (modules[r * size + c])
                    gfxFillRect(qx + (quiet + c) * mod, qy + (quiet + r) * mod, mod, mod, GFX_RGB(0, 0, 0));
        int tx = qx + box + 36, tw = x + w - 32 - tx, ty = qy;
        char line[300];
        if (page_only) {
            snprintf(line, sizeof(line), "Scan it with your phone: the mod's page on %s opens.", site);
            ty += uiText(FONT_REGULAR, 18, tx, ty, tw, 26, 4, line, C_TEXT) * 26 + 12;
            if (!phone)
                ty += uiText(FONT_REGULAR, 15, tx, ty, tw, 22, 4,
                             "No network yet, so the file can't come back from the phone: connect the console "
                             "to the same Wi-Fi as your phone.",
                             C_TEXT2) * 22 + 12;
        } else {
            static const char *const how[3] = {"Scan it with your phone.", NULL, "Tap Send and pick the file."};
            snprintf(line, sizeof(line), "Tap Open on %s and download the file.", site);
            for (int i = 0; i < 3; i++) {
                gfxFillCircle(tx + 13, ty + 13, 13, C_ACCENT_DIM);
                char n[4];
                snprintf(n, sizeof(n), "%d", i + 1);
                fontDrawCentered(FONT_BOLD, 15, tx + 13, ty + 13, n, C_ACCENT);
                ty += uiText(FONT_REGULAR, 18, tx + 40, ty, tw - 40, 26, 2, how[i] ? how[i] : line, C_TEXT) * 26 + 10;
            }
            snprintf(line, sizeof(line), "It installs here by itself, for %s.", app->sgame ? app->sgame->name : "this game");
            ty += 6;
            ty += uiText(FONT_BOLD, 17, tx, ty, tw, 25, 2, line, C_TEXT) * 25 + 16;
            if (app->phone.verb[0]) {
                double f = app->phone.total > 0 ? (double)app->phone.done / (double)app->phone.total : 0;
                snprintf(line, sizeof(line), "Receiving %s  ·  %d%%", app->phone.file, (int)(f * 100));
                fontDrawClipped(FONT_REGULAR, 15, tx, ty, tw, line, C_TEXT2);
                uiProgress(tx, ty + 26, tw, 8, f, C_ACCENT);
            } else {
                uiSpinner((float)tx + 10, (float)ty + 10, 9, app->t, C_TEXT3);
                fontDraw(FONT_REGULAR, 15, tx + 30, ty, "Waiting for the file. Keep this open.", C_TEXT2);
            }
            ty += 52;
        }
        if (nexus)
            ty += uiText(FONT_REGULAR, 14, tx, ty, tw, 20, 3,
                         "Nexus Mods asks you to log in. A free account can download: choose Slow download.",
                         C_TEXT3) * 20 + 8;
        else
            ty += uiText(FONT_REGULAR, 14, tx, ty, tw, 20, 3,
                         "Or skip the phone: press A on this page and KaiMods downloads it itself.", C_TEXT3) * 20 + 8;
        snprintf(line, sizeof(line), "On a PC: %s", url);
        fontDrawClipped(FONT_REGULAR, 14, tx, ty, tw, line, C_TEXT3);
        drawModalButtons(x, y + h - 44, w, NULL, "Close", !phone ? NULL : page_only ? "Send code" : "Page only");
        return;
    }
    if (m->kind == MODAL_MENU) {
        // Choices with a line under each (subs) are taller, in a wider box; text goes above them.
        int rows = m->item_count;
        bool two = false;
        for (int i = 0; i < rows; i++)
            two |= m->subs[i] != NULL;
        int w = two ? 680 : 520, pitch = two ? 64 : 52, rh = two ? 58 : 46;
        static char lines[6][256];
        int tn = m->text[0] ? uiWrap(FONT_REGULAR, 15, m->text, w - 64, lines, 6) : 0;
        int h = 130 + rows * pitch + (tn ? tn * 21 + 10 : 0);
        panel(w, h, &x, &y);
        fontDrawClipped(FONT_BOLD, UI_H2, x + 32, y + 28, w - 64, m->title, C_TEXT);
        int ry = y + 70;
        for (int i = 0; i < tn; i++)
            fontDraw(FONT_REGULAR, 15, x + 32, ry + i * 21, lines[i], C_TEXT2);
        ry += tn ? tn * 21 + 10 : 4;
        for (int i = 0; i < rows; i++) {
            bool sel = i == m->sel;
            touchAdd(x + 24, ry, w - 48, rh, &m->sel, i, K_A);  // A tap chooses it.
            gfxFillRoundRect(x + 24, ry, w - 48, rh, 12, sel ? C_SURFACE2 : C_SURFACE);
            if (sel)
                gfxFillRoundRect(x + 24, ry + (rh - 28) / 2, 4, 28, 2, C_ACCENT);
            if (two) {
                fontDrawClipped(FONT_BOLD, 16, x + 44, ry + 8, w - 96, m->items[i], C_TEXT);
                if (m->subs[i])
                    fontDrawClipped(FONT_REGULAR, 13, x + 44, ry + 32, w - 96, m->subs[i], C_TEXT3);
            } else {
                fontDrawMiddle(FONT_BOLD, 16, x + 44, ry + 23, m->items[i], C_TEXT);
            }
            ry += pitch;
        }
        drawModalButtons(x, y + h - 44, w, m->yes, m->no, NULL);
        return;
    }
    if (m->kind == MODAL_CHECKS) {
        int n = m->check_count, rows = n < MODAL_ROWS ? n : MODAL_ROWS, w = 860;
        if (rows < 1)
            rows = 1;
        int h = 176 + rows * CHECK_PITCH;
        panel(w, h, &x, &y);
        fontDrawClipped(FONT_BOLD, UI_H2, x + 32, y + 28, w - 64, m->title, C_TEXT);
        fontDrawClipped(FONT_REGULAR, 15, x + 32, y + 64, w - 64, m->text, C_TEXT2);
        int list_y = y + 98, view_h = rows * CHECK_PITCH - 6;
        if (!n)
            fontDraw(FONT_REGULAR, 16, x + 44, list_y + 16, "Nothing here.", C_TEXT3);
        modalFollow(m, rows, 0);
        int px = smoothBy(&m->top, &m->smooth, 0, n, CHECK_PITCH, 6, view_h);
        int ry = list_y - px;
        touchScrollArea(x, list_y, w, view_h, SCROLL_CHECKS);
        gfxSetClip(x, list_y, w, view_h);
        touchClip(x, list_y, w, view_h);
        for (int i = m->top; i < n && ry < list_y + view_h; i++) {
            CheckRow r;
            memset(&r, 0, sizeof(r));
            m->check_row(app, i, &r);
            bool sel = i == m->sel;
            touchAdd(x + 24, ry, w - 48, 52, &m->sel, i, K_A);         // A tap: A (opens a folder, ticks the rest).
            touchAdd(x + 24, ry, 60, 52, &m->sel, i, m->check_box_key);  // On the box: ticks it.
            gfxFillRoundRect(x + 24, ry, w - 48, 52, 12, sel ? C_SURFACE2 : C_SURFACE);
            if (sel)
                gfxFillRoundRect(x + 24, ry + 10, 4, 32, 2, C_ACCENT);
            gfxFillRoundRect(x + 40, ry + 14, 24, 24, 6,
                             r.state == 2 ? C_ACCENT : r.state == 1 ? C_ACCENT_DIM : C_OUTLINE);
            if (r.state)
                uiIcon(ICON_CHECK, (float)x + 52, (float)ry + 26, 14, r.state == 2 ? C_ON_ACCENT : C_ACCENT);
            if (r.game)
                drawGameIcon(r.game, x + 76, ry + 7, 38, 8);
            else
                uiIcon(r.icon, (float)x + 95, (float)ry + 26, 18, r.opens ? C_ACCENT : C_TEXT3);
            fontDrawClipped(FONT_BOLD, 16, x + 128, ry + 7, w - 200, r.label, C_TEXT);
            fontDrawClipped(FONT_REGULAR, 13, x + 128, ry + 30, w - 200, r.sub, C_TEXT3);
            if (r.opens)
                fontDrawMiddle(FONT_BOLD, 20, x + w - 56, (float)ry + 26, ">", C_TEXT3);
            ry += CHECK_PITCH;
        }
        gfxResetClip();
        touchClipOff();
        fontDrawMiddle(FONT_BOLD, 15, x + 32, (float)y + h - 32, m->status, C_TEXT2);
        drawHintRow(x, y + h - 44, w, m->hints, m->hint_count);
        return;
    }
    if (m->kind == MODAL_DETAILS && m->mod) {
        Mod *mod = m->mod;
        int h = 560;
        panel(820, h, &x, &y);
        fontDrawClipped(FONT_BOLD, 24, x + 32, y + 28, 756, mod->name, C_TEXT);
        char line[400], size[24];
        strBytes(size, sizeof(size), mod->bytes);
        int at = 0;
        line[0] = '\0';
        if (mod->author[0])
            at += snprintf(line + at, sizeof(line) - (size_t)at, "by %s  ·  ", mod->author);
        if (mod->version[0] && at < (int)sizeof(line))
            at += snprintf(line + at, sizeof(line) - (size_t)at, "version %s  ·  ", mod->version);
        if (at < (int)sizeof(line))
            snprintf(line + at, sizeof(line) - (size_t)at, "%d file%s, %s", mod->files, mod->files == 1 ? "" : "s",
                     size);
        fontDrawClipped(FONT_REGULAR, 15, x + 32, y + 66, 756, line, C_TEXT3);
        int cy = y + 98, cx = x + 32;
        if (!strncmp(mod->source, "gamebanana", 10))
            cx += uiChip(cx, cy, "GameBanana", C_INFO, C_INFO_DIM) + 6;
        else if (!strncmp(mod->source, "nexus", 5))
            cx += uiChip(cx, cy, "Nexus Mods", C_INFO, C_INFO_DIM) + 6;
        else if (!strncmp(mod->source, "inbox", 5) || !strncmp(mod->source, "files", 5))
            cx += uiChip(cx, cy, "Your file", C_INFO, C_INFO_DIM) + 6;
        if (mod->kinds & MOD_KIND_IPS)
            cx += uiChip(cx, cy, "Code patch", C_TEXT2, C_SURFACE2) + 6;
        if (mod->kinds & MOD_KIND_ROMFS)
            cx += uiChip(cx, cy, "Data", C_TEXT2, C_SURFACE2) + 6;
        if (mod->game_version[0]) {
            char v[64];
            snprintf(v, sizeof(v), "For %s", mod->game_version);
            cx += uiChip(cx, cy, v, C_TEXT2, C_SURFACE2) + 6;
        }
        if (mod->state == MOD_ON)
            uiChip(cx, cy, "On", C_ON, C_ON_DIM);
        else if (mod->state == MOD_PARTIAL)
            uiChip(cx, cy, "Needs repair", C_WARN, C_WARN_DIM);
        int ty = cy + 42;
        int n = uiText(FONT_REGULAR, 16, x + 32, ty, 756, 23, 7, mod->summary[0] ? mod->summary : "No description.",
                       C_TEXT2);
        ty += n * 23 + 14;
        if (mod->notes[0]) {
            static char note_lines[6][256];
            int lines = uiWrap(FONT_REGULAR, 15, mod->notes, 740, note_lines, 6);
            gfxFillRoundRect(x + 24, ty - 6, 772, lines * 22 + 22, 12, C_WARN_DIM);
            uiText(FONT_REGULAR, 15, x + 40, ty + 4, 740, 22, 6, mod->notes, C_WARN);
            ty += lines * 22 + 30;
        }
        if (mod->has_undo) {
            uiText(FONT_REGULAR, 15, x + 32, ty, 756, 21, 4,
                   mod->undo_note[0] ? mod->undo_note : "Turning it off installs a restore file first.", C_INFO);
        }
        char src[300];
        snprintf(src, sizeof(src), "Source: %s  ·  Folder: %s", mod->source,
                 mod->slug);
        fontDrawClipped(FONT_REGULAR, 13, x + 32, y + h - 76, 756, src, C_TEXT3);
        const char *a = mod->state == MOD_OFF ? "Turn on" : mod->state == MOD_UNDO_PENDING ? "Finish" : "Turn off";
        drawModalButtons(x, y + h - 44, 820, a, "Close", "Delete");
    }
}

// While files move over the cable (and a moment after): what's moving, and
// what the PC did last, over the page's bottom right. It goes by itself.
static void drawTransfers(App *app)
{
    if (!app->xfer_shown)
        return;
    XferEvent ev[5];
    int n = xferLogRecent(ev, 5);
    int w = 470, h = 108 + n * 26, x = GFX_WIDTH - 20 - w, y = BOTTOM - 8 - h;
    touchAdd(x, y, w, h, NULL, 0, 0);  // Taps on it go nowhere (not to the page under it).
    gfxBlendRoundRect(x + 4, y + 6, w, h, 18, GFX_RGB(0, 0, 0), 60);
    uiRing(x, y, w, h, 18, 1, C_OUTLINE);
    gfxFillRoundRect(x, y, w, h, 18, C_SURFACE);
    const PcStatus *pc = &app->pc;
    bool moving = pc->verb[0] != '\0';
    char line[200];
    if (moving && pc->total > 0)
        snprintf(line, sizeof(line), "PC: %s  %d%%", pc->verb, (int)(pc->done * 100 / pc->total));
    else
        snprintf(line, sizeof(line), "PC: %s", moving ? pc->verb : "Done");
    if (moving)
        uiSpinner((float)x + 26, (float)y + 26, 8, app->t, C_ACCENT);
    else
        uiIcon(ICON_CHECK, (float)x + 26, (float)y + 26, 16, C_ON);
    fontDrawMiddle(FONT_BOLD, 17, x + 46, (float)y + 26, line, C_TEXT);
    if (pc->speed[0])
        fontDrawMiddle(FONT_REGULAR, 13, x + w - 20 - fontTextWidth(FONT_REGULAR, 13, pc->speed), (float)y + 26,
                       pc->speed, C_TEXT3);
    // The file moving now, and how far.
    fontDrawClipped(FONT_REGULAR, 15, x + 20, y + 46, w - 40, moving ? pc->file : "Nothing moving now", C_TEXT2);
    double frac = moving ? (pc->total > 0 ? (double)pc->done / (double)pc->total : 0.0) : 1.0;
    uiProgress(x + 20, y + 74, w - 40, 6, frac, moving ? C_ACCENT : C_ON);
    // The last things the PC did, newest first.
    for (int i = 0; i < n; i++) {
        int ly = y + 92 + i * 26;
        Color c = ev[i].kind == XFER_RECEIVED ? C_ON
                  : ev[i].kind == XFER_SENT   ? C_INFO
                  : ev[i].kind == XFER_FAILED || ev[i].kind == XFER_DELETED ? C_DANGER
                                                                           : C_TEXT2;
        const char *verb = xferVerb(ev[i].kind);
        fontDraw(FONT_BOLD, 14, x + 20, ly + 4, verb, c);
        int vx = x + 20 + 96;
        char what[XFER_PATH_MAX + 64];
        if (ev[i].bytes > 0 && (ev[i].kind == XFER_RECEIVED || ev[i].kind == XFER_SENT)) {
            char size[32];
            strBytes(size, sizeof(size), ev[i].bytes);
            snprintf(what, sizeof(what), "%s  (%s)", pathName(ev[i].path), size);
        } else {
            snprintf(what, sizeof(what), "%s", pathName(ev[i].path));
        }
        fontDrawClipped(FONT_REGULAR, 14, vx, ly + 4, x + w - 20 - vx, what, C_TEXT);
    }
}

static void drawToast(App *app)
{
    if (!app->toast[0])
        return;
    int w = fontTextWidth(FONT_BOLD, 16, app->toast) + 56;
    int x = (GFX_WIDTH - w) / 2, y = GFX_HEIGHT - 110;
    gfxFillRoundRect(x, y, w, 44, 22, C_SURFACE2);
    gfxFillCircle(x + 24, y + 22, 6, C_ON);
    fontDrawMiddle(FONT_BOLD, 16, x + 40, (float)y + 22, app->toast, C_TEXT);
}

// ---- Files > Your phone (drawing)

static void drawPhone(App *app)
{
    drawTitle("Your phone", "Send mods from your phone's browser, and save the Album's screenshots and videos to it.");
    phoneQr(app);
    const char *hints[] = {"Y", "New code", "B", "Back"};
    if (!app->phone_on || !app->qr_size) {
        drawEmpty(300, ICON_PHONE, app->phone_failed ? "The phone page didn't start" : "No network",
                  app->phone_failed ? "KaiMods couldn't open its port (8090). Close KaiMods and open it again."
                                    : "Connect the Switch to your Wi-Fi (System Settings, Internet), then come "
                                      "back here.");
        uiHints(hints + 2, 1);
        return;
    }
    // Dark modules on white, with the light border scanners need, whatever the mode.
    int mod = 8, quiet = 4, side = (app->qr_size + 2 * quiet) * mod;
    int qx = LEFT, qy = TOP + 70;
    gfxFillRoundRect(qx - 8, qy - 8, side + 16, side + 16, 18, GFX_RGB(255, 255, 255));
    for (int y = 0; y < app->qr_size; y++)
        for (int x = 0; x < app->qr_size; x++)
            if (app->qr[y * app->qr_size + x])
                gfxFillRect(qx + (quiet + x) * mod, qy + (quiet + y) * mod, mod, mod, GFX_RGB(0, 0, 0));
    // Beside it: how, the address (to type), and what the phone is doing.
    int rx = qx + side + 56, rw = RIGHT - rx;
    static const char *const steps[] = {
        "1.  Join the same Wi-Fi as your Switch.",
        "2.  Point your phone's camera at the code, and open the link.",
        "3.  Send a mod's file: it goes to Downloads, and KaiMods asks to install it.",
        "4.  Album: tap a screenshot or video to open it, or Save to keep it.",
    };
    int y = qy;
    for (int i = 0; i < 4; i++) {
        y += uiText(FONT_REGULAR, 17, rx, y, rw, 25, 2, steps[i], C_TEXT) * 25 + 10;
    }
    y += 8;
    // A PC can't scan the code: a short address, and a code to type there.
    char addr[64], code[16];
    snprintf(addr, sizeof(addr), "%s:%d", app->phone_ip, PHONE_PORT);
    snprintf(code, sizeof(code), "%.3s %.3s", app->phone_code, app->phone_code + 3);
    fontDraw(FONT_REGULAR, 14, rx, y, "On a PC (or to type it): open this address, and enter the code", C_TEXT3);
    fontDraw(FONT_BOLD, 22, rx, y + 22, addr, C_TEXT);
    int cx = rx + fontTextWidth(FONT_BOLD, 22, addr) + 28;
    fontDraw(FONT_REGULAR, 15, cx, y + 27, "Code", C_TEXT3);
    fontDraw(FONT_BOLD, 22, cx + fontTextWidth(FONT_REGULAR, 15, "Code") + 10, y + 22, code, C_ACCENT);
    y += 66;
    char line[300];
    if (app->phone.verb[0] && app->phone.total > 0) {
        snprintf(line, sizeof(line), "Receiving %s: %d%%", app->phone.file,
                 (int)(app->phone.done * 100 / app->phone.total));
        uiChip(rx, y, line, C_ACCENT, C_ACCENT_DIM);
        uiProgress(rx, y + 40, rw - 20, 8, (double)app->phone.done / (double)app->phone.total, C_ACCENT);
    } else if (app->phone.code_misses >= PHONE_CODE_TRIES) {
        uiChip(rx, y, "Too many wrong codes typed: Y for a new code", C_WARN, C_WARN_DIM);
    } else {
        const char *state = app->phone.asked ? "Your phone has the page open" : "Waiting for your phone";
        uiChip(rx, y, state, app->phone.asked ? C_ON : C_TEXT2, app->phone.asked ? C_ON_DIM : C_SURFACE2);
    }
    y += 64;
    uiText(FONT_REGULAR, 15, rx, y, rw, 22, 4,
           "Quickest for a mod: open it in Get mods and press Y. Scan that code, download the file on your phone "
           "(Nexus Mods too, with a free account) and tap Send: it installs by itself.",
           C_TEXT2);
    uiHints(hints, 2);
}

// ---- Settings > Themes (drawing)

#define LOOK_ROW_H 54
#define LOOK_STEP 64

static void lookRow(App *app, int index, int y, const char *title, const char *text, int text_w)
{
    uiCard(LEFT, y, RIGHT - LEFT, LOOK_ROW_H, app->look_sel == index);
    touchAdd(LEFT, y, RIGHT - LEFT, LOOK_ROW_H, &app->look_sel, index, K_A);
    fontDraw(FONT_BOLD, 17, LEFT + 24, y + 6, title, C_TEXT);
    fontDrawClipped(FONT_REGULAR, 14, LEFT + 24, y + 31, text_w, text, C_TEXT2);
}

// Two choices side by side in a row (on: the one picked); a tap picks one.
static void lookChoice(App *app, int index, int y, const char *left, const char *right, int on)
{
    const char *names[2] = {left, right};
    int pw = 140, sx = LEFT + 290, sy = y + 8;
    // Set apart from the row under it, picked or not.
    gfxFillRoundRect(sx, sy, 2 * pw + 8, 38, 19, app->look_sel == index ? C_TOP_BAR : C_SURFACE2);
    for (int i = 0; i < 2; i++) {
        int px = sx + 4 + i * pw;
        if (i == on)
            gfxFillRoundRect(px, sy + 4, pw, 30, 15, C_ACCENT);
        touchAdd(px, y, pw, LOOK_ROW_H, &app->look_sel, index, i == 0 ? K_LEFT : K_RIGHT);  // Tapped: that one.
        fontDrawCentered(FONT_BOLD, 15, px + pw / 2, sy + 19, names[i], i == on ? C_ON_ACCENT : C_TEXT2);
    }
}

// The themes side by side, each with a dot of its colour; a tap picks one.
static void themeChoice(App *app, int y)
{
    int pw = 150, sx = LEFT + 290, sy = y + 8;
    gfxFillRoundRect(sx, sy, UI_THEMES * pw + 8, 38, 19, app->look_sel == LOOK_THEME ? C_TOP_BAR : C_SURFACE2);
    for (int i = 0; i < UI_THEMES; i++) {
        int px = sx + 4 + i * pw;
        bool on = i == app->palette;
        if (on)
            gfxFillRoundRect(px, sy + 4, pw, 30, 15, C_ACCENT);
        touchAdd(px, y, pw, LOOK_ROW_H, &app->theme_tap, i + 1, K_A);
        int tw = fontTextWidth(FONT_BOLD, 15, UI_THEME_NAMES[i]), dx = px + (pw - tw - 18) / 2;
        Color dot = uiThemeAccent(i, app->light);
        gfxFillCircle(dx + 5, sy + 19, 6, on ? C_ON_ACCENT : dot);
        if (on)
            gfxFillCircle(dx + 5, sy + 19, 4, dot);
        fontDrawMiddle(FONT_BOLD, 15, dx + 18, (float)sy + 19, UI_THEME_NAMES[i], on ? C_ON_ACCENT : C_TEXT2);
    }
}

static void drawLook(App *app)
{
    drawTitle("Themes", NULL);
    int y = TOP + 48, step = LOOK_STEP;
    // The colours: plain greys, or a game series'.
    lookRow(app, LOOK_THEME, y, "Theme", "Its colours", 220);
    themeChoice(app, y);
    y += step;
    // Dark or light.
    lookRow(app, LOOK_MODE, y, "Mode", "Left and right, or A", 220);
    lookChoice(app, LOOK_MODE, y, "Dark", "Light", app->light ? 1 : 0);
    y += step;
    // Pages sliding, or (easier on some eyes) fading.
    lookRow(app, LOOK_MOTION, y, "Motion",
            app->calm ? "Reduced: pages fade in place" : "Full: pages slide with your finger", 260);
    lookChoice(app, LOOK_MOTION, y, "Full", "Reduced", app->calm ? 1 : 0);
    const char *hints[] = {"Left/Right", "Change", "A", "Select", "B", "Back"};
    uiHints(hints, 3);
}

// ---- The tour (drawing)

// A page's picture, in the card at x, y (w by h).
static void tourArt(const TourPage *t, int x, int y, int w, int h)
{
    int cx = x + w / 2, cy = y + h / 2;
    if (t->icon == TOUR_LOGO) {
        gfxFillRoundRect(cx - 90, cy - 90, 180, 180, 48, C_ACCENT);
        fontDrawCentered(FONT_BOLD, 110, (float)cx, (float)cy, "K", C_ON_ACCENT);
    } else {
        gfxFillCircle(cx, cy, 120, C_ACCENT_DIM);
        uiIcon(t->icon, (float)cx, (float)cy, 72, C_ACCENT);
    }
}

static void drawTour(App *app)
{
    const Tour *tour = tourNow(app);
    int pages = tour->count;
    int page = app->tour_page < 0 || app->tour_page >= pages ? 0 : app->tour_page;
    const TourPage *t = &tour->pages[page];
    // The name at the top left, how far along at the top right.
    gfxFillRoundRect(LEFT, 20, 34, 34, 10, C_ACCENT);
    fontDrawCentered(FONT_BOLD, 22, LEFT + 17, 37, "K", C_ON_ACCENT);
    fontDrawMiddle(FONT_BOLD, 24, LEFT + 46, 37, KAIMODS_NAME, C_TEXT);
    fontDrawMiddle(FONT_REGULAR, 15, LEFT + 46 + fontTextWidth(FONT_BOLD, 24, KAIMODS_NAME) + 8, 40,
                   "v" KAIMODS_VERSION, C_TEXT3);
    char along[32];
    snprintf(along, sizeof(along), "%d of %d", page + 1, pages);
    fontDrawMiddle(FONT_REGULAR, 16, RIGHT - fontTextWidth(FONT_REGULAR, 16, along), 37, along, C_TEXT2);
    // The picture, then what to know beside it.
    int ax = LEFT + 20, ay = 148, aw = 420, ah = 440;
    gfxFillRoundRect(ax, ay, aw, ah, 28, C_SURFACE);
    tourArt(t, ax, ay, aw, ah);
    int x = ax + aw + 60, w = RIGHT - x;
    static char lines[4][256];
    int text_h = 58 + uiWrap(FONT_REGULAR, 19, t->lead, w, lines, 3) * 28 + 22;
    for (int i = 0; i < TOUR_POINTS && t->points[i]; i++)
        text_h += uiWrap(FONT_REGULAR, 18, t->points[i], w - 34, lines, 3) * 26 + 14;
    int y = ay + (ah - (text_h - 14)) / 2;
    fontDraw(FONT_BOLD, 34, x, y, t->title, C_TEXT);
    y += 58;
    y += uiText(FONT_REGULAR, 19, x, y, w, 28, 3, t->lead, C_TEXT2) * 28 + 22;
    for (int i = 0; i < TOUR_POINTS && t->points[i]; i++) {
        const char *text = t->points[i];
        if (text[0] >= '1' && text[0] <= '9' && text[1] == '.' && text[2] == ' ') {
            char number[2] = {text[0], 0};
            gfxFillCircle(x + 11, y + 10, 12, C_ACCENT);
            fontDrawCentered(FONT_BOLD, 14, (float)x + 11, (float)y + 10, number, C_ON_ACCENT);
            text += 3;
        } else {
            gfxFillCircle(x + 11, y + 10, 4, C_TEXT3);
        }
        y += uiText(FONT_REGULAR, 18, x + 34, y, w - 34, 26, 3, text, C_TEXT) * 26 + 14;
    }
    // At the bottom: a dot for each page (tap one to go there), and the buttons.
    int dots_w = (pages - 1) * 20 + 26, dx = (GFX_WIDTH - dots_w) / 2, dy = GFX_HEIGHT - 24;
    for (int i = 0; i < pages; i++) {
        if (i == page) {
            gfxFillRoundRect(dx, dy - 4, 26, 8, 4, C_ACCENT);
            touchAdd(dx - 4, dy - 20, 34, 40, &app->tour_tap, i + 1, 0);
            dx += 26 + 12;
        } else {
            gfxFillCircle(dx + 4, dy, 4, C_TEXT3);
            touchAdd(dx - 6, dy - 20, 20, 40, &app->tour_tap, i + 1, 0);
            dx += 8 + 12;
        }
    }
    const char *last[] = {"B", "Back", "A", tour->last};
    const char *first[] = {"A", "Next", "+", "Skip"};
    const char *middle[] = {"B", "Back", "A", "Next", "+", "Skip"};
    if (page == pages - 1)
        uiHints(last, 2);
    else if (page == 0)
        uiHints(first, 2);
    else
        uiHints(middle, 3);
}

// The page open, without the tabs above it (the picture viewer: the whole screen).
static void drawPage(App *app)
{
    switch (app->view) {
    case VIEW_VIEWER: drawViewer(app); break;
    case VIEW_GAME: drawGamePage(app); break;
    case VIEW_STORE: drawStore(app); break;
    case VIEW_MODPAGE: drawModPage(app); break;
    case VIEW_LOG: drawLog(app); break;
    case VIEW_FILES: drawFolder(app); break;
    case VIEW_TEXT: drawText(app); break;
    case VIEW_LOOK: drawLook(app); break;
    case VIEW_PHONE: drawPhone(app); break;
    case VIEW_TOUR: drawTour(app); break;
    default:
        switch (app->tab) {
        case TAB_GAMES: drawGames(app); break;
        case TAB_FILES: drawFiles(app); break;
        case TAB_SETTINGS: drawSettings(app); break;
        default: break;
        }
    }
}

// The screen as it is, nothing moving.
static void drawScreen(App *app)
{
    if (app->view == VIEW_VIEWER) {
        drawViewer(app);
        return;
    }
    if (app->view == VIEW_TOUR) {
        uiBackground();
        drawTour(app);
        return;
    }
    uiBackground();
    drawTopBar(app);
    drawPage(app);
    drawBottomStatus(app);  // After the page: its button hints say where the bar has room.
}

// ---- Pages that slide: what changed, and drawing it moving

// The picture viewer and the tour have the whole screen (no tabs above them).
static bool fullScreen(int view)
{
    return view == VIEW_VIEWER || view == VIEW_TOUR;
}

static PageKey pageKey(const App *app)
{
    PageKey k = {(int)app->view, 0, 0, 1};
    switch (app->view) {
    case VIEW_TABS:
        k.tab = (int)app->tab;
        k.depth = 0;
        break;
    case VIEW_STORE:
        k.sub = (int)app->src;
        k.depth = 2;
        break;
    case VIEW_MODPAGE: k.depth = 3; break;
    case VIEW_FILES: {
        // A folder in a folder is deeper; the SD card and External Storage are side by side.
        k.sub = !strncmp(app->place_root, "ums", 3);
        size_t n = strlen(app->place_root);
        if (!strncmp(app->dir, app->place_root, n))
            for (const char *c = app->dir + n; *c && k.depth < 30; c++)
                k.depth += *c == '/';
        break;
    }
    case VIEW_TEXT: k.depth = 40; break;
    case VIEW_VIEWER:
        k.sub = app->viewer_index;
        k.depth = 41;
        break;
    case VIEW_TOUR:
        k.sub = app->tour_page;
        k.depth = 42;
        break;
    default: break;  // A game's page, Themes, the log.
    }
    return k;
}

static bool sameKey(const PageKey *a, const PageKey *b)
{
    return a->view == b->view && a->tab == b->tab && a->sub == b->sub && a->depth == b->depth;
}

// The page just left (in SNAP_LAST) goes under the one opened over it.
static void underPush(App *app, const PageKey *k)
{
    Slide *s = &app->slide;
    if (!gfxSnapHas(SNAP_LAST)) {
        s->under_count = 0;  // No picture of it: none of the pages under are shown.
        return;
    }
    if (s->under_count == UNDER_MAX) {
        for (int i = 1; i < UNDER_MAX; i++) {
            gfxSnapCopy(SNAP_UNDER + i - 1, SNAP_UNDER + i);
            s->under[i - 1] = s->under[i];
        }
        s->under_count--;
    }
    gfxSnapCopy(SNAP_UNDER + s->under_count, SNAP_LAST);
    s->under[s->under_count++] = *k;
}

// Back at depth: pages that deep, or deeper, aren't under any more.
static void underPop(App *app, int depth)
{
    Slide *s = &app->slide;
    while (s->under_count > 0 && s->under[s->under_count - 1].depth >= depth)
        s->under_count--;
}

// Before a frame: if the page changed since the last one, its slide begins.
static void slideDetect(App *app)
{
    Slide *s = &app->slide;
    PageKey k = pageKey(app);
    if (!s->has_last) {
        s->last = k;
        s->has_last = true;
        return;
    }
    bool changed = !sameKey(&k, &s->last);
    if (s->back_sent) {
        // A finger let go of a page far enough to go back, and B was pressed:
        // it slides off from there, or (B didn't go anywhere) back in place.
        s->back_sent = false;
        float slope;
        if (changed) {
            underPop(app, k.depth);
            float dur = slideDur((1.0f - s->from) * GFX_WIDTH, s->back_vx, &slope);
            slideStart(app, SLIDE_POP, s->from, dur, slope);
        } else {
            float dur = slideDur((float)s->settle_dx, 0, &slope);
            slideStart(app, SLIDE_SETTLE_BACK, 0, dur, slope);
        }
        s->last = k;
        return;
    }
    if (!changed)
        return;
    PageKey old = s->last;
    s->last = k;
    if (k.depth > old.depth)
        underPush(app, &old);
    else if (k.depth < old.depth)
        underPop(app, k.depth);
    if (s->claimed) {  // A finger turned the tab: its slide is on already.
        s->claimed = false;
        return;
    }
    int kind;
    s->old_tab = -1;
    if (app->calm) {
        kind = SLIDE_FADE;
    } else if (k.view == VIEW_TABS && old.view == VIEW_TABS) {
        kind = SLIDE_PAGER;
        s->old_tab = old.tab;
        s->dir = (k.tab - old.tab + TAB_COUNT) % TAB_COUNT == 1 ? 1 : -1;  // R, or L (round the end too).
    } else if (fullScreen(k.view) || fullScreen(old.view)) {
        kind = k.view == old.view ? SLIDE_PAGER : SLIDE_FADE;  // Picture to picture, page to page; in and out, a fade.
        s->dir = k.sub > old.sub ? 1 : -1;
    } else if (k.view == old.view && k.depth == old.depth && k.sub != old.sub) {
        kind = SLIDE_PAGER;  // Get mods' sites, the SD card and External Storage: side by side.
        s->dir = k.sub > old.sub ? 1 : -1;
    } else if (k.depth != old.depth) {
        kind = k.depth > old.depth ? SLIDE_PUSH : SLIDE_POP;
    } else {
        kind = SLIDE_FADE;
    }
    if (s->old_tab < 0) {
        if (!gfxSnapHas(SNAP_LAST)) {
            s->kind = SLIDE_NONE;  // No picture of the page before: it just changes.
            return;
        }
        gfxSnapCopy(SNAP_OLD, SNAP_LAST);
    }
    slideStart(app, kind, 0, kind == SLIDE_FADE ? 0.18f : SLIDE_BUTTON_S, SLIDE_BUTTON_SLOPE);
}

// Progress of the animation (0-1), slowing to a stop as a page does on a phone.
static float slideProgress(const App *app, double now, bool eased)
{
    const Slide *s = &app->slide;
    double e = s->dur > 0 ? (now - s->t0) / s->dur : 1.0;
    float t = e < 0 ? 0.0f : e > 1 ? 1.0f : (float)e;
    if (eased) {
        // Starts at the slope's speed and comes to rest with no overshoot (cubic Hermite: none for slope <= 3).
        float k = s->slope;
        t = k * (t - 2.0f * t * t + t * t * t) + 3.0f * t * t - 2.0f * t * t * t;
    }
    return s->from + (1.0f - s->from) * t;
}

static int pageTop(const App *app)
{
    return app->view == VIEW_VIEWER ? 0 : PAGE_Y;
}

// The bottom bar (its buttons and kaiHEN's state) stays while pages slide.
#define BAR_Y (GFX_HEIGHT - 48)

static int pageBottom(const App *app)
{
    return app->view == VIEW_VIEWER ? GFX_HEIGHT : BAR_Y;
}

// The page open, moved dx px, inside the part of the screen it covers then.
// opaque: a page of its own beside or over another, so it brings its
// background along; else (the tabs) it moves over the background.
static void drawPageAt(App *app, int dx, bool opaque)
{
    int top = pageTop(app), bottom = pageBottom(app);
    int x0 = dx > 0 ? dx : 0, x1 = dx < 0 ? GFX_WIDTH + dx : GFX_WIDTH;
    if (x1 <= x0)
        return;
    gfxSetBounds(x0, top, x1 - x0, bottom - top);
    gfxSetOffset(dx);
    if (opaque && app->view != VIEW_VIEWER)
        uiBackground();
    drawPage(app);
    gfxSetOffset(0);
    gfxResetClip();
    gfxResetBounds();
}

// A tab other than the one picked, as it is, beside it.
static void drawTabAt(App *app, int tab, int dx)
{
    Tab keep = app->tab;
    app->tab = (Tab)tab;
    drawPageAt(app, dx, false);
    app->tab = keep;
}

// A snapshot of a page, moved dx px, between the tabs and the bottom bar (or the whole screen).
static void drawSnapAt(const App *app, int slot, int dx)
{
    int top = pageTop(app);
    gfxSetBounds(0, top, GFX_WIDTH, pageBottom(app) - top);
    gfxSnapDraw(slot, dx, 255);
    gfxResetBounds();
}

// A page under another one is a little darker, the more it's covered.
static void slideDim(float covered)
{
    unsigned a = (unsigned)(70.0f * (covered < 0 ? 0 : covered > 1 ? 1 : covered));
    if (a)
        gfxBlendRect(0, PAGE_Y, GFX_WIDTH, BAR_Y - PAGE_Y, GFX_RGB(0, 0, 0), a);
}

// A soft shadow along the left edge of a page at x, over the one under it.
static void slideShadow(int x)
{
    if (x <= 0 || x >= GFX_WIDTH)
        return;
    for (int i = 0; i < 12; i++)
        gfxBlendRect(x - 12 + i, PAGE_Y, 1, BAR_Y - PAGE_Y, GFX_RGB(0, 0, 0), (unsigned)(3 + i * 4));
}

static void drawSliding(App *app, double now)
{
    Slide *s = &app->slide;
    int W = GFX_WIDTH;
    if (s->follow == FOLLOW_NONE && s->kind == SLIDE_FADE) {
        drawScreen(app);
        gfxSnapDraw(SNAP_OLD, 0, (unsigned)(255.0f * (1.0f - slideProgress(app, now, false))));
        return;
    }
    float p = slideProgress(app, now, true);
    bool viewer = app->view == VIEW_VIEWER;  // Picture to picture: the whole screen slides.
    if (!viewer)
        uiBackground();
    float tab_pos = (float)app->tab;
    int dx;
    switch (s->follow != FOLLOW_NONE ? -s->follow : s->kind) {
    case -FOLLOW_TABS:
    case SLIDE_SETTLE_TABS: {
        bool finger = s->follow == FOLLOW_TABS;
        int beside = finger ? s->follow_tab : s->settle_tab;
        dx = finger ? s->dx : (int)lroundf((float)s->settle_dx * (1.0f - p));
        drawPageAt(app, dx, false);
        if (beside >= 0)
            drawTabAt(app, beside, dx < 0 ? dx + W : dx - W);
        tab_pos = (float)app->tab - (float)dx / W;
        break;
    }
    case SLIDE_PAGER: {
        int new_dx = (int)lroundf((float)s->dir * (1.0f - p) * W), old_dx = new_dx - s->dir * W;
        if (s->old_tab >= 0)
            drawTabAt(app, s->old_tab, old_dx);
        else
            drawSnapAt(app, SNAP_OLD, old_dx);  // With its background: the new page brings its own.
        drawPageAt(app, new_dx, s->old_tab < 0);
        if (app->view == VIEW_TABS && s->old_tab >= 0)
            tab_pos = (float)s->old_tab + (float)((int)app->tab - s->old_tab) * p;
        break;
    }
    case SLIDE_PUSH:
        // The page opened comes in from the right over the one before, which
        // moves a little way left and darkens.
        drawSnapAt(app, SNAP_OLD, -(int)lroundf(0.3f * W * p));
        slideDim(p);
        dx = (int)lroundf((1.0f - p) * W);
        slideShadow(dx);
        drawPageAt(app, dx, true);
        break;
    case SLIDE_POP:
        // Going back: the page leaving slides off right, the one under it
        // comes back from a little way left.
        drawPageAt(app, -(int)lroundf(0.3f * W * (1.0f - p)), true);
        slideDim(1.0f - p);
        dx = (int)lroundf(p * W);
        slideShadow(dx);
        drawSnapAt(app, SNAP_OLD, dx);
        break;
    case -FOLLOW_BACK:
    case SLIDE_SETTLE_BACK: {
        // A finger pulling the page right: the one under it shows.
        dx = s->follow == FOLLOW_BACK ? s->dx : (int)lroundf((float)s->settle_dx * (1.0f - p));
        float gone = (float)dx / W;
        if (s->under_count > 0)
            drawSnapAt(app, SNAP_UNDER + s->under_count - 1, -(int)lroundf(0.3f * W * (1.0f - gone)));
        slideDim(1.0f - gone);
        slideShadow(dx);
        drawPageAt(app, dx, true);
        break;
    }
    default: drawPageAt(app, 0, false); break;
    }
    if (app->view == VIEW_TOUR) {
        // Its name at the top, its dots and buttons at the bottom: in place while its pages slide.
        gfxSetBounds(0, 0, GFX_WIDTH, PAGE_Y);
        drawPage(app);
        gfxResetClip();
        gfxSetBounds(0, BAR_Y, GFX_WIDTH, GFX_HEIGHT - BAR_Y);
        drawPage(app);
        gfxResetClip();
        gfxResetBounds();
    } else if (!viewer) {
        drawTopBarAt(app, tab_pos);
        // The bottom bar, in place: the page's buttons (the page drawn again, only there).
        gfxSetBounds(0, BAR_Y, GFX_WIDTH, GFX_HEIGHT - BAR_Y);
        drawPage(app);
        gfxResetClip();
        gfxResetBounds();
        drawBottomStatus(app);
    }
}

void appSettle(App *app)
{
    slideDetect(app);
    app->slide.kind = SLIDE_NONE;
}

void appDraw(App *app)
{
    app->dirty = false;
    touchClear();
    uiHintsReset();
    uiSetHintTap(hintTap);  // Every button hint drawn can be tapped.
    double now = nowSeconds(app);
    slideDetect(app);
    Slide *s = &app->slide;
    if (s->kind != SLIDE_NONE && now - s->t0 >= s->dur)
        s->kind = SLIDE_NONE;  // Done: drawn in place from now on.
    bool moving = s->kind != SLIDE_NONE || s->follow != FOLLOW_NONE;
    if (moving) {
        touchMute(true);  // Nothing is where it will be: taps wait for the page to settle.
        drawSliding(app, now);
        touchMute(false);
    } else {
        drawScreen(app);
    }
    gfxSetOffset(0);
    gfxResetBounds();
    gfxResetClip();
    gfxSnapTake(SNAP_LAST);  // What's on screen, under any message or question, for the next change.
    drawTransfers(app);  // Over the page (not in its snapshot), under a toast, a task or a question.
    drawToast(app);  // Under a task or a question, which dim it.
    if (app->task.active)
        drawTask(app);
    if (app->modal.kind != MODAL_NONE)
        drawModal(app);
    // What a finger is on looks pressed until it lifts (or moves: then it scrolls).
    TouchHit pressed;
    if (!moving && touchPressed(&s_touch, &pressed) && (pressed.var || pressed.key) &&
        (pressed.w < GFX_WIDTH || pressed.h < GFX_HEIGHT))  // Not "anywhere else", or a gap that does nothing.
        gfxBlendRoundRect(pressed.x, pressed.y, pressed.w, pressed.h, pressed.h < 28 ? pressed.h / 2 : 14, C_TEXT,
                          40);
    if (moving)
        app->dirty = true;  // The next frame moves it on.
}
