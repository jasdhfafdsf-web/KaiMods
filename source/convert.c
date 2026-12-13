#include "convert.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "ini.h"
#include "log.h"
#include "mods.h"

enum {
    K_ROMFS = 1,   // inner: the path inside romfs/
    K_EXEFS,       // inner: a code file's name
    K_PCHTXT,      // inner: the .pchtxt's name
    K_IPS,         // inner: the .ips/.ips32's name
    K_ROMFS_BIN,
    K_EXEFS_NSP,
    K_NRO,         // inner: an nro_patches .ips/.ips32's name (named by the NRO's build ID)
};

struct ConvFile {
    char *rel;     // Path in the extracted tree.
    char *inner;
    int option;
    int kind;
    long long size;
};

#define COMPONENTS_MAX 40
#define IPS_MAX (64 * 1024 * 1024)
#define PCHTXT_MAX (4 * 1024 * 1024)

// Top folders of the games' data: a mod without a romfs folder that holds
// these is a bare romfs.
static const char *const ROMFS_DIRS[] = {
    // Tears of the Kingdom (and other Nintendo EPD games)
    "Actor", "AI", "AS", "Banc", "Cave", "Component", "Effect", "Env", "Event", "Font", "GameData",
    "GameParameter", "Layout", "Logic", "Mals", "Material", "Model", "Movie", "Pack", "Phive", "Preset", "RSDB",
    "Sequence", "Shader", "Sound", "System", "Texture", "UI", "Physics", "Map", "Message", "Bake", "Terrain",
    // Elden Ring (the Switch 2 RomFS, as GameDump listed it)
    "asset", "chr", "parts", "script_interroot", "script", "param", "action", "cutscene", "sfx", "menu", "msg",
    "other", "shader", "capture", "expression", "paramdef", "facegen", "map", "event", "font", "movie", "sound",
    "material",
};

static const char *const SKIP_NAMES[] = {".DS_Store", "Thumbs.db", "desktop.ini"};

bool convIsTotk(const char *folder)
{
    return !strcasecmp(folder, "0100f2c0115b6000") || !strcasecmp(folder, "0400f2c0115b6000");
}

bool convIsEldenRing(const char *folder)
{
    return !strcasecmp(folder, "0400f5802371e000");
}

// ---------------------------------------------------------------- versions

int convVersionAt(const char *text, const char *p, int *len)
{
    if (*p != '1' || (p > text && (isdigit((unsigned char)p[-1]) || p[-1] == '.')))
        return -1;
    // 1.b.c (c may be 'x', as in "1.2.x")
    if (p[1] == '.' && isdigit((unsigned char)p[2]) && p[3] == '.' &&
        (isdigit((unsigned char)p[4]) || p[4] == 'x' || p[4] == 'X') && !isdigit((unsigned char)p[5])) {
        if (len)
            *len = 5;
        return 100 + (p[2] - '0') * 10 + (isdigit((unsigned char)p[4]) ? p[4] - '0' : 0);
    }
    // v100, v121: three digits right after a 'v'
    if (p > text && (p[-1] == 'v' || p[-1] == 'V') && isdigit((unsigned char)p[1]) && isdigit((unsigned char)p[2]) &&
        !isdigit((unsigned char)p[3])) {
        if (len)
            *len = 3;
        return 100 + (p[1] - '0') * 10 + (p[2] - '0');
    }
    return -1;
}

bool convFindVersion(const char *text, char *out, size_t size)
{
    for (const char *p = text; *p; p++) {
        int v = convVersionAt(text, p, NULL);
        if (v >= 0) {
            snprintf(out, size, "%d.%d.%d", v / 100, v / 10 % 10, v % 10);
            return true;
        }
    }
    return false;
}

int convVersionNumber(const char *version)
{
    if (!version || !isdigit((unsigned char)version[0]) || version[1] != '.' || !isdigit((unsigned char)version[2]) ||
        version[3] != '.' || !isdigit((unsigned char)version[4]))
        return -1;
    return (version[0] - '0') * 100 + (version[2] - '0') * 10 + (version[4] - '0');
}

bool convRetargetProduct(const char *rel, int version, char *out, size_t size, int *from)
{
    const char *p = strstr(rel, ".Product.");
    if (!p || !isdigit((unsigned char)p[9]) || !isdigit((unsigned char)p[10]) || !isdigit((unsigned char)p[11]) ||
        p[12] != '.')
        return false;
    if (from)
        *from = (p[9] - '0') * 100 + (p[10] - '0') * 10 + (p[11] - '0');
    const char *rest = p + 13;
    // 1.4.x adds the platform ("ResourceSizeTable.Product.142.Nin_NX_NVN.rsizetable.zs");
    // the versions before it don't have that part.
    if (version < 140 && !strncmp(rest, "Nin_NX_NVN.", 11))
        rest += 11;
    int n = snprintf(out, size, "%.*s.Product.%03d.%s", (int)(p - rel), rel, version, rest);
    return n > 0 && (size_t)n < size;
}

// ---------------------------------------------------------------- analysis

typedef struct {
    char buf[KM_PATH_MAX];
    char *part[COMPONENTS_MAX];
    int count;
} Parts;

static bool splitPath(const char *rel, Parts *out)
{
    strCopy(out->buf, sizeof(out->buf), rel);
    out->count = 0;
    for (char *p = out->buf; p && *p && out->count < COMPONENTS_MAX;) {
        out->part[out->count++] = p;
        char *slash = strchr(p, '/');
        if (!slash)
            break;
        *slash = '\0';
        p = slash + 1;
    }
    return out->count > 0;
}

static bool isHexId(const char *s)
{
    uint64_t v;
    return strlen(s) == 16 && parseHex64(s, &v);
}

static bool isBuildIdName(const char *name)
{
    size_t n = 0;
    while (isxdigit((unsigned char)name[n]))
        n++;
    return n >= 16 && n <= 64 && (!strcasecmp(name + n, ".ips") || !strcasecmp(name + n, ".ips32"));
}

