#include "dumpkit.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "convert.h"
#include "util.h"

// ---------------------------------------------------------------- LZ4

// The length that follows a 15 in a token: bytes added until one isn't 255.
static bool lz4Length(const uint8_t *src, size_t n, size_t *i, size_t *len)
{
    uint8_t b;
    do {
        if (*i >= n)
            return false;
        b = src[(*i)++];
        *len += b;
    } while (b == 255);
    return true;
}

long lz4Decompress(const uint8_t *src, size_t n, uint8_t *dst, size_t cap)
{
    size_t i = 0, o = 0;
    while (i < n) {
        uint8_t token = src[i++];
        size_t lit = token >> 4;
        if (lit == 15 && !lz4Length(src, n, &i, &lit))
            return -1;
        if (lit > n - i || lit > cap - o)
            return -1;
        memcpy(dst + o, src + i, lit);
        i += lit;
        o += lit;
        if (i == n)
            break;  // The last sequence has only literals.
        if (n - i < 2)
            return -1;
        size_t off = (size_t)src[i] | (size_t)src[i + 1] << 8;
        i += 2;
        if (off == 0 || off > o)
            return -1;
        size_t len = token & 15;
        if (len == 15 && !lz4Length(src, n, &i, &len))
            return -1;
        len += 4;
        if (len > cap - o)
            return -1;
        for (size_t k = 0; k < len; k++)  // Byte by byte: the copy may overlap itself.
            dst[o + k] = dst[o - off + k];
        o += len;
    }
    return (long)o;
}

// ---------------------------------------------------------------- NSO

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t le64(const uint8_t *p)
{
    return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32;
}

#define NSO_HEADER 0x100
#define NSO_FILE_MAX (256LL * 1024 * 1024)
#define NSO_IMAGE_MAX (512LL * 1024 * 1024)
#define DT_NULL 0
#define DT_PLTRELSZ 2
#define DT_STRTAB 5
#define DT_SYMTAB 6
#define DT_RELA 7
#define DT_RELASZ 8
#define DT_STRSZ 10
#define DT_JMPREL 23

typedef struct {
    const uint8_t *bytes;
    uint64_t size;
} Mem;

static bool inMem(const Mem *m, uint64_t at, uint64_t len)
{
    return at <= m->size && len <= m->size - at;
}

// A name from the string table (strtab, strsz bytes), or NULL.
static const char *nameAt(const Mem *m, uint64_t strtab, uint64_t strsz, uint32_t name)
{
    if (name >= strsz || !inMem(m, strtab, strsz))
        return NULL;
    const char *s = (const char *)m->bytes + strtab + name;
    size_t max = (size_t)(strsz - name);
    size_t len = strnlen(s, max);
    return len && len < max ? s : NULL;
}

typedef struct {
    uint64_t symtab, symcount, strtab, strsz;
} Syms;

// Functions and data the file names itself (exports).
static int writeExports(FILE *out, const Mem *m, const Syms *s)
{
    int written = 0;
    for (uint64_t i = 1; i < s->symcount; i++) {
        const uint8_t *e = m->bytes + s->symtab + i * 24;
        uint16_t section = le16(e + 6);
        uint64_t value = le64(e + 8), size = le64(e + 16);
        if (!section || !value)
            continue;
        const char *name = nameAt(m, s->strtab, s->strsz, le32(e));
        if (!name)
            continue;
        int type = e[4] & 15;
        fprintf(out, "0x%08llX  %-6s %s  (%llu bytes)\n", (unsigned long long)value,
                type == 2 ? "func" : type == 1 ? "data" : "other", name, (unsigned long long)size);
        written++;
    }
    return written;
}

