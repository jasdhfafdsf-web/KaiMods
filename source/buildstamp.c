#include "buildstamp.h"

#include <stdio.h>
#include <stdlib.h>

const char *kmBuildStamp(void)
{
    static char stamp[24];
    if (!stamp[0]) {
        // __DATE__ is "Dec 12 2026" (a space before one-digit days), __TIME__ "14:25:07".
        const char *date = __DATE__, *time = __TIME__;
        snprintf(stamp, sizeof(stamp), "%.3s %d %.5s", date, atoi(date + 4), time);
    }
    return stamp;
}
