#include "loader.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __SWITCH__
#include <switch.h>
#include <kaihen.h>
#endif

#include "log.h"
#include "util.h"

void loaderLastFolder(const char *status_txt, char *out, size_t size)
{
    out[0] = '\0';
    // The last "contents/<16 hex digits>" in the text.
    const char *p = status_txt, *found = NULL;
    while ((p = strstr(p, "contents/"))) {
        p += 9;
        int n = 0;
        while (n < 16 && isxdigit((unsigned char)p[n]))
            n++;
        if (n == 16)
            found = p;
    }
    if (found) {
        snprintf(out, size, "%.16s", found);
        for (char *c = out; *c; c++)
            *c = (char)tolower((unsigned char)*c);
    }
}

#ifdef __SWITCH__
static const char *phaseName(u32 phase)
{
    static const char *names[] = {"Waiting", "Preparing", "Installing", "Growing heap", "Staging", "Cleaning",
                                  "Mapping", "Testing", "Verifying", "Activating", "Ready", "Failed"};
    if (phase < sizeof(names) / sizeof(names[0]))
        return names[phase];
    if (phase == HenLayeredFsPhase_Unsafe)
        return "Off (unsafe FS build)";
    if (phase == HenLayeredFsPhase_Disabled)
        return "Off (kaihen.ini)";
    return "Unknown";
}
#endif

#define KAIHEN_INI "kaihen/config/kaihen.ini"