// Imports: each relocation that fills a GOT slot with a symbol from another file.
static int writeImports(FILE *out, const Mem *m, const Syms *s, uint64_t rela, uint64_t relasz)
{
    int written = 0;
    if (!rela || !inMem(m, rela, relasz))
        return 0;
    for (uint64_t r = 0; r + 24 <= relasz; r += 24) {
        const uint8_t *e = m->bytes + rela + r;
        uint64_t offset = le64(e), info = le64(e + 8);
        uint32_t type = (uint32_t)info, sym = (uint32_t)(info >> 32);
        if (!sym || sym >= s->symcount || (type != 1025 && type != 1026 && type != 257))
            continue;  // GLOB_DAT, JUMP_SLOT and ABS64, with a symbol.
        const uint8_t *se = m->bytes + s->symtab + (uint64_t)sym * 24;
        if (le16(se + 6) != 0)
            continue;  // Defined in this file: an export.
        const char *name = nameAt(m, s->strtab, s->strsz, le32(se));
        if (!name)
            continue;
        fprintf(out, "0x%08llX  import %s\n", (unsigned long long)offset, name);
        written++;
    }
    return written;
}

// The symbol tables, from the file's dynamic section (found through MOD0).
static void writeSymbols(FILE *out, const Mem *m, uint32_t text_at, const uint8_t *header, uint32_t ro_at,
                         NsoFacts *f)
{
    Syms s = {0};
    // The header names the tables, relative to rodata.
    uint32_t str_off = le32(header + 0x90), str_size = le32(header + 0x94);
    uint32_t sym_off = le32(header + 0x98), sym_size = le32(header + 0x9C);
    if (sym_size >= 24 && inMem(m, (uint64_t)ro_at + sym_off, sym_size) && inMem(m, (uint64_t)ro_at + str_off, str_size)) {
        s.symtab = (uint64_t)ro_at + sym_off;
        s.symcount = sym_size / 24;
        s.strtab = (uint64_t)ro_at + str_off;
        s.strsz = str_size;
    }
    uint64_t rela = 0, relasz = 0, jmprel = 0, pltrelsz = 0;
    if (inMem(m, text_at, 8)) {
        uint64_t mod0 = (uint64_t)text_at + le32(m->bytes + text_at + 4);
        if (inMem(m, mod0, 8) && !memcmp(m->bytes + mod0, "MOD0", 4)) {
            uint64_t dyn = mod0 + (uint64_t)(int64_t)(int32_t)le32(m->bytes + mod0 + 4);
            for (int i = 0; i < 4096 && inMem(m, dyn + (uint64_t)i * 16, 16); i++) {
                const uint8_t *d = m->bytes + dyn + (uint64_t)i * 16;
                uint64_t tag = le64(d), val = le64(d + 8);
                if (tag == DT_NULL)
                    break;
                if (tag == DT_RELA)
                    rela = val;
                else if (tag == DT_RELASZ)
                    relasz = val;
                else if (tag == DT_JMPREL)
                    jmprel = val;
                else if (tag == DT_PLTRELSZ)
                    pltrelsz = val;
                else if (tag == DT_SYMTAB && !s.symtab)
                    s.symtab = val;
                else if (tag == DT_STRTAB && !s.strtab)
                    s.strtab = val;
                else if (tag == DT_STRSZ && !s.strsz)
                    s.strsz = val;
            }
        }
    }
    if (!s.symtab || !s.strtab || !inMem(m, s.symtab, 24) || !inMem(m, s.strtab, s.strsz)) {
        fprintf(out, "\n# No symbol table in this file.\n");
        return;
    }
    if (!s.symcount) {
        // Without the header's size: the table ends where the strings start (the usual layout).
        s.symcount = s.strtab > s.symtab ? (s.strtab - s.symtab) / 24 : 0;
    }
    if (!inMem(m, s.symtab, s.symcount * 24))
        s.symcount = (m->size - s.symtab) / 24;
    fprintf(out, "\n# Names this file carries: address, kind, name (C++ names are mangled).\n");
    fprintf(out, "# Exports: functions and data defined here.\n");
    f->symbols = writeExports(out, m, &s);
    fprintf(out, "\n# Imports: functions and data from other files (sdk, subsdk*). The address is the\n"
                 "# GOT slot the loader fills in; code calls them through it (often via a PLT stub).\n");
    f->imports = writeImports(out, m, &s, jmprel, pltrelsz) + writeImports(out, m, &s, rela, relasz);
}

