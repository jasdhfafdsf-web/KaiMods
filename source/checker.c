#include "checker.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "db.h"
#include "log.h"
#include "util.h"

#define VERDICTS_MAX 1500
#define BATCH 20
#define CONTENT_CHECKS 3  // Files of one mod whose contents are looked into for a list.
#define ANSWER_MAX (16 << 20)

typedef struct {
    Site site;
    int mod_id;
    bool done;
    Compat verdict;
    char why[200];
} Verdict;

static struct {
    pthread_mutex_t lock;
    pthread_cond_t cond;
    pthread_t thread;
    bool started, quit;
    volatile bool cancel;  // The game changed: the batch running is given up.
    CheckGame game[SITE_COUNT];
    bool have_game[SITE_COUNT];
    unsigned gen[SITE_COUNT];
    Verdict *items;
    int count;
    unsigned changes;
} g_ck = {.lock = PTHREAD_MUTEX_INITIALIZER, .cond = PTHREAD_COND_INITIALIZER};

// ---------------------------------------------------------------- one file

static bool isArchiveName(const char *name)
{
    static const char *const ext[] = {".zip", ".7z", ".rar", ".tar", ".gz", ".xz", ".bz2", ".tgz", ".bnp"};
    for (size_t i = 0; i < sizeof(ext) / sizeof(ext[0]); i++)
        if (strEndsWithCase(name, ext[i]))
            return true;
    return false;
}

// Verdicts checked against the player's dump are kept apart from the others.
static const char *cacheVersion(const ConvGame *game, char *buf, size_t size)
{
    if (!game->files)
        return game->version;
    snprintf(buf, size, "%s+dump", game->version);
    return buf;
}

static Compat fitFirst(const ConvGame *game, const CompatFile *f, char *why, size_t why_size)
{
    char made_for[16] = "";
    Fit fit = dbFit(f->description, f->name, game->version, made_for, sizeof(made_for));
    return compatOfFit(fit, made_for, game->version, why, why_size);
}

Compat checkerGbFile(NetClient *c, CompatCache *cache, const ConvGame *game, const CompatFile *f, char *why,
                     size_t why_size)
{
    Compat v = fitFirst(game, f, why, why_size);
    if (v != COMPAT_UNCHECKED)
        return v;
    char key[40];
    const char *version = cacheVersion(game, key, sizeof(key));
    if (compatCacheGet(cache, 'g', f->id, version, &v, why, why_size))
        return v;
    char url[DB_URL_MAX];
    gbFileUrl(url, sizeof(url), f->id);
    NetResponse r;
    if (!netFetchTextEx(c, url, NULL, NULL, ANSWER_MAX, &r)) {
        logLine("checker: file %d: %s", f->id, r.error[0] ? r.error : "no answer");
        snprintf(why, why_size, "couldn't look inside yet");
        return COMPAT_UNCHECKED;
    }
    char **paths = NULL;
    int count = 0;
    bool tree = gbParseFileTree(r.data, r.size, &paths, &count);
    netResponseFree(&r);
    if (!tree && !isArchiveName(f->name)) {
        // Not an archive (a .pchtxt or a .tkcl on its own): the file is what's in it.
        paths = malloc(sizeof(char *));
        if (paths && (paths[0] = malloc(strlen(f->name) + 1))) {
            memcpy(paths[0], f->name, strlen(f->name) + 1);
            count = 1;
            tree = true;
        }
    }
    if (!tree || !count) {
        // No list, or an empty one: GameBanana couldn't open the archive
        // (password, nested archives). It's checked once downloaded.
        dbPathsFree(paths, count);
        snprintf(why, why_size, "checked after download");
        return COMPAT_UNCHECKED;
    }
    v = compatOfPaths(paths, count, game, why, why_size);
    dbPathsFree(paths, count);
    compatCachePut(cache, 'g', f->id, version, v, why);
    return v;
}