static bool isCodeName(const char *name)
{
    return !strcmp(name, "main") || !strcmp(name, "rtld") || !strcmp(name, "sdk") || !strcmp(name, "main.npdm") ||
           (!strncmp(name, "subsdk", 6) && isdigit((unsigned char)name[6])) || strEndsWithCase(name, ".stub");
}

static bool isRomfsDir(const char *name)
{
    for (size_t i = 0; i < sizeof(ROMFS_DIRS) / sizeof(ROMFS_DIRS[0]); i++)
        if (!strcmp(name, ROMFS_DIRS[i]))
            return true;
    return false;
}

static const char *optionDisplayName(const Parts *prefix, char *title_hint)
{
    const char *name = NULL;
    for (int i = 0; i < prefix->count; i++) {
        const char *c = prefix->part[i];
        if (isHexId(c)) {
            if (title_hint && !title_hint[0])
                strCopy(title_hint, 17, c);
            continue;
        }
        if (!strcasecmp(c, "atmosphere") || !strcasecmp(c, "contents") || !strcasecmp(c, "exefs_patches") ||
            !strcasecmp(c, "nro_patches") ||
            !strcasecmp(c, "sd") || !strcasecmp(c, "sdcard") || !strcasecmp(c, "sd card") ||
            !strcasecmp(c, "kaihen") || !strcasecmp(c, "titles") || !strcasecmp(c, "mods") || !strcasecmp(c, "mod") ||
            !strcasecmp(c, "game"))
            continue;
        name = c;
    }
    return name;
}

static int optionFor(ConvPlan *plan, const char *prefix)
{
    for (int i = 0; i < plan->option_count; i++)
        if (!strcmp(plan->options[i].prefix, prefix))
            return i;
    if (plan->option_count == CONV_OPTIONS_MAX)
        return -1;
    ConvOption *o = &plan->options[plan->option_count];
    memset(o, 0, sizeof(*o));
    strCopy(o->prefix, sizeof(o->prefix), prefix);
    Parts parts;
    parts.count = 0;
    if (prefix[0])
        splitPath(prefix, &parts);
    if (parts.count && !parts.part[parts.count - 1][0])
        parts.count--;  // The trailing '/'.
    const char *name = optionDisplayName(&parts, o->title_hint);
    strCopy(o->name, sizeof(o->name), name ? name : "Main files");
    convFindVersion(prefix, o->version_hint, sizeof(o->version_hint));
    if (o->title_hint[0] && !plan->title_hint[0])
        strCopy(plan->title_hint, sizeof(plan->title_hint), o->title_hint);
    return plan->option_count++;
}

static bool addFile(ConvPlan *plan, const char *rel, const char *prefix, const char *inner, int kind,
                    long long size)
{
    int option = optionFor(plan, prefix);
    if (option < 0)
        return true;  // Too many variants: the rest are left out.
    if (plan->file_count == plan->file_cap) {
        int cap = plan->file_cap ? plan->file_cap * 2 : 128;
        ConvFile *grown = realloc(plan->files, (size_t)cap * sizeof(ConvFile));
        if (!grown)
            return false;
        plan->files = grown;
        plan->file_cap = cap;
    }
    ConvFile *f = &plan->files[plan->file_count];
    f->rel = strdup(rel);
    f->inner = strdup(inner);
    f->option = option;
    f->kind = kind;
    f->size = size;
    if (!f->rel || !f->inner) {
        free(f->rel);
        free(f->inner);
        return false;
    }
    plan->file_count++;
    ConvOption *o = &plan->options[option];
    o->files++;
    o->bytes += size;
    o->kinds |= kind == K_ROMFS || kind == K_ROMFS_BIN ? MOD_KIND_ROMFS
              : kind == K_EXEFS || kind == K_EXEFS_NSP ? MOD_KIND_EXEFS
              : kind == K_NRO                          ? MOD_KIND_NRO_IPS
                                                      : MOD_KIND_IPS;
    return true;
}

// The first count components of p joined with '/' and ending in '/' ("" for 0).
static void joinPrefix(const Parts *p, int count, char *out, size_t size)
{
    out[0] = '\0';
    size_t at = 0;
    for (int i = 0; i < count; i++) {
        int n = snprintf(out + at, size - at, "%s/", p->part[i]);
        if (n < 0 || (size_t)n >= size - at)
            break;
        at += (size_t)n;
    }
}

static void joinFrom(const Parts *p, int from, char *out, size_t size)
{
    out[0] = '\0';
    size_t at = 0;
    for (int i = from; i < p->count; i++) {
        int n = snprintf(out + at, size - at, "%s%s", i > from ? "/" : "", p->part[i]);
        if (n < 0 || (size_t)n >= size - at)
            break;
        at += (size_t)n;
    }
}

typedef struct {
    ConvPlan *plan;
    const ConvGame *game;
    bool ok;
} AnalyzeCtx;