bool nsoUnpack(const char *nso_path, const char *out_base, NsoFacts *f, char *error, size_t error_size)
{
    memset(f, 0, sizeof(*f));
    size_t size = 0;
    uint8_t *file = (uint8_t *)fileRead(nso_path, (size_t)NSO_FILE_MAX, &size);
    if (!file) {
        snprintf(error, error_size, "Can't read %s", pathName(nso_path));
        return false;
    }
    bool ok = false;
    uint8_t *image = NULL;
    if (size < NSO_HEADER || memcmp(file, "NSO0", 4) != 0) {
        snprintf(error, error_size, "%s isn't a code file (NSO)", pathName(nso_path));
        goto done;
    }
    uint32_t flags = le32(file + 0x0C);
    const uint8_t *h = file;
    char hex[65];
    for (int i = 0; i < 32; i++)
        snprintf(hex + i * 2, 3, "%02X", h[0x40 + i]);
    int digits = 64;
    while (digits > 2 && hex[digits - 1] == '0' && hex[digits - 2] == '0')
        digits -= 2;
    hex[digits] = '\0';
    strCopy(f->build_id, sizeof(f->build_id), hex);
    if ((flags & 0x80) && (flags & 7)) {
        f->zbic = true;
        snprintf(error, error_size, "Switch 2 code (ZBIC): it can't be unpacked or patched");
        goto done;
    }
    uint32_t *parts[3] = {f->text, f->rodata, f->data};
    uint32_t file_off[3], comp_size[3];
    uint64_t end = 0;
    for (int s = 0; s < 3; s++) {
        const uint8_t *seg = h + 0x10 + s * 0x10;
        file_off[s] = le32(seg);
        parts[s][0] = le32(seg + 4);
        parts[s][1] = le32(seg + 8);
        comp_size[s] = le32(h + 0x60 + s * 4);
        if ((uint64_t)parts[s][0] + parts[s][1] > end)
            end = (uint64_t)parts[s][0] + parts[s][1];
        uint32_t stored = (flags & (1u << s)) ? comp_size[s] : parts[s][1];
        if ((uint64_t)file_off[s] + stored > size) {
            snprintf(error, error_size, "%s is cut short", pathName(nso_path));
            goto done;
        }
    }
    f->bss_size = le32(h + 0x3C);
    if (!end || end > (uint64_t)NSO_IMAGE_MAX) {
        snprintf(error, error_size, "%s has a size that makes no sense", pathName(nso_path));
        goto done;
    }
    image = calloc(1, (size_t)end);
    if (!image) {
        snprintf(error, error_size, "Not enough memory to unpack %s", pathName(nso_path));
        goto done;
    }
    for (int s = 0; s < 3; s++) {
        if (flags & (1u << s)) {
            long got = lz4Decompress(file + file_off[s], comp_size[s], image + parts[s][0], parts[s][1]);
            if (got != (long)parts[s][1]) {
                snprintf(error, error_size, "%s: part %d doesn't unpack", pathName(nso_path), s);
                goto done;
            }
        } else {
            memcpy(image + parts[s][0], file + file_off[s], parts[s][1]);
        }
    }
    f->image_size = (long long)end;
    char path[KM_PATH_MAX];
    snprintf(path, sizeof(path), "%s.bin", out_base);
    mkdirsFor(path);
    if (!fileWrite(path, image, (size_t)end)) {
        snprintf(error, error_size, "Can't write %s (is the SD card full?)", pathName(path));
        goto done;
    }
    snprintf(path, sizeof(path), "%s.txt", out_base);
    FILE *out = fopen(path, "w");
    if (!out) {
        snprintf(error, error_size, "Can't write %s", pathName(path));
        goto done;
    }
    const char *name = pathName(out_base);
    fprintf(out, "# %s, unpacked by KaiMods from exefs/%s\n", name, pathName(nso_path));
    fprintf(out, "build_id=%s\n", f->build_id);
    fprintf(out, "image=%s.bin  (the code as it sits in memory: address 0 is its first byte)\n", name);
    fprintf(out, "text   0x%08X-0x%08X  code (read, execute)\n", f->text[0], f->text[0] + f->text[1]);
    fprintf(out, "rodata 0x%08X-0x%08X  constants (read only)\n", f->rodata[0], f->rodata[0] + f->rodata[1]);
    fprintf(out, "data   0x%08X-0x%08X  variables with a starting value\n", f->data[0], f->data[0] + f->data[1]);
    fprintf(out, "bss    0x%08X-0x%08X  zeroed variables (not in the .bin)\n", f->data[0] + f->data[1],
            f->data[0] + f->data[1] + f->bss_size);
    fprintf(out, "\n# A kaiHEN code patch for this file: sdmc:/kaihen/exefs_patches/<patch name>/%s.ips\n", f->build_id);
    fprintf(out, "# Each patch offset is the address here + 0x100 (the NSO header): to change the\n"
                 "# instruction at 0x00123450, write at 0x00123550. Code is AArch64 (ARMv8, little endian).\n");
    Mem m = {image, end};
    writeSymbols(out, &m, f->text[0], h, f->rodata[0], f);
    ok = fclose(out) == 0;
    if (!ok)
        snprintf(error, error_size, "Can't write %s", pathName(path));
done:
    free(image);
    free(file);
    return ok;
}

