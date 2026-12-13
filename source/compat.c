#include "compat.h"

#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "json.h"
#include "log.h"
#include "nexus.h"
#include "util.h"

CompatArea compatArea(Compat c)
{
    switch (c) {
    case COMPAT_WORKS:
    case COMPAT_LIKELY:
        return AREA_WORKS;
    case COMPAT_OTHER:
    case COMPAT_UNLIKELY:
    case COMPAT_NO:
        return AREA_NO;
    default:
        return AREA_CHECKING;
    }
}

const char *compatLabel(Compat c)
{
    switch (c) {
    case COMPAT_WORKS:
        return "Works";
    case COMPAT_LIKELY:
        return "Should work";
    case COMPAT_OTHER:
        return "Other version";
    case COMPAT_UNLIKELY:
        return "Probably not";
    case COMPAT_NO:
        return "Won't work";
    default:
        return "Not sure";
    }
}

// How much a verdict says that a mod works: the best of its files speaks for it.
static int rank(Compat c)
{
    static const int r[] = {[COMPAT_NO] = 0,    [COMPAT_UNLIKELY] = 1, [COMPAT_UNCHECKED] = 2,
                            [COMPAT_OTHER] = 3, [COMPAT_LIKELY] = 4,   [COMPAT_WORKS] = 5};
    return (unsigned)c < sizeof(r) / sizeof(r[0]) ? r[c] : 2;
}

void compatSentence(Compat c, const char *why, char *out, size_t size)
{
    if (why && why[0])
        snprintf(out, size, "%s: %s.", compatLabel(c), why);
    else
        snprintf(out, size, "%s.", compatLabel(c));
}

// What a mod that works leaves out, in a few words.
static void leftOut(const ConvPlan *plan, char *why, size_t why_size)
{
    if (plan->skipped_pc || plan->pc_regulation)
        snprintf(why, why_size, "PC files left out");
    else if (plan->skipped_tkcl)
        snprintf(why, why_size, "PC tool parts left out");
    else if (plan->skipped_cheats)
        snprintf(why, why_size, "cheats left out");
    else
        snprintf(why, why_size, "files checked");
}

Compat compatBetter(Compat a, Compat b)
{
    return rank(b) > rank(a) ? b : a;
}

Compat compatOfPaths(char *const *paths, int count, const ConvGame *game, char *why, size_t why_size)
{
    why[0] = '\0';
    if (count <= 0) {
        snprintf(why, why_size, "empty download");
        return COMPAT_NO;
    }
    ConvPlan *plan = calloc(1, sizeof(ConvPlan));
    if (!plan) {
        snprintf(why, why_size, "out of memory");
        return COMPAT_UNCHECKED;
    }
    Compat c = COMPAT_NO;
    if (!convAnalyzePaths(paths, count, game, plan)) {
        snprintf(why, why_size, "couldn't look inside");
        c = COMPAT_UNCHECKED;
    } else if (convUsable(plan, why, why_size)) {
        c = COMPAT_WORKS;
        leftOut(plan, why, why_size);
        if (game->files) {
            // The game was dumped at this version: the mod's data files must be ones it has.
            ConvFit fit;
            char not_fit[160];
            convCheckFiles(plan, game, game->files, &fit);
            if (!convFitsGame(&fit, game->version, not_fit, sizeof(not_fit))) {
                c = COMPAT_OTHER;
                snprintf(why, why_size, "made for another version: %s", not_fit);
            } else if (fit.files && !strcmp(why, "files checked")) {
                snprintf(why, why_size, "fits your dumped game");
            }
        }
    } else if (plan->option_count) {
        // Usable parts, none of them for this version.
        c = COMPAT_OTHER;
    } else if (!plan->skipped_pc && !plan->skipped_tkcl && !plan->skipped_wiiu) {
        // Say what it is when that's clear.
        bool saves = false;
        for (int i = 0; i < count && !saves; i++)
            saves = strEndsWithCase(paths[i], ".sav") || strFindCase(paths[i], "/save") ||
                    strStartsWithCase(paths[i], "save");
        if (saves)
            snprintf(why, why_size, "a save file, not a mod");
        else if (plan->skipped_cheats)
            snprintf(why, why_size, "cheats (not supported)");
    }
    convPlanFree(plan);
    free(plan);
    return c;
}

