// When this build was made, as "Dec 12 14:25": tells two builds of one
// version apart (shown at the bottom of the screen, in About and in the log).
// buildstamp.c is compiled again for every build (the build script touches it).
#pragma once

const char *kmBuildStamp(void);
