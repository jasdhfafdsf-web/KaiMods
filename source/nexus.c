#include "nexus.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "json.h"
#include "util.h"

#ifndef KAIMODS_VERSION
#define KAIMODS_VERSION "dev"
#endif

static const char *const SORT_NAMES[NX_SORT_COUNT] = {"Most endorsed", "Most downloaded", "Recently updated",
                                                       "Newest"};
static const char *const SORT_FIELDS[NX_SORT_COUNT] = {"endorsements", "downloads", "updatedAt", "createdAt"};

const char *nxSortName(int sort)
{
    return SORT_NAMES[((sort % NX_SORT_COUNT) + NX_SORT_COUNT) % NX_SORT_COUNT];
}

void nxHeaders(char *out, size_t size, const char *api_key)
{
    // Nexus asks every app to name itself (its API's acceptable use policy).
    int n = snprintf(out, size, "Application-Name: KaiMods\nApplication-Version: %s\n", KAIMODS_VERSION);
    if (api_key && api_key[0] && n > 0 && (size_t)n < size) {
        // Only characters a key can have: nothing that could end the header.
        char clean[NX_KEY_MAX];
        size_t at = 0;
        for (const char *p = api_key; *p && at + 1 < sizeof(clean); p++)
            if (isalnum((unsigned char)*p) || strchr("-_=+/.", *p))
                clean[at++] = *p;
        clean[at] = '\0';
        snprintf(out + n, size - (size_t)n, "apikey: %s\n", clean);
    }
}

void nxJsonEscape(const char *in, char *out, size_t size)
{
    size_t at = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && at + 7 < size; p++) {
        if (*p == '"' || *p == '\\') {
            out[at++] = '\\';
            out[at++] = (char)*p;
        } else if (*p < 0x20) {
            at += (size_t)snprintf(out + at, size - at, "\\u%04x", *p);
        } else {
            out[at++] = (char)*p;
        }
    }
    out[at] = '\0';
}

bool nxGamesBody(char *out, size_t size, const char *name)
{
    char q[300];
    nxJsonEscape(name, q, sizeof(q));
    int n = snprintf(out, size,
                     "{\"query\":\"query($f: GamesSearchFilter) { games(filter: $f, count: 20) { totalCount nodes "
                     "{ id name domainName modCount } } }\",\"variables\":{\"f\":{\"name\":[{\"value\":\"%s\","
                     "\"op\":\"WILDCARD\"}]}}}",
                     q);
    return n > 0 && (size_t)n < size;
}

bool nxModsBody(char *out, size_t size, const char *domain, const char *query, int sort, int offset, int count,
                bool adult, const char *category)
{
    char d[200], q[300], cat[120];
    nxJsonEscape(domain, d, sizeof(d));
    nxJsonEscape(query ? query : "", q, sizeof(q));
    nxJsonEscape(category ? category : "", cat, sizeof(cat));
    char name_filter[400] = "", cat_filter[200] = "";
    if (q[0])
        snprintf(name_filter, sizeof(name_filter), ",\"name\":[{\"value\":\"%s\",\"op\":\"WILDCARD\"}]", q);
    if (cat[0])
        snprintf(cat_filter, sizeof(cat_filter), ",\"categoryName\":[{\"value\":\"%s\",\"op\":\"EQUALS\"}]", cat);
    const char *adult_filter = adult ? "" : ",\"adultContent\":[{\"value\":false,\"op\":\"EQUALS\"}]";
    // A search is in order of how well it matches; a list in the chosen order.
    char sort_json[120];
    if (q[0])
        snprintf(sort_json, sizeof(sort_json), "[{\"relevance\":{\"direction\":\"DESC\"}}]");
    else
        snprintf(sort_json, sizeof(sort_json), "[{\"%s\":{\"direction\":\"DESC\"}}]",
                 SORT_FIELDS[((sort % NX_SORT_COUNT) + NX_SORT_COUNT) % NX_SORT_COUNT]);
    int n = snprintf(out, size,
                     "{\"query\":\"query($f: ModsFilter, $s: [ModsSort!], $o: Int, $c: Int) { mods(filter: $f, "
                     "sort: $s, offset: $o, count: $c) { totalCount nodes { modId name summary author version "
                     "endorsements downloads thumbnailUrl pictureUrl adultContent uploader { name } modCategory "
                     "{ name } } } }\",\"variables\":{\"f\":{\"gameDomainName\":[{\"value\":\"%s\",\"op\":"
                     "\"EQUALS\"}]%s%s%s},\"s\":%s,\"o\":%d,\"c\":%d}}",
                     d, name_filter, cat_filter, adult_filter, sort_json, offset, count);
    return n > 0 && (size_t)n < size;
}