static bool analyzeOne(const char *full, const char *rel, long long size, void *user)
{
    (void)full;
    AnalyzeCtx *c = user;
    ConvPlan *plan = c->plan;
    Parts p;
    if (!splitPath(rel, &p))
        return true;
    const char *name = p.part[p.count - 1];
    for (int i = 0; i < p.count - 1; i++)
        if (!strcmp(p.part[i], "__MACOSX"))
            return true;
    for (size_t i = 0; i < sizeof(SKIP_NAMES) / sizeof(SKIP_NAMES[0]); i++)
        if (!strcasecmp(name, SKIP_NAMES[i]))
            return true;
    if (strEndsWithCase(name, ".dll") || strEndsWithCase(name, ".exe") || strEndsWithCase(name, ".asi")) {
        plan->skipped_pc++;
        return true;
    }
    if (strEndsWithCase(name, ".tkcl")) {
        plan->skipped_tkcl++;
        return true;
    }
    char prefix[KM_PATH_MAX], inner[KM_PATH_MAX];
    // A romfs or exefs folder anywhere.
    for (int i = 0; i < p.count - 1; i++) {
        bool romfs = !strcasecmp(p.part[i], "romfs");
        bool exefs = !strcasecmp(p.part[i], "exefs");
        if (!romfs && !exefs)
            continue;
        joinPrefix(&p, i, prefix, sizeof(prefix));
        joinFrom(&p, i + 1, inner, sizeof(inner));
        if (romfs) {
            c->ok = addFile(plan, rel, prefix, inner, K_ROMFS, size);
        } else if (strEndsWithCase(name, ".pchtxt")) {
            c->ok = addFile(plan, rel, prefix, name, K_PCHTXT, size);
        } else if (strEndsWithCase(name, ".ips") || strEndsWithCase(name, ".ips32")) {
            c->ok = addFile(plan, rel, prefix, name, K_IPS, size);
        } else if (i == p.count - 2 && isCodeName(name)) {
            if (!strcmp(name, "main.npdm"))
                plan->skipped_npdm++;  // kaiHEN always uses the game's own.
            else
                c->ok = addFile(plan, rel, prefix, name, K_EXEFS, size);
        }
        return c->ok;
    }
    for (int i = 0; i < p.count - 1; i++) {
        if (!strcasecmp(p.part[i], "cheats")) {
            plan->skipped_cheats++;
            return true;
        }
        // NRO patches (nro_patches/<name>/<BUILD ID>.ips, or straight in nro_patches/): kaiHEN
        // applies them to the game's NRO with that build ID, not to its code.
        if (!strcasecmp(p.part[i], "nro_patches") && (i + 1 == p.count - 1 || i + 2 == p.count - 1) &&
            (strEndsWithCase(name, ".ips") || strEndsWithCase(name, ".ips32"))) {
            joinPrefix(&p, p.count - 1, prefix, sizeof(prefix));
            c->ok = addFile(plan, rel, prefix, name, K_NRO, size);
            return c->ok;
        }
        if (!strcasecmp(p.part[i], "exefs_patches") && i + 2 == p.count - 1 &&
            (strEndsWithCase(name, ".ips") || strEndsWithCase(name, ".ips32"))) {
            joinPrefix(&p, i + 2, prefix, sizeof(prefix));
            c->ok = addFile(plan, rel, prefix, name, K_IPS, size);
            return c->ok;
        }
    }
    if (strEndsWithCase(name, ".pchtxt") || isBuildIdName(name)) {
        joinPrefix(&p, p.count - 1, prefix, sizeof(prefix));
        c->ok = addFile(plan, rel, prefix, name, strEndsWithCase(name, ".pchtxt") ? K_PCHTXT : K_IPS, size);
        return c->ok;
    }
    if (!strcmp(name, "romfs.bin") || !strcmp(name, "exefs.nsp")) {
        joinPrefix(&p, p.count - 1, prefix, sizeof(prefix));
        c->ok = addFile(plan, rel, prefix, name, name[0] == 'r' ? K_ROMFS_BIN : K_EXEFS_NSP, size);
        return c->ok;
    }
    // The Wii U game's layout (Cemu, BCML .bnp for Wii U): content/Pack/..., aoc/0010/...
    // Its files are big-endian: the Switch game can't read them.
    // Also any folder named after a Wii U title ID (00050000...).
    for (int i = 0; i < p.count - 1; i++) {
        bool wiiu_id = strlen(p.part[i]) == 16 && !strncmp(p.part[i], "00050000", 8);
        bool data = i > 0 && isRomfsDir(p.part[i]);
        bool after_content = data && (!strcasecmp(p.part[i - 1], "content") || !strcasecmp(p.part[i - 1], "aoc") ||
                                      (i > 1 && !strcasecmp(p.part[i - 2], "aoc") && strlen(p.part[i - 1]) == 4));
        if (wiiu_id || after_content) {
            plan->skipped_wiiu++;
            return true;
        }
    }
    // A bare romfs: the first folder that is one of the game's data folders.
    for (int i = 0; i < p.count - 1; i++) {
        if (isRomfsDir(p.part[i])) {
            joinPrefix(&p, i, prefix, sizeof(prefix));
            joinFrom(&p, i, inner, sizeof(inner));
            c->ok = addFile(plan, rel, prefix, inner, K_ROMFS, size);
            return c->ok;
        }
    }
    // Elden Ring's balance file at a mod's top ("mod/regulation.bin" for PC).
    if (!strcasecmp(name, "regulation.bin")) {
        joinPrefix(&p, p.count - 1, prefix, sizeof(prefix));
        c->ok = addFile(plan, rel, prefix, name, K_ROMFS, size);
        return c->ok;
    }
    return true;  // readme, pictures, licenses...
}

static int compareOptions(const void *a, const void *b)
{
    const ConvOption *x = a, *y = b;
    return strcasecmp(x->name, y->name) ? strcasecmp(x->name, y->name) : strcmp(x->prefix, y->prefix);
}

// The path a file ends up at in the mod, before version renaming.
static void destOf(const ConvFile *f, char *out, size_t size)
{
    switch (f->kind) {
    case K_ROMFS: snprintf(out, size, "romfs/%s", f->inner); break;
    case K_EXEFS: snprintf(out, size, "exefs/%s", f->inner); break;
    case K_PCHTXT:
    case K_IPS: snprintf(out, size, "exefs_patches/%s", f->inner); break;
    case K_NRO: snprintf(out, size, "nro_patches/%s", f->inner); break;
    case K_ROMFS_BIN: snprintf(out, size, "romfs.bin"); break;
    default: snprintf(out, size, "exefs.nsp"); break;
    }
}

// Two files of the analyzed tree with the same bytes.
static bool sameBytes(const ConvPlan *plan, const ConvFile *a, const ConvFile *b)
{
    if (a->size != b->size || !plan->root[0])
        return false;
    char pa[KM_PATH_MAX], pb[KM_PATH_MAX];
    pathJoin(pa, sizeof(pa), plan->root, a->rel);
    pathJoin(pb, sizeof(pb), plan->root, b->rel);
    return filesEqual(pa, pb);
}

