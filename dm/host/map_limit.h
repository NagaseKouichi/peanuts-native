// The map limit (hle_svc.c SetHeapSize, MapPhysicalMemory, GetInfo): a map that would take the process past the application pool fails with ResultLimitReached, as on
// Horizon, so an SDK that keeps freed pages mapped gives them back (Pokémon Legends: Z-A's startup probe). Which pool: a profile's app_pool below the Switch's own 3285 MiB
// was chosen for address room (a 1 GB pool keeps StandardAllocator's region and Unity's own regions inside the 4.375 GB alias region of the 5 GB block), not because the
// game uses less: Unity 2022 maps past such a pool (Cult of the Lamb and Castlevania: Belmont's Curse up to 1.76 GB against 1 GB), and with the limit at that pool its
// allocator crashed on the refused map. So the profile's pool is what the game is told (GetInfo's totals, which size StandardAllocator), and the limit is the pool the
// console enforces: the larger of the profile's and the Switch's. The game can map no more than on the console, and a probe sized from the reported total still finds
// the limit. iOS keeps the profile's pool (a phone with less memory to spare and a block of about 6 GB). Profiles at the Switch's pool see no change.
// The profile key mem_map_limit off still turns the limit off; DM_MEM_MAP_LIMIT=0 / 1 / 2 (off / the profile's pool / the Switch's) wins for one run.
// Pure, so that the unit test (tests/t_map_limit.c) checks it without a game or a platform
#pragma once
#include <stdint.h>
#include <stdlib.h>

#ifndef DM_SWITCH_APP_POOL
#define DM_SWITCH_APP_POOL UINT64_C(0xCD500000)   // the application pool of a 4 GB Switch (3285 MiB), game.py's app_pool default
#endif

enum { ML_OFF, ML_PROFILE, ML_SWITCH };   // no limit; the limit at the profile's app_pool (before 0.1.11); at the larger of it and the Switch's pool
enum { ML_FROM_HOST, ML_FROM_PROFILE, ML_FROM_ENV };

// profile_on: the profile's mem_map_limit (1 on, the default; 0 off); env: DM_MEM_MAP_LIMIT (NULL or empty: not set; 0, 1 or 2, anything else is not set); ios: the
// platform keeps the profile's pool. *from (may be NULL): which decided
static inline int map_limit_mode(int profile_on, const char *env, int ios, int *from) {
    int m, f;
    if (env && (env[0] == '0' || env[0] == '1' || env[0] == '2') && !env[1]) { m = env[0] - '0'; f = ML_FROM_ENV; }
    else if (!profile_on) { m = ML_OFF; f = ML_FROM_PROFILE; }
    else { m = ios ? ML_PROFILE : ML_SWITCH; f = ML_FROM_HOST; }
    if (from) *from = f;
    return m;
}
// The pool the limit counts against (mode ML_OFF: the profile's, which the lift of GetInfo's reported total still uses)
static inline uint64_t map_limit_pool(int mode, uint64_t app_pool) {
    return mode == ML_SWITCH && app_pool < DM_SWITCH_APP_POOL ? DM_SWITCH_APP_POOL : app_pool;
}
// The total GetInfo reports after a memory read (hle_svc.c GetInfo TotalMemorySize): rt the total reported so far, used the used memory this read reports, margin
// REP_LIFT_MARGIN (64 MiB), app_pool the profile's, limit_pool the limit's (map_limit_pool). A reported total below the profile's pool (DM_APP_POOL_MB)
// is lifted to the profile's pool when used memory comes within the margin of it, as before 0.1.11: a game that sizes its heap as total - used (Pokémon
// Brilliant Diamond, Fire Emblem Engage, Super Mario RPG, Chained Echoes) and SetHeapSize, which still refuses past the profile's pool, see the pool they always saw.
// Only used memory strictly past the profile's pool, which only the larger limit allows (Unity 2022's alias maps), lifts the total to the limit's pool
static inline uint64_t map_limit_lift(uint64_t rt, uint64_t used, uint64_t margin, uint64_t app_pool, uint64_t limit_pool) {
    if (rt < app_pool && used + margin > rt) rt = app_pool;
    if (rt < limit_pool && used > app_pool) rt = limit_pool;
    return rt;
}
