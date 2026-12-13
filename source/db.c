#include "db.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "convert.h"
#include "json.h"
#include "util.h"

// ---------------------------------------------------------------- catalog

// A JSON list of strings (a catalog's "versions", a file's "for") holds text.
static bool listHas(const JsonValue *list, const char *text)
{
    for (const JsonValue *v = list && list->type == JSON_ARRAY ? list->child : NULL; v; v = v->next)
        if (v->type == JSON_STRING && !strcmp(v->text, text))
            return true;
    return false;
}

static void catFile(const JsonValue *f, CatFile *out)
{
    memset(out, 0, sizeof(*out));
    out->id = (int)jsonInt(f, "id");
    strCopy(out->name, sizeof(out->name), jsonText(f, "name"));
    strCopy(out->label, sizeof(out->label), jsonText(f, "label"));
    out->size = jsonInt(f, "size");
    strCopy(out->parts, sizeof(out->parts), jsonText(f, "parts"));
    strCopy(out->skip, sizeof(out->skip), jsonText(f, "skip"));
    strCopy(out->skip_why, sizeof(out->skip_why), jsonText(f, "why"));
}

bool dbCatalogLoad(const char *dir, const char *folder, const char *game_version, Catalog *out)
{
    memset(out, 0, sizeof(*out));
    if (!game_version || !game_version[0])
        return false;
    char path[KM_PATH_MAX], name[40];
    snprintf(name, sizeof(name), "%s.json", folder);
    pathJoin(path, sizeof(path), dir, name);
    size_t size = 0;
    char *text = fileRead(path, 16 << 20, &size);
    if (!text)
        return false;
    JsonDoc *doc = jsonParse(text, size);
    free(text);
    if (!doc)
        return false;
    const JsonValue *root = jsonRoot(doc);
    const char *version = jsonText(root, "version");
    bool ok = !strcasecmp(jsonText(root, "folder"), folder) &&
              (!strcmp(version, game_version) || !strcmp(version, "*") || listHas(jsonGet(root, "versions"), game_version));
    const JsonValue *mods = jsonGet(root, "mods");
    ok = ok && mods && mods->type == JSON_ARRAY;
    int n = 0;
    for (const JsonValue *m = ok ? mods->child : NULL; m; m = m->next)
        n++;
    if (ok && n) {
        out->mods = calloc((size_t)n, sizeof(CatMod));
        ok = out->mods != NULL;
    }
    if (ok) {
        strCopy(out->folder, sizeof(out->folder), folder);
        strCopy(out->version, sizeof(out->version), game_version);
        strCopy(out->checked, sizeof(out->checked), jsonText(root, "checked"));
        strCopy(out->note, sizeof(out->note), jsonText(root, "note"));
        for (const JsonValue *m = mods->child; m; m = m->next) {
            CatMod *c = &out->mods[out->count];
            c->mod.id = (int)jsonInt(m, "id");
            strCopy(c->mod.name, sizeof(c->mod.name), jsonText(m, "name"));
            strCopy(c->mod.author, sizeof(c->mod.author), jsonText(m, "author"));
            strCopy(c->mod.category, sizeof(c->mod.category), jsonText(m, "category"));
            strCopy(c->mod.summary, sizeof(c->mod.summary), jsonText(m, "summary"));
            strCopy(c->mod.thumb_url, sizeof(c->mod.thumb_url), jsonText(m, "thumb"));
            strCopy(c->image, sizeof(c->image), jsonText(m, "image"));
            c->mod.likes = jsonInt(m, "likes");
            c->mod.downloads = jsonInt(m, "downloads");
            c->updated = jsonInt(m, "updated");
            const JsonValue *pick = jsonGet(m, "pick");
            c->pick = pick && pick->type == JSON_TRUE;
            const JsonValue *files = jsonGet(m, "files");
            for (const JsonValue *f = files && files->type == JSON_ARRAY ? files->child : NULL;
                 f && c->file_count < CAT_FILES_MAX; f = f->next) {
                // A file checked for some versions only: "for" lists them.
                const JsonValue *only = jsonGet(f, "for");
                if (only && !listHas(only, game_version))
                    continue;
                catFile(f, &c->files[c->file_count]);
                if (c->files[c->file_count].id > 0)
                    c->file_count++;
            }
            if (c->mod.id > 0 && c->mod.name[0] && c->file_count)
                out->count++;
        }
    }
    jsonFree(doc);
    if (!ok)
        dbCatalogFree(out);
    return ok;
}