Compat compatOfFit(Fit fit, const char *made_for, const char *version, char *why, size_t why_size)
{
    why[0] = '\0';
    if (fit == FIT_NEVER) {
        snprintf(why, why_size, "needs a PC tool (TotK Mod Manager)");
        return COMPAT_NO;
    }
    if (fit == FIT_OTHER) {
        if (made_for && made_for[0])
            snprintf(why, why_size, "for version %s (you have %s)", made_for,
                     version && version[0] ? version : "another");
        else
            snprintf(why, why_size, "for another version");
        return COMPAT_OTHER;
    }
    return COMPAT_UNCHECKED;
}

// ---------------------------------------------------------------- words

static char *lowerCopy(const char *s)
{
    size_t n = strlen(s);
    char *out = malloc(n + 1);
    if (!out)
        return NULL;
    for (size_t i = 0; i <= n; i++)
        out[i] = (char)tolower((unsigned char)s[i]);
    return out;
}

// A word on its own (not inside another word: "save" but not "saved" or "unsaved").
static bool hasWord(const char *hay, const char *word)
{
    size_t n = strlen(word);
    for (const char *p = strstr(hay, word); p; p = strstr(p + 1, word)) {
        bool start = p == hay || !isalnum((unsigned char)p[-1]);
        bool end = !isalnum((unsigned char)p[n]) || (p[n] == 's' && !isalnum((unsigned char)p[n + 1]));
        if (start && end)
            return true;
    }
    return false;
}

// Said, and not as "not a ..." / "no ..." / "without ...": "Better Fog (Not a Reshade)".
static bool mentions(const char *hay, const char *sub)
{
    static const char *const negations[] = {"not a ", "not an ", "not ", "no ", "non-", "non ", "without ",
                                            "doesn't need ", "does not need ", "no need for "};
    for (const char *p = strstr(hay, sub); p; p = strstr(p + 1, sub)) {
        bool negated = false;
        for (size_t i = 0; i < sizeof(negations) / sizeof(negations[0]) && !negated; i++) {
            size_t n = strlen(negations[i]);
            negated = (size_t)(p - hay) >= n && !strncmp(p - n, negations[i], n);
        }
        if (!negated)
            return true;
    }
    return false;
}

static bool hasAny(const char *hay, const char *const *subs)
{
    for (; *subs; subs++)
        if (mentions(hay, *subs))
            return true;
    return false;
}