bool convOptionsOverlap(const ConvPlan *plan, int a, int b)
{
    if (a == b)
        return false;
    for (int i = 0; i < plan->file_count; i++) {
        if (plan->files[i].option != a)
            continue;
        char da[KM_PATH_MAX];
        destOf(&plan->files[i], da, sizeof(da));
        for (int k = 0; k < plan->file_count; k++) {
            if (plan->files[k].option != b)
                continue;
            char db[KM_PATH_MAX];
            destOf(&plan->files[k], db, sizeof(db));
            if (!strcasecmp(da, db) && !sameBytes(plan, &plan->files[i], &plan->files[k]))
                return true;
        }
    }
    return false;
}

void convPickParts(ConvPlan *plan, const char *parts)
{
    if (!parts)
        return;
    bool any = false;
    for (int i = 0; i < plan->option_count; i++)
        any |= strFindCase(parts, plan->options[i].name) != NULL;
    if (!any)
        return;
    for (int i = 0; i < plan->option_count; i++)
        plan->options[i].selected = false;
    const char *p = parts;
    while (*p) {
        const char *end = strchr(p, ';');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        for (int i = 0; i < plan->option_count; i++) {
            if (strlen(plan->options[i].name) != n || strncasecmp(plan->options[i].name, p, n) != 0)
                continue;
            bool clash = false;
            for (int k = 0; k < plan->option_count; k++)
                clash |= plan->options[k].selected && convOptionsOverlap(plan, i, k);
            plan->options[i].selected = !clash;
        }
        if (!end)
            break;
        p = end + 1;
    }
}

static void preselect(ConvPlan *plan, const ConvGame *game)
{
    int game_v = convVersionNumber(game->version);
    bool any_hint = false, any_match = false;
    for (int i = 0; i < plan->option_count; i++) {
        ConvOption *o = &plan->options[i];
        if (!o->version_hint[0])
            continue;
        any_hint = true;
        o->matches_version = game_v >= 0 && convVersionNumber(o->version_hint) == game_v;
        any_match |= o->matches_version;
    }
    int best = -1, best_distance = 1 << 30;
    if (any_hint && !any_match) {
        // None for this version: the nearest one (the oldest when all are newer).
        for (int i = 0; i < plan->option_count; i++) {
            const ConvOption *o = &plan->options[i];
            int v = convVersionNumber(o->version_hint);
            if (v < 0)
                continue;
            int distance = game_v >= 0 ? abs(v - game_v) * 2 + (v > game_v) : v;
            if (distance < best_distance) {
                best_distance = distance;
                best = i;
            }
        }
    }
    // The biggest first, so a main mod wins over a small variant of it.
    int order[CONV_OPTIONS_MAX];
    for (int i = 0; i < plan->option_count; i++)
        order[i] = i;
    for (int i = 1; i < plan->option_count; i++) {
        int k = i, v = order[i];
        while (k > 0 && plan->options[order[k - 1]].files < plan->options[v].files) {
            order[k] = order[k - 1];
            k--;
        }
        order[k] = v;
    }
    for (int n = 0; n < plan->option_count; n++) {
        int i = order[n];
        ConvOption *o = &plan->options[i];
        bool fits = !o->version_hint[0] || o->matches_version || i == best;
        if (!fits)
            continue;
        bool clash = false;
        for (int k = 0; k < plan->option_count && !clash; k++)
            if (plan->options[k].selected && convOptionsOverlap(plan, i, k))
                clash = true;
        o->selected = !clash;
    }
}

static bool analyzeFinish(ConvPlan *plan, const ConvGame *game);

bool convAnalyze(const char *root, const ConvGame *game, ConvPlan *plan)
{
    memset(plan, 0, sizeof(*plan));
    strCopy(plan->root, sizeof(plan->root), root);
    AnalyzeCtx c = {plan, game, true};
    walkFiles(root, analyzeOne, &c);
    if (!c.ok) {
        convPlanFree(plan);
        return false;
    }
    return analyzeFinish(plan, game);
}

bool convAnalyzePaths(char *const *paths, int count, const ConvGame *game, ConvPlan *plan)
{
    memset(plan, 0, sizeof(*plan));
    AnalyzeCtx c = {plan, game, true};
    for (int i = 0; i < count && c.ok; i++) {
        size_t n = strlen(paths[i]);
        if (n && paths[i][n - 1] != '/' && pathIsSafeRelative(paths[i]))
            analyzeOne(paths[i], paths[i], 0, &c);
    }
    if (!c.ok) {
        convPlanFree(plan);
        return false;
    }
    return analyzeFinish(plan, game);
}

static bool analyzeFinish(ConvPlan *plan, const ConvGame *game)
{
    if (convIsEldenRing(game->folder)) {
        for (int i = 0; i < plan->file_count; i++)
            if (plan->files[i].kind == K_ROMFS && !strcasecmp(plan->files[i].inner, "regulation.bin"))
                plan->pc_regulation = true;
    }
    // Sorted by name; files keep pointing at the right option.
    int map[CONV_OPTIONS_MAX];
    ConvOption sorted[CONV_OPTIONS_MAX];
    memcpy(sorted, plan->options, sizeof(ConvOption) * (size_t)plan->option_count);
    qsort(sorted, (size_t)plan->option_count, sizeof(ConvOption), compareOptions);
    for (int i = 0; i < plan->option_count; i++)
        for (int k = 0; k < plan->option_count; k++)
            if (!strcmp(plan->options[i].prefix, sorted[k].prefix))
                map[i] = k;
    for (int i = 0; i < plan->file_count; i++)
        plan->files[i].option = map[plan->files[i].option];
    memcpy(plan->options, sorted, sizeof(ConvOption) * (size_t)plan->option_count);
    preselect(plan, game);
    return true;
}

bool convUsable(const ConvPlan *plan, char *why, size_t why_size)
{
    why[0] = '\0';
    if (!plan->option_count) {
        snprintf(why, why_size, "%s",
                 plan->skipped_wiiu ? "made for Wii U (Cemu), not Switch"
                 : plan->skipped_tkcl ? "needs a PC tool (TotK Mod Manager)"
                 : plan->skipped_pc ? "a PC mod"
                                    : "nothing the Switch can load");
        return false;
    }
    // Replacement code (exefs) is allowed: kaiHEN 20261128.1 and later can
    // replace a game's code files, and the player decides.
    bool any = false;
    for (int i = 0; i < plan->option_count; i++)
        any |= plan->options[i].selected;
    if (!any) {
        snprintf(why, why_size, "for another version");
        return false;
    }
    return true;
}