// ---------------------------------------------------------------- the guide

#define KINDS_MAX 48
#define TOPS_MAX 40

typedef struct {
    char name[40];
    long long files, bytes;
} Tally;

typedef struct {
    Tally kinds[KINDS_MAX + 1];  // The last one: everything else.
    int kind_count;
    Tally tops[TOPS_MAX + 1];
    int top_count;
    long long files, bytes;
} ListStats;

static void tallyAdd(Tally *list, int *count, int max, const char *name, long long bytes)
{
    for (int i = 0; i < *count; i++)
        if (!strcmp(list[i].name, name)) {
            list[i].files++;
            list[i].bytes += bytes;
            return;
        }
    Tally *t = *count < max ? &list[(*count)++] : &list[max];
    if (t == &list[max])
        strCopy(t->name, sizeof(t->name), "(others)");
    else
        strCopy(t->name, sizeof(t->name), name);
    t->files++;
    t->bytes += bytes;
}

static int compareTally(const void *a, const void *b)
{
    const Tally *x = a, *y = b;
    return x->files < y->files ? 1 : x->files > y->files ? -1 : strcmp(x->name, y->name);
}

// A file's kind: its extension, with the one before it when the last only
// says it's compressed ("pack.zs", "msgbnd.dcx").
static void kindOf(const char *path, char *out, size_t size)
{
    const char *name = pathName(path);
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) {
        strCopy(out, size, "(no extension)");
        return;
    }
    static const char *const WRAPPERS[] = {"zs", "dcx", "gz", "lz4", "zst", "zstd", "lz", "cmp", "z"};
    for (size_t i = 0; i < sizeof(WRAPPERS) / sizeof(WRAPPERS[0]); i++) {
        if (strcasecmp(dot + 1, WRAPPERS[i]) != 0)
            continue;
        const char *before = dot;
        while (before > name && before[-1] != '.')
            before--;
        if (before > name)
            dot = before - 1;
        break;
    }
    strCopy(out, size, dot + 1);
    for (char *p = out; *p; p++)
        *p = (char)tolower((unsigned char)*p);
}