bool nxCategoriesBody(char *out, size_t size, const char *domain)
{
    char d[200];
    nxJsonEscape(domain, d, sizeof(d));
    int n = snprintf(out, size,
                     "{\"query\":\"query($f: ModsFilter) { mods(filter: $f, count: 0, facets: {categoryName: []}) "
                     "{ totalCount facetsData } }\",\"variables\":{\"f\":{\"gameDomainName\":[{\"value\":"
                     "\"%s\",\"op\":\"EQUALS\"}],\"adultContent\":[{\"value\":false,\"op\":\"EQUALS\"}]}}}",
                     d);
    return n > 0 && (size_t)n < size;
}

bool nxModBody(char *out, size_t size, int game_id, int mod_id)
{
    int n = snprintf(out, size,
                     "{\"query\":\"query($m: ID!, $g: ID!) { mod(modId: $m, gameId: $g) { modId name summary "
                     "description author version endorsements downloads pictureUrl thumbnailUrl adultContent "
                     "updatedAt uploader { name } } modFiles(modId: $m, gameId: $g) { fileId name version category "
                     "sizeInBytes date description primary uri } }\",\"variables\":{\"m\":\"%d\",\"g\":\"%d\"}}",
                     mod_id, game_id);
    return n > 0 && (size_t)n < size;
}

void nxDownloadLinkUrl(char *out, size_t size, const char *domain, int mod_id, int file_id)
{
    snprintf(out, size, NX_API "/games/%s/mods/%d/files/%d/download_link.json", domain, mod_id, file_id);
}

void nxValidateUrl(char *out, size_t size)
{
    snprintf(out, size, NX_API "/users/validate.json");
}

void nxModPageUrl(char *out, size_t size, const char *domain, int mod_id)
{
    snprintf(out, size, "https://www.nexusmods.com/%s/mods/%d", domain, mod_id);
}

// ---------------------------------------------------------------- answers

// The "data" object of a GraphQL answer, or NULL (no data, or errors only).
static const JsonValue *gqlData(const JsonDoc *doc)
{
    const JsonValue *data = jsonGet(jsonRoot(doc), "data");
    return data && data->type == JSON_OBJECT ? data : NULL;
}

bool nxParseGames(const char *json, size_t size, NxGame *out, int max, int *count)
{
    *count = 0;
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return false;
    const JsonValue *nodes = jsonGet(jsonGet(gqlData(doc), "games"), "nodes");
    bool ok = nodes && nodes->type == JSON_ARRAY;
    for (const JsonValue *g = ok ? nodes->child : NULL; g && *count < max; g = g->next) {
        NxGame *x = &out[*count];
        memset(x, 0, sizeof(*x));
        x->id = (int)jsonInt(g, "id");
        strCopy(x->name, sizeof(x->name), jsonText(g, "name"));
        strCopy(x->domain, sizeof(x->domain), jsonText(g, "domainName"));
        x->mods = (int)jsonInt(g, "modCount");
        bool safe = x->domain[0] != '\0';
        for (const char *c = x->domain; *c; c++)
            safe &= isalnum((unsigned char)*c) != 0;  // It goes into addresses.
        if (x->id > 0 && safe)
            (*count)++;
    }
    jsonFree(doc);
    return ok;
}

static void nxMod(const JsonValue *m, DbMod *out)
{
    memset(out, 0, sizeof(*out));
    out->id = (int)jsonInt(m, "modId");
    strCopy(out->name, sizeof(out->name), jsonText(m, "name"));
    const char *author = jsonText(m, "author");
    if (!author[0])
        author = jsonText(jsonGet(m, "uploader"), "name");
    strCopy(out->author, sizeof(out->author), author);
    strCopy(out->version, sizeof(out->version), jsonText(m, "version"));
    // Summaries can hold BBCode and entities too.
    nxBbcodeToText(jsonText(m, "summary"), out->summary, sizeof(out->summary));
    out->likes = jsonInt(m, "endorsements");
    out->downloads = jsonInt(m, "downloads");
    const char *thumb = jsonText(m, "thumbnailUrl");
    strCopy(out->thumb_url, sizeof(out->thumb_url), thumb[0] ? thumb : jsonText(m, "pictureUrl"));
    strCopy(out->category, sizeof(out->category), jsonText(jsonGet(m, "modCategory"), "name"));
    const JsonValue *adult = jsonGet(m, "adultContent");
    if (adult && adult->type == JSON_TRUE)
        strCopy(out->category, sizeof(out->category), "Adult");
}

