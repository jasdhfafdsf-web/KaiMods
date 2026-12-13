#include "select.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int lower(int c) { return tolower((unsigned char)c); }

static bool globMatch(const char* p, const char* s) {
    // Iterative matcher with single-star backtracking.
    const char* star = NULL;
    const char* resume = NULL;
    while (*s) {
        if (*p == '*') {
            star = p++;
            resume = s;
        } else if (*p == '?' || (*p && lower(*p) == lower(*s))) {
            p++;
            s++;
        } else if (star) {
            p = star + 1;
            s = ++resume;
        } else {
            return false;
        }
    }
    while (*p == '*') p++;
    return *p == '\0';
}

bool selectMatch(const char* pattern, const char* path) {
    size_t length = strlen(pattern);
    if (length && pattern[length - 1] == '/') {
        // Folder: everything below it.
        if (strlen(path) < length) return false;
        for (size_t i = 0; i < length; i++)
            if (lower(pattern[i]) != lower(path[i])) return false;
        return true;
    }
    return globMatch(pattern, path);
}

void selectParseWant(const char* text, WantList* out) {
    out->count = 0;
    // A byte-order mark (Notepad, PowerShell) isn't part of the first line.
    if (text && !strncmp(text, "\xEF\xBB\xBF", 3)) text += 3;
    while (text && *text && out->count < SELECT_MAX_PATTERNS) {
        const char* end = strchr(text, '\n');
        size_t length = end ? (size_t)(end - text) : strlen(text);
        const char* line = text;
        text = end ? end + 1 : text + length;
        while (length && (line[0] == ' ' || line[0] == '\t')) { line++; length--; }
        while (length && (line[length - 1] == '\r' || line[length - 1] == ' ' ||
                          line[length - 1] == '\t')) length--;
        if (!length || line[0] == '#') continue;
        char* pattern = out->patterns[out->count];
        size_t at = 0;
        if (line[0] != '/') pattern[at++] = '/';
        if (length > SELECT_PATTERN_SIZE - 1 - at) continue;  // too long: skipped
        memcpy(pattern + at, line, length);
        pattern[at + length] = '\0';
        // Windows-style separators become '/'.
        for (char* c = pattern; *c; c++) if (*c == '\\') *c = '/';
        out->count++;
    }
}

bool selectWanted(const WantList* want, const char* path) {
    for (int i = 0; i < want->count; i++)
        if (selectMatch(want->patterns[i], path)) return true;
    return false;
}

static bool hasPattern(const WantList* want, const char* pattern) {
    for (int i = 0; i < want->count; i++) {
        const char *a = want->patterns[i], *b = pattern;
        while (*a && lower(*a) == lower(*b)) { a++; b++; }
        if (!*a && !*b) return true;
    }
    return false;
}

int selectFromInput(const char* input, WantList* out) {
    int added = 0;
    while (input && *input) {
        size_t length = strcspn(input, ",;\n\r");
        const char* token = input;
        input += length;
        if (*input) input++;
        while (length && (*token == ' ' || *token == '\t')) { token++; length--; }
        while (length && (token[length - 1] == ' ' || token[length - 1] == '\t')) length--;
        if (!length || length > SELECT_PATTERN_SIZE - 8 || out->count >= SELECT_MAX_PATTERNS) continue;
        char word[SELECT_PATTERN_SIZE], pattern[SELECT_PATTERN_SIZE];
        memcpy(word, token, length);
        word[length] = '\0';
        for (char* c = word; *c; c++) if (*c == '\\') *c = '/';
        if (strchr(word, '/'))
            snprintf(pattern, sizeof(pattern), "%s%s", word[0] == '/' ? "" : "/", word);
        else if (strpbrk(word, "*?"))
            snprintf(pattern, sizeof(pattern), "/*%s", word);
        else
            snprintf(pattern, sizeof(pattern), "/*%s*", word);
        if (hasPattern(out, pattern)) continue;
        memcpy(out->patterns[out->count++], pattern, strlen(pattern) + 1);
        added++;
    }
    return added;
}

int selectCountList(const WantList* want, const char* list_text, long long* bytes) {
    int count = 0;
    long long total = 0;
    const char* line = list_text;
    while (line && *line) {
        const char* end = strchr(line, '\n');
        size_t length = end ? (size_t)(end - line) : strlen(line);
        const char* tab = memchr(line, '\t', length);
        if (line[0] != '#' && tab) {
            char path[SELECT_PATTERN_SIZE];
            size_t n = length - (size_t)(tab + 1 - line);
            while (n && tab[n] == '\r') n--;  // tab[n] is the line's last byte.
            if (n && n < sizeof(path)) {
                memcpy(path, tab + 1, n);
                path[n] = '\0';
                if (selectWanted(want, path)) {
                    count++;
                    total += strtoll(line, NULL, 10);
                }
            }
        }
        line = end ? end + 1 : NULL;
    }
    if (bytes) *bytes = total;
    return count;
}

static bool endsWithNoCase(const char* s, const char* suffix) {
    size_t a = strlen(s), b = strlen(suffix);
    if (a < b) return false;
    for (size_t i = 0; i < b; i++)
        if (lower(s[a - b + i]) != lower(suffix[i])) return false;
    return true;
}

