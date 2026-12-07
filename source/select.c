#include "select.h"

#include <ctype.h>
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