void convPlanFree(ConvPlan *plan)
{
    for (int i = 0; i < plan->file_count; i++) {
        free(plan->files[i].rel);
        free(plan->files[i].inner);
    }
    free(plan->files);
    plan->files = NULL;
    plan->file_count = plan->file_cap = 0;
}

static void skippedText(const ConvPlan *plan, bool regulation, char *out, size_t size)
{
    out[0] = '\0';
    size_t at = 0;
#define ADD(...)                                                                                                    \
    do {                                                                                                            \
        int n_ = snprintf(out + at, size - at, __VA_ARGS__);                                                        \
        if (n_ > 0 && (size_t)n_ < size - at)                                                                       \
            at += (size_t)n_;                                                                                       \
    } while (0)
    if (plan->skipped_pc)
        ADD("%sLeft out %d PC file%s.", at ? " " : "", plan->skipped_pc, plan->skipped_pc == 1 ? "" : "s");
    if (plan->skipped_wiiu)
        ADD("%sLeft out %d Wii U (Cemu) file%s: the Switch game can't read them.", at ? " " : "", plan->skipped_wiiu,
            plan->skipped_wiiu == 1 ? "" : "s");
    if (plan->skipped_tkcl)
        ADD("%sLeft out a TotK Mod Manager file (it needs a PC). Pick the manual-install file instead.",
            at ? " " : "");
    if (plan->skipped_cheats)
        ADD("%sLeft out cheats (not supported).", at ? " " : "");
    if (plan->pc_regulation && regulation)
        ADD("%sLeaves out regulation.bin (the game keeps a copy in the save: it needs a ready mod folder with an "
            "undo copy).", at ? " " : "");
#undef ADD
}

void convSkippedText(const ConvPlan *plan, char *out, size_t size)
{
    skippedText(plan, true, out, size);
}

// ---------------------------------------------------------------- pchtxt

typedef struct {
    char id[65];
    uint8_t *data;
    size_t size, cap;
} IpsOut;

static bool ipsAppend(IpsOut *o, const void *bytes, size_t n)
{
    if (o->size + n + 4 > IPS_MAX)
        return false;
    if (o->size + n > o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 4096;
        while (cap < o->size + n)
            cap *= 2;
        uint8_t *grown = realloc(o->data, cap);
        if (!grown)
            return false;
        o->data = grown;
        o->cap = cap;
    }
    memcpy(o->data + o->size, bytes, n);
    o->size += n;
    return true;
}

static bool ipsRecord(IpsOut *o, uint32_t offset, const uint8_t *data, size_t n)
{
    while (n) {
        size_t part = n > 0xFFFF ? 0xFFFF : n;
        uint8_t head[6] = {(uint8_t)(offset >> 24), (uint8_t)(offset >> 16), (uint8_t)(offset >> 8), (uint8_t)offset,
                           (uint8_t)(part >> 8), (uint8_t)part};
        // "EEOF" as an offset would read as the end.
        if (!memcmp(head, "EEOF", 4))
            return false;
        if (!ipsAppend(o, head, 6) || !ipsAppend(o, data, part))
            return false;
        offset += (uint32_t)part;
        data += part;
        n -= part;
    }
    return true;
}