Compat compatOfText(const char *name, const char *text, char *why, size_t why_size)
{
    why[0] = '\0';
    char *n = lowerCopy(name ? name : "");
    char *t = lowerCopy(text ? text : "");
    if (!n || !t) {
        free(n);
        free(t);
        return COMPAT_UNCHECKED;
    }
    Compat c = COMPAT_UNCHECKED;
    // What its name says it is comes first: a tool or a save, whatever its
    // description says about the game's files.
    static const char *const pc_names[] = {".exe", ".dll", "reshade", "mod manager", "save editor", "merger",
                                           "repacker", "launcher", "script extender", "smapi", "bepinex",
                                           "melonloader", ".asi", NULL};
    static const char *const tkmm_names[] = {".tkcl", "tkmm only", "only tkmm", "for tkmm", "tkcl", NULL};
    static const char *const save_names[] = {"save", "savefile", "savedata", "savegame", NULL};
    static const char *const kaihen_words[] = {"romfs", "exefs", "pchtxt", "atmosphere", "layeredfs",
                                               "exefs_patches", "/contents/01", "\\contents\\01", NULL};
    static const char *const console_words[] = {"switch", "yuzu", "ryujinx", "suyu", "sudachi", "citron",
                                                "emulator", "cfw", NULL};
    static const char *const pc_words[] = {"smapi", "bepinex", "melonloader", "script extender", ".dll ",
                                           "reshade", NULL};
    // The Wii U game (BotW's first release), played on PC with Cemu: its files don't load on Switch.
    static const char *const wiiu_words[] = {"cemu", "wii u", "wiiu", "graphic pack", "graphicpack", NULL};
    bool save = false;
    for (int i = 0; save_names[i]; i++)
        save |= hasWord(n, save_names[i]);
    if (hasAny(n, pc_names)) {
        snprintf(why, why_size, "a PC program");
        c = COMPAT_UNLIKELY;
    } else if (hasAny(n, tkmm_names)) {
        snprintf(why, why_size, "needs a PC tool (TotK Mod Manager)");
        c = COMPAT_UNLIKELY;
    } else if (save) {
        snprintf(why, why_size, "a save file, not a mod");
        c = COMPAT_UNLIKELY;
    } else if (hasAny(n, kaihen_words) || hasAny(t, kaihen_words)) {
        snprintf(why, why_size, "made for Switch");
        c = COMPAT_LIKELY;
    } else if (mentions(t, "tkmm") || mentions(t, "tkcl")) {
        snprintf(why, why_size, "needs a PC tool (TotK Mod Manager)");
        c = COMPAT_UNLIKELY;
    } else if (hasAny(t, pc_words)) {
        snprintf(why, why_size, "a PC mod");
        c = COMPAT_UNLIKELY;
    } else if ((hasAny(n, wiiu_words) || hasAny(t, wiiu_words)) && !mentions(n, "switch") && !mentions(t, "switch")) {
        // Wii U or Cemu, and no word of Switch.
        snprintf(why, why_size, "made for Wii U (Cemu), not Switch");
        c = COMPAT_UNLIKELY;
    } else if (hasAny(n, console_words) || hasAny(t, console_words)) {
        snprintf(why, why_size, "made for Switch");
        c = COMPAT_LIKELY;
    }
    free(n);
    free(t);
    return c;
}

// ---------------------------------------------------------------- GameBanana

void gbMultiFilesUrl(char *out, size_t size, const int *mod_ids, int count)
{
    int n = snprintf(out, size, GB_API "/Mod/Multi?_csvProperties=_idRow,_aFiles&_csvRowIds=");
    for (int i = 0; i < count && n > 0 && (size_t)n < size; i++)
        n += snprintf(out + n, size - (size_t)n, "%s%d", i ? "," : "", mod_ids[i]);
}

static int compareNewest(const void *a, const void *b)
{
    const CompatFile *x = a, *y = b;
    return x->date > y->date ? -1 : x->date < y->date ? 1 : 0;
}

int gbParseMultiFiles(const char *json, size_t size, CompatMod *out, int max)
{
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return 0;
    const JsonValue *root = jsonRoot(doc);
    int count = 0;
    for (const JsonValue *m = root && root->type == JSON_ARRAY ? root->child : NULL; m && count < max; m = m->next) {
        CompatMod *cm = &out[count];
        memset(cm, 0, sizeof(*cm));
        cm->mod_id = (int)jsonInt(m, "_idRow");
        if (cm->mod_id <= 0)
            continue;
        const JsonValue *files = jsonGet(m, "_aFiles");
        CompatFile all[32];
        int n = 0;
        for (const JsonValue *f = files && files->type == JSON_ARRAY ? files->child : NULL; f && n < 32; f = f->next) {
            const JsonValue *archived = jsonGet(f, "_bIsArchived");
            if (archived && archived->type == JSON_TRUE)
                continue;
            CompatFile *x = &all[n];
            memset(x, 0, sizeof(*x));
            x->id = (int)jsonInt(f, "_idRow");
            strCopy(x->name, sizeof(x->name), jsonText(f, "_sFile"));
            strCopy(x->description, sizeof(x->description), jsonText(f, "_sDescription"));
            x->size = jsonInt(f, "_nFilesize");
            x->date = jsonInt(f, "_tsDateAdded");
            if (x->id > 0)
                n++;
        }
        qsort(all, (size_t)n, sizeof(CompatFile), compareNewest);
        cm->file_count = n < COMPAT_FILES_MAX ? n : COMPAT_FILES_MAX;
        memcpy(cm->files, all, sizeof(CompatFile) * (size_t)cm->file_count);
        count++;
    }
    jsonFree(doc);
    return count;
}

