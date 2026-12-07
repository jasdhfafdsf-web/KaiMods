// Dumping for DumpTruck (console only), grown from GameDump 1.6. See dump.h.
#ifdef __SWITCH__

#include <switch.h>

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <kaihen.h>

#include "dump.h"
#include "dumpinfo.h"
#include "dumpkit.h"
#include "log.h"
#include "select.h"
#include "util.h"

#define COPY_CHUNK (1024 * 1024)
#define MAX_CODE_FILES 32
#define SPACE_MARGIN (64LL * 1024 * 1024)

static u8 g_buffer[COPY_CHUNK];
static FILE *g_log;
static const DumpUi *g_ui;
static bool g_stop;
static bool g_bulk;                   // Copying every data file: no line per file, no read-back.
static s64 g_base_done, g_base_total; // Progress across many files (bytes).

__attribute__((format(printf, 1, 2))) static void say(const char *format, ...)
{
    char line[300];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    size_t n = strlen(line);
    while (n && line[n - 1] == '\n')
        line[--n] = '\0';
    if (g_log) {
        fprintf(g_log, "%s\n", line);
        fflush(g_log);
    }
    if (g_ui && g_ui->say)
        g_ui->say(line, g_ui->user);
}

static bool progress(const char *what, long long done, long long total)
{
    if (g_base_total) {
        done += g_base_done;
        total = g_base_total;
    }
    if (g_ui && g_ui->progress && !g_ui->progress(what, done, total, g_ui->user))
        g_stop = true;
    return !g_stop;
}

static void sayResult(const char *what, Result rc)
{
    say("  %s: 0x%08X (%04u-%04u)", what, rc, 2000 + R_MODULE(rc), R_DESCRIPTION(rc));
}

static void hexString(const u8 *bytes, size_t count, char *out)
{
    static const char digits[] = "0123456789ABCDEF";
    for (size_t i = 0; i < count; i++) {
        out[i * 2] = digits[bytes[i] >> 4];
        out[i * 2 + 1] = digits[bytes[i] & 15];
    }
    out[count * 2] = '\0';
}

static const char *storageName(int storage)
{
    switch (storage) {
    case NcmStorageId_GameCard: return "cartridge";
    case NcmStorageId_BuiltInUser: return "console memory";
    case NcmStorageId_SdCard: return "SD card";
    case NcmStorageId_Any: return "any storage";
    default: return "other";
    }
}

static s64 freeSpace(void);

long long dumpFreeSpace(void)
{
    return freeSpace();
}

static s64 freeSpace(void)
{
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    s64 free_bytes = -1;
    if (!sd || R_FAILED(fsFsGetFreeSpace(sd, "/", &free_bytes)))
        return -1;
    return free_bytes;
}