Compat checkerNxFile(NetClient *c, CompatCache *cache, const ConvGame *game, const char *preview,
                     const CompatFile *f, const char *mod_text, char *why, size_t why_size)
{
    Compat v = fitFirst(game, f, why, why_size);
    if (v != COMPAT_UNCHECKED)
        return v;
    if (preview && preview[0]) {
        char key[40];
        const char *version = cacheVersion(game, key, sizeof(key));
        if (compatCacheGet(cache, 'n', f->id, version, &v, why, why_size))
            return v;
        // Its address can hold spaces (the file's name): sent encoded.
        char url[DB_URL_MAX * 3];
        size_t at = 0;
        for (const char *p = preview; *p && at + 4 < sizeof(url); p++) {
            if (*p == ' ') {
                memcpy(url + at, "%20", 3);
                at += 3;
            } else {
                url[at++] = *p;
            }
        }
        url[at] = '\0';
        NetResponse r;
        if (netFetchTextEx(c, url, NULL, NULL, ANSWER_MAX, &r)) {
            char **paths = NULL;
            int count = 0;
            bool ok = nxParsePreview(r.data, r.size, &paths, &count);
            netResponseFree(&r);
            if (ok) {
                v = compatOfPaths(paths, count, game, why, why_size);
                dbPathsFree(paths, count);
                compatCachePut(cache, 'n', f->id, version, v, why);
                return v;
            }
        }
        // No preview: the words below tell what they can.
    }
    size_t len = strlen(f->description) + (mod_text ? strlen(mod_text) : 0) + 2;
    char *text = malloc(len);
    if (!text)
        return COMPAT_UNCHECKED;
    snprintf(text, len, "%s\n%s", f->description, mod_text ? mod_text : "");
    v = compatOfText(f->name, text, why, why_size);
    free(text);
    return v;
}

// ---------------------------------------------------------------- a batch

typedef struct {
    int mod_id;
    Compat verdict;
    char why[200];
} Result;

static bool cancelled(void)
{
    return g_ck.cancel || g_ck.quit;
}

// The game's dumped files, kept for the checker's thread.
static GameFilesKeep s_files;

static void convGameOf(const CheckGame *g, ConvGame *cg)
{
    memset(cg, 0, sizeof(*cg));
    strCopy(cg->folder, sizeof(cg->folder), g->folder);
    strCopy(cg->version, sizeof(cg->version), g->version);
    strCopy(cg->build_id, sizeof(cg->build_id), g->build_id);
    cg->files = gameFilesKeep(&s_files, g->files_list, g->version);
}

static const CompatMod *findMod(const CompatMod *mods, int count, int id)
{
    for (int i = 0; i < count; i++)
        if (mods[i].mod_id == id)
            return &mods[i];
    return NULL;
}

static void gbBatch(NetClient *c, CompatCache *cache, const CheckGame *g, const int *ids, int n, Result *out)
{
    char url[1024];
    gbMultiFilesUrl(url, sizeof(url), ids, n);
    NetResponse r;
    CompatMod *mods = calloc((size_t)n, sizeof(CompatMod));
    int got = 0;
    char error[NET_ERROR_MAX] = "";
    if (mods && netFetchTextEx(c, url, NULL, NULL, ANSWER_MAX, &r)) {
        got = gbParseMultiFiles(r.data, r.size, mods, n);
        netResponseFree(&r);
    } else {
        strCopy(error, sizeof(error), mods ? r.error : "Out of memory");
    }
    ConvGame cg;
    convGameOf(g, &cg);
    for (int i = 0; i < n && !cancelled(); i++) {
        Result *res = &out[i];
        const CompatMod *m = findMod(mods, got, ids[i]);
        if (!m) {
            res->verdict = COMPAT_UNCHECKED;
            snprintf(res->why, sizeof(res->why), "couldn't check it");
            continue;
        }
        if (!m->file_count) {
            res->verdict = COMPAT_NO;
            snprintf(res->why, sizeof(res->why), "no download on GameBanana");
            continue;
        }
        res->verdict = COMPAT_NO;
        res->why[0] = '\0';
        bool first = true;
        int looked = 0;
        for (int k = 0; k < m->file_count && !cancelled(); k++) {
            char why[200];
            Compat v = fitFirst(&cg, &m->files[k], why, sizeof(why));
            if (v == COMPAT_UNCHECKED) {
                if (looked >= CONTENT_CHECKS)
                    continue;
                looked++;
                v = checkerGbFile(c, cache, &cg, &m->files[k], why, sizeof(why));
            }
            if (first || compatBetter(res->verdict, v) != res->verdict) {
                res->verdict = v;
                strCopy(res->why, sizeof(res->why), why);
            }
            first = false;
            if (v == COMPAT_WORKS)
                break;
        }
    }
    free(mods);
}