// A line's text without spaces at both ends, into out (lowercase when lower).
static void lineTrim(const char *start, const char *end, char *out, size_t size, bool lower)
{
    while (start < end && (*start == ' ' || *start == '\t' || *start == '\r'))
        start++;
    while (end > start && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        end--;
    size_t n = (size_t)(end - start) < size - 1 ? (size_t)(end - start) : size - 1;
    for (size_t i = 0; i < n; i++)
        out[i] = lower ? (char)tolower((unsigned char)start[i]) : start[i];
    out[n] = '\0';
}

// Walks the lines of ini text: for each, whether it's in [layeredfs] and
// whether it's its enabled line. Calls fn with the line's bounds.
typedef void (*IniLineFn)(const char *start, const char *end, bool in_section, bool is_header, bool is_key, void *user);

static void iniWalk(const char *text, IniLineFn fn, void *user)
{
    bool in_section = false;
    for (const char *p = text; p && *p;) {
        const char *nl = strchr(p, '\n');
        const char *end = nl ? nl : p + strlen(p);
        char line[256];
        lineTrim(p, end, line, sizeof(line), true);
        bool header = line[0] == '[';
        if (header)
            in_section = !strncmp(line, "[layeredfs]", 11);
        bool key = false;
        if (!header && in_section && line[0] != ';' && line[0] != '#') {
            char *eq = strchr(line, '=');
            if (eq) {
                char name[64];
                lineTrim(line, eq, name, sizeof(name), true);
                key = !strcmp(name, "enabled");
            }
        }
        fn(p, end, in_section, header && in_section, key, user);
        p = nl ? nl + 1 : end;
    }
}

typedef struct {
    int value;
} EnabledCtx;

static void enabledLine(const char *start, const char *end, bool in_section, bool is_header, bool is_key, void *user)
{
    (void)in_section;
    (void)is_header;
    if (!is_key)
        return;
    char line[256];
    lineTrim(start, end, line, sizeof(line), true);
    char *v = strchr(line, '=') + 1;
    while (*v == ' ' || *v == '\t')
        v++;
    // A ";" after a space ends the line (kaiHEN's ini rules).
    char *comment = strstr(v, " ;");
    if (comment)
        *comment = '\0';
    char value[32];
    lineTrim(v, v + strlen(v), value, sizeof(value), true);
    ((EnabledCtx *)user)->value = !strcmp(value, "0") || !strcmp(value, "false") ? 0 : 1;
}

int loaderIniEnabled(const char *text)
{
    EnabledCtx c = {-1};
    if (text)
        iniWalk(text, enabledLine, &c);
    return c.value;
}

typedef struct {
    char *out;
    size_t at, cap;
    bool enabled, done, saw_section;
} SetCtx;

static void put(SetCtx *c, const char *s, size_t n)
{
    if (!c->out || c->at + n + 1 > c->cap)
        return;
    memcpy(c->out + c->at, s, n);
    c->at += n;
    c->out[c->at] = '\0';
}

static void setLine(const char *start, const char *end, bool in_section, bool is_header, bool is_key, void *user)
{
    (void)in_section;
    SetCtx *c = user;
    const char *value = c->enabled ? "enabled = 1\n" : "enabled = 0\n";
    if (is_key) {
        if (!c->done)
            put(c, value, strlen(value));
        c->done = true;  // A second enabled line in the section goes.
        return;
    }
    put(c, start, (size_t)(end - start));
    put(c, "\n", 1);
    if (is_header) {
        c->saw_section = true;
    }
}

char *loaderIniSetEnabled(const char *text, bool enabled)
{
    size_t len = text ? strlen(text) : 0;
    SetCtx c = {malloc(len + 64), 0, len + 64, enabled, false, false};
    if (!c.out)
        return NULL;
    c.out[0] = '\0';
    if (text)
        iniWalk(text, setLine, &c);
    if (!c.done) {
        // No enabled line: put one right under [layeredfs], or add the section.
        if (c.saw_section) {
            char *with = malloc(c.at + 64);
            if (!with) {
                free(c.out);
                return NULL;
            }
            const char *h = c.out;
            const char *found = NULL;
            for (const char *p = c.out; *p;) {
                const char *nl = strchr(p, '\n');
                const char *e = nl ? nl : p + strlen(p);
                char line[256];
                lineTrim(p, e, line, sizeof(line), true);
                if (!strncmp(line, "[layeredfs]", 11)) {
                    found = nl ? nl + 1 : e;
                    break;
                }
                p = nl ? nl + 1 : e;
            }
            size_t head = (size_t)(found - h);
            memcpy(with, h, head);
            int n = snprintf(with + head, 64, "enabled = %d\n", enabled ? 1 : 0);
            strcpy(with + head + (size_t)n, h + head);
            free(c.out);
            return with;
        }
        if (c.at && c.out[c.at - 1] != '\n')
            put(&c, "\n", 1);
        const char *add = enabled ? "[layeredfs]\nenabled = 1\n" : "[layeredfs]\nenabled = 0\n";
        put(&c, add, strlen(add));
    }
    return c.out;
}

void loaderRead(LoaderStatus *out)
{
    memset(out, 0, sizeof(*out));
    char path[KM_PATH_MAX];
    kmSdPath(path, sizeof(path), KAIHEN_INI);
    char *ini = fileRead(path, 256 * 1024, NULL);
    out->disabled_file = loaderIniEnabled(ini) == 0;
    free(ini);
    kmSdPath(path, sizeof(path), "kaihen/layeredfs/status.txt");
    char *text = fileRead(path, 64 * 1024, NULL);
    if (text) {
        strCopy(out->status_txt, sizeof(out->status_txt), text);
        loaderLastFolder(text, out->last_folder, sizeof(out->last_folder));
        free(text);
    }
    strCopy(out->loader, sizeof(out->loader), out->disabled_file ? "Off (kaihen.ini)" : "Unknown");
    snprintf(out->last_launch, sizeof(out->last_launch), "No game launched since kaiHEN started");
#ifdef __SWITCH__
    Service ro, hen;
    Result rc = kaihenGetRoSession(&ro);
    if (R_SUCCEEDED(rc))
        rc = kaihenOpenHomebrewSession(&ro, &hen);
    if (R_FAILED(rc)) {
        snprintf(out->loader, sizeof(out->loader), "No answer from kaiHEN (0x%08X)", rc);
        logLine("hen: no session 0x%08X", rc);
        return;
    }
    out->session = true;
    HenApplicationLaunchStatus launch;
    HenLayeredFsStatus layered;
    memset(&launch, 0, sizeof(launch));
    memset(&layered, 0, sizeof(layered));
    Result launch_rc = henGetApplicationLaunchStatus(&hen, &launch);
    Result layered_rc = henGetLayeredFsStatus(&hen, &layered);
    serviceClose(&hen);
    if (R_SUCCEEDED(layered_rc)) {
        snprintf(out->loader, sizeof(out->loader), "%s", phaseName(layered.phase));
        out->loader_ok = layered.phase == 10;
        bool running_off = layered.phase == HenLayeredFsPhase_Disabled;
        out->restart_needed = running_off != out->disabled_file;
        if (layered.phase == 11)
            snprintf(out->loader, sizeof(out->loader), "Failed (0x%08X)", layered.result);
    }
    if (R_SUCCEEDED(launch_rc) && launch.program_id) {
        out->last_applied = launch.overlay_published != 0;
        out->last_files = launch.overlay_files;
        snprintf(out->last_launch, sizeof(out->last_launch), "%016llX: %u mod file%s, %s",
                 (unsigned long long)launch.program_id, launch.overlay_files, launch.overlay_files == 1 ? "" : "s",
                 launch.overlay_published ? "applied" : launch.overlay_files ? "NOT applied" : "nothing to apply");
        if (!out->last_folder[0])
            snprintf(out->last_folder, sizeof(out->last_folder), "%016llx",
                     (unsigned long long)(launch.program_id & ~0xFFFULL));
    }
    logLine("hen: layeredfs 0x%08X phase %u result 0x%08X; launch 0x%08X program %016llX files %u published %u",
            layered_rc, (unsigned)layered.phase, layered.result, launch_rc, (unsigned long long)launch.program_id,
            launch.overlay_files, launch.overlay_published);
#else
    out->session = true;
    out->loader_ok = !out->disabled_file;
    strCopy(out->loader, sizeof(out->loader), out->disabled_file ? "Off (kaihen.ini)" : "Ready");
#endif
}

bool loaderSetAllModsOff(bool off)
{
    char path[KM_PATH_MAX];
    kmSdPath(path, sizeof(path), KAIHEN_INI);
    char *text = fileRead(path, 256 * 1024, NULL);
    char *updated = loaderIniSetEnabled(text, !off);
    free(text);
    bool ok = updated && mkdirsFor(path) && fileWrite(path, updated, strlen(updated));
    free(updated);
    // The file older kaiHEN builds read: gone, so it never disagrees with the ini.
    char old[KM_PATH_MAX];
    kmSdPath(old, sizeof(old), "kaihen/layeredfs/disabled");
    if (fileExists(old))
        remove(old);
    logLine("hen: all mods %s (kaihen.ini): %s", off ? "off" : "on", ok ? "ok" : "failed");
    return ok;
}