static bool checkSpace(s64 needed, const char *what)
{
    s64 free_bytes = freeSpace();
    say("  %s: %.1f MB to copy, %.1f MB free on the SD card.", what, needed / 1048576.0, free_bytes / 1048576.0);
    if (free_bytes < 0) {
        say("  Could not read the SD card's free space. Stopped.");
        return false;
    }
    if (needed + SPACE_MARGIN > free_bytes) {
        say("  Not enough space (64 MB is kept free). Free some space and try again.");
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- copying

static s64 hashFile(const char *path, u8 out_hash[32])
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return -1;
    Sha256Context hash;
    sha256ContextCreate(&hash);
    s64 total = 0;
    size_t got;
    while ((got = fread(g_buffer, 1, COPY_CHUNK, file)) > 0) {
        sha256ContextUpdate(&hash, g_buffer, got);
        total += got;
    }
    bool failed = ferror(file);
    fclose(file);
    if (failed)
        return -1;
    sha256ContextGetHash(&hash, out_hash);
    return total;
}

// Copies source to target while hashing it, reads the copy back and compares.
static bool copyChecked(const char *source, const char *target, const char *label, u8 *out_header,
                        size_t header_size, char *out_hash_hex)
{
    FILE *in = fopen(source, "rb");
    if (!in) {
        say("  Could not open %s (error %d).", label, errno);
        return false;
    }
    FILE *out = fopen(target, "wb");
    if (!out) {
        say("  Could not create %s (error %d).", target, errno);
        fclose(in);
        return false;
    }
    fseek(in, 0, SEEK_END);
    s64 size = ftell(in);
    fseek(in, 0, SEEK_SET);
    Sha256Context hash;
    sha256ContextCreate(&hash);
    s64 copied = 0;
    bool ok = size >= 0;
    size_t got;
    while (ok && (got = fread(g_buffer, 1, COPY_CHUNK, in)) > 0) {
        if (copied == 0 && out_header)
            memcpy(out_header, g_buffer, got < header_size ? got : header_size);
        sha256ContextUpdate(&hash, g_buffer, got);
        if (fwrite(g_buffer, 1, got, out) != got) {
            say("  Writing to the SD card failed (is it full?).");
            ok = false;
        }
        copied += got;
        if (!progress(label, copied, size)) {
            say("  Stopped.");
            ok = false;
        }
    }
    if (ferror(in)) {
        say("  Reading %s failed.", label);
        ok = false;
    }
    fclose(in);
    if (fclose(out) != 0)
        ok = false;
    if (ok && copied != size) {
        say("  %s: copied %lld of %lld bytes.", label, (long long)copied, (long long)size);
        ok = false;
    }
    if (!ok) {
        remove(target);
        return false;
    }
    if (g_bulk) {
        if (g_log)
            fprintf(g_log, "  %s: %lld bytes\n", label, (long long)copied);
        return true;
    }
    u8 source_hash[32], copy_hash[32];
    sha256ContextGetHash(&hash, source_hash);
    if (hashFile(target, copy_hash) != copied || memcmp(source_hash, copy_hash, 32) != 0) {
        say("  The SD copy of %s does not match. Try again.", label);
        remove(target);
        return false;
    }
    char hex[65];
    hexString(source_hash, 32, hex);
    say("  %s: %lld bytes, checked.", label, (long long)copied);
    if (g_log)
        fprintf(g_log, "    sha256 %s\n", hex);
    if (out_hash_hex)
        memcpy(out_hash_hex, hex, 65);
    return true;
}

// ---------------------------------------------------------------- own FS session
//
// libounce gives every program a clone of HEN's FS root without
// SetCurrentProcess, so FS doesn't know which process asks and "the current
// process's data" fails. Like a game, KaiMods opens its own fsp-srv session
// and sends SetCurrentProcess (the kernel supplies the process ID). FS then
// answers as it answers the game that hbmenu runs in (start it holding R).

static Service g_own_fs;
static bool g_own_fs_open, g_own_fs_tried;
static u64 g_current_program;

static bool openOwnFs(void)
{
    if (g_own_fs_open)
        return true;
    if (g_own_fs_tried)
        return false;
    g_own_fs_tried = true;
    Handle handle = INVALID_HANDLE;
    Result rc = smGetServiceOriginal(&handle, smEncodeName("fsp-srv"));
    if (R_FAILED(rc)) {
        sayResult("own fsp-srv session", rc);
        return false;
    }
    serviceCreate(&g_own_fs, handle);
    const u64 placeholder = 0;
    rc = serviceDispatchIn(&g_own_fs, 1, placeholder, .in_send_pid = true);
    if (R_FAILED(rc)) {
        sayResult("SetCurrentProcess on the own session", rc);
        serviceClose(&g_own_fs);
        return false;
    }
    g_own_fs_open = true;
    return true;
}

void dumpExit(void)
{
    if (g_own_fs_open)
        serviceClose(&g_own_fs);
    g_own_fs_open = false;
    g_own_fs_tried = false;
}

static Result ownOpenWithPatch(u64 program_id, u32 type, FsFileSystem *out)
{
    const struct {
        u32 type;
        u32 pad;
        u64 id;
    } in = {type, 0, program_id};
    return serviceDispatchIn(&g_own_fs, 7, in, .out_num_objects = 1, .out_objects = &out->s);
}

// ---------------------------------------------------------------- code (ExeFS)

static bool g_fsldr_open;

static void closeFsldr(void)
{
    if (g_fsldr_open) {
        fsldrExit();
        g_fsldr_open = false;
    }
}

static bool useCode(FsFileSystem *code, const char *how)
{
    FsFile probe;
    Result rc = fsFsOpenFile(code, "/main.npdm", FsOpenMode_Read, &probe);
    if (R_FAILED(rc)) {
        char what[96];
        snprintf(what, sizeof(what), "%s: opened, but main.npdm could not be opened", how);
        sayResult(what, rc);
        fsFsClose(code);
        return false;
    }
    fsFileClose(&probe);
    if (g_log)
        fprintf(g_log, "  code opened with %s\n", how);
    return fsdevMountDevice("code", *code) >= 0;
}

static bool mountCodeLdr(u64 program_id, NcmStorageId storage, const char *path, bool quiet)
{
    const FsContentAttributes attributes[] = {FsContentAttributes_None, FsContentAttributes_All};
    FsFileSystem code;
    Result rc = fsldrInitialize();
    if (R_FAILED(rc)) {
        if (!quiet)
            sayResult("fsp-ldr could not start", rc);
        return false;
    }
    g_fsldr_open = true;
    for (int i = 0; i < 2; i++) {
        static FsCodeInfo info;
        memset(&info, 0, sizeof(info));
        rc = fsldrOpenCodeFileSystem(&info, program_id, storage, path, attributes[i], &code);
        char what[96];
        snprintf(what, sizeof(what), "fsp-ldr, %s hint, attributes %s", storageName(storage), i ? "All" : "None");
        if (R_SUCCEEDED(rc)) {
            if (useCode(&code, what))
                return true;
        } else if (!quiet) {
            sayResult(what, rc);
        } else if (g_log) {
            fprintf(g_log, "  %s: 0x%08X\n", what, rc);
        }
    }
    closeFsldr();
    return false;
}

static bool mountCode(u64 program_id, NcmStorageId storage, const char *path, bool quiet)
{
    const FsContentAttributes attributes[] = {FsContentAttributes_None, FsContentAttributes_All};
    FsFileSystem code;
    const NcmStorageId hints[5] = {storage, NcmStorageId_GameCard, NcmStorageId_Any, NcmStorageId_BuiltInUser,
                                   NcmStorageId_SdCard};
    for (int h = 0; h < 5; h++) {
        bool repeat = false;
        for (int k = 0; k < h; k++)
            repeat |= hints[k] == hints[h];
        if (!repeat && mountCodeLdr(program_id, hints[h], path, quiet))
            return true;
    }
    for (int i = 0; i < 2; i++) {
        Result rc = fsOpenFileSystemWithId(&code, program_id, (FsFileSystemType)0, path, attributes[i]);
        if (R_SUCCEEDED(rc)) {
            if (useCode(&code, i ? "fsp-srv, attributes All" : "fsp-srv, attributes None"))
                return true;
        } else if (!quiet) {
            sayResult(i ? "fsp-srv, attributes All" : "fsp-srv, attributes None", rc);
        }
    }
    return false;
}

static bool contentPathOfType(int storage, const u8 key_bytes[16], u64 program_id, NcmContentType type,
                              char *out_path)
{
    NcmContentMetaKey key;
    memcpy(&key, key_bytes, sizeof(key));
    NcmContentMetaDatabase db;
    NcmContentStorage cs;
    NcmContentId content;
    Result rc = ncmOpenContentMetaDatabase(&db, (NcmStorageId)storage);
    if (R_FAILED(rc))
        return false;
    u8 index = (u8)(program_id & 0xFF);
    rc = index ? ncmContentMetaDatabaseGetContentIdByTypeAndIdOffset(&db, &content, &key, type, index)
               : ncmContentMetaDatabaseGetContentIdByType(&db, &content, &key, type);
    ncmContentMetaDatabaseClose(&db);
    if (R_FAILED(rc))
        return false;
    rc = ncmOpenContentStorage(&cs, (NcmStorageId)storage);
    if (R_FAILED(rc))
        return false;
    memset(out_path, 0, FS_MAX_PATH);
    rc = ncmContentStorageGetPath(&cs, out_path, FS_MAX_PATH, &content);
    ncmContentStorageClose(&cs);
    return R_SUCCEEDED(rc);
}

static void describeNso(FILE *info, const char *name, const u8 *header, char *build_out, size_t build_size)
{
    u32 flags = header[0x0C] | header[0x0D] << 8 | header[0x0E] << 16 | (u32)header[0x0F] << 24;
    char build_id[65];
    hexString(header + 0x40, 32, build_id);
    int digits = 64;
    while (digits > 2 && build_id[digits - 1] == '0' && build_id[digits - 2] == '0')
        digits -= 2;
    bool zbic = (flags & 0x80) && (flags & 7);
    say("  %s: build ID %.*s, %s", name, digits, build_id,
        (flags & 7) ? (zbic ? "ZBIC compressed (kaiHEN can't patch it)" : "LZ4 compressed") : "not compressed");
    if (info)
        fprintf(info, "nso=%s build_id=%s ips_name=%.*s.ips flags=0x%X compression=%s kaihen_ips_patches=%s\n", name,
                build_id, digits, build_id, flags, (flags & 7) ? ((flags & 0x80) ? "ZBIC (zstd)" : "LZ4") : "none",
                zbic ? "no (ZBIC)" : "yes");
    if (build_out && !strcmp(name, "main"))
        snprintf(build_out, build_size, "%.*s", digits, build_id);
}

typedef struct {
    GameLocation where;
    bool update;
} Candidate;

static int candidates(const Game *g, Candidate *out)
{
    int n = 0;
    for (int i = 0; i < g->update_count; i++) {
        int at = n++;
        while (at > 0 && out[at - 1].update && out[at - 1].where.version < g->updates[i].version) {
            out[at] = out[at - 1];
            at--;
        }
        out[at].where = g->updates[i];
        out[at].update = true;
    }
    const int order[3] = {NcmStorageId_SdCard, NcmStorageId_BuiltInUser, NcmStorageId_GameCard};
    for (int o = 0; o < 3; o++)
        for (int i = 0; i < g->base_count; i++)
            if (g->bases[i].storage == order[o]) {
                out[n].where = g->bases[i];
                out[n++].update = false;
            }
    return n;
}

// Mounts the game's code as "code:". quiet: no messages (for the build ID).
static bool openCode(const Game *g, FILE *info, bool quiet)
{
    Candidate list[6];
    int count = candidates(g, list);
    char path[FS_MAX_PATH];
    for (int i = 0; i < count; i++) {
        if (!quiet)
            say("  Trying the %s (v%u, %s)...", list[i].update ? "update" : "base game", list[i].where.version,
                storageName(list[i].where.storage));
        if (!contentPathOfType(list[i].where.storage, list[i].where.key, g->id, NcmContentType_Program, path))
            continue;
        if (mountCode(g->id, (NcmStorageId)list[i].where.storage, path, quiet)) {
            if (info)
                fprintf(info, "code_from=%s v%u (%s)\n", list[i].update ? "update" : "base", list[i].where.version,
                        storageName(list[i].where.storage));
            return true;
        }
    }
    FsFileSystem code;
    Result rc = fsOpenFileSystemWithPatch(&code, g->id, (FsFileSystemType)0);
    if (R_SUCCEEDED(rc) && useCode(&code, "fsp-srv, with patch")) {
        if (info)
            fprintf(info, "code_from=by program ID with patch\n");
        return true;
    }
    if ((g_current_program & ~0xFFFULL) == g->program_id && openOwnFs()) {
        rc = ownOpenWithPatch(g_current_program, 0, &code);
        if (R_SUCCEEDED(rc) && useCode(&code, "own session, with patch")) {
            if (info)
                fprintf(info, "code_from=own session, by program ID with patch\n");
            return true;
        }
        if (!quiet)
            sayResult("own session, with patch", rc);
    }
    return false;
}

// The first 0x100 bytes of the game's main code file (its NSO header).
static bool readMainHeader(const Game *g, u8 *header)
{
    svcGetInfo(&g_current_program, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);
    if (!R_SUCCEEDED(ncmInitialize()))
        return false;
    bool ok = openCode(g, NULL, true);
    if (ok) {
        FILE *f = fopen("code:/main", "rb");
        ok = f && fread(header, 1, 0x100, f) == 0x100 && !memcmp(header, "NSO0", 4);
        if (f)
            fclose(f);
        fsdevUnmountDevice("code");
        closeFsldr();
    }
    ncmExit();
    return ok;
}

bool dumpReadBuildId(const Game *g, char *out, size_t size)
{
    out[0] = '\0';
    u8 header[0x100] = {0};
    if (!readMainHeader(g, header))
        return false;
    const DumpUi *saved = g_ui;
    g_ui = NULL;
    describeNso(NULL, "main", header, out, size);
    g_ui = saved;
    return out[0] != '\0';
}

int dumpCodeKind(const Game *g)
{
    u8 header[0x100] = {0};
    if (!readMainHeader(g, header))
        return -1;
    u32 flags = header[0x0C] | header[0x0D] << 8 | header[0x0E] << 16 | (u32)header[0x0F] << 24;
    return (flags & 0x80) && (flags & 7) ? 0 : 1;
}

// Each copied code file that isn't Switch 2 code, unpacked into code/ for
// reading (dumpkit.h). True if main was.
static bool unpackCode(const char *folder, char names[][64], int count)
{
    bool main_ok = false;
    for (int i = 0; i < count && !g_stop; i++) {
        char source[KM_PATH_MAX], base[KM_PATH_MAX];
        snprintf(source, sizeof(source), "%s/exefs/%.63s", folder, names[i]);
        u8 head[16] = {0};
        FILE *f = fopen(source, "rb");
        bool nso = f && fread(head, 1, sizeof(head), f) == sizeof(head) && !memcmp(head, "NSO0", 4);
        if (f)
            fclose(f);
        if (!nso)
            continue;
        u32 flags = head[12] | head[13] << 8 | head[14] << 16 | (u32)head[15] << 24;
        if ((flags & 0x80) && (flags & 7)) {
            say("  %s: Switch 2 code (ZBIC): it can't be unpacked.", names[i]);
            continue;
        }
        progress("Unpacking the code", i, count);
        snprintf(base, sizeof(base), "%s/code/%.63s", folder, names[i]);
        NsoFacts facts;
        char error[200];
        if (nsoUnpack(source, base, &facts, error, sizeof(error))) {
            say("  %s: unpacked into code/%s.bin (%.1f MB, %d names).", names[i], names[i],
                facts.image_size / 1048576.0, facts.symbols + facts.imports);
            main_ok |= !strcmp(names[i], "main");
        } else {
            say("  %s: %s", names[i], error);
        }
    }
    return main_ok;
}

static bool dumpCode(const Game *g, const char *folder, FILE *info, char *build_id, size_t build_size,
                     bool *readable)
{
    say("Code (ExeFS): opening it...");
    if (!openCode(g, info, false)) {
        say("  The game's code could not be opened. For a game-key card game, keep");
        say("  the card inserted (ideally start the game holding R first).");
        if (info)
            fprintf(info, "code_from=none (could not open)\n");
        return false;
    }
    char names[MAX_CODE_FILES][64];
    s64 sizes[MAX_CODE_FILES];
    int count = 0;
    s64 total = 0;
    DIR *dir = opendir("code:/");
    if (dir) {
        struct dirent *entry;
        while ((entry = readdir(dir)) && count < MAX_CODE_FILES) {
            char full[FS_MAX_PATH + 8];
            snprintf(full, sizeof(full), "code:/%s", entry->d_name);
            struct stat st;
            if (stat(full, &st) != 0 || !S_ISREG(st.st_mode) || strlen(entry->d_name) >= sizeof(names[0]))
                continue;
            snprintf(names[count], sizeof(names[0]), "%.63s", entry->d_name);
            sizes[count] = st.st_size;
            total += st.st_size;
            count++;
        }
        closedir(dir);
    }
    bool ok = count > 0;
    if (!ok)
        say("  The code folder is empty or could not be listed (error %d).", errno);
    if (ok)
        ok = checkSpace(total, "Code");
    if (ok) {
        char target[KM_PATH_MAX];
        snprintf(target, sizeof(target), "%s/exefs/x", folder);
        mkdirsFor(target);
        for (int i = 0; i < count && ok; i++) {
            char source[FS_MAX_PATH + 8];
            snprintf(source, sizeof(source), "code:/%.63s", names[i]);
            snprintf(target, sizeof(target), "%s/exefs/%.63s", folder, names[i]);
            u8 header[0x100] = {0};
            char hash[65] = "";
            ok = copyChecked(source, target, names[i], header, sizeof(header), hash);
            if (!ok)
                break;
            if (info)
                fprintf(info, "file=exefs/%s size=%lld sha256=%s\n", names[i], (long long)sizes[i], hash);
            if (!memcmp(header, "NSO0", 4))
                describeNso(info, names[i], header, build_id, build_size);
        }
    }
    fsdevUnmountDevice("code");
    closeFsldr();
    if (ok && checkSpace(total * 2, "Unpacked code")) {
        say("Code: unpacking it for reading...");
        *readable = unpackCode(folder, names, count);
    }
    return ok;
}

// ---------------------------------------------------------------- data (RomFS)

enum DataMount { DataNone, DataFsdev, DataRomfs };

static enum DataMount mountData(const Game *g, FILE *info)
{
    Result rc;
    FsStorage storage;
    bool running = (g_current_program & ~0xFFFULL) == g->program_id;
    if (running && openOwnFs()) {
        memset(&storage, 0, sizeof(storage));
        rc = serviceDispatch(&g_own_fs, 200, .out_num_objects = 1, .out_objects = &storage.s);
        if (R_SUCCEEDED(rc) && R_SUCCEEDED(romfsMountFromStorage(storage, 0, "game"))) {
            if (info)
                fprintf(info, "data_from=own session, current process (update applied)\n");
            return DataRomfs;
        }
        memset(&storage, 0, sizeof(storage));
        const u8 program_index = 0;
        rc = serviceDispatchIn(&g_own_fs, 205, program_index, .out_num_objects = 1, .out_objects = &storage.s);
        if (R_SUCCEEDED(rc) && R_SUCCEEDED(romfsMountFromStorage(storage, 0, "game"))) {
            if (info)
                fprintf(info, "data_from=own session, program index 0\n");
            return DataRomfs;
        }
        FsFileSystem data_fs;
        memset(&data_fs, 0, sizeof(data_fs));
        rc = serviceDispatch(&g_own_fs, 2, .out_num_objects = 1, .out_objects = &data_fs.s);
        if (R_SUCCEEDED(rc) && fsdevMountDevice("game", data_fs) >= 0) {
            if (info)
                fprintf(info, "data_from=own session, data file system\n");
            return DataFsdev;
        }
    }
    if (running) {
        rc = romfsMountFromCurrentProcess("game");
        if (R_SUCCEEDED(rc)) {
            if (info)
                fprintf(info, "data_from=running game (update applied)\n");
            return DataRomfs;
        }
    }
    FsFileSystem fs;
    const u32 types[2] = {1, FsFileSystemType_ContentData};
    for (int t = 0; t < 2; t++) {
        rc = fsOpenFileSystemWithPatch(&fs, g->id, (FsFileSystemType)types[t]);
        if (R_SUCCEEDED(rc) && fsdevMountDevice("game", fs) >= 0) {
            if (info)
                fprintf(info, "data_from=by program ID with patch (type %u)\n", types[t]);
            return DataFsdev;
        }
    }
    rc = fsOpenDataFileSystemByProgramId(&fs, g->id);
    if (R_SUCCEEDED(rc) && fsdevMountDevice("game", fs) >= 0) {
        if (info)
            fprintf(info, "data_from=data file system by program ID\n");
        return DataFsdev;
    }
    rc = romfsMountDataStorageFromProgram(g->id, "game");
    if (R_SUCCEEDED(rc)) {
        if (info)
            fprintf(info, "data_from=data storage by program ID\n");
        return DataRomfs;
    }
    return DataNone;
}

typedef struct {
    FILE *list;
    FILE *selected;
    const WantList *want;
    s64 files, bytes, picked, picked_bytes, default_bytes, errors;
    bool default_capped;
} Walk;

static void walk(Walk *w, const char *device_path, const char *relative, int depth)
{
    if (depth > 40 || g_stop)
        return;
    DIR *dir = opendir(device_path);
    if (!dir) {
        w->errors++;
        return;
    }
    struct dirent *entry;
    while ((entry = readdir(dir)) && !g_stop) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        char child_device[0x400], child_relative[0x400];
        size_t length = strlen(device_path);
        snprintf(child_device, sizeof(child_device), "%s%s%s", device_path,
                 length && device_path[length - 1] == '/' ? "" : "/", entry->d_name);
        snprintf(child_relative, sizeof(child_relative), "%s/%s", strcmp(relative, "/") ? relative : "",
                 entry->d_name);
        struct stat st;
        if (stat(child_device, &st) != 0) {
            w->errors++;
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            walk(w, child_device, child_relative, depth + 1);
            continue;
        }
        s64 size = st.st_size;
        fprintf(w->list, "%lld\t%s\n", (long long)size, child_relative);
        w->files++;
        w->bytes += size;
        bool wanted = selectWanted(w->want, child_relative);
        bool fallback = !wanted && selectDefault(child_relative, size);
        if (fallback && w->default_bytes + size > SELECT_DEFAULT_TOTAL_CAP) {
            fallback = false;
            w->default_capped = true;
        }
        if (wanted || fallback) {
            fprintf(w->selected, "%lld\t%s\n", (long long)size, child_relative);
            w->picked++;
            w->picked_bytes += size;
            if (fallback)
                w->default_bytes += size;
        }
        if (w->files % 500 == 0)
            progress("Listing data files", w->files, 0);
    }
    closedir(dir);
}