void dbCatalogFree(Catalog *c)
{
    free(c->mods);
    memset(c, 0, sizeof(*c));
}

void dbCatalogFiles(const CatMod *m, const char *version, DbProfile *p)
{
    p->file_count = 0;
    for (int i = 0; i < m->file_count && p->file_count < DB_FILES_MAX; i++) {
        const CatFile *c = &m->files[i];
        DbFile *d = &p->files[p->file_count++];
        memset(d, 0, sizeof(*d));
        d->id = c->id;
        strCopy(d->name, sizeof(d->name), c->name);
        strCopy(d->description, sizeof(d->description), c->label);
        d->size = c->size;
        snprintf(d->url, sizeof(d->url), "https://gamebanana.com/dl/%d", c->id);
        strCopy(d->made_for, sizeof(d->made_for), version);
        d->fit = FIT_EXACT;
        d->usable = USE_OK;
        strCopy(d->parts, sizeof(d->parts), c->parts);
        strCopy(d->skip, sizeof(d->skip), c->skip);
        strCopy(d->skip_why, sizeof(d->skip_why), c->skip_why);
    }
}

int dbGameBananaId(const char *folder)
{
    if (convIsTotk(folder))
        return 7617;
    if (convIsEldenRing(folder))
        return 16364;
    if (!strcasecmp(folder, "01007ef00011e000"))  // Breath of the Wild
        return 5866;
    return 0;
}

// ---------------------------------------------------------------- text

static void appendChar(char *out, size_t size, size_t *at, char c)
{
    if (*at + 1 < size)
        out[(*at)++] = c;
}