bool nxParseCategories(const char *json, size_t size, DbCategory *out, int max, int *count)
{
    *count = 0;
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return false;
    const JsonValue *names = jsonGet(jsonGet(jsonGet(gqlData(doc), "mods"), "facetsData"), "categoryName");
    bool ok = names && names->type == JSON_OBJECT;
    DbCategory all[64];
    int n = 0;
    for (const JsonValue *c = ok ? names->child : NULL; c && n < 64; c = c->next) {
        if (c->type != JSON_NUMBER || c->number < 1 || !c->key || !c->key[0])
            continue;
        memset(&all[n], 0, sizeof(all[n]));
        strCopy(all[n].name, sizeof(all[n].name), c->key);
        all[n].count = c->number > 1e9 ? 1000000000 : (int)c->number;
        n++;
    }
    dbSortCategories(all, n);
    for (int i = 0; i < n && *count < max; i++)
        out[(*count)++] = all[i];
    jsonFree(doc);
    return ok;
}

bool nxParseMods(const char *json, size_t size, DbMod *out, int max, int *count, int *total)
{
    *count = 0;
    if (total)
        *total = 0;
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return false;
    const JsonValue *mods = jsonGet(gqlData(doc), "mods");
    const JsonValue *nodes = jsonGet(mods, "nodes");
    bool ok = nodes && nodes->type == JSON_ARRAY;
    if (total)
        *total = (int)jsonInt(mods, "totalCount");
    for (const JsonValue *m = ok ? nodes->child : NULL; m && *count < max; m = m->next) {
        nxMod(m, &out[*count]);
        if (out[*count].id > 0)
            (*count)++;
    }
    jsonFree(doc);
    return ok;
}

// Where a file's category puts it in the list (lower first), and its label.
static int categoryRank(const char *category, const char **label)
{
    static const struct {
        const char *name, *label;
    } order[] = {{"MAIN", "Main"},       {"UPDATE", "Update"},     {"OPTIONAL", "Optional"},
                 {"MISCELLANEOUS", "Misc"}, {"OLD_VERSION", "Old"}, {"ARCHIVED", "Archived"}};
    for (int i = 0; i < (int)(sizeof(order) / sizeof(order[0])); i++)
        if (!strcasecmp(category, order[i].name)) {
            *label = order[i].label;
            return i;
        }
    *label = "";
    return 3;
}

typedef struct {
    DbFile file;
    int rank;
    long long date;
} NxFileSort;

static int compareFiles(const void *a, const void *b)
{
    const NxFileSort *x = a, *y = b;
    if (x->rank != y->rank)
        return x->rank - y->rank;
    return x->date > y->date ? -1 : x->date < y->date ? 1 : 0;
}

bool nxParseProfile(const char *json, size_t size, const char *domain, const char *game_version, DbProfile *out)
{
    memset(out, 0, sizeof(*out));
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return false;
    const JsonValue *data = gqlData(doc);
    const JsonValue *m = jsonGet(data, "mod");
    bool ok = m && m->type == JSON_OBJECT;
    if (ok) {
        nxMod(m, &out->mod);
        ok = out->mod.id > 0;
        nxBbcodeToText(jsonText(m, "description"), out->text, sizeof(out->text));
        const char *picture = jsonText(m, "pictureUrl");
        if (picture[0]) {
            strCopy(out->images[out->image_count], DB_URL_MAX, picture);
            strCopy(out->images_big[out->image_count++], DB_URL_MAX, picture);
        }
        nxModPageUrl(out->page_url, sizeof(out->page_url), domain, out->mod.id);
    }
    const JsonValue *files = jsonGet(data, "modFiles");
    int n = 0;
    for (const JsonValue *f = ok && files && files->type == JSON_ARRAY ? files->child : NULL; f; f = f->next)
        n++;
    NxFileSort *sorted = n ? calloc((size_t)n, sizeof(NxFileSort)) : NULL;
    int kept = 0;
    for (const JsonValue *f = sorted ? files->child : NULL; f; f = f->next) {
        NxFileSort *s = &sorted[kept];
        DbFile *d = &s->file;
        d->id = (int)jsonInt(f, "fileId");
        const char *uri = jsonText(f, "uri");
        strCopy(d->name, sizeof(d->name), uri[0] ? uri : jsonText(f, "name"));
        const char *label = "";
        s->rank = categoryRank(jsonText(f, "category"), &label);
        strCopy(d->tag, sizeof(d->tag), label);
        const char *version = jsonText(f, "version");
        if (version[0])
            snprintf(d->description, sizeof(d->description), "%s  (v%s)", jsonText(f, "name"), version);
        else
            strCopy(d->description, sizeof(d->description), jsonText(f, "name"));
        d->size = jsonInt(f, "sizeInBytes");
        s->date = jsonInt(f, "date");
        snprintf(d->url, sizeof(d->url), "nexus:%s:%d:%d", domain, out->mod.id, d->id);
        // The fit is read from the file's own description and its name.
        char *text = malloc(8192);
        if (text) {
            nxBbcodeToText(jsonText(f, "description"), text, 8192);
            char both[600];
            snprintf(both, sizeof(both), "%s %s", jsonText(f, "name"), text);
            d->fit = dbFit(both, d->name, game_version, d->made_for, sizeof(d->made_for));
            free(text);
        }
        d->usable = USE_UNCHECKED;
        if (d->id > 0)
            kept++;
    }
    if (kept)
        qsort(sorted, (size_t)kept, sizeof(NxFileSort), compareFiles);
    for (int i = 0; i < kept && out->file_count < DB_FILES_MAX; i++)
        out->files[out->file_count++] = sorted[i].file;
    free(sorted);
    jsonFree(doc);
    return ok;
}