// Copies every file in the list that isn't there yet with its size.
static bool copyAll(const char *folder, const char *list_path, s64 *copied_out)
{
    FILE *list = fopen(list_path, "r");
    if (!list)
        return false;
    say("  Checking what's already copied...");
    char line[0x500];
    s64 needed = 0, todo_files = 0, have = 0, seen = 0;
    while (fgets(line, sizeof(line), list) && !g_stop) {
        char *tab = line[0] != '#' ? strchr(line, '\t') : NULL;
        if (!tab)
            continue;
        char *relative = tab + 1;
        relative[strcspn(relative, "\r\n")] = '\0';
        s64 size = atoll(line);
        char target[0x600];
        snprintf(target, sizeof(target), "%s/romfs%s", folder, relative);
        struct stat st;
        if (stat(target, &st) == 0 && st.st_size == size)
            have++;
        else {
            needed += size;
            todo_files++;
        }
        if (++seen % 1000 == 0)
            progress("Checking what's already copied", seen, 0);
    }
    say("  %lld already copied, %lld to copy.", (long long)have, (long long)todo_files);
    bool ok = !g_stop && checkSpace(needed, "Every data file");
    s64 copied = 0, failed = 0;
    if (ok && todo_files) {
        rewind(list);
        g_bulk = true;
        g_base_done = 0;
        g_base_total = needed;
        while (fgets(line, sizeof(line), list) && !g_stop) {
            char *tab = line[0] != '#' ? strchr(line, '\t') : NULL;
            if (!tab)
                continue;
            char *relative = tab + 1;
            relative[strcspn(relative, "\r\n")] = '\0';
            s64 size = atoll(line);
            char source[0x500], target[0x600];
            snprintf(target, sizeof(target), "%s/romfs%s", folder, relative);
            struct stat st;
            if (stat(target, &st) == 0 && st.st_size == size)
                continue;
            snprintf(source, sizeof(source), "game:%s", relative);
            mkdirsFor(target);
            remove(target);
            if (copyChecked(source, target, relative, NULL, 0, NULL))
                copied++;
            else if (!g_stop)
                failed++;
            g_base_done += size;
            if ((copied + failed) % 1000 == 0)
                say("  %lld of %lld files copied...", (long long)copied, (long long)todo_files);
        }
        g_bulk = false;
        g_base_done = g_base_total = 0;
        say("  Copied %lld file(s), %lld failed.", (long long)copied, (long long)failed);
    }
    fclose(list);
    *copied_out = have + copied;
    return ok && !failed && !g_stop;
}

