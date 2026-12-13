#include "dumpinfo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ini.h"
#include "util.h"

void dumpInfoFolder(uint64_t program_id, char *out, size_t size)
{
    char rel[64];
    snprintf(rel, sizeof(rel), DUMP_ROOT "/%016llX", (unsigned long long)program_id);
    kmSdPath(out, size, rel);
}

static void infoPath(uint64_t program_id, const char *name, char *out, size_t size)
{
    char folder[KM_PATH_MAX];
    dumpInfoFolder(program_id, folder, sizeof(folder));
    pathJoin(out, size, folder, name);
}

// A value from a GameDump info.txt: "key=value", the key at a line's start or
// after a space. whole_line: the value runs to the line's end (a game's name),
// otherwise to the next space.
static void infoValueOf(const char *text, const char *key, bool whole_line, char *out, size_t size)
{
    out[0] = '\0';
    const char *p = strstr(text, key);
    while (p && p != text && p[-1] != '\n' && p[-1] != ' ')
        p = strstr(p + 1, key);
    if (!p)
        return;
    p += strlen(key);
    size_t n = strcspn(p, whole_line ? "\r\n" : " \r\n");
    if (n >= size)
        n = size - 1;
    memcpy(out, p, n);
    out[n] = '\0';
}

static void infoValue(const char *text, const char *key, char *out, size_t size)
{
    infoValueOf(text, key, false, out, size);
}

#define INFO_FILE "kaimods-dump.ini"
#define INFO_FILE_OLD "dumptruck.ini"  // The same record, as dumps before 1.1 named it.

// A dump from before those records: its info.txt says what's there.
static bool loadOld(uint64_t program_id, DumpInfo *out)
{
    char path[KM_PATH_MAX];
    infoPath(program_id, "info.txt", path, sizeof(path));
    char *text = fileRead(path, 256 * 1024, NULL);
    if (!text)
        return false;
    char value[256];
    infoValueOf(text, "game=", true, out->name, sizeof(out->name));
    char version[24];
    infoValue(text, "display_version=", version, sizeof(version));
    const char *main_line = strstr(text, "nso=main ");
    if (main_line) {
        infoValue(main_line, "build_id=", value, sizeof(value));
        // GameDump wrote all 32 bytes; the build ID is the part before the zero padding.
        size_t n = strlen(value);
        while (n > 2 && value[n - 1] == '0' && value[n - 2] == '0')
            n -= 2;
        value[n] = '\0';
        strCopy(out->build_id, sizeof(out->build_id), value);
        strCopy(out->code_version, sizeof(out->code_version), version);
        infoValue(main_line, "kaihen_ips_patches=", value, sizeof(value));
        out->code_readable = !strcmp(value, "yes");
    }
    infoValue(text, "romfs_files=", value, sizeof(value));
    char list[KM_PATH_MAX];
    infoPath(program_id, "romfs_list.txt", list, sizeof(list));
    if (value[0] && atoll(value) > 0 && fileExists(list)) {
        out->data_files = atoll(value);
        infoValue(text, "romfs_bytes=", value, sizeof(value));
        out->data_bytes = atoll(value);
        strCopy(out->data_version, sizeof(out->data_version), version);
    }
    free(text);
    out->found = out->code_version[0] || out->data_version[0];
    return out->found;
}

bool dumpInfoLoad(uint64_t program_id, DumpInfo *out)
{
    memset(out, 0, sizeof(*out));
    char path[KM_PATH_MAX];
    infoPath(program_id, INFO_FILE, path, sizeof(path));
    static Ini ini;
    if (!iniLoad(&ini, path)) {
        infoPath(program_id, INFO_FILE_OLD, path, sizeof(path));
        if (!iniLoad(&ini, path))
            return loadOld(program_id, out);
    }
    strCopy(out->name, sizeof(out->name), iniGet(&ini, "name"));
    strCopy(out->code_version, sizeof(out->code_version), iniGet(&ini, "code_version"));
    strCopy(out->build_id, sizeof(out->build_id), iniGet(&ini, "build_id"));
    out->code_readable = !strcmp(iniGet(&ini, "code_readable"), "yes");
    strCopy(out->data_version, sizeof(out->data_version), iniGet(&ini, "data_version"));
    out->data_files = iniGetInt(&ini, "data_files", 0);
    out->data_bytes = iniGetInt(&ini, "data_bytes", 0);
    out->data_copied = iniGetInt(&ini, "data_copied", 0);
    out->data_all = !strcmp(iniGet(&ini, "data_all"), "yes");
    strCopy(out->saves_version, sizeof(out->saves_version), iniGet(&ini, "saves_version"));
    out->updated = iniGetInt(&ini, "updated", 0);
    out->found = true;
    return true;
}