static int hexValue(int c)
{
    c = tolower(c);
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

bool convPchtxtToIps(const char *text, ConvIpsOut out, void *user, char *error, size_t error_size)
{
    IpsOut outs[8];
    int out_count = 0, current = -1;
    long long shift = 0;
    bool enabled = true, ok = true;
    int line_no = 0;
    uint8_t *value = malloc(65536);
    if (!value) {
        snprintf(error, error_size, "out of memory");
        return false;
    }
    error[0] = '\0';
    const char *p = text;
    while (ok && *p) {
        const char *end = strchr(p, '\n');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        line_no++;
        char line[2048];
        if (len >= sizeof(line))
            len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        p = end ? end + 1 : p + len;
        // Comments: "//" outside a string, and lines starting with '#'.
        bool in_string = false;
        for (char *c = line; *c; c++) {
            if (*c == '"' && (c == line || c[-1] != '\\'))
                in_string = !in_string;
            if (!in_string && c[0] == '/' && c[1] == '/') {
                *c = '\0';
                break;
            }
        }
        strTrim(line);
        if (!line[0] || line[0] == '#')
            continue;
        if (line[0] == '@') {
            if (!strncasecmp(line, "@nsobid-", 8)) {
                char id[65] = "";
                size_t n = 0;
                for (const char *c = line + 8; isxdigit((unsigned char)*c) && n < 64; c++)
                    id[n++] = (char)toupper((unsigned char)*c);
                id[n] = '\0';
                if (n < 16) {
                    snprintf(error, error_size, "line %d: the build ID is too short", line_no);
                    ok = false;
                    break;
                }
                current = -1;
                for (int i = 0; i < out_count; i++)
                    if (!strcmp(outs[i].id, id))
                        current = i;
                if (current < 0) {
                    if (out_count == 8) {
                        snprintf(error, error_size, "more than 8 build IDs in one file");
                        ok = false;
                        break;
                    }
                    current = out_count++;
                    memset(&outs[current], 0, sizeof(IpsOut));
                    strCopy(outs[current].id, sizeof(outs[current].id), id);
                    ok = ipsAppend(&outs[current], "IPS32", 5);
                }
                shift = 0;
                enabled = true;
            } else if (!strncasecmp(line, "@flag", 5)) {
                const char *flag = line + 5;
                while (*flag == ' ' || *flag == '\t')
                    flag++;
                if (!strncasecmp(flag, "offset_shift", 12))
                    shift = strtoll(flag + 12, NULL, 0);
            } else if (!strcasecmp(line, "@enabled")) {
                enabled = true;
            } else if (!strcasecmp(line, "@disabled")) {
                enabled = false;
            } else if (!strcasecmp(line, "@stop")) {
                break;
            }
            continue;  // @little-endian, @big-endian and others change nothing in byte order.
        }
        // "<offset> <hex bytes>" or "<offset> \"text\""
        char *space = line;
        while (*space && !isspace((unsigned char)*space))
            space++;
        if (!*space) {
            snprintf(error, error_size, "line %d: no value", line_no);
            ok = false;
            break;
        }
        *space++ = '\0';
        while (isspace((unsigned char)*space))
            space++;
        char *end_offset = NULL;
        unsigned long long offset = strtoull(line, &end_offset, 16);
        if (!end_offset || *end_offset) {
            snprintf(error, error_size, "line %d: \"%s\" isn't an offset", line_no, line);
            ok = false;
            break;
        }
        size_t n = 0;
        if (*space == '"') {
            for (const char *c = space + 1; *c && *c != '"' && n < 65536; c++) {
                if (*c == '\\' && c[1]) {
                    c++;
                    value[n++] = *c == 'n' ? '\n' : *c == '0' ? '\0' : *c == 't' ? '\t' : (uint8_t)*c;
                } else {
                    value[n++] = (uint8_t)*c;
                }
            }
        } else {
            for (const char *c = space; *c && !isspace((unsigned char)*c); c += 2) {
                int hi = hexValue(c[0]), lo = c[1] ? hexValue(c[1]) : -1;
                if (hi < 0 || lo < 0 || n == 65536) {
                    snprintf(error, error_size, "line %d: \"%s\" isn't hex bytes", line_no, space);
                    ok = false;
                    break;
                }
                value[n++] = (uint8_t)(hi << 4 | lo);
            }
        }
        if (!ok)
            break;
        if (current < 0) {
            snprintf(error, error_size, "line %d: a patch before any @nsobid line", line_no);
            ok = false;
            break;
        }
        if (!enabled || !n)
            continue;
        long long at = (long long)offset + shift;
        if (at < 0 || at > 0xFFFFFFFFLL) {
            snprintf(error, error_size, "line %d: offset out of range", line_no);
            ok = false;
            break;
        }
        ok = ipsRecord(&outs[current], (uint32_t)at, value, n);
        if (!ok)
            snprintf(error, error_size, "line %d: the patch can't be written as IPS32", line_no);
    }
    free(value);
    if (ok && !out_count) {
        snprintf(error, error_size, "no @nsobid line: it doesn't say which game version it's for");
        ok = false;
    }
    for (int i = 0; i < out_count; i++) {
        if (ok)
            ok = ipsAppend(&outs[i], "EEOF", 4);
        // A build ID without one enabled patch writes nothing.
        if (ok && outs[i].size > 9)
            ok = out(outs[i].id, outs[i].data, outs[i].size, user);
        free(outs[i].data);
    }
    return ok;
}

// ---------------------------------------------------------------- build

// The build ID with its trailing zero bytes left out, uppercase.
static void trimBuildId(const char *in, char *out, size_t size)
{
    size_t n = 0;
    for (; in[n] && n + 1 < size && isxdigit((unsigned char)in[n]); n++)
        out[n] = (char)toupper((unsigned char)in[n]);
    while (n >= 2 && out[n - 1] == '0' && out[n - 2] == '0')
        n -= 2;
    out[n] = '\0';
}

// 1 if a patch's build ID is the game's (it may be a shorter prefix), 0 if it
// isn't, -1 if the game's isn't known.
static int buildIdMatches(const char *patch_id, const ConvGame *game)
{
    if (!game->build_id[0])
        return -1;
    char a[65], b[65];
    trimBuildId(patch_id, a, sizeof(a));
    trimBuildId(game->build_id, b, sizeof(b));
    size_t la = strlen(a), lb = strlen(b);
    size_t common = la < lb ? la : lb;
    return common >= 16 && !strncmp(a, b, common) ? 1 : 0;
}

typedef struct {
    const ConvGame *game;
    const char *dir;       // The mod's exefs_patches folder.
    int written, skipped_version;
    char skipped_id[65];
    bool failed;
} PatchCtx;

static bool writePatch(const char *build_id, const uint8_t *ips, size_t size, void *user)
{
    PatchCtx *c = user;
    int match = buildIdMatches(build_id, c->game);
    if (match == 0) {
        c->skipped_version++;
        strCopy(c->skipped_id, sizeof(c->skipped_id), build_id);
        return true;
    }
    char name[80], path[KM_PATH_MAX], trimmed[65];
    // Named by the game's full build ID when known: kaiHEN matches the whole ID.
    trimBuildId(match == 1 ? c->game->build_id : build_id, trimmed, sizeof(trimmed));
    snprintf(name, sizeof(name), "%s.ips32", trimmed);
    pathJoin(path, sizeof(path), c->dir, name);
    // Two patch files for one build ID: the second's records go after the first's.
    size_t old_size = 0;
    char *old = fileRead(path, IPS_MAX, &old_size);
    bool ok;
    if (old && old_size >= 9 && !memcmp(old, "IPS32", 5)) {
        size_t total = old_size - 4 + size - 5;
        uint8_t *merged = malloc(total);
        ok = merged != NULL;
        if (ok) {
            memcpy(merged, old, old_size - 4);
            memcpy(merged + old_size - 4, ips + 5, size - 5);
            ok = fileWrite(path, merged, total);
        }
        free(merged);
    } else {
        ok = fileWrite(path, ips, size);
    }
    free(old);
    if (ok)
        c->written++;
    else
        c->failed = true;
    return ok;
}

// The version a versioned TotK file name says, or -1.
static int productOf(const char *inner)
{
    char tmp[KM_PATH_MAX];
    int from = -1;
    return convRetargetProduct(inner, 0, tmp, sizeof(tmp), &from) ? from : -1;
}

// True if path starts with one of the ';'-separated prefixes in list.
static bool skipped(const char *list, const char *path)
{
    if (!list)
        return false;
    for (const char *p = list; *p;) {
        const char *end = strchr(p, ';');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        if (n && !strncasecmp(path, p, n))
            return true;
        if (!end)
            break;
        p = end + 1;
    }
    return false;
}

__attribute__((format(printf, 3, 4))) static void noteAdd(char *notes, size_t size, const char *format, ...)
{
    size_t at = strlen(notes);
    if (at && at + 1 < size) {
        notes[at++] = ' ';
        notes[at] = 0;
    }
    if (at + 1 >= size)
        return;
    va_list args;
    va_start(args, format);
    vsnprintf(notes + at, size - at, format, args);
    va_end(args);
}

#define NOTE(...) noteAdd(notes, notes_size, __VA_ARGS__)

bool convBuild(const char *root, const ConvPlan *plan, const ConvGame *game, const ConvInfo *info,
               char *out_slug, size_t slug_size, char *notes, size_t notes_size, char *msg, size_t msg_size)
{
    notes[0] = msg[0] = '\0';
    char lib[KM_PATH_MAX], base[KM_PATH_MAX];
    modsUniqueSlug(game->folder, info->name, out_slug, slug_size);
    modsLibraryDir(game->folder, lib, sizeof(lib));
    pathJoin(base, sizeof(base), lib, out_slug);
    if (dirExists(base))
        removeTree(base);
    int game_v = convVersionNumber(game->version);
    bool totk = convIsTotk(game->folder), er = convIsEldenRing(game->folder);
    int renamed = 0, renamed_from = -1, replaced = 0, copied = 0, left_out_reg = 0, left_out_skip = 0;
    bool ok = true;
    char patches_dir[KM_PATH_MAX];
    pathJoin(patches_dir, sizeof(patches_dir), base, "exefs_patches");
    PatchCtx patch = {game, patches_dir, 0, 0, "", false};
    int ips_files = 0;

    for (int i = 0; i < plan->file_count && ok; i++) {
        const ConvFile *f = &plan->files[i];
        if (!plan->options[f->option].selected)
            continue;
        char src[KM_PATH_MAX], dest_rel[KM_PATH_MAX], dest[KM_PATH_MAX];
        pathJoin(src, sizeof(src), root, f->rel);
        destOf(f, dest_rel, sizeof(dest_rel));
        if (skipped(info->skip, dest_rel)) {
            left_out_skip++;
            continue;
        }
        if (f->kind == K_PCHTXT) {
            char *text = fileRead(src, PCHTXT_MAX, NULL);
            char error[200];
            if (!text || !convPchtxtToIps(text, writePatch, &patch, error, sizeof(error))) {
                NOTE("%s was left out (%s).", f->inner, text ? error : "unreadable");
            }
            free(text);
            ok = !patch.failed;
            if (!ok)
                snprintf(msg, msg_size, "Writing a patch to the SD card failed");
            continue;
        }
        if (f->kind == K_NRO) {  // Kept as it is: its build ID is the NRO's, not the game's code's.
            size_t size = 0;
            char *data = fileRead(src, IPS_MAX, &size);
            bool valid = data && ((size >= 8 && !memcmp(data, "PATCH", 5)) || (size >= 9 && !memcmp(data, "IPS32", 5)));
            free(data);
            if (!valid) {
                NOTE("%s isn't an IPS patch and was left out.", f->inner);
                continue;
            }
        } else if (f->kind == K_IPS) {
            char id[80];
            strCopy(id, sizeof(id), f->inner);
            char *dot = strchr(id, '.');
            if (dot)
                *dot = '\0';
            if (buildIdMatches(id, game) == 0) {
                patch.skipped_version++;
                strCopy(patch.skipped_id, sizeof(patch.skipped_id), id);
                continue;
            }
            size_t size = 0;
            char *data = fileRead(src, IPS_MAX, &size);
            bool valid = data && ((size >= 8 && !memcmp(data, "PATCH", 5)) || (size >= 9 && !memcmp(data, "IPS32", 5)));
            free(data);
            if (!valid) {
                NOTE("%s isn't an IPS patch and was left out.", f->inner);
                continue;
            }
            char name[96], trimmed[65];
            trimBuildId(buildIdMatches(id, game) == 1 ? game->build_id : id, trimmed, sizeof(trimmed));
            snprintf(name, sizeof(name), "%s%s", trimmed, strEndsWithCase(f->inner, ".ips32") ? ".ips32" : ".ips");
            snprintf(dest_rel, sizeof(dest_rel), "exefs_patches/%s", name);
            ips_files++;
        } else if (f->kind == K_ROMFS) {
            if (er && !strcasecmp(f->inner, "regulation.bin")) {
                left_out_reg++;
                continue;
            }
            char inner[KM_PATH_MAX];
            strCopy(inner, sizeof(inner), f->inner);
            int from = -1;
            if (totk && game_v >= 0 && productOf(f->inner) >= 0 && productOf(f->inner) != game_v) {
                // Another version's copy of a versioned file. If the mod also has
                // one closer to the game's version, that one is used instead.
                int mine = productOf(f->inner);
                bool better = false;
                for (int k = 0; k < plan->file_count && !better; k++) {
                    const ConvFile *g = &plan->files[k];
                    if (k == i || g->kind != K_ROMFS || !plan->options[g->option].selected)
                        continue;
                    int theirs = productOf(g->inner);
                    char a[KM_PATH_MAX], b[KM_PATH_MAX];
                    if (theirs < 0 || !convRetargetProduct(g->inner, game_v, a, sizeof(a), NULL) ||
                        !convRetargetProduct(f->inner, game_v, b, sizeof(b), NULL) || strcmp(a, b))
                        continue;
                    int dt = abs(theirs - game_v), dm = abs(mine - game_v);
                    better = dt < dm || (dt == dm && theirs < mine) || (dt == dm && theirs == mine && k < i);
                }
                if (better)
                    continue;
                convRetargetProduct(f->inner, game_v, inner, sizeof(inner), &from);
                renamed++;
                renamed_from = from;
            }
            if (!pathIsSafeRelative(inner)) {
                NOTE("%s has an unsafe name and was left out.", f->rel);
                continue;
            }
            snprintf(dest_rel, sizeof(dest_rel), "romfs/%s", inner);
        } else {
            destOf(f, dest_rel, sizeof(dest_rel));
        }
        pathJoin(dest, sizeof(dest), base, dest_rel);
        if (fileExists(dest)) {
            if (filesEqual(src, dest))
                continue;  // Another chosen part brought the same file.
            replaced++;
        }
        char error[200];
        if (!fileCopyChecked(src, dest, NULL, NULL, error, sizeof(error))) {
            snprintf(msg, msg_size, "Copying failed: %s", error);
            ok = false;
        }
        copied++;
    }
    if (ok && !copied && !patch.written) {
        snprintf(msg, msg_size, patch.skipped_version ? "Its code patches are for another version of the game "
                                                        "(build %.16s...): none fits yours"
                                                      : "Nothing in it can be installed",
                 patch.skipped_id);
        ok = false;
    }
    if (!ok) {
        removeTree(base);
        return false;
    }
    // What was adapted, for the mod's page.
    int made_for = convVersionNumber(info->made_for);
    if (renamed)
        NOTE("Adapted to your game version %s: %d versioned data file%s renamed from %d.%d.%d.", game->version,
             renamed, renamed == 1 ? "" : "s", renamed_from / 100, renamed_from / 10 % 10, renamed_from % 10);
    if (made_for >= 0 && game_v >= 0 && made_for != game_v && (copied - ips_files) > 0 && !renamed)
        NOTE("Made for %s, you have %s: data mods usually work across versions, but test it.", info->made_for,
             game->version);
    if (patch.skipped_version)
        NOTE("%d code patch%s for other game versions left out.", patch.skipped_version,
             patch.skipped_version == 1 ? "" : "es");
    if (patch.written && !game->build_id[0])
        NOTE("Code patches are named by their build ID: kaiHEN applies only the one that matches your game.");
    if (er && (patch.written || ips_files))
        NOTE("Note: Elden Ring's code is stored compressed (ZBIC), which kaiHEN can't patch.");
    if (left_out_skip)
        NOTE("%d file%s left out: %s", left_out_skip, left_out_skip == 1 ? "" : "s",
             info->skip_why && info->skip_why[0] ? info->skip_why : "they don't fit your game version.");
    if (left_out_reg)
        NOTE("regulation.bin was left out. A PC one breaks the Switch game, and the game keeps a copy of any "
             "one in your save, so a mod installed this way couldn't be taken out again. One made from your own "
             "game's file goes in a ready mod folder with an undo copy (docs/MAKING_MODS_WITH_AI.md, route B).");
    if (replaced)
        NOTE("%d file%s appeared in more than one chosen part: the later one was used.", replaced,
             replaced == 1 ? "" : "s");
    char skipped[600];
    skippedText(plan, false, skipped, sizeof(skipped));  // The regulation has its own note above.
    if (skipped[0])
        NOTE("%s", skipped);
    // Which parts were chosen, when there was a choice.
    char parts[600] = "";
    int chosen = 0;
    for (int i = 0; i < plan->option_count; i++) {
        if (!plan->options[i].selected)
            continue;
        size_t at = strlen(parts);
        snprintf(parts + at, sizeof(parts) - at, "%s%s", chosen ? ", " : "", plan->options[i].name);
        chosen++;
    }
    static Ini ini;
    memset(&ini, 0, sizeof(ini));
    iniSet(&ini, "name", info->name);
    if (info->author && info->author[0])
        iniSet(&ini, "author", info->author);
    if (info->version && info->version[0])
        iniSet(&ini, "version", info->version);
    iniSet(&ini, "game_version", info->made_for && info->made_for[0] ? info->made_for : game->version);
    if (info->summary && info->summary[0])
        iniSet(&ini, "summary", info->summary);
    if (info->source && info->source[0])
        iniSet(&ini, "source", info->source);
    if (plan->option_count > 1)
        iniSet(&ini, "parts", parts);
    if (notes[0])
        iniSet(&ini, "notes", notes);
    char path[KM_PATH_MAX];
    pathJoin(path, sizeof(path), base, "mod.ini");
    if (!iniSave(&ini, path)) {
        snprintf(msg, msg_size, "Couldn't write mod.ini on the SD card");
        removeTree(base);
        return false;
    }
    logLine("convert: %s -> %s/%s: %d files, %d patches. %s", info->name, game->folder, out_slug, copied,
            patch.written, notes);
    return true;
}

// ---------------------------------------------------------------- against the game's own files

void convCheckFiles(const ConvPlan *plan, const ConvGame *game, const GameFiles *files, ConvFit *out)
{
    memset(out, 0, sizeof(*out));
    int game_v = convVersionNumber(game->version);
    bool totk = convIsTotk(game->folder);
    for (int i = 0; i < plan->file_count; i++) {
        const ConvFile *f = &plan->files[i];
        if (f->kind != K_ROMFS || f->option < 0 || f->option >= plan->option_count ||
            !plan->options[f->option].selected)
            continue;
        char path[KM_PATH_MAX];
        strCopy(path, sizeof(path), f->inner);
        // TotK's versioned files are renamed for the game's version when installed (convBuild).
        if (totk && game_v >= 0 && productOf(f->inner) >= 0 && productOf(f->inner) != game_v)
            convRetargetProduct(f->inner, game_v, path, sizeof(path), NULL);
        out->files++;
        if (gameFilesHas(files, path)) {
            out->replaces++;
            continue;
        }
        char dir[KM_PATH_MAX];
        strCopy(dir, sizeof(dir), path);
        char *slash = strrchr(dir, '/');
        if (!slash || gameFilesHasDir(files, (*slash = '\0', dir))) {
            out->adds++;  // At the top, or in a folder the game has.
            continue;
        }
        if (!out->unknown)
            snprintf(out->example, sizeof(out->example), "romfs/%s", path);
        out->unknown++;
    }
}

bool convFitsGame(const ConvFit *fit, const char *version, char *why, size_t why_size)
{
    why[0] = '\0';
    if (!fit->files || fit->unknown * 2 <= fit->files)
        return true;
    (void)version;
    snprintf(why, why_size, "%d of %d files don't match your game", fit->unknown, fit->files);
    return false;
}