void compatModsFree(CompatMod *mods, int count)
{
    for (int i = 0; mods && i < count; i++) {
        free(mods[i].text);
        mods[i].text = NULL;
    }
}

// ---------------------------------------------------------------- Nexus

bool nxFilesBody(char *out, size_t size, int game_id, const int *mod_ids, int count)
{
    int n = snprintf(out, size, "{\"query\":\"query {");
    for (int i = 0; i < count && n > 0 && (size_t)n < size; i++)
        n += snprintf(out + n, size - (size_t)n,
                      " m%d: modFiles(modId: \\\"%d\\\", gameId: \\\"%d\\\") { fileId name version category "
                      "sizeInBytes date description uri } d%d: mod(modId: \\\"%d\\\", gameId: \\\"%d\\\") "
                      "{ name summary description }",
                      mod_ids[i], mod_ids[i], game_id, mod_ids[i], mod_ids[i], game_id);
    if (n > 0 && (size_t)n < size)
        n += snprintf(out + n, size - (size_t)n, " }\"}");
    return n > 0 && (size_t)n < size;
}

static int nxCategoryRank(const char *category)
{
    static const char *const order[] = {"MAIN", "UPDATE", "OPTIONAL", "MISCELLANEOUS", "OLD_VERSION"};
    for (int i = 0; i < (int)(sizeof(order) / sizeof(order[0])); i++)
        if (!strcasecmp(category, order[i]))
            return i;
    return 3;
}

typedef struct {
    CompatFile file;
    int rank;
} RankedFile;

static int compareRanked(const void *a, const void *b)
{
    const RankedFile *x = a, *y = b;
    if (x->rank != y->rank)
        return x->rank - y->rank;
    return compareNewest(&x->file, &y->file);
}

int nxParseFiles(const char *json, size_t size, CompatMod *out, int max)
{
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return 0;
    const JsonValue *data = jsonGet(jsonRoot(doc), "data");
    int count = 0;
    for (const JsonValue *v = data && data->type == JSON_OBJECT ? data->child : NULL; v && count < max; v = v->next) {
        if (v->key[0] != 'm' || v->type != JSON_ARRAY)
            continue;
        int id = atoi(v->key + 1);
        if (id <= 0)
            continue;
        CompatMod *cm = &out[count];
        memset(cm, 0, sizeof(*cm));
        cm->mod_id = id;
        RankedFile all[48];
        int n = 0;
        for (const JsonValue *f = v->child; f && n < 48; f = f->next) {
            const char *category = jsonText(f, "category");
            if (!strcasecmp(category, "ARCHIVED"))
                continue;
            RankedFile *r = &all[n];
            memset(r, 0, sizeof(*r));
            r->rank = nxCategoryRank(category);
            r->file.id = (int)jsonInt(f, "fileId");
            const char *uri = jsonText(f, "uri");
            strCopy(r->file.name, sizeof(r->file.name), uri[0] ? uri : jsonText(f, "name"));
            char text[1200];
            snprintf(text, sizeof(text), "%s. %s", jsonText(f, "name"), jsonText(f, "description"));
            nxBbcodeToText(text, r->file.description, sizeof(r->file.description));
            r->file.size = jsonInt(f, "sizeInBytes");
            r->file.date = jsonInt(f, "date");
            if (r->file.id > 0)
                n++;
        }
        qsort(all, (size_t)n, sizeof(RankedFile), compareRanked);
        for (int i = 0; i < n && cm->file_count < COMPAT_FILES_MAX; i++)
            cm->files[cm->file_count++] = all[i].file;
        char key[24];
        snprintf(key, sizeof(key), "d%d", id);
        const JsonValue *about = jsonGet(data, key);
        strCopy(cm->name, sizeof(cm->name), jsonText(about, "name"));
        const char *summary = jsonText(about, "summary"), *description = jsonText(about, "description");
        size_t len = strlen(summary) + strlen(description) + 2;
        cm->text = malloc(len);
        if (cm->text)
            snprintf(cm->text, len, "%s\n%s", summary, description);
        count++;
    }
    jsonFree(doc);
    return count;
}

