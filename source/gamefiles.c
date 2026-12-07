#include "gamefiles.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

#define LIST_MAX (64 * 1024 * 1024)

static int comparePaths(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static int compareDirs(const void *a, const void *b)
{
    const GameDir *x = a, *y = b;
    int n = x->len < y->len ? x->len : y->len;
    int c = memcmp(x->p, y->p, (size_t)n);
    return c ? c : x->len - y->len;
}

bool gameFilesLoad(const char *list_path, const char *version, GameFiles *out)
{
    memset(out, 0, sizeof(*out));
    size_t size = 0;
    char *text = fileRead(list_path, LIST_MAX, &size);
    if (!text)
        return false;
    int lines = 1;
    for (size_t i = 0; i < size; i++) {
        text[i] = (char)tolower((unsigned char)text[i]);
        lines += text[i] == '\n';
    }
    char **paths = malloc((size_t)lines * sizeof(char *));
    if (!paths) {
        free(text);
        return false;
    }
    int count = 0, refs = 0;
    for (char *line = text; line && *line;) {
        char *next = strchr(line, '\n');
        if (next)
            *next++ = '\0';
        size_t n = strlen(line);
        if (n && line[n - 1] == '\r')
            line[--n] = '\0';
        char *tab = line[0] != '#' ? strchr(line, '\t') : NULL;
        if (tab) {
            char *path = tab + 1;
            while (*path == '/')
                path++;
            if (*path) {
                paths[count++] = path;
                for (char *p = path; *p; p++)
                    refs += *p == '/';
            }
        }
        line = next;
    }
    if (!count) {
        free(paths);
        free(text);
        return false;
    }
    qsort(paths, (size_t)count, sizeof(char *), comparePaths);
    GameDir *dirs = malloc((size_t)(refs ? refs : 1) * sizeof(GameDir));
    if (!dirs) {
        free(paths);
        free(text);
        return false;
    }
    int dir_count = 0;
    for (int i = 0; i < count; i++)
        for (char *p = paths[i]; *p; p++)
            if (*p == '/')
                dirs[dir_count++] = (GameDir){paths[i], (int)(p - paths[i])};
    qsort(dirs, (size_t)dir_count, sizeof(GameDir), compareDirs);
    int kept = 0;
    for (int i = 0; i < dir_count; i++)
        if (!kept || compareDirs(&dirs[kept - 1], &dirs[i]) != 0)
            dirs[kept++] = dirs[i];
    out->text = text;
    out->paths = paths;
    out->count = count;
    out->dirs = dirs;
    out->dir_count = kept;
    strCopy(out->version, sizeof(out->version), version ? version : "");
    return true;
}

void gameFilesFree(GameFiles *f)
{
    free(f->dirs);
    free(f->paths);
    free(f->text);
    memset(f, 0, sizeof(*f));
}

// The path lower-cased, without leading or trailing '/'.
static bool normal(const char *in, char *out, size_t size)
{
    while (*in == '/')
        in++;
    size_t n = strlen(in);
    while (n && in[n - 1] == '/')
        n--;
    if (!n || n >= size)
        return false;
    for (size_t i = 0; i < n; i++)
        out[i] = in[i] == '\\' ? '/' : (char)tolower((unsigned char)in[i]);
    out[n] = '\0';
    return true;
}

bool gameFilesHas(const GameFiles *f, const char *path)
{
    char key[KM_PATH_MAX];
    if (!f || !f->count || !normal(path, key, sizeof(key)))
        return false;
    const char *k = key;
    return bsearch(&k, f->paths, (size_t)f->count, sizeof(char *), comparePaths) != NULL;
}

bool gameFilesHasDir(const GameFiles *f, const char *dir)
{
    char key[KM_PATH_MAX];
    if (!f || !f->dir_count || !normal(dir, key, sizeof(key)))
        return false;
    GameDir k = {key, (int)strlen(key)};
    return bsearch(&k, f->dirs, (size_t)f->dir_count, sizeof(GameDir), compareDirs) != NULL;
}

const GameFiles *gameFilesKeep(GameFilesKeep *k, const char *list_path, const char *version)
{
    if (!list_path || !list_path[0])
        return NULL;
    if (!version)
        version = "";
    if (!k->tried || strcmp(k->path, list_path) || strcmp(k->version, version)) {
        gameFilesKeepFree(k);
        k->tried = true;
        strCopy(k->path, sizeof(k->path), list_path);
        strCopy(k->version, sizeof(k->version), version);
        k->ok = gameFilesLoad(list_path, version, &k->files);
    }
    return k->ok ? &k->files : NULL;
}

void gameFilesKeepFree(GameFilesKeep *k)
{
    if (k->ok)
        gameFilesFree(&k->files);
    memset(k, 0, sizeof(*k));
}