bool nxParseDownloadLink(const char *json, size_t size, char *url, size_t url_size)
{
    url[0] = '\0';
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return false;
    const JsonValue *root = jsonRoot(doc);
    for (const JsonValue *l = root && root->type == JSON_ARRAY ? root->child : NULL; l && !url[0]; l = l->next) {
        const char *uri = jsonText(l, "URI");
        if (!strncasecmp(uri, "https://", 8))
            strCopy(url, url_size, uri);
    }
    jsonFree(doc);
    return url[0] != '\0';
}

bool nxParseUser(const char *json, size_t size, char *name, size_t name_size, bool *premium)
{
    name[0] = '\0';
    *premium = false;
    JsonDoc *doc = jsonParse(json, size);
    if (!doc)
        return false;
    const JsonValue *root = jsonRoot(doc);
    strCopy(name, name_size, jsonText(root, "name"));
    const JsonValue *p = jsonGet(root, "is_premium");
    *premium = p && p->type == JSON_TRUE;
    bool ok = name[0] != '\0';
    jsonFree(doc);
    return ok;
}

// ---------------------------------------------------------------- BBCode

void nxBbcodeToText(const char *bb, char *out, size_t size)
{
    if (!size)
        return;
    // BBCode first (into HTML-ish text), then dbHtmlToText for <br /> and entities.
    size_t cap = strlen(bb) * 2 + 64;
    char *mid = malloc(cap);
    if (!mid) {
        out[0] = '\0';
        return;
    }
    size_t at = 0;
    mid[0] = '\0';
    for (const char *p = bb; *p && at + 1 < cap;) {
        if (*p != '[') {
            mid[at++] = *p++;
            continue;
        }
        const char *end = strchr(p, ']');
        if (!end || end - p > 300) {
            mid[at++] = *p++;
            continue;
        }
        char tag[16] = "";
        size_t n = 0;
        for (const char *t = p + 1; t < end && n + 1 < sizeof(tag) && (isalnum((unsigned char)*t) || *t == '/' ||
                                                                        *t == '*');
             t++)
            tag[n++] = (char)tolower((unsigned char)*t);
        tag[n] = '\0';
        static const char *const dropped[] = {"img", "youtube", "video"};  // Their contents go too.
        bool drop = false;
        for (size_t i = 0; i < sizeof(dropped) / sizeof(dropped[0]); i++)
            if (!strcmp(tag, dropped[i])) {
                char close[24];
                snprintf(close, sizeof(close), "[/%s]", dropped[i]);
                const char *c = strFindCase(end, close);
                p = c ? c + strlen(close) : end + 1;
                drop = true;
            }
        if (drop)
            continue;
        static const char *const known[] = {"b",     "/b",    "i",      "/i",    "u",     "/u",      "s",
                                            "/s",    "size",  "/size",  "color", "/color", "font",   "/font",
                                            "center", "/center", "right", "/right", "left", "/left", "url",
                                            "/url",  "quote", "/quote", "spoiler", "/spoiler", "code", "/code",
                                            "list",  "/list", "*",      "/*",    "line",  "heading", "/heading",
                                            "style", "/style", "email", "/email", "ol", "/ol", "ul", "/ul", "li",
                                            "/li"};
        bool is_known = false;
        for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++)
            is_known |= !strcmp(tag, known[i]);
        if (!is_known) {  // Not a tag: the bracket stays as text.
            mid[at++] = *p++;
            continue;
        }
        // As the HTML dbHtmlToText reads: items and blocks end lines once.
        const char *add = "";
        if (!strcmp(tag, "*") || !strcmp(tag, "li"))
            add = "<li>";
        else if (!strcmp(tag, "/list") || !strcmp(tag, "/ol") || !strcmp(tag, "/ul"))
            add = "</ul>";
        else if (!strcmp(tag, "/quote") || !strcmp(tag, "/heading") || !strcmp(tag, "/center") ||
                 !strcmp(tag, "/spoiler") || !strcmp(tag, "/code"))
            add = "</p>";
        else if (!strcmp(tag, "line"))
            add = "<br />";
        size_t len = strlen(add);
        if (at + len + 1 < cap) {
            memcpy(mid + at, add, len);
            at += len;
        }
        p = end + 1;
    }
    mid[at] = '\0';
    dbHtmlToText(mid, out, size);
    free(mid);
}