void nxFileListUrl(char *out, size_t size, const char *domain, int mod_id)
{
    snprintf(out, size, NX_API "/games/%s/mods/%d/files.json", domain, mod_id);
}

int nxParseFileList(const char *json, size_t size, NxPreview *out, int max)
{
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return 0;
    const JsonValue *files = jsonGet(jsonRoot(doc), "files");
    int count = 0;
    for (const JsonValue *f = files && files->type == JSON_ARRAY ? files->child : NULL; f && count < max;
         f = f->next) {
        const char *link = jsonText(f, "content_preview_link");
        int id = (int)jsonInt(f, "file_id");
        if (id <= 0 || strncasecmp(link, "https://", 8))
            continue;
        out[count].file_id = id;
        strCopy(out[count].preview, sizeof(out[count].preview), link);
        count++;
    }
    jsonFree(doc);
    return count;
}

typedef struct {
    char **paths;
    int count, cap;
    bool ok;
} PathList;

static void addPath(PathList *l, const char *path)
{
    if (!path[0] || l->count >= DB_PATHS_MAX)
        return;
    if (l->count == l->cap) {
        int cap = l->cap ? l->cap * 2 : 64;
        char **grown = realloc(l->paths, sizeof(char *) * (size_t)cap);
        if (!grown) {
            l->ok = false;
            return;
        }
        l->paths = grown;
        l->cap = cap;
    }
    size_t n = strlen(path);
    char *copy = malloc(n + 1);
    if (!copy) {
        l->ok = false;
        return;
    }
    for (size_t i = 0; i <= n; i++)
        copy[i] = path[i] == '\\' ? '/' : path[i];
    l->paths[l->count++] = copy;
}

static void walkPreview(const JsonValue *node, PathList *l, int depth)
{
    if (!node || depth > 40 || !l->ok)
        return;
    const JsonValue *children = jsonGet(node, "children");
    const char *type = jsonText(node, "type");
    if (!strcmp(type, "file") || (!children && !type[0] && jsonText(node, "path")[0]))
        addPath(l, jsonText(node, "path"));
    for (const JsonValue *c = children && children->type == JSON_ARRAY ? children->child : NULL; c; c = c->next)
        walkPreview(c, l, depth + 1);
}

bool nxParsePreview(const char *json, size_t size, char ***paths, int *count)
{
    *paths = NULL;
    *count = 0;
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return false;
    const JsonValue *root = jsonRoot(doc);
    bool shaped = jsonGet(root, "children") != NULL;
    PathList l = {NULL, 0, 0, true};
    walkPreview(root, &l, 0);
    jsonFree(doc);
    if (!l.ok || !shaped) {
        dbPathsFree(l.paths, l.count);
        return false;
    }
    *paths = l.paths;
    *count = l.count;
    return true;
}

// ---------------------------------------------------------------- the SD card's verdicts

typedef struct {
    char site;
    int file_id;
    char version[24];
    Compat verdict;
    char why[200];
} CacheEntry;

struct CompatCache {
    char path[KM_PATH_MAX];
    CacheEntry *items;
    int count, cap;
};

static pthread_mutex_t g_cache_lock = PTHREAD_MUTEX_INITIALIZER;

