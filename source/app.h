// KaiMods' screens. Three tabs: Games (each game's page: its mods on and off,
// Get mods, Dump for modding), Files (SD card, External Storage, Album) and
// Settings (mods for every game, Nexus Mods, kaiHEN's mod loader, colours and
// background, log). The PC connection (MTP) and FTP are always on while it
// runs. Platform-free: main.c runs it on the console, tests/preview on the PC.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KAIMODS_NAME "KaiMods"

enum {
    K_A = 1 << 0,
    K_B = 1 << 1,
    K_X = 1 << 2,
    K_Y = 1 << 3,
    K_L = 1 << 4,
    K_R = 1 << 5,
    K_ZL = 1 << 6,
    K_ZR = 1 << 7,
    K_PLUS = 1 << 8,
    K_MINUS = 1 << 9,
    K_UP = 1 << 10,
    K_DOWN = 1 << 11,
    K_LEFT = 1 << 12,
    K_RIGHT = 1 << 13,
    K_RUP = 1 << 14,    // The right stick pushed up or down: scrolls lists and pages.
    K_RDOWN = 1 << 15,
    K_QUIT = 1 << 30,  // The system asks the app to close.
};
#define K_RSTICK (K_RUP | K_RDOWN)

typedef struct App App;

typedef struct {
    // Draws what the app shows now and puts it on the screen (used while a
    // long task runs).
    void (*present)(App *app);
    // Buttons pressed since the last call (with repeat for held directions).
    uint64_t (*keys)(void);
    uint64_t (*now_ns)(void);
    // The software keyboard. False if cancelled.
    bool (*keyboard)(const char *title, const char *initial, char *out, size_t size);
    // While a task runs: true if B was pressed (or the app must close).
    bool (*cancel)(void);
    // The touchscreen: true while a finger is on it, with its position (may be NULL).
    bool (*touch)(int *x, int *y);
} Platform;

// Where KaiMods' catalogs of checked mods are ("romfs:/catalog" on the console).
void appSetCatalogDir(const char *dir);
// The phone page's HTML (romfs:/phone.html on the console).
void appSetPhonePage(const char *path);
App *appCreate(const Platform *platform);
// Handles pressed buttons. Returns false when the app should exit.
bool appUpdate(App *app, uint64_t keys);
// True if the screen needs drawing (something changed or moves).
bool appWantsDraw(App *app);
void appDraw(App *app);
// Any page sliding or fading in ends where it would (a finger dragging a page
// stays). For still pictures of the screen (the previews).
void appSettle(App *app);
void appDestroy(App *app);