static bool readListStats(const char *folder, ListStats *st)
{
    memset(st, 0, sizeof(*st));
    char path[KM_PATH_MAX];
    pathJoin(path, sizeof(path), folder, "romfs_list.txt");
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    char line[2048];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#')
            continue;
        char *tab = strchr(line, '\t');
        if (!tab)
            continue;
        long long bytes = atoll(line);
        char *rel = tab + 1;
        rel[strcspn(rel, "\r\n")] = '\0';
        if (*rel == '/')
            rel++;
        if (!*rel)
            continue;
        st->files++;
        st->bytes += bytes;
        char kind[40];
        kindOf(rel, kind, sizeof(kind));
        tallyAdd(st->kinds, &st->kind_count, KINDS_MAX, kind, bytes);
        char top[40];
        size_t n = strcspn(rel, "/");
        if (rel[n] == '/')
            snprintf(top, sizeof(top), "%.*s/", (int)(n < 38 ? n : 38), rel);
        else
            strCopy(top, sizeof(top), "(files at the top)");
        tallyAdd(st->tops, &st->top_count, TOPS_MAX, top, bytes);
    }
    fclose(f);
    int kinds = st->kind_count + (st->kinds[KINDS_MAX].files ? 1 : 0);
    if (st->kinds[KINDS_MAX].files && st->kind_count < KINDS_MAX + 1)
        st->kinds[st->kind_count] = st->kinds[KINDS_MAX];
    st->kind_count = kinds;
    int tops = st->top_count + (st->tops[TOPS_MAX].files ? 1 : 0);
    if (st->tops[TOPS_MAX].files)
        st->tops[st->top_count] = st->tops[TOPS_MAX];
    st->top_count = tops;
    qsort(st->kinds, (size_t)st->kind_count, sizeof(Tally), compareTally);
    qsort(st->tops, (size_t)st->top_count, sizeof(Tally), compareTally);
    return true;
}

static void sizeText(long long bytes, char *out, size_t size)
{
    if (bytes >= 1024LL * 1024 * 1024)
        snprintf(out, size, "%.1f GB", bytes / (1024.0 * 1024 * 1024));
    else if (bytes >= 1024 * 1024)
        snprintf(out, size, "%.1f MB", bytes / (1024.0 * 1024));
    else if (bytes >= 1024)
        snprintf(out, size, "%.1f KB", bytes / 1024.0);
    else
        snprintf(out, size, "%lld bytes", bytes);
}

typedef struct {
    int files;
    long long bytes;
} Count;

static bool countOne(const char *full, const char *rel, long long size, void *user)
{
    (void)full;
    (void)rel;
    Count *c = user;
    c->files++;
    c->bytes += size;
    return true;
}

static Count countIn(const char *folder, const char *sub)
{
    Count c = {0, 0};
    char dir[KM_PATH_MAX];
    pathJoin(dir, sizeof(dir), folder, sub);
    if (dirExists(dir))
        walkFiles(dir, countOne, &c);
    return c;
}

static void codeFiles(FILE *out, const char *folder)
{
    char dir[KM_PATH_MAX];
    pathJoin(dir, sizeof(dir), folder, "code");
    static const char *const NAMES[] = {"main", "rtld", "sdk", "subsdk0", "subsdk1", "subsdk2", "subsdk3",
                                        "subsdk4", "subsdk5", "subsdk6", "subsdk7", "subsdk8", "subsdk9"};
    for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
        char bin[KM_PATH_MAX], name[32];
        snprintf(name, sizeof(name), "%s.bin", NAMES[i]);
        pathJoin(bin, sizeof(bin), dir, name);
        long long size = fileSize(bin);
        if (size < 0)
            continue;
        char text[32];
        sizeText(size, text, sizeof(text));
        fprintf(out, "| `code/%s.bin` + `code/%s.txt` | %s, unpacked: the code and its map and names |\n", NAMES[i],
                NAMES[i], text);
    }
}