static void nxBatch(NetClient *c, CompatCache *cache, const CheckGame *g, const int *ids, int n, Result *out)
{
    char headers[600];
    nxHeaders(headers, sizeof(headers), NULL);
    size_t body_size = 600 + (size_t)n * 400;
    char *body = malloc(body_size);
    CompatMod *mods = calloc((size_t)n, sizeof(CompatMod));
    int got = 0;
    char error[NET_ERROR_MAX] = "Out of memory";
    NetResponse r;
    if (body && mods && nxFilesBody(body, body_size, g->nx_game_id, ids, n)) {
        if (netFetchTextEx(c, NX_GRAPHQL, body, headers, ANSWER_MAX, &r)) {
            got = nxParseFiles(r.data, r.size, mods, n);
            netResponseFree(&r);
        } else {
            strCopy(error, sizeof(error), r.error);
        }
    }
    free(body);
    ConvGame cg;
    convGameOf(g, &cg);
    char key_headers[1000];
    nxHeaders(key_headers, sizeof(key_headers), g->nx_key);
    for (int i = 0; i < n && !cancelled(); i++) {
        Result *res = &out[i];
        const CompatMod *m = findMod(mods, got, ids[i]);
        if (!m) {
            res->verdict = COMPAT_UNCHECKED;
            snprintf(res->why, sizeof(res->why), "couldn't check it");
            continue;
        }
        // With a key: each file's contents preview.
        NxPreview previews[48];
        int preview_count = 0;
        if (g->nx_key[0]) {
            char url[DB_URL_MAX];
            nxFileListUrl(url, sizeof(url), g->nx_domain, m->mod_id);
            if (netFetchTextEx(c, url, NULL, key_headers, ANSWER_MAX, &r)) {
                preview_count = nxParseFileList(r.data, r.size, previews, 48);
                netResponseFree(&r);
            }
        }
        // A name that says "save" or "tool" settles it, unless contents were seen.
        char name_why[200];
        Compat by_name = compatOfText(m->name, "", name_why, sizeof(name_why));
        res->verdict = COMPAT_NO;
        res->why[0] = '\0';
        bool first = true, seen = false;
        for (int k = 0; k < m->file_count && !cancelled(); k++) {
            const char *preview = "";
            for (int p = 0; p < preview_count && k < CONTENT_CHECKS; p++)
                if (previews[p].file_id == m->files[k].id)
                    preview = previews[p].preview;
            char why[200];
            Compat v = checkerNxFile(c, cache, &cg, preview, &m->files[k], m->text, why, sizeof(why));
            seen |= preview[0] && (v == COMPAT_WORKS || v == COMPAT_NO || v == COMPAT_OTHER);
            if (first || compatBetter(res->verdict, v) != res->verdict) {
                res->verdict = v;
                strCopy(res->why, sizeof(res->why), why);
            }
            first = false;
            if (v == COMPAT_WORKS)
                break;
        }
        if (first) {
            res->verdict = compatOfText(m->name, m->text ? m->text : "", res->why, sizeof(res->why));
            if (res->verdict == COMPAT_UNCHECKED && !res->why[0])
                snprintf(res->why, sizeof(res->why), "no download on Nexus");
        }
        if (!seen && by_name == COMPAT_UNLIKELY) {
            res->verdict = by_name;
            strCopy(res->why, sizeof(res->why), name_why);
        }
        if (res->verdict == COMPAT_UNCHECKED && !res->why[0])
            snprintf(res->why, sizeof(res->why), "%s",
                     g->nx_key[0] ? "doesn't say" : "add a Nexus key to look inside");
    }
    compatModsFree(mods, got);
    free(mods);
}

// ---------------------------------------------------------------- the table

static Verdict *findVerdict(Site site, int mod_id)
{
    for (int i = 0; i < g_ck.count; i++)
        if (g_ck.items[i].site == site && g_ck.items[i].mod_id == mod_id)
            return &g_ck.items[i];
    return NULL;
}

