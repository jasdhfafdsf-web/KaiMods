// KaiMods on the console: the framebuffer, the controller, the system's
// keyboard, then app.c's screens until + (or HOME's close) ends it.
#ifdef __SWITCH__

#include <switch.h>

#include <stdio.h>
#include <string.h>

#include "app.h"
#include "files.h"
#include "dump.h"
#include "font.h"
#include "gallery.h"
#include "gfx.h"
#include "input.h"
#include "keyboard_system.h"
#include "log.h"
#include "mods.h"
#include "net.h"
#include "tls.h"
#include "util.h"

static PadState g_pad;
static InputRepeat g_repeat;

// The touchscreen's first finger, in layout pixels (1280 x 720), which is what
// the screen reports. Should it ever report the full 1920 x 1080 (a touch
// past 1280 or 720 shows it), its points are scaled down from then on.
static bool readTouch(int *x, int *y)
{
    static bool full_hd;
    HidTouchScreenState st;
    if (hidGetTouchScreenStates(&st, 1) < 1 || st.count < 1)
        return false;
    int tx = (int)st.touches[0].x, ty = (int)st.touches[0].y;
    if (tx >= 1280 || ty >= 720)
        full_hd = true;
    *x = full_hd ? tx * 2 / 3 : tx;
    *y = full_hd ? ty * 2 / 3 : ty;
    return true;
}

static uint64_t nowNs(void)
{
    return armTicksToNs(armGetSystemTick());
}

static uint64_t readKeys(void)
{
    if (!appletMainLoop())
        return K_QUIT;
    padUpdate(&g_pad);
    u64 down = padGetButtonsDown(&g_pad);
    u64 held = padGetButtons(&g_pad);
    u64 pressed = inputRepeatUpdate(&g_repeat, down, held, nowNs());
    uint64_t keys = 0;
    if (pressed & HidNpadButton_A)
        keys |= K_A;
    if (pressed & HidNpadButton_B)
        keys |= K_B;
    if (pressed & HidNpadButton_X)
        keys |= K_X;
    if (pressed & HidNpadButton_Y)
        keys |= K_Y;
    if (pressed & HidNpadButton_L)
        keys |= K_L;
    if (pressed & HidNpadButton_R)
        keys |= K_R;
    if (pressed & HidNpadButton_ZL)
        keys |= K_ZL;
    if (pressed & HidNpadButton_ZR)
        keys |= K_ZR;
    if (pressed & HidNpadButton_Plus)
        keys |= K_PLUS;
    if (pressed & HidNpadButton_Minus)
        keys |= K_MINUS;
    if (pressed & (HidNpadButton_Up | HidNpadButton_StickLUp))
        keys |= K_UP;
    if (pressed & (HidNpadButton_Down | HidNpadButton_StickLDown))
        keys |= K_DOWN;
    if (pressed & (HidNpadButton_Left | HidNpadButton_StickLLeft))
        keys |= K_LEFT;
    if (pressed & (HidNpadButton_Right | HidNpadButton_StickLRight))
        keys |= K_RIGHT;
    return keys;
}

// How many frames a second go out (while something moves, and on the GPU
// while the screen is kept awake): logged a few times, to see whether the
// 120 Hz screen is used. The screen's own interval isn't asked for: asking
// opens a display event that libounce closes only at exit, after the GPU.
static void frameRate(void)
{
    static uint64_t first, last;
    static int run, logged;
    static double logged_fps;
    uint64_t now = nowNs();
    if (!last || now - last > 50000000ULL) {  // After a pause: a new run of frames.
        first = now;
        run = 0;
    }
    last = now;
    if (++run <= 120 || logged >= 6)
        return;
    double fps = 120.0 * 1e9 / (double)(now - first);  // 120 frames back to back.
    first = now;
    run = 1;
    if (logged && fps > logged_fps * 0.9 && fps < logged_fps * 1.1)
        return;  // About the same as before.
    logLine("frames: %.0f a second", fps);
    logged_fps = fps;
    logged++;
}

static void present(App *app)
{
    gfxBegin();
    appDraw(app);
    gfxEnd();
    frameRate();
}

// Frames keep going out, at every refresh, while nothing changes. When KaiMods
// stopped presenting, the console's screen rested, and on the next press took
// about 0.1 s to wake: the first frames of a slide (drawn within a few ms)
// were each shown for a 30th of a second, then the page jumped half the
// screen to catch up. A slide that began while frames were still going out
// had none of that. GPU only (the CPU would draw whole frames for nothing),
// in focus, and for 5 minutes after the last change.
#define KEEP_AWAKE_NS (5ULL * 60 * 1000000000ULL)

static bool keepScreenAwake(uint64_t still_ns)
{
#ifdef KAIMODS_GPU
    return gfxOnGpu() && still_ns < KEEP_AWAKE_NS && appletGetFocusState() == AppletFocusState_InFocus;
#else
    (void)still_ns;
    return false;
#endif
}

