#include "ini.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "util.h"

#define INI_FILE_MAX (64 * 1024)

static void unescape(char *s)
{
    char *w = s;
    for (const char *r = s; *r; r++) {
        if (r[0] == '\\' && r[1] == 'n') {
            *w++ = '\n';
            r++;
        } else {
            *w++ = *r;
        }
    }
    *w = '\0';
}

void iniParse(Ini *ini, const char *text)
{
    memset(ini, 0, sizeof(*ini));
    if (!text)
        return;
    const char *p = text;
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF)
        p += 3;  // A UTF-8 byte order mark.
    while (*p) {
        const char *end = strchr(p, '\n');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        char line[INI_KEY_MAX + INI_VALUE_MAX + 8];
        if (len >= sizeof(line))
            len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        strTrim(line);
        char *eq = strchr(line, '=');
        if (line[0] && line[0] != '#' && line[0] != ';' && line[0] != '[' && eq) {
            *eq = '\0';
            char *key = strTrim(line);
            char *value = strTrim(eq + 1);
            unescape(value);
            if (key[0])
                iniSet(ini, key, value);
        }
        if (!end)
            break;
        p = end + 1;
    }
}

bool iniLoad(Ini *ini, const char *path)
{
    char *text = fileRead(path, INI_FILE_MAX, NULL);
    iniParse(ini, text);
    bool ok = text != NULL;
    free(text);
    return ok;
}

const char *iniGet(const Ini *ini, const char *key)
{
    for (int i = 0; i < ini->count; i++)
        if (!strcasecmp(ini->keys[i], key))
            return ini->values[i];
    return "";
}

long long iniGetInt(const Ini *ini, const char *key, long long fallback)
{
    const char *v = iniGet(ini, key);
    if (!v[0])
        return fallback;
    char *end = NULL;
    long long n = strtoll(v, &end, 0);
    return end && *end == '\0' ? n : fallback;
}

void iniSet(Ini *ini, const char *key, const char *value)
{
    for (int i = 0; i < ini->count; i++) {
        if (!strcasecmp(ini->keys[i], key)) {
            strCopy(ini->values[i], INI_VALUE_MAX, value);
            return;
        }
    }
    if (ini->count == INI_MAX_KEYS)
        return;
    strCopy(ini->keys[ini->count], INI_KEY_MAX, key);
    strCopy(ini->values[ini->count], INI_VALUE_MAX, value);
    ini->count++;
}

bool iniSave(const Ini *ini, const char *path)
{
    size_t cap = (size_t)ini->count * (INI_KEY_MAX + INI_VALUE_MAX * 2 + 4) + 1;
    char *text = malloc(cap);
    if (!text)
        return false;
    size_t at = 0;
    for (int i = 0; i < ini->count; i++) {
        at += (size_t)snprintf(text + at, cap - at, "%s=", ini->keys[i]);
        for (const char *v = ini->values[i]; *v && at + 3 < cap; v++) {
            if (*v == '\n') {
                text[at++] = '\\';
                text[at++] = 'n';
            } else if (*v != '\r') {
                text[at++] = *v;
            }
        }
        text[at++] = '\n';
    }
    bool ok = fileWrite(path, text, at);
    free(text);
    return ok;
}