// Takes the next batch to check (lock held). False if there's none.
static bool takeBatch(Site *site, CheckGame *game, unsigned *gen, int *ids, int *n)
{
    *n = 0;
    for (int i = 0; i < g_ck.count && *n < BATCH; i++) {
        Verdict *v = &g_ck.items[i];
        if (v->done || (*n && v->site != *site) || !g_ck.have_game[v->site])
            continue;
        *site = v->site;
        ids[(*n)++] = v->mod_id;
    }
    if (!*n)
        return false;
    *game = g_ck.game[*site];
    *gen = g_ck.gen[*site];
    return true;
}

static void runBatch(NetClient *c, CompatCache **cache, char *cache_folder, Site site, const CheckGame *game,
                     const int *ids, int n, Result *results)
{
    if (strcmp(cache_folder, game->folder)) {
        compatCacheClose(*cache);
        *cache = compatCacheOpen(game->folder);
        strCopy(cache_folder, 17, game->folder);
    }
    for (int i = 0; i < n; i++) {
        results[i].mod_id = ids[i];
        results[i].verdict = COMPAT_UNCHECKED;
        results[i].why[0] = '\0';
    }
    if (site == SITE_GAMEBANANA)
        gbBatch(c, *cache, game, ids, n, results);
    else
        nxBatch(c, *cache, game, ids, n, results);
}

static void keepResults(Site site, unsigned gen, const Result *results, int n)
{
    if (gen != g_ck.gen[site])
        return;  // Another game since: these don't belong to it.
    for (int i = 0; i < n; i++) {
        Verdict *v = findVerdict(site, results[i].mod_id);
        if (!v)
            continue;
        v->done = true;
        v->verdict = results[i].verdict;
        strCopy(v->why, sizeof(v->why), results[i].why);
    }
    g_ck.changes++;
}

#ifndef KAIMODS_PREVIEW
static void *checkerMain(void *arg)
{
    (void)arg;
    NetClient *c = netClientOpen();
    netClientSetCancel(c, &g_ck.cancel);
    CompatCache *cache = NULL;
    char cache_folder[17] = "";
    pthread_mutex_lock(&g_ck.lock);
    for (;;) {
        Site site = SITE_GAMEBANANA;
        CheckGame game;
        unsigned gen = 0;
        int ids[BATCH], n = 0;
        while (!g_ck.quit && !takeBatch(&site, &game, &gen, ids, &n))
            pthread_cond_wait(&g_ck.cond, &g_ck.lock);
        if (g_ck.quit)
            break;
        g_ck.cancel = false;
        pthread_mutex_unlock(&g_ck.lock);
        Result results[BATCH];
        runBatch(c, &cache, cache_folder, site, &game, ids, n, results);
        pthread_mutex_lock(&g_ck.lock);
        if (!g_ck.cancel)
            keepResults(site, gen, results, n);
    }
    pthread_mutex_unlock(&g_ck.lock);
    compatCacheClose(cache);
    netClientClose(c);
    gameFilesKeepFree(&s_files);
    return NULL;
}
#endif

// Starts the thread, or (previews) checks what's waiting right here.
static void wake(void)
{
#ifdef KAIMODS_PREVIEW
    NetClient *c = netClientOpen();
    CompatCache *cache = NULL;
    char cache_folder[17] = "";
    for (;;) {
        Site site = SITE_GAMEBANANA;
        CheckGame game;
        unsigned gen = 0;
        int ids[BATCH], n = 0;
        pthread_mutex_lock(&g_ck.lock);
        bool any = takeBatch(&site, &game, &gen, ids, &n);
        g_ck.cancel = false;
        pthread_mutex_unlock(&g_ck.lock);
        if (!any)
            break;
        Result results[BATCH];
        runBatch(c, &cache, cache_folder, site, &game, ids, n, results);
        pthread_mutex_lock(&g_ck.lock);
        keepResults(site, gen, results, n);
        pthread_mutex_unlock(&g_ck.lock);
    }
    compatCacheClose(cache);
    netClientClose(c);
#else
    if (!g_ck.started) {
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 512 * 1024);  // curl, TLS and the converter's plan
        g_ck.started = pthread_create(&g_ck.thread, &attr, checkerMain, NULL) == 0;
        pthread_attr_destroy(&attr);
        if (!g_ck.started)
            logLine("checker: the background thread couldn't start");
    }
    pthread_cond_signal(&g_ck.cond);
#endif
}

