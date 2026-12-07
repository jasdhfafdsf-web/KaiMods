#include "log.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "util.h"

static FILE *g_file;
static char g_lines[LOG_KEEP][LOG_LINE_MAX];
static int g_next, g_count;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

void logOpen(void)
{
    logOpenNamed("kaihen/mods/kaimods.log", "kaihen/mods/kaimods.old.log");
}

void logOpenNamed(const char *rel, const char *old_rel)
{
    char path[KM_PATH_MAX], old[KM_PATH_MAX];
    kmSdPath(path, sizeof(path), rel);
    kmSdPath(old, sizeof(old), old_rel);
    mkdirsFor(path);
    remove(old);
    rename(path, old);
    g_file = fopen(path, "w");
}

void logClose(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_file)
        fclose(g_file);
    g_file = NULL;
    pthread_mutex_unlock(&g_lock);
}

void logLine(const char *format, ...)
{
    char line[LOG_LINE_MAX];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    pthread_mutex_lock(&g_lock);
    strCopy(g_lines[g_next], LOG_LINE_MAX, line);
    g_next = (g_next + 1) % LOG_KEEP;
    if (g_count < LOG_KEEP)
        g_count++;
    if (g_file) {
        time_t now = time(NULL);
        struct tm *t = localtime(&now);
        if (t)
            fprintf(g_file, "%02d:%02d:%02d %s\n", t->tm_hour, t->tm_min, t->tm_sec, line);
        else
            fprintf(g_file, "%s\n", line);
        fflush(g_file);
    }
    pthread_mutex_unlock(&g_lock);
}

int logCount(void)
{
    return g_count;
}

const char *logGet(int index)
{
    if (index < 0 || index >= g_count)
        return "";
    int start = (g_next - g_count + LOG_KEEP) % LOG_KEEP;
    return g_lines[(start + index) % LOG_KEEP];
}
