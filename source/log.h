// KaiMods' log: sdmc:/kaihen/mods/kaimods.log (the run before is kept as
// kaimods.old.log), and the last lines in memory for the Log screen.
#pragma once

#include <stdbool.h>

#define LOG_KEEP 200
#define LOG_LINE_MAX 200

void logOpen(void);
// The same for another app: its log and the one before, relative to the SD card.
void logOpenNamed(const char *rel, const char *old_rel);
void logClose(void);
__attribute__((format(printf, 1, 2))) void logLine(const char *format, ...);
// The last count lines kept in memory, oldest first.
int logCount(void);
const char *logGet(int index);