static void appendUtf8(char *out, size_t size, size_t *at, unsigned cp)
{
    if (cp < 0x80) {
        appendChar(out, size, at, (char)cp);
    } else if (cp < 0x800) {
        if (*at + 2 >= size)
            return;
        out[(*at)++] = (char)(0xC0 | cp >> 6);
        out[(*at)++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        if (*at + 3 >= size)
            return;
        out[(*at)++] = (char)(0xE0 | cp >> 12);
        out[(*at)++] = (char)(0x80 | (cp >> 6 & 0x3F));
        out[(*at)++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x110000) {
        if (*at + 4 >= size)
            return;
        out[(*at)++] = (char)(0xF0 | cp >> 18);
        out[(*at)++] = (char)(0x80 | (cp >> 12 & 0x3F));
        out[(*at)++] = (char)(0x80 | (cp >> 6 & 0x3F));
        out[(*at)++] = (char)(0x80 | (cp & 0x3F));
    }
}

// A line break for <br>: two in a row make one empty line, never more.
static void newline(char *out, size_t size, size_t *at)
{
    while (*at && out[*at - 1] == ' ')
        (*at)--;
    if (*at >= 2 && out[*at - 1] == '\n' && out[*at - 2] == '\n')
        return;
    if (*at)
        appendChar(out, size, at, '\n');
}

// The end of a block (a paragraph, a list item): a new line, unless at one already.
static void blockEnd(char *out, size_t size, size_t *at)
{
    while (*at && out[*at - 1] == ' ')
        (*at)--;
    if (*at && out[*at - 1] != '\n')
        appendChar(out, size, at, '\n');
}

void dbHtmlToText(const char *html, char *out, size_t size)
{
    size_t at = 0;
    for (const char *p = html; *p && at + 1 < size;) {
        if (*p == '<') {
            const char *end = strchr(p, '>');
            if (!end)
                break;
            char tag[16] = "";
            size_t n = 0;
            for (const char *t = p + 1; t < end && n + 1 < sizeof(tag) && (isalnum((unsigned char)*t) || *t == '/');
                 t++)
                tag[n++] = (char)tolower((unsigned char)*t);
            tag[n] = '\0';
            if (!strcmp(tag, "br"))
                newline(out, size, &at);
            else if (!strcmp(tag, "/p") || !strcmp(tag, "/div") || !strcmp(tag, "/li") || !strcmp(tag, "/h1") ||
                     !strcmp(tag, "/h2") || !strcmp(tag, "/h3") || !strcmp(tag, "/ul") || !strcmp(tag, "/tr"))
                blockEnd(out, size, &at);
            else if (!strcmp(tag, "li")) {
                blockEnd(out, size, &at);
                appendUtf8(out, size, &at, 0x2022);  // a bullet
                appendChar(out, size, &at, ' ');
            }
            p = end + 1;
            continue;
        }
        if (*p == '&') {
            const char *semi = strchr(p, ';');
            if (semi && semi - p < 10) {
                unsigned cp = 0;
                if (p[1] == '#')
                    cp = (unsigned)(p[2] == 'x' || p[2] == 'X' ? strtoul(p + 3, NULL, 16) : strtoul(p + 2, NULL, 10));
                else if (!strncmp(p, "&amp;", 5))
                    cp = '&';
                else if (!strncmp(p, "&lt;", 4))
                    cp = '<';
                else if (!strncmp(p, "&gt;", 4))
                    cp = '>';
                else if (!strncmp(p, "&quot;", 6))
                    cp = '"';
                else if (!strncmp(p, "&apos;", 6))
                    cp = '\'';
                else if (!strncmp(p, "&nbsp;", 6))
                    cp = ' ';
                if (cp) {
                    appendUtf8(out, size, &at, cp == 0xA0 ? ' ' : cp);
                    p = semi + 1;
                    continue;
                }
            }
        }
        if (*p == '\r' || *p == '\n' || *p == '\t') {
            if (at && out[at - 1] != ' ' && out[at - 1] != '\n')
                appendChar(out, size, &at, ' ');
            p++;
            continue;
        }
        if (*p == ' ' && at && (out[at - 1] == ' ' || out[at - 1] == '\n')) {
            p++;
            continue;
        }
        appendChar(out, size, &at, *p++);
    }
    while (at && (out[at - 1] == ' ' || out[at - 1] == '\n'))
        at--;
    out[at] = '\0';
}

// ---------------------------------------------------------------- versions

// True if text says it's for every version: "All Game Update Versions", "any
// version", "every version" (the word all, any or every at most two words
// before "version"; not "install" or "additionally").
static bool saysAllVersions(const char *text)
{
    for (const char *v = strFindCase(text, "version"); v; v = strFindCase(v + 7, "version")) {
        // The up to three words before it.
        const char *p = v;
        for (int words = 0; words < 3 && p > text; words++) {
            while (p > text && (p[-1] == ' ' || p[-1] == '_' || p[-1] == '-'))  // "all_versions" too
                p--;
            const char *end = p;
            while (p > text && isalpha((unsigned char)p[-1]))
                p--;
            size_t n = (size_t)(end - p);
            if ((n == 3 && (!strncasecmp(p, "all", 3) || !strncasecmp(p, "any", 3))) ||
                (n == 5 && !strncasecmp(p, "every", 5)))
                return true;
            if (!n)
                break;
        }
    }
    return false;
}

static int versionsIn(const char *text, int *out, int max)
{
    int n = 0;
    for (const char *p = text; *p && n < max; p++) {
        int len = 0, v = convVersionAt(text, p, &len);
        if (v < 0)
            continue;
        bool counted = false;
        for (int i = 0; i < n; i++)
            counted |= out[i] == v;
        if (!counted)
            out[n++] = v;
        p += len - 1;
    }
    return n;
}

Fit dbFit(const char *description, const char *file_name, const char *game_version, char *made_for, size_t size)
{
    made_for[0] = '\0';
    if (strEndsWithCase(file_name, ".tkcl") || strFindCase(description, "TKMM only") ||
        strFindCase(description, "for TKMM") || strFindCase(description, "TKCL"))
        return FIT_NEVER;
    int game = convVersionNumber(game_version);
    int found[8], n = versionsIn(description, found, 8);
    if (!n)
        n = versionsIn(file_name, found, 8);
    bool all = saysAllVersions(description) || saysAllVersions(file_name);
    if (n) {
        int nearest = found[0];
        for (int i = 0; i < n; i++)
            if (game >= 0 && abs(found[i] - game) < abs(nearest - game))
                nearest = found[i];
        snprintf(made_for, size, "%d.%d.%d", nearest / 100, nearest / 10 % 10, nearest % 10);
        if (game < 0)
            return FIT_UNKNOWN;
        int lo = found[0], hi = found[0];
        for (int i = 0; i < n; i++) {
            if (found[i] == game)
                return FIT_EXACT;
            lo = found[i] < lo ? found[i] : lo;
            hi = found[i] > hi ? found[i] : hi;
        }
        // "1.0.0 - v1.1.2", "1.1.0 to 1.2.1": a range.
        if (n >= 2 && game > lo && game < hi &&
            (strchr(description, '-') || strFindCase(description, " to ") || strFindCase(description, "through")))
            return FIT_EXACT;
        return all ? FIT_ALL : FIT_OTHER;
    }
    return all ? FIT_ALL : FIT_UNKNOWN;
}

int dbBestFile(const DbProfile *p)
{
    static const int rank[] = {0, 1, 2, 3, 99};  // FIT_* order
    int best = -1;
    for (int i = 0; i < p->file_count; i++) {
        const DbFile *f = &p->files[i];
        if (f->fit == FIT_NEVER || f->fit == FIT_OTHER || f->usable == USE_NO)
            continue;
        if (best < 0 || rank[f->fit] < rank[p->files[best].fit])
            best = i;
    }
    return best;
}

// ---------------------------------------------------------------- GameBanana

static void urlEncode(const char *in, char *out, size_t size)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t at = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && at + 4 < size; p++) {
        if (isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '~') {
            out[at++] = (char)*p;
        } else {
            out[at++] = '%';
            out[at++] = hex[*p >> 4];
            out[at++] = hex[*p & 15];
        }
    }
    out[at] = '\0';
}