static bool dumpData(const Game *g, const char *folder, FILE *info, bool all, DumpInfo *rec)
{
    say("Data (RomFS): opening it...");
    enum DataMount mount = mountData(g, info);
    if (mount == DataNone) {
        say("  The data could not be opened from here. To include it, start this");
        say("  game while holding R, then open KaiMods and press ZR on it.");
        if (info)
            fprintf(info, "data_from=none (start the game holding R to include data)\n");
        return false;
    }
    static WantList want;
    char path[KM_PATH_MAX];
    snprintf(path, sizeof(path), "%s/want.txt", folder);
    char *text = fileRead(path, 256 * 1024, NULL);
    if (!text) {  // Windows hides ".txt", so a text file named "want.txt" there is want.txt.txt.
        snprintf(path, sizeof(path), "%s/want.txt.txt", folder);
        text = fileRead(path, 256 * 1024, NULL);
    }
    selectParseWant(text, &want);
    free(text);
    say("  want.txt: %d pattern(s).", want.count);
    char list_path[KM_PATH_MAX], selected_path[KM_PATH_MAX];
    snprintf(list_path, sizeof(list_path), "%s/romfs_list.txt", folder);
    snprintf(selected_path, sizeof(selected_path), "%s/romfs_selected.txt", folder);
    Walk w = {0};
    w.want = &want;
    w.list = fopen(list_path, "w");
    w.selected = fopen(selected_path, "w");
    bool ok = w.list && w.selected;
    if (ok) {
        fprintf(w.list, "# size\tpath (every file in the game's RomFS)\n");
        say("  Listing every file...");
        walk(&w, "game:/", "/", 0);
    } else {
        say("  Could not create the list files on the SD card.");
    }
    if (w.list)
        fclose(w.list);
    if (w.selected)
        fclose(w.selected);
    say("  %lld files, %.1f MB in total: romfs_list.txt", (long long)w.files, w.bytes / 1048576.0);
    if (info)
        fprintf(info, "romfs_files=%lld romfs_bytes=%lld listing_errors=%lld\n", (long long)w.files,
                (long long)w.bytes, (long long)w.errors);
    if (ok && !g_stop && w.files) {
        strCopy(rec->data_version, sizeof(rec->data_version), g->version);
        rec->data_files = w.files;
        rec->data_bytes = w.bytes;
    }
    if (ok && all && !g_stop) {
        say("  Copying every data file (%.1f GB)...", w.bytes / 1073741824.0);
        s64 have = 0;
        ok = copyAll(folder, list_path, &have);
        rec->data_copied = have;
        rec->data_all = ok;
    } else if (ok && w.picked && !g_stop) {
        ok = checkSpace(w.picked_bytes, "Chosen data files");
        if (ok) {
            say("  Copying %lld key file(s)...", (long long)w.picked);
            FILE *picked = fopen(selected_path, "r");
            char line[0x500];
            s64 copied = 0, failed = 0;
            while (picked && fgets(line, sizeof(line), picked) && !g_stop) {
                char *tab = strchr(line, '\t');
                if (!tab)
                    continue;
                char *relative = tab + 1;
                relative[strcspn(relative, "\r\n")] = '\0';
                char source[0x500], target[0x600];
                snprintf(source, sizeof(source), "game:%s", relative);
                snprintf(target, sizeof(target), "%s/romfs%s", folder, relative);
                mkdirsFor(target);
                remove(target);
                if (copyChecked(source, target, relative, NULL, 0, NULL))
                    copied++;
                else
                    failed++;
            }
            if (picked)
                fclose(picked);
            say("  Copied %lld file(s), %lld failed.", (long long)copied, (long long)failed);
            if (info)
                fprintf(info, "romfs_copied=%lld romfs_copy_failed=%lld\n", (long long)copied, (long long)failed);
            ok = failed == 0;
            if (rec->data_copied < copied)
                rec->data_copied = copied;
        }
    }
    if (mount == DataFsdev)
        fsdevUnmountDevice("game");
    else
        romfsUnmount("game");
    return ok && !g_stop;
}

