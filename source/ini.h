// mod.ini and the app's small settings files: "key=value" lines. Lines that
// start with '#' or ';', blank lines and [sections] are skipped. In a value,
// "\n" stands for a line break.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define INI_MAX_KEYS 48
#define INI_KEY_MAX 32
#define INI_VALUE_MAX 1024

typedef struct {
    int count;
    char keys[INI_MAX_KEYS][INI_KEY_MAX];
    char values[INI_MAX_KEYS][INI_VALUE_MAX];
} Ini;

void iniParse(Ini *ini, const char *text);
bool iniLoad(Ini *ini, const char *path);
// "" if the key isn't there.
const char *iniGet(const Ini *ini, const char *key);
long long iniGetInt(const Ini *ini, const char *key, long long fallback);
// Adds or replaces.
void iniSet(Ini *ini, const char *key, const char *value);
bool iniSave(const Ini *ini, const char *path);