static void gameNotes(FILE *out, const GuideFacts *g)
{
    if (convIsTotk(g->folder)) {  // The Switch 1 game, or its Switch 2 Edition.
        char digits[24] = "";  // "1.0.0" -> "100", as in the size table's name.
        size_t n = 0;
        for (const char *p = g->version; *p && n + 1 < sizeof(digits); p++)
            if (*p != '.')
                digits[n++] = *p;
        digits[n] = '\0';
        // From 1.4.0 the table's name says the platform too (as convRetargetProduct knows).
        bool platform = n == 3 && atoi(digits) >= 140;
        fprintf(out,
                "## Notes for Tears of the Kingdom\n\n"
                "- Most data files end in `.zs`: they're compressed with zstd, and most need one of the\n"
                "  dictionaries in `Pack/ZsDic.pack.zs` (a SARC archive, itself zstd-compressed without a\n"
                "  dictionary): `pack.zsdic` for `.pack.zs`, `bcett.byml.zsdic` for `.bcett.byml.zs`, `zs.zsdic`\n"
                "  for the rest. KaiMods copies `Pack/ZsDic.pack.zs` and the size tables by itself.\n"
                "- `.pack` files are SARC archives; `.byml` and `.bgyml` are BYML (game data in a tree of\n"
                "  values); models and textures are `.bfres` (many packed further); `.msbt` files (in\n"
                "  `Mals/*.sarc.zs`) are the texts.\n"
                "- `System/Resource/ResourceSizeTable.Product.%s.%srsizetable.zs` lists how much memory each\n"
                "  file needs (the number in its name is the game version without dots; from 1.4.0 the name\n"
                "  has `Nin_NX_NVN.` before `rsizetable`). A mod that makes a\n"
                "  file bigger, or adds one, usually has to list it there too, or the game can crash while\n"
                "  loading. Files with a version number in their name belong to that version only.\n"
                "- Code patches (`.ips`) are known to work with kaiHEN on 1.0.0 (build ID\n"
                "  `082CE09B06E33A123CB1E2770F5F9147709033DB`). A patch only applies to the build ID it's\n"
                "  named after.\n\n",
                digits[0] ? digits : "<version>", platform ? "Nin_NX_NVN." : "");
    } else if (!strcasecmp(g->folder, "0400f5802371e000")) {
        fprintf(out,
                "## Notes for Elden Ring (Switch 2)\n\n"
                "- `regulation.bin` holds the game's numbers (weapons, enemies, shops, drops: the \"params\").\n"
                "  It's encrypted the same way as the PC version's, so PC tools that open the PC file (like\n"
                "  WitchyBND) open it. This version's params are newer than the PC 1.16 layouts, so check\n"
                "  that the tool knows them.\n"
                "- The game keeps a copy of `regulation.bin` in the save, and on start uses whichever has\n"
                "  the higher version number, then saves that one. A changed `regulation.bin` must have a\n"
                "  higher version than the one it replaces, and taking a mod out means installing one with\n"
                "  an even higher version (with the original data) once.\n"
                "- `.dcx` files are compressed containers (Oodle Kraken, `DCX_KRAK`). `msg/<language>/` has the\n"
                "  texts (`.msgbnd.dcx`), `script/talk/` the NPC scripts (`.talkesdbnd.dcx`: shops, dialog).\n"
                "- The game's code can't be read or patched on Switch 2: everything is done through data.\n\n");
    }
}