// ---------------------------------------------------------------- saves (read only)

static int copyTree(const char *device_dir, const char *out_dir, s64 *bytes)
{
    DIR *dir = opendir(device_dir);
    if (!dir) {
        say("  Could not list %s (error %d).", device_dir, errno);
        return -1;
    }
    int copied = 0;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        char source[0x400], target[0x500];
        size_t length = strlen(device_dir);
        snprintf(source, sizeof(source), "%s%s%s", device_dir, length && device_dir[length - 1] == '/' ? "" : "/",
                 entry->d_name);
        snprintf(target, sizeof(target), "%s/%s", out_dir, entry->d_name);
        struct stat st;
        if (stat(source, &st) != 0) {
            closedir(dir);
            return -1;
        }
        if (S_ISDIR(st.st_mode)) {
            mkdirs(target);
            int inner = copyTree(source, target, bytes);
            if (inner < 0) {
                closedir(dir);
                return -1;
            }
            copied += inner;
            continue;
        }
        remove(target);
        if (!copyChecked(source, target, entry->d_name, NULL, 0, NULL)) {
            closedir(dir);
            return -1;
        }
        *bytes += st.st_size;
        copied++;
    }
    closedir(dir);
    return copied;
}

static bool openSaveReadOnly(const Game *g, FsSaveDataAttribute *attr, FsFileSystem *out)
{
    Result rc = fsOpenReadOnlySaveDataFileSystem(out, FsSaveDataSpaceId_User, attr);
    if (g_log)
        fprintf(g_log, "  save read-only through HEN's FS: 0x%08X\n", rc);
    if (R_SUCCEEDED(rc))
        return true;
    if ((g_current_program & ~0xFFFULL) == g->program_id && openOwnFs()) {
        const struct {
            u8 space_id;
            u8 pad[7];
            FsSaveDataAttribute attr;
        } in = {FsSaveDataSpaceId_User, {0}, *attr};
        rc = serviceDispatchIn(&g_own_fs, 53, in, .out_num_objects = 1, .out_objects = &out->s);
        if (g_log)
            fprintf(g_log, "  save read-only through the own session: 0x%08X\n", rc);
        if (R_SUCCEEDED(rc))
            return true;
    }
    return false;
}

