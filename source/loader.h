// kaiHEN's mod loader, as KaiMods shows it: whether LayeredFS is running,
// what happened at the last game launch, and the switch that turns every mod
// off: [layeredfs] enabled = 0 in sdmc:/kaihen/config/kaihen.ini (kaiHEN
// 20261201 and later; the older sdmc:/kaihen/layeredfs/disabled file is no
// longer read by kaiHEN). kaiHEN reads its ini when it starts, so a change
// applies after the console restarts.
#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    bool session;              // HEN answered.
    char loader[96];           // "Ready", "Off (disabled file)", "Failed: ..."
    bool loader_ok;
    char last_launch[160];     // "Elden Ring: 2 mod files applied" or "No game launched since kaiHEN started"
    char last_folder[17];      // The folder the last game's mods were read from ("" if unknown).
    bool last_applied;
    unsigned last_files;
    char status_txt[600];      // sdmc:/kaihen/layeredfs/status.txt, as it is.
    bool disabled_file;        // Mods are switched off for every game (in kaihen.ini).
    bool restart_needed;       // kaihen.ini says one thing and the running kaiHEN does another.
} LoaderStatus;

void loaderRead(LoaderStatus *out);
// Sets [layeredfs] enabled in kaihen.ini (every other line stays as it is).
// It applies from kaiHEN's next start.
bool loaderSetAllModsOff(bool off);
// The same on ini text (for the tests): returns the new text (free it), NULL
// if memory ran out. text may be NULL (no file yet).
char *loaderIniSetEnabled(const char *text, bool enabled);
// [layeredfs] enabled from ini text: 1, 0, or -1 when it isn't set (on).
int loaderIniEnabled(const char *text);
// The folder named in status.txt's last line ("" if none).
void loaderLastFolder(const char *status_txt, char *out, size_t size);