static void cacheAdd(CompatCache *c, char site, int file_id, const char *version, Compat verdict, const char *why)
{
    for (int i = 0; i < c->count; i++) {
        CacheEntry *e = &c->items[i];
        if (e->site == site && e->file_id == file_id && !strcmp(e->version, version)) {
            e->verdict = verdict;
            strCopy(e->why, sizeof(e->why), why);
            return;
        }
    }
    if (c->count == c->cap) {
        int cap = c->cap ? c->cap * 2 : 128;
        CacheEntry *grown = realloc(c->items, sizeof(CacheEntry) * (size_t)cap);
        if (!grown)
            return;
        c->items = grown;
        c->cap = cap;
    }
    CacheEntry *e = &c->items[c->count++];
    e->site = site;
    e->file_id = file_id;
    strCopy(e->version, sizeof(e->version), version);
    e->verdict = verdict;
    strCopy(e->why, sizeof(e->why), why);
}

CompatCache *compatCacheOpen(const char *folder)
{
    CompatCache *c = calloc(1, sizeof(CompatCache));
    if (!c)
        return NULL;
    char rel[96];
    snprintf(rel, sizeof(rel), "kaihen/mods/.cache/compat3/%s.txt", folder);  // 3.0's wording.
    kmSdPath(c->path, sizeof(c->path), rel);
    pthread_mutex_lock(&g_cache_lock);
    size_t size = 0;
    char *text = fileRead(c->path, 4 << 20, &size);
    for (char *line = text, *next; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next)
            *next++ = '\0';
        // site \t file \t version \t verdict \t why
        char *f[5] = {line, NULL, NULL, NULL, NULL};
        for (int i = 1; i < 5 && f[i - 1]; i++) {
            char *tab = strchr(f[i - 1], '\t');
            if (tab) {
                *tab = '\0';
                f[i] = tab + 1;
            }
        }
        if (!f[4] || strlen(f[0]) != 1)
            continue;
        int verdict = atoi(f[3]);
        if (verdict >= COMPAT_WORKS && verdict <= COMPAT_NO)
            cacheAdd(c, f[0][0], atoi(f[1]), f[2], (Compat)verdict, f[4]);
    }
    free(text);
    pthread_mutex_unlock(&g_cache_lock);
    return c;
}

void compatCacheClose(CompatCache *c)
{
    if (!c)
        return;
    free(c->items);
    free(c);
}

bool compatCacheGet(CompatCache *c, char site, int file_id, const char *version, Compat *verdict, char *why,
                    size_t why_size)
{
    if (!c)
        return false;
    bool found = false;
    pthread_mutex_lock(&g_cache_lock);
    for (int i = 0; i < c->count && !found; i++) {
        const CacheEntry *e = &c->items[i];
        if (e->site == site && e->file_id == file_id && !strcmp(e->version, version)) {
            *verdict = e->verdict;
            strCopy(why, why_size, e->why);
            found = true;
        }
    }
    pthread_mutex_unlock(&g_cache_lock);
    return found;
}

void compatCachePut(CompatCache *c, char site, int file_id, const char *version, Compat verdict, const char *why)
{
    // Only what doesn't change: not "couldn't be checked".
    if (!c || verdict == COMPAT_UNCHECKED)
        return;
    char clean[200];
    strCopy(clean, sizeof(clean), why ? why : "");
    for (char *p = clean; *p; p++)
        if (*p == '\t' || *p == '\n' || *p == '\r')
            *p = ' ';
    char v[24];
    strCopy(v, sizeof(v), version);
    for (char *p = v; *p; p++)
        if (*p == '\t' || *p == '\n' || *p == '\r')
            *p = ' ';
    pthread_mutex_lock(&g_cache_lock);
    cacheAdd(c, site, file_id, v, verdict, clean);
    if (mkdirsFor(c->path)) {
        FILE *f = fopen(c->path, "a");
        if (f) {
            fprintf(f, "%c\t%d\t%s\t%d\t%s\n", site, file_id, v, (int)verdict, clean);
            fclose(f);
        }
    }
    pthread_mutex_unlock(&g_cache_lock);
}