static int backupSaves(const Game *g, const char *folder)
{
    say("Saves: copying them (read only)...");
    AccountUid users[8];
    s32 user_count = 0;
    Result rc = accountInitialize(AccountServiceType_Application);
    if (R_SUCCEEDED(rc)) {
        rc = accountListAllUsers(users, 8, &user_count);
        accountExit();
    }
    if (R_FAILED(rc)) {
        sayResult("Could not list the console's users", rc);
        user_count = 0;
    }
    int saves = 0;
    uint64_t ids[2] = {g->id, g->program_id != g->id ? g->program_id : 0};
    for (int k = 0; k < 2; k++) {
        if (!ids[k])
            continue;
        for (int u = -1; u < user_count; u++) {
            FsSaveDataAttribute attr;
            memset(&attr, 0, sizeof(attr));
            attr.application_id = ids[k];
            char label[64];
            if (u < 0) {
                attr.save_data_type = FsSaveDataType_Device;
                snprintf(label, sizeof(label), "device");
            } else {
                attr.uid = users[u];
                attr.save_data_type = FsSaveDataType_Account;
                snprintf(label, sizeof(label), "user-%016llX%016llX", (unsigned long long)users[u].uid[0],
                         (unsigned long long)users[u].uid[1]);
            }
            FsFileSystem fs;
            if (!openSaveReadOnly(g, &attr, &fs))
                continue;
            if (fsdevMountDevice("save", fs) < 0) {
                say("  %s: could not mount.", label);
                continue;
            }
            char out_dir[KM_PATH_MAX];
            snprintf(out_dir, sizeof(out_dir), "%s/save/%s%s", folder, k ? "s2-" : "", label);
            mkdirs(out_dir);
            s64 bytes = 0;
            int files = copyTree("save:/", out_dir, &bytes);
            fsdevUnmountDevice("save");
            if (files < 0) {
                say("  %s: the backup is incomplete. Try again.", label);
            } else {
                say("  %s: %d file(s), %lld bytes, all checked.", label, files, (long long)bytes);
                saves++;
            }
        }
    }
    if (!saves)
        say("  No save could be opened. Start the game while holding R, then try again.");
    return saves;
}