// Quitting closes the screen in an order that leaves nothing for libounce's
// own exit, which runs after the GPU driver has shut down: KaiMods crashed
// instead of going back to the homebrew menu while its window still asked
// for 120 Hz then. The request is taken back while the GPU still draws, and
// once drawing has stopped, the window's display layer is closed (as
// libounce's notes say to before the GPU is opened again: the homebrew menu
// opens it next). The result is logged.
static void screenExit(void)
{
#ifdef __SWITCH2__
    nwindowSetSwapInterval(nwindowGetDefault(), 1);  // Every 60th of a second: the 120 Hz request goes.
#endif
    gfxExit();
#ifdef __SWITCH2__
    Result rc = nwindowReleaseVi2Layer(nwindowGetDefault());
    logLine("exit: screen closed (0x%X)", rc);
#endif
}

static bool cancelPressed(void)
{
    return (readKeys() & (K_B | K_QUIT)) != 0;
}

static bool keyboard(const char *title, const char *initial, char *out, size_t size)
{
    return systemKeyboardText(title, initial, out, size, size - 1) == SYSTEM_KEYBOARD_OK;
}

// KaiMods' own files (the romfs inside its .nro) are copied to the SD card and
// read from there, so KaiMods doesn't keep its .nro open while it runs: a PC
// can then replace it with a new copy over the cable. Only files that changed
// are written. False leaves them to be read from the .nro, as before.
static bool ownFilesOut(void)
{
    char dir[KM_PATH_MAX], ca[KM_PATH_MAX], catalog[KM_PATH_MAX], page[KM_PATH_MAX];
    if (!kmSdPath(dir, sizeof(dir), "kaihen/mods/.cache/app") || !pathJoin(ca, sizeof(ca), dir, "cacert.pem") ||
        !pathJoin(catalog, sizeof(catalog), dir, "catalog") || !pathJoin(page, sizeof(page), dir, "phone.html"))
        return false;
    if (!filesMirror("romfs:/cacert.pem", ca) || !filesMirror("romfs:/catalog", catalog) ||
        !filesMirror("romfs:/phone.html", page))
        return false;
    tlsSetCaPath(ca);
    appSetCatalogDir(catalog);
    appSetPhonePage(page);
    return true;
}

int main(int argc, char **argv)
{
    Result romfs = romfsInit();
    kmSetSdRoot("sdmc:/");
    if (argc > 0 && argv[0])
        filesSetSelf(argv[0]);  // KaiMods itself: Files never deletes it.
    tlsSetCaPath("romfs:/cacert.pem");
    appSetCatalogDir("romfs:/catalog");
    appSetPhonePage("romfs:/phone.html");
    logOpen();
    logLine("romfs 0x%08X", romfs);
    bool own_out = R_SUCCEEDED(romfs) && ownFilesOut();
    if (own_out) {
        romfsExit();
        filesSetSelfFree(true);
        logLine("own files: on the SD card, so a PC can replace KaiMods' .nro while it runs");
    } else {
        logLine("own files: read from the .nro (a PC can't replace it while KaiMods runs)");
    }
    bool net = netInit();
    logLine("network: %s", net ? "on" : "unavailable");
    if (!gfxInit()) {
        logLine("the framebuffer didn't open");
        logClose();
        return 1;
    }
    fontInit();
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&g_pad);
    hidInitializeTouchScreen();
    inputRepeatInit(&g_repeat, HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left | HidNpadButton_Right |
                                   HidNpadButton_StickLUp | HidNpadButton_StickLDown | HidNpadButton_StickLLeft |
                                   HidNpadButton_StickLRight | HidNpadButton_ZL | HidNpadButton_ZR);
    // A first frame while the game list is read.
    gfxBegin();
    gfxClear(GFX_RGB(14, 16, 22));
    fontDrawCentered(FONT_BOLD, 28, GFX_WIDTH / 2, GFX_HEIGHT / 2, "KaiMods", GFX_RGB(238, 241, 247));
    gfxEnd();
    Platform platform = {present, readKeys, nowNs, keyboard, cancelPressed, readTouch};
    App *app = appCreate(&platform);
    uint64_t last_change = nowNs();
    while (app) {
        uint64_t keys = readKeys();
        if (!appUpdate(app, keys))
            break;
        uint64_t now = nowNs();
        bool change = appWantsDraw(app);
        if (change)
            last_change = now;
        if (change || keepScreenAwake(now - last_change))
            present(app);
        else
            svcSleepThread(4000000ULL);  // Nothing to draw: the buttons again in 4 ms, so a press shows at once.
    }
    logLine("exit: closing");
    appDestroy(app);
    logLine("exit: background work stopped");
    dumpExit();
    galleryUnmount();
    fontExit();
    screenExit();
    if (net)
        netExit();
    logLine("bye");
    logClose();
    if (R_SUCCEEDED(romfs) && !own_out)
        romfsExit();
    return 0;
}

#endif