bool dumpWriteGuide(const char *folder, const GuideFacts *g)
{
    char path[KM_PATH_MAX];
    pathJoin(path, sizeof(path), folder, "AI-README.md");
    FILE *out = fopen(path, "w");
    if (!out)
        return false;
    char id[17];
    snprintf(id, sizeof(id), "%016llX", (unsigned long long)g->program_id);
    ListStats *st = calloc(1, sizeof(ListStats));
    bool listed = st && readListStats(folder, st);
    Count copied = countIn(folder, "romfs"), saves = countIn(folder, "save"), exefs = countIn(folder, "exefs");
    char total[32], text[32];

    fprintf(out, "# %s %s: mod kit\n\n", g->name, g->version);
    fprintf(out,
            "KaiMods made this folder on your console from your own copy of the game. It holds what\n"
            "you need to make mods for it: give this file (and the folder) to an AI assistant on your PC,\n"
            "say what you want the mod to do, and ask it to follow the steps here. These are the game's\n"
            "files: keep them to yourself, and play modded games offline.\n\n");

    fprintf(out, "## The game\n\n| | |\n| --- | --- |\n");
    fprintf(out, "| Name | %s |\n| Version | %s |\n| Program ID | `%s` |\n", g->name, g->version[0] ? g->version : "?",
            id);
    fprintf(out, "| kaiHEN folder | `%s` |\n", g->folder);
    fprintf(out, "| Made for | %s |\n", g->switch2 ? "Switch 2" : "Switch 1 (running on Switch 2)");
    if (g->build_id[0])
        fprintf(out, "| Code build ID | `%s` (main) |\n", g->build_id);
    fprintf(out, "\n");

    fprintf(out, "## What's in this folder\n\n| Where | What |\n| --- | --- |\n");
    fprintf(out, "| `AI-README.md` | This guide |\n");
    if (exefs.files) {
        sizeText(exefs.bytes, text, sizeof(text));
        fprintf(out, "| `exefs/` | The game's code files as stored (%d files, %s) |\n", exefs.files, text);
    }
    if (g->code_readable)
        codeFiles(out, folder);
    if (listed) {
        sizeText(st->bytes, total, sizeof(total));
        fprintf(out, "| `romfs_list.txt` | Every data file: size, a tab, then its path (%lld files, %s) |\n",
                st->files, total);
    }
    if (copied.files) {
        sizeText(copied.bytes, text, sizeof(text));
        fprintf(out, "| `romfs/` | Copies of data files, at their own paths (%d files, %s) |\n", copied.files, text);
    }
    if (saves.files)
        fprintf(out, "| `save/` | A read-only backup of your saves (not needed for mods) |\n");
    fprintf(out, "| `kaimods-dump.ini`, `info.txt` | What was dumped and when (KaiMods reads these) |\n\n");

    fprintf(out,
            "## How kaiHEN loads mods\n\n"
            "kaiHEN never changes the game. When the game starts, it lays these over it:\n\n"
            "- **Data files:** a file at `sdmc:/kaihen/contents/%s/romfs/<path>` replaces the game's file\n"
            "  at `<path>` (the same path as in `romfs_list.txt`, without its first `/`). A path the game\n"
            "  doesn't have adds a new file.\n",
            g->folder);
    if (g->switch2)
        fprintf(out,
                "- **Code:** a Switch 2 game's code is stored compressed (ZBIC) and can't be read or patched\n"
                "  on this console. Mods for it change data files only.\n\n");
    else
        fprintf(out,
                "- **Code patches:** `sdmc:/kaihen/exefs_patches/<patch name>/<BUILD ID>.ips` changes bytes of\n"
                "  the code file with that build ID while it loads. The offsets are the address in\n"
                "  `code/<file>.bin` + 0x100 (the code file's header): `code/<file>.txt` has the addresses\n"
                "  of the code's parts and the names the file carries. Use IPS32 (`IPS32` at the start, 4-byte\n"
                "  big-endian offsets, 2-byte sizes, `EEOF` at the end) for offsets past 16 MB. Code is\n"
                "  AArch64 (ARMv8, little endian). `info.txt` lists every code file (`main`, `subsdk...`)\n"
                "  with its build ID and the name its `.ips` must have.\n"
                "- **`.pchtxt` (IPSwitch text)** works too: KaiMods turns it into IPS when it installs the mod.\n"
                "  Two things it doesn't warn about: `@flag offset_shift 0x100` must come after the\n"
                "  `@nsobid-<BUILD ID>` line (each `@nsobid` line resets it), and each patch's bytes must\n"
                "  have no spaces (`1F2003D5`, not `1F 20 03 D5`: only the first byte would be kept).\n\n");

    fprintf(out,
            "## Making a mod for KaiMods\n\n"
            "Make a folder named after the mod (or a .zip of it) like this:\n\n"
            "```\n"
            "Infinite Stamina/\n"
            "  %s/romfs/<path of each data file>\n",
            id);
    if (!g->switch2 && g->build_id[0])
        fprintf(out, "  %s/exefs/%s.ips      (a code patch, if it has one; or a .pchtxt)\n", id, g->build_id);
    fprintf(out,
            "```\n\n"
            "Copy it to the SD card (with KaiMods open, a PC on the USB cable sees the SD card), then in\n"
            "KaiMods' Files tab open it and choose Install as mod. KaiMods names the mod after the folder\n"
            "or .zip and writes the mod's own record: a `mod.ini` in it isn't read. Keep the `%s` folder\n"
            "in the paths, for code patches too: KaiMods uses it to know the mod was made for this game.\n"
            "KaiMods checks every path against `romfs_list.txt` and says so if a file isn't somewhere the\n"
            "game has files.\n\n"
            "To give the mod its own name, summary and notes, it can be a ready mod folder instead, copied\n"
            "to `sdmc:/kaihen/mods/%s/<mod folder>/`: `romfs/<path>`%s straight inside\n"
            "it, with a `mod.ini`, one setting per line:\n\n"
            "```\n"
            "name=Infinite Stamina\n"
            "author=you\n"
            "version=1.0\n"
            "game_version=%s\n"
            "summary=One line about what it does\n"
            "```\n\n"
            "It shows on the game's page as it is: nothing is checked or converted.\n\n",
            id, g->folder, g->switch2 ? "" : " and `exefs_patches/<BUILD ID>.ips` (IPS only)", g->version);

    if (listed && st->files) {
        fprintf(out, "## The game's data at a glance\n\nKinds of files (from `romfs_list.txt`):\n\n");
        fprintf(out, "| Kind | Files | Size |\n| --- | ---: | ---: |\n");
        for (int i = 0; i < st->kind_count && i < 25; i++) {
            sizeText(st->kinds[i].bytes, text, sizeof(text));
            fprintf(out, "| `%s` | %lld | %s |\n", st->kinds[i].name, st->kinds[i].files, text);
        }
        fprintf(out, "\nTop folders:\n\n| Folder | Files | Size |\n| --- | ---: | ---: |\n");
        for (int i = 0; i < st->top_count && i < 25; i++) {
            sizeText(st->tops[i].bytes, text, sizeof(text));
            fprintf(out, "| `%s` | %lld | %s |\n", st->tops[i].name, st->tops[i].files, text);
        }
        fprintf(out, "\n");
    } else {
        fprintf(out,
                "## The game's data\n\n"
                "The data files weren't listed yet: start the game holding R (hbmenu opens inside it), open\n"
                "KaiMods and press ZR on the game. Then `romfs_list.txt` lists every file.\n\n");
    }

    fprintf(out,
            "## Getting more data files\n\n"
            "KaiMods copies a few key files by itself. To get others, write their paths (from\n"
            "`romfs_list.txt`) into `want.txt` in this folder, one per line, and dump the data again.\n"
            "A line ending in `/` takes a whole folder; `*` matches anything, `?` one character:\n\n"
            "```\n/Pack/Actor/\n/System/Resource/*.rsizetable.zs\n```\n\n"
            "Or on the console: start the game holding R, open KaiMods, press ZR on the game and pick\n"
            "**Pick files**: tick files and whole folders from the list (Y types names, parts of names\n"
            "or paths: `zonai`, `*.bfres`, `Pack/Actor/`). KaiMods adds them to `want.txt` and copies\n"
            "them.\n\n"
            "Or copy all of them: start the game holding R, open KaiMods, press ZR on the game and\n"
            "pick **Every game file**. A stopped copy carries on where it left off.\n\n");

    gameNotes(out, g);

    fprintf(out,
            "## Asking an AI\n\n"
            "Something like: *\"This folder is a KaiMods dump of my copy of %s, version %s.\n"
            "Read AI-README.md first. I want a mod that ... Work out which files to change, write any tools you need, and\n"
            "give me the finished mod as a folder named after it, laid out as in Making a mod for KaiMods.\"*\n"
            "Test one change at a time, and keep a copy of every file you replace.\n\n"
            "KaiMods' source has a longer guide for this: `docs/MAKING_MODS_WITH_AI.md` (file formats,\n"
            "tools, checks before installing), and a prompt to start from in `docs/AI_MOD_PROMPT.md`.\n",
            g->name, g->version);
    free(st);
    return fclose(out) == 0;
}