// ---------------------------------------------------------------- all of it

void dumpFolder(const Game *g, char *out, size_t size)
{
    dumpInfoFolder(g->program_id, out, size);
}

bool dumpGame(const GameList *games, const Game *g, int what, const DumpUi *ui, char *summary, size_t size)
{
    (void)games;
    g_ui = ui;
    g_stop = false;
    svcGetInfo(&g_current_program, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);
    char folder[KM_PATH_MAX], path[KM_PATH_MAX];
    dumpFolder(g, folder, sizeof(folder));
    mkdirs(folder);
    snprintf(path, sizeof(path), "%s/dumptruck-log.txt", folder);
    g_log = fopen(path, "w");
    FILE *info = NULL;
    if (what & (DUMP_CODE | DUMP_DATA | DUMP_ALLDATA)) {
        snprintf(path, sizeof(path), "%s/info.txt", folder);
        info = fopen(path, "w");
        if (info)
            fprintf(info, "game=%s\nprogram_id=%016llX\ndisplay_version=%s\nrunning_now=%s\n", g->name,
                    (unsigned long long)g->program_id, g->version,
                    (g_current_program & ~0xFFFULL) == g->program_id ? "yes" : "no");
    }
    say("%s  (%016llX, version %s)", g->name, (unsigned long long)g->program_id, g->version[0] ? g->version : "?");
    say("Output: %s/", folder);
    bool ncm = R_SUCCEEDED(ncmInitialize());
    bool code_ok = true, data_ok = true, readable = false;
    int saves = 0;
    char build_id[65] = "";
    static DumpInfo rec;
    dumpInfoLoad(g->program_id, &rec);  // What earlier dumps did stays.
    strCopy(rec.name, sizeof(rec.name), g->name);
    if ((what & DUMP_CODE) && !g_stop) {
        code_ok = ncm && dumpCode(g, folder, info, build_id, sizeof(build_id), &readable);
        if (code_ok) {
            strCopy(rec.code_version, sizeof(rec.code_version), g->version);
            strCopy(rec.build_id, sizeof(rec.build_id), build_id);
            rec.code_readable = readable;
        }
    }
    if ((what & (DUMP_DATA | DUMP_ALLDATA)) && !g_stop)
        data_ok = dumpData(g, folder, info, (what & DUMP_ALLDATA) != 0, &rec);
    if ((what & DUMP_SAVE) && !g_stop) {
        saves = backupSaves(g, folder);
        if (saves)
            strCopy(rec.saves_version, sizeof(rec.saves_version), g->version);
    }
    if (ncm)
        ncmExit();
    if (info)
        fclose(info);
    rec.updated = 0;  // Now.
    if (!dumpInfoSave(g->program_id, &rec))
        say("Could not save dumptruck.ini on the SD card.");
    GuideFacts facts = {g->name,
                        g->program_id,
                        g->folder,
                        g->version,
                        !strcmp(rec.code_version, g->version) ? rec.build_id : "",
                        // Switch 2 code unless this version's code was read: a 04 program can hold Switch 1 code.
                        (g->program_id >> 56) == 0x04 && !(rec.code_readable && !strcmp(rec.code_version, g->version)),
                        rec.code_readable && !strcmp(rec.code_version, g->version),
                        rec.saves_version[0] != 0};
    if (dumpWriteGuide(folder, &facts))
        say("AI-README.md: the guide to making mods from this dump.");
    bool ok = code_ok && data_ok && (!(what & DUMP_SAVE) || saves > 0) && !g_stop;
    snprintf(summary, size, "%s Everything is in %s/", g_stop ? "Stopped." : ok ? "Done." : "Finished with problems.",
             folder);
    say("%s", summary);
    logLine("dump: %s what=%d code=%d data=%d saves=%d", g->folder, what, code_ok, data_ok, saves);
    if (g_log)
        fclose(g_log);
    g_log = NULL;
    g_ui = NULL;
    return ok;
}

#endif