void checkerSetGame(Site site, const CheckGame *g)
{
    pthread_mutex_lock(&g_ck.lock);
    bool same = g_ck.have_game[site] && !memcmp(&g_ck.game[site], g, sizeof(*g));
    if (!same) {
        // Another game (or key): its verdicts go.
        bool folder_changed = !g_ck.have_game[site] || strcmp(g_ck.game[site].folder, g->folder) ||
                              strcmp(g_ck.game[site].version, g->version);
        g_ck.game[site] = *g;
        g_ck.have_game[site] = true;
        g_ck.gen[site]++;
        g_ck.cancel = true;
        int kept = 0;
        for (int i = 0; i < g_ck.count; i++) {
            Verdict *v = &g_ck.items[i];
            if (v->site == site)
                continue;
            if (folder_changed && g_ck.have_game[v->site] && strcmp(g_ck.game[v->site].folder, g->folder))
                continue;  // The other site's verdicts were for another game too.
            g_ck.items[kept++] = *v;
        }
        g_ck.count = kept;
        g_ck.changes++;
    }
    pthread_mutex_unlock(&g_ck.lock);
}

void checkerAsk(Site site, const int *mod_ids, int count)
{
    pthread_mutex_lock(&g_ck.lock);
    if (!g_ck.items)
        g_ck.items = calloc(VERDICTS_MAX, sizeof(Verdict));
    bool added = false;
    for (int i = 0; g_ck.items && i < count; i++) {
        if (mod_ids[i] <= 0 || findVerdict(site, mod_ids[i]))
            continue;
        if (g_ck.count == VERDICTS_MAX) {
            // Full: the oldest finished ones make room.
            int kept = 0;
            for (int k = 0; k < g_ck.count; k++)
                if (!g_ck.items[k].done || k >= VERDICTS_MAX / 2)
                    g_ck.items[kept++] = g_ck.items[k];
            g_ck.count = kept;
            if (g_ck.count == VERDICTS_MAX)
                break;
        }
        Verdict *v = &g_ck.items[g_ck.count++];
        memset(v, 0, sizeof(*v));
        v->site = site;
        v->mod_id = mod_ids[i];
        added = true;
    }
#ifdef KAIMODS_PREVIEW
    pthread_mutex_unlock(&g_ck.lock);
    if (added)
        wake();
#else
    if (added)
        wake();
    pthread_mutex_unlock(&g_ck.lock);
#endif
}

bool checkerGet(Site site, int mod_id, Compat *verdict, char *why, size_t why_size)
{
    pthread_mutex_lock(&g_ck.lock);
    const Verdict *v = findVerdict(site, mod_id);
    bool done = v && v->done;
    *verdict = done ? v->verdict : COMPAT_UNCHECKED;
    if (why)
        strCopy(why, why_size, done ? v->why : "");
    pthread_mutex_unlock(&g_ck.lock);
    return done;
}

void checkerRetry(void)
{
    pthread_mutex_lock(&g_ck.lock);
    bool any = false;
    for (int i = 0; i < g_ck.count; i++)
        if (g_ck.items[i].done && g_ck.items[i].verdict == COMPAT_UNCHECKED &&
            strstr(g_ck.items[i].why, "couldn't be checked")) {
            g_ck.items[i].done = false;
            any = true;
        }
#ifdef KAIMODS_PREVIEW
    pthread_mutex_unlock(&g_ck.lock);
    if (any)
        wake();
#else
    if (any)
        wake();
    pthread_mutex_unlock(&g_ck.lock);
#endif
}

unsigned checkerChanges(void)
{
    pthread_mutex_lock(&g_ck.lock);
    unsigned n = g_ck.changes;
    pthread_mutex_unlock(&g_ck.lock);
    return n;
}

void checkerStop(void)
{
#ifndef KAIMODS_PREVIEW
    pthread_mutex_lock(&g_ck.lock);
    bool started = g_ck.started;
    g_ck.quit = true;
    g_ck.cancel = true;
    pthread_cond_signal(&g_ck.cond);
    pthread_mutex_unlock(&g_ck.lock);
    if (started)
        pthread_join(g_ck.thread, NULL);
    g_ck.started = false;
    g_ck.quit = false;
#endif
    pthread_mutex_lock(&g_ck.lock);
    free(g_ck.items);
    g_ck.items = NULL;
    g_ck.count = 0;
    pthread_mutex_unlock(&g_ck.lock);
}
