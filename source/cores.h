// Background work on the console's other CPU cores.
//
// A thread made with pthread_create runs on the core of the thread that made
// it, and Horizon doesn't share a core between busy threads of one priority:
// a worker unpacking a mod, building it or decoding pictures held the screen's
// thread back until it waited on something (a file, the network). Each
// background thread that does that work (building mods, reading the mod list,
// USB) moves itself off the screen's core when it starts, to the other cores
// KaiMods may use (one each in turn, free to move among them). Threads that use
// the network stay: on the Switch 2, name lookups failed from the other cores.
#pragma once

// Once, from the main (screen) thread, before any background thread starts:
// notes the screen's core and the cores the process may use (logged).
void coresInit(void);
// At the start of a background thread. Does nothing when the process has only
// the screen's core, or off the console.
void coresMoveWorker(void);
