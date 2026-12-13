#include "cores.h"

#include "log.h"

#ifdef __SWITCH__
#include <switch.h>

static u32 g_screen_core;
static u64 g_mask;
static int g_next;

void coresInit(void)
{
    g_screen_core = svcGetCurrentProcessorNumber();
    u64 mask = 0;
    Result rc = svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
    g_mask = R_SUCCEEDED(rc) ? mask : 0;
    u64 spare = g_mask & ~(1ULL << g_screen_core);
    logLine("cores: screen on core %u, may use mask 0x%llX (0x%08X); background work on %d other core%s", g_screen_core,
            (unsigned long long)g_mask, rc, __builtin_popcountll(spare), __builtin_popcountll(spare) == 1 ? "" : "s");
}

void coresMoveWorker(void)
{
    u64 spare = g_mask & ~(1ULL << g_screen_core);
    if (!spare || svcGetCurrentProcessorNumber() != g_screen_core)
        return;
    // The next spare core in turn is where it starts; it may move among all of them.
    int pick = __atomic_fetch_add(&g_next, 1, __ATOMIC_RELAXED) % __builtin_popcountll(spare), core = -1;
    for (int c = 0; c < 64 && core < 0; c++)
        if ((spare >> c) & 1 && pick-- == 0)
            core = c;
    Result rc = svcSetThreadCoreMask(CUR_THREAD_HANDLE, core, (u32)spare);
    static int failed;
    if (R_FAILED(rc) && !__atomic_exchange_n(&failed, 1, __ATOMIC_RELAXED))
        logLine("cores: a thread couldn't move to core %d (0x%08X): it stays with the screen", core, rc);
}

#else

void coresInit(void)
{
}

void coresMoveWorker(void)
{
}

#endif
