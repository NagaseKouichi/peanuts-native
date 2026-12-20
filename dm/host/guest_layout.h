// The guest block's alias region size (hle_svc.c mem_init_once). Horizon gives a process with a 39-bit address space a 64 GB alias region; games size their own reservations
// for it (Monolith's 60 GB malloc region, the nu:: engine's 62 GB one, Snowdrop's three 4 GB ranges). The host gives a game whose profile states that type (address_space 39, the
// NPDM's address space type) the same size, reserved without commit: only address space grows, the application pool still bounds what is mapped (mem_map_limit), and the heap
// and stack regions stay as the profile has them (the block grows by the difference). A profile without the key keeps its own mem_alias, as before. iOS keeps the profile's size
// (a single reservation there is at most about 6 GB). DM_ALIAS_SIZE=<bytes> sets the size for one run over both, on every platform (at least 256 MB, whole host pages).
// Pure, so that the unit test (tests/t_guest_layout.c) checks it without a game or a platform
#pragma once
#include <stdint.h>
#include <stdlib.h>

#define GL_SWITCH_ALIAS_39 UINT64_C(0x1000000000)   // Horizon's alias region in a 39-bit address space: 64 GB
#define GL_ALIAS_MIN UINT64_C(0x10000000)           // DM_ALIAS_SIZE's floor, 256 MB

enum { GL_PROFILE, GL_SWITCH, GL_ENV, GL_BAD_ENV };   // where the size comes from (GL_BAD_ENV: DM_ALIAS_SIZE is not a size the host can use; the caller stops)
typedef struct { uint64_t alias, reserve; int from; } guest_alias_t;

// reserve / profile_alias: the profile's mem_reserve and mem_alias; as_bits: its address_space (0 = not stated); ios: the platform keeps the profile's size; env: DM_ALIAS_SIZE
// (NULL or empty: not set); pg: the host page size. Returns the alias region's size, the block's size (reserve less the profile's alias plus the one chosen) and where it came from
static inline guest_alias_t guest_alias(uint64_t reserve, uint64_t profile_alias, unsigned as_bits, int ios, const char *env, uint64_t pg) {
    guest_alias_t r = {profile_alias, reserve, GL_PROFILE};
    if (env && *env) {
        uint64_t v = (uint64_t)strtoull(env, NULL, 0);
        if (v < GL_ALIAS_MIN || (v & (pg - 1))) { r.from = GL_BAD_ENV; return r; }
        r.alias = v; r.from = GL_ENV;
    } else if (!ios && as_bits == 39 && profile_alias < GL_SWITCH_ALIAS_39) {
        r.alias = GL_SWITCH_ALIAS_39; r.from = GL_SWITCH;
    }
    r.reserve = reserve - profile_alias + r.alias;
    return r;
}

// SDK 0.12.17 constructs the stack allocator at resource manager + 0x40 in nnosInitialize. Its byte range is
// [0x8000000, 0x80000000) with four guard pages added to the stored end. Only take that initialized layout in writable data.
static inline uint64_t *guest_legacy_stack(uint8_t *base, size_t data_off, size_t key_page_off, const void *resource) {
    if ((uintptr_t)resource < (uintptr_t)base || (uintptr_t)resource % _Alignof(uint64_t)) return NULL;
    size_t off = (uintptr_t)resource - (uintptr_t)base;
    const size_t stack_off = 0x40;
    if (off < data_off || off > key_page_off || key_page_off - off < stack_off + 4 * sizeof(uint64_t)) return NULL;
    uint64_t *stack = (uint64_t *)(base + off + stack_off);
    return stack[1] == 0x8000 && stack[2] == 0x80004 && stack[3] == 4 ? stack : NULL;
}