bool dumpInfoSave(uint64_t program_id, const DumpInfo *in)
{
    static Ini ini;
    memset(&ini, 0, sizeof(ini));
    char number[32];
    iniSet(&ini, "name", in->name);
    snprintf(number, sizeof(number), "%016llX", (unsigned long long)program_id);
    iniSet(&ini, "program_id", number);
    iniSet(&ini, "code_version", in->code_version);
    iniSet(&ini, "build_id", in->build_id);
    iniSet(&ini, "code_readable", in->code_readable ? "yes" : "no");
    iniSet(&ini, "data_version", in->data_version);
    snprintf(number, sizeof(number), "%lld", in->data_files);
    iniSet(&ini, "data_files", number);
    snprintf(number, sizeof(number), "%lld", in->data_bytes);
    iniSet(&ini, "data_bytes", number);
    snprintf(number, sizeof(number), "%lld", in->data_copied);
    iniSet(&ini, "data_copied", number);
    iniSet(&ini, "data_all", in->data_all ? "yes" : "no");
    iniSet(&ini, "saves_version", in->saves_version);
    snprintf(number, sizeof(number), "%lld", in->updated ? in->updated : (long long)time(NULL));
    iniSet(&ini, "updated", number);
    char path[KM_PATH_MAX];
    infoPath(program_id, INFO_FILE, path, sizeof(path));
    return mkdirsFor(path) && iniSave(&ini, path);
}

bool dumpInfoListFor(uint64_t program_id, const char *version, char *out, size_t size)
{
    out[0] = '\0';
    DumpInfo info;
    if (!version[0] || !dumpInfoLoad(program_id, &info) || strcmp(info.data_version, version) != 0)
        return false;
    infoPath(program_id, "romfs_list.txt", out, size);
    if (!fileExists(out)) {
        out[0] = '\0';
        return false;
    }
    return true;
}

bool dumpWantAdd(uint64_t program_id, const WantList *add, int *added)
{
    *added = 0;
    char path[KM_PATH_MAX], other[KM_PATH_MAX];
    infoPath(program_id, "want.txt", path, sizeof(path));
    infoPath(program_id, "want.txt.txt", other, sizeof(other));
    if (!fileExists(path) && fileExists(other))
        strCopy(path, sizeof(path), other);
    char *text = fileRead(path, 256 * 1024, NULL);
    static WantList have;
    selectParseWant(text, &have);
    size_t length = text ? strlen(text) : 0;
    size_t size = length + 512 + (size_t)add->count * (SELECT_PATTERN_SIZE + 1);
    char *out = malloc(size);
    if (!out) {
        free(text);
        return false;
    }
    size_t at = 0;
    if (length) {
        memcpy(out, text, length);
        at = length;
        if (out[at - 1] != '\n')
            out[at++] = '\n';
    } else {
        at = (size_t)snprintf(out, size,
                              "# The game files KaiMods copies when it dumps this game's data, one a line: a path\n"
                              "# from the game's RomFS (a folder ends in /), * any run of characters, ? one.\n");
    }
    free(text);
    for (int i = 0; i < add->count; i++) {
        int before = have.count;
        selectFromInput(add->patterns[i], &have);  // A pattern from it is read back as it is.
        if (have.count == before)
            continue;
        at += (size_t)snprintf(out + at, size - at, "%s\n", add->patterns[i]);
        (*added)++;
    }
    bool ok = *added == 0 || (mkdirsFor(path) && fileWrite(path, out, at));
    free(out);
    return ok;
}