bool selectDefault(const char* path, int64_t size) {
    const char* name = strrchr(path, '/');
    name = name ? name + 1 : path;
    char lowered[16];
    size_t n = strlen(name);
    if (n == strlen("regulation.bin")) {
        for (size_t i = 0; i <= n; i++) lowered[i] = (char)lower(name[i]);
        if (!strcmp(lowered, "regulation.bin")) return true;
    }
    if ((endsWithNoCase(name, ".bhd") || endsWithNoCase(name, ".bhd5")) &&
        size <= SELECT_HEADER_CAP)
        return true;
    // Nintendo games' size tables and zstd dictionaries (Tears of the Kingdom):
    // mods that change files need them.
    if ((endsWithNoCase(name, ".rsizetable.zs") || endsWithNoCase(name, ".rsizetable") ||
         endsWithNoCase(name, "zsdic.pack.zs")) &&
        size <= SELECT_HEADER_CAP)
        return true;
    // Root-level file: no '/' after the leading one.
    if (strchr(path + 1, '/') == NULL && size <= SELECT_ROOT_CAP) return true;
    return false;
}

// ---- Picking from the list

static int compareNoCase(const char* a, const char* b) {
    for (;; a++, b++) {
        int d = lower(*a) - lower(*b);
        if (d || !*a) return d;
    }
}

static int compareEntries(const void* a, const void* b) {
    const SelectEntry* x = a;
    const SelectEntry* y = b;
    if (x->folder != y->folder) return x->folder ? -1 : 1;
    int d = compareNoCase(x->name, y->name);
    return d ? d : strcmp(x->name, y->name);
}

int selectListFolder(const char* list_text, const char* folder, SelectEntry* out, int max, int* total) {
    size_t prefix = strlen(folder);
    int count = 0, all = 0, last_folder = -1;
    const char* dropped = NULL;  // The last folder there was no room for (counted once).
    size_t dropped_n = 0;
    const char* line = list_text;
    while (line && *line) {
        const char* end = strchr(line, '\n');
        size_t length = end ? (size_t)(end - line) : strlen(line);
        const char* tab = memchr(line, '\t', length);
        if (line[0] != '#' && tab) {
            const char* path = tab + 1;
            size_t n = length - (size_t)(path - line);
            while (n && path[n - 1] == '\r') n--;
            if (n > prefix && !strncmp(path, folder, prefix)) {
                const char* rest = path + prefix;
                size_t rest_n = n - prefix;
                const char* slash = memchr(rest, '/', rest_n);
                size_t name_n = slash ? (size_t)(slash - rest) : rest_n;
                long long size = strtoll(line, NULL, 10);
                if (name_n && name_n < SELECT_NAME_SIZE) {
                    int at = -1;
                    if (slash) {  // A folder: the last one seen first (the list goes folder by folder).
                        if (last_folder >= 0 && !strncmp(out[last_folder].name, rest, name_n) &&
                            !out[last_folder].name[name_n])
                            at = last_folder;
                        for (int i = 0; at < 0 && i < count; i++)
                            if (out[i].folder && !strncmp(out[i].name, rest, name_n) && !out[i].name[name_n]) at = i;
                    }
                    bool counted = at < 0 && slash && dropped && dropped_n == name_n &&
                                   !strncmp(dropped, rest, name_n);  // No room for it, counted already.
                    if (at < 0 && !counted) {
                        all++;
                        if (count >= max && slash) {
                            dropped = rest;
                            dropped_n = name_n;
                        }
                        if (count < max) {
                            at = count++;
                            memcpy(out[at].name, rest, name_n);
                            out[at].name[name_n] = '\0';
                            out[at].folder = slash != NULL;
                            out[at].files = 0;
                            out[at].bytes = 0;
                        }
                    }
                    if (at >= 0) {
                        out[at].files++;
                        out[at].bytes += size;
                        if (slash) last_folder = at;
                    }
                }
            }
        }
        line = end ? end + 1 : NULL;
    }
    qsort(out, (size_t)count, sizeof(*out), compareEntries);
    if (total) *total = all;
    return count;
}

static bool startsNoCase(const char* s, const char* prefix) {
    for (; *prefix; s++, prefix++)
        if (lower(*s) != lower(*prefix)) return false;
    return true;
}

bool selectToggle(WantList* want, const char* path) {
    size_t n = strlen(path);
    if (!n || path[0] != '/' || n >= SELECT_PATTERN_SIZE) return false;
    for (int i = 0; i < want->count; i++) {
        if (!compareNoCase(want->patterns[i], path)) {  // Picked: unpicked.
            memmove(want->patterns[i], want->patterns[i + 1], (size_t)(want->count - i - 1) * SELECT_PATTERN_SIZE);
            want->count--;
            return false;
        }
    }
    if (path[n - 1] == '/') {  // A folder: what's picked inside it goes (the folder has it all).
        for (int i = 0; i < want->count;) {
            if (startsNoCase(want->patterns[i], path) && !strpbrk(want->patterns[i], "*?")) {
                memmove(want->patterns[i], want->patterns[i + 1],
                        (size_t)(want->count - i - 1) * SELECT_PATTERN_SIZE);
                want->count--;
            } else {
                i++;
            }
        }
    }
    if (want->count >= SELECT_MAX_PATTERNS) return false;
    memcpy(want->patterns[want->count++], path, n + 1);
    return true;
}

int selectPicked(const WantList* want, const char* path) {
    int found = 0;
    size_t n = strlen(path);
    for (int i = 0; i < want->count; i++) {
        const char* p = want->patterns[i];
        size_t pn = strlen(p);
        if (pn == n && !compareNoCase(p, path)) return 2;
        if (pn < n && pn && p[pn - 1] == '/' && startsNoCase(path, p) && !strpbrk(p, "*?")) found = 1;
    }
    return found;
}