void gbListUrl(char *out, size_t size, int game_id, const char *sort, int page, int per_page, int category_id)
{
    int n = snprintf(out, size, GB_API "/Mod/Index?_nPage=%d&_nPerpage=%d&_aFilters%%5BGeneric_Game%%5D=%d&_sSort=%s",
                     page, per_page, game_id, sort);
    if (category_id > 0 && n > 0 && (size_t)n < size)
        snprintf(out + n, size - (size_t)n, "&_aFilters%%5BGeneric_Category%%5D=%d", category_id);
}

void gbCategoriesUrl(char *out, size_t size, int game_id)
{
    snprintf(out, size, GB_API "/Mod/Categories?_idGameRow=%d&_sSort=a_to_z&_bShowEmpty=true", game_id);
}

static int moreMods(const void *a, const void *b)
{
    const DbCategory *x = a, *y = b;
    if (x->count != y->count)
        return x->count > y->count ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

void dbSortCategories(DbCategory *cats, int count)
{
    if (count > 1)
        qsort(cats, (size_t)count, sizeof(*cats), moreMods);
}

bool gbParseCategories(const char *json, size_t size, DbCategory *out, int max, int *count)
{
    *count = 0;
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return false;
    const JsonValue *root = jsonRoot(doc);
    bool ok = root && root->type == JSON_ARRAY;
    // Every one first (to keep the biggest), then cut to max.
    int n = 0;
    for (const JsonValue *c = ok ? root->child : NULL; c; c = c->next)
        n++;
    DbCategory *all = n ? calloc((size_t)n, sizeof(DbCategory)) : NULL;
    int kept = 0;
    for (const JsonValue *c = all ? root->child : NULL; c; c = c->next) {
        const JsonValue *obsolete = jsonGet(c, "_bIsObsolete");
        DbCategory *x = &all[kept];
        x->id = (int)jsonInt(c, "_idRow");
        strCopy(x->name, sizeof(x->name), jsonText(c, "_sName"));
        x->count = (int)jsonInt(c, "_nItemCount");
        if (x->id > 0 && x->name[0] && x->count > 0 && !(obsolete && obsolete->type == JSON_TRUE))
            kept++;
    }
    dbSortCategories(all, kept);
    for (int i = 0; i < kept && *count < max; i++)
        out[(*count)++] = all[i];
    free(all);
    jsonFree(doc);
    return ok;
}

void gbSearchUrl(char *out, size_t size, int game_id, const char *query, int page)
{
    char q[200];
    urlEncode(query, q, sizeof(q));
    snprintf(out, size, GB_API "/Util/Search/Results?_sModelName=Mod&_sOrder=best_match&_idGameRow=%d"
             "&_sSearchString=%s&_nPage=%d", game_id, q, page);
}

void gbProfileUrl(char *out, size_t size, int mod_id)
{
    snprintf(out, size, GB_API "/Mod/%d/ProfilePage", mod_id);
}

void gbGameSearchUrl(char *out, size_t size, const char *name)
{
    char q[200];
    urlEncode(name, q, sizeof(q));
    snprintf(out, size, GB_API "/Util/Search/Results?_sModelName=Game&_sSearchString=%s&_nPage=1", q);
}

static void gbImage(const JsonValue *media, char *out, size_t size, bool big)
{
    out[0] = '\0';
    const JsonValue *images = jsonGet(media, "_aImages");
    if (!images || images->type != JSON_ARRAY || !images->child)
        return;
    const JsonValue *first = images->child;
    const char *base = jsonText(first, "_sBaseUrl");
    const char *file = jsonText(first, big ? "_sFile530" : "_sFile220");
    if (!file[0])
        file = jsonText(first, "_sFile");
    if (base[0] && file[0])
        snprintf(out, size, "%s/%s", base, file);
}

static void gbMod(const JsonValue *r, DbMod *m)
{
    memset(m, 0, sizeof(*m));
    m->id = (int)jsonInt(r, "_idRow");
    strCopy(m->name, sizeof(m->name), jsonText(r, "_sName"));
    strCopy(m->author, sizeof(m->author), jsonText(jsonGet(r, "_aSubmitter"), "_sName"));
    const JsonValue *cat = jsonGet(r, "_aRootCategory");
    if (!cat)
        cat = jsonGet(r, "_aCategory");
    strCopy(m->category, sizeof(m->category), jsonText(cat, "_sName"));
    strCopy(m->version, sizeof(m->version), jsonText(r, "_sVersion"));
    m->likes = jsonInt(r, "_nLikeCount");
    m->downloads = jsonHasNumber(r, "_nDownloadCount") ? jsonInt(r, "_nDownloadCount") : jsonInt(r, "_nViewCount");
    gbImage(jsonGet(r, "_aPreviewMedia"), m->thumb_url, sizeof(m->thumb_url), false);
}

bool gbParseList(const char *json, size_t size, DbMod *out, int max, int *count, int *total)
{
    *count = 0;
    if (total)
        *total = 0;
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return false;
    const JsonValue *root = jsonRoot(doc);
    const JsonValue *records = jsonGet(root, "_aRecords");
    bool ok = records && records->type == JSON_ARRAY;
    if (total)
        *total = (int)jsonInt(jsonGet(root, "_aMetadata"), "_nRecordCount");
    for (const JsonValue *r = ok ? records->child : NULL; r && *count < max; r = r->next) {
        if (strcmp(jsonText(r, "_sModelName"), "Mod") != 0)
            continue;
        gbMod(r, &out[*count]);
        if (out[*count].id > 0)
            (*count)++;
    }
    jsonFree(doc);
    return ok;
}

bool gbParseProfile(const char *json, size_t size, const char *game_version, DbProfile *out)
{
    memset(out, 0, sizeof(*out));
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return false;
    const JsonValue *r = jsonRoot(doc);
    gbMod(r, &out->mod);
    bool ok = out->mod.id > 0;
    char *text = malloc(64 * 1024);
    if (text) {
        dbHtmlToText(jsonText(r, "_sText"), text, 64 * 1024);
        strCopy(out->text, sizeof(out->text), text);
        dbHtmlToText(jsonText(r, "_sDescription"), text, 64 * 1024);
        strCopy(out->mod.summary, sizeof(out->mod.summary), text);
        free(text);
    }
    strCopy(out->page_url, sizeof(out->page_url), jsonText(r, "_sProfileUrl"));
    const JsonValue *images = jsonGet(jsonGet(r, "_aPreviewMedia"), "_aImages");
    for (const JsonValue *i = images && images->type == JSON_ARRAY ? images->child : NULL;
         i && out->image_count < DB_IMAGES_MAX; i = i->next) {
        const char *base = jsonText(i, "_sBaseUrl");
        const char *full = jsonText(i, "_sFile");
        const char *file = jsonText(i, "_sFile530");
        if (!file[0])
            file = full;
        if (base[0] && file[0]) {
            snprintf(out->images[out->image_count], DB_URL_MAX, "%s/%s", base, file);
            snprintf(out->images_big[out->image_count], DB_URL_MAX, "%s/%s", base, full[0] ? full : file);
            out->image_count++;
        }
    }
    const JsonValue *files = jsonGet(r, "_aFiles");
    for (const JsonValue *f = files && files->type == JSON_ARRAY ? files->child : NULL;
         f && out->file_count < DB_FILES_MAX; f = f->next) {
        DbFile *d = &out->files[out->file_count];
        memset(d, 0, sizeof(*d));
        d->id = (int)jsonInt(f, "_idRow");
        strCopy(d->name, sizeof(d->name), jsonText(f, "_sFile"));
        dbHtmlToText(jsonText(f, "_sDescription"), d->description, sizeof(d->description));
        strCopy(d->url, sizeof(d->url), jsonText(f, "_sDownloadUrl"));
        d->size = jsonInt(f, "_nFilesize");
        d->downloads = jsonInt(f, "_nDownloadCount");
        d->fit = dbFit(d->description, d->name, game_version, d->made_for, sizeof(d->made_for));
        // Files GameBanana's virus check didn't pass, and old archived ones, are never offered.
        const char *av = jsonText(f, "_sAvResult");
        const JsonValue *archived = jsonGet(f, "_bIsArchived");
        if (d->id > 0 && d->url[0] && (!av[0] || !strcmp(av, "clean") || !strcmp(av, "unknown")) &&
            !strncmp(d->url, "https://gamebanana.com/", 23) && !(archived && archived->type == JSON_TRUE))
            out->file_count++;
    }
    jsonFree(doc);
    return ok;
}

int gbParseGameSearch(const char *json, size_t size, char *name, size_t name_size)
{
    return gbParseGameSearchFor(json, size, NULL, name, name_size);
}

int gbParseGameSearchFor(const char *json, size_t size, const char *want, char *name, size_t name_size)
{
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return 0;
    int id = 0;
    const JsonValue *records = jsonGet(jsonRoot(doc), "_aRecords");
    for (const JsonValue *r = records && records->type == JSON_ARRAY ? records->child : NULL; r && !id; r = r->next) {
        if (strcmp(jsonText(r, "_sModelName"), "Game") != 0)
            continue;
        if (want && !gameNameMatches(jsonText(r, "_sName"), want))
            continue;
        id = (int)jsonInt(r, "_idRow");
        if (name)
            strCopy(name, name_size, jsonText(r, "_sName"));
    }
    jsonFree(doc);
    return id;
}

void gbFileUrl(char *out, size_t size, int file_id)
{
    snprintf(out, size, GB_API "/File/%d", file_id);
}

typedef struct {
    char **paths;
    int count, cap;
    bool ok;
} Paths;

static void addPath(Paths *p, const char *prefix, const char *name)
{
    if (!p->ok || p->count >= DB_PATHS_MAX)
        return;
    if (p->count == p->cap) {
        int cap = p->cap ? p->cap * 2 : 64;
        char **grown = realloc(p->paths, (size_t)cap * sizeof(char *));
        if (!grown) {
            p->ok = false;
            return;
        }
        p->paths = grown;
        p->cap = cap;
    }
    size_t n = strlen(prefix) + strlen(name) + 1;
    char *path = malloc(n);
    if (!path) {
        p->ok = false;
        return;
    }
    snprintf(path, n, "%s%s", prefix, name);
    p->paths[p->count++] = path;
}

// GameBanana's tree: folders are objects (name: contents), a folder's files
// are an array of names (with sub-objects for folders next to them).
static void walkTree(const JsonValue *v, const char *prefix, Paths *p, int depth)
{
    if (!v || depth > 40 || !p->ok)
        return;
    if (v->type == JSON_OBJECT) {
        for (const JsonValue *c = v->child; c; c = c->next) {
            if (!c->key)
                continue;
            size_t n = strlen(prefix) + strlen(c->key) + 2;
            char *sub = malloc(n);
            if (!sub) {
                p->ok = false;
                return;
            }
            snprintf(sub, n, "%s%s/", prefix, c->key);
            if (c->type == JSON_STRING)
                addPath(p, sub, c->text);
            else
                walkTree(c, sub, p, depth + 1);
            free(sub);
        }
    } else if (v->type == JSON_ARRAY) {
        for (const JsonValue *c = v->child; c; c = c->next) {
            if (c->type == JSON_STRING)
                addPath(p, prefix, c->text);
            else
                walkTree(c, prefix, p, depth + 1);
        }
    } else if (v->type == JSON_STRING) {
        addPath(p, prefix, v->text);
    }
}

bool gbParseFileTree(const char *json, size_t size, char ***paths, int *count)
{
    *paths = NULL;
    *count = 0;
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return false;
    const JsonValue *tree = jsonGet(jsonRoot(doc), "_aArchiveFileTree");
    Paths p = {NULL, 0, 0, true};
    bool ok = tree && (tree->type == JSON_OBJECT || tree->type == JSON_ARRAY);
    if (ok)
        walkTree(tree, "", &p, 0);
    jsonFree(doc);
    if (!ok || !p.ok) {
        dbPathsFree(p.paths, p.count);
        return false;
    }
    *paths = p.paths;
    *count = p.count;
    return true;
}

void dbPathsFree(char **paths, int count)
{
    for (int i = 0; i < count; i++)
        free(paths[i]);
    free(paths);
}
