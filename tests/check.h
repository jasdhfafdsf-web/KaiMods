// A tiny test harness: CHECK keeps going and counts failures.
#pragma once

#include <stdio.h>

extern int g_checks, g_failures;

#define CHECK(cond)                                                                                                  \
    do {                                                                                                             \
        g_checks++;                                                                                                  \
        if (!(cond)) {                                                                                               \
            g_failures++;                                                                                            \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                          \
        }                                                                                                            \
    } while (0)

#define CHECK_STR(a, b)                                                                                              \
    do {                                                                                                             \
        g_checks++;                                                                                                  \
        const char *a_ = (a), *b_ = (b);                                                                             \
        if (strcmp(a_, b_) != 0) {                                                                                   \
            g_failures++;                                                                                            \
            fprintf(stderr, "FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, a_, b_);                           \
        }                                                                                                            \
    } while (0)
