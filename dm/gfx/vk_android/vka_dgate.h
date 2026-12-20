// Default gates (peanuts-docs/development/development.md "Default gates"): a DM_VK_* switch whose default changed keeps the default it had before for a game whose baseline (game.tsv)
// is below the epoch the change came with, so a default flip reaches a game only when its profile takes it. The default gates come from peanuts-docs/reference/env_switches.tsv
// through vka_dgates.h (dm/tools/env_switches.py writes it). vka_env_slow (vka_ctl.c) takes a default gate's old default when the switch is not set (env.txt, the
// launcher, live control), and logs one "[gate]" line for the switch in the run. Not the GPU's gates of vka_dev.c (vka_gate_add).
// Header only, no Vulkan headers: dm/host/tests/t_android_dgate.c tests it.
#ifndef VKA_DGATE_H
#define VKA_DGATE_H
#include <stdio.h>
#include <string.h>
#include "vka_dgates.h"

typedef struct { const char *key; unsigned epoch; double old_default; } vka_dgate;

// The default gate of key that a game at baseline is below, so the game keeps its old default; NULL when the switch has no default gate or the game took it
static inline const vka_dgate *vka_dgate_of(const vka_dgate *t, int n, const char *key, unsigned baseline) {
    for (int i = 0; i < n; i++) if (baseline < t[i].epoch && !strcmp(t[i].key, key)) return &t[i];
    return NULL;
}

#define VKA_DGATE_ROW(k, e, d) {k, e, d},
static const vka_dgate vka_dgates[] = {VKA_DGATES(VKA_DGATE_ROW) {NULL, 0, 0}};   // the last row only keeps the array from being empty
enum { VKA_NDGATES = (int)(sizeof vka_dgates / sizeof vka_dgates[0]) - 1 };

// The log line for a game at baseline that keeps g's old default
static inline void vka_dgate_line(char *b, size_t n, const vka_dgate *g, unsigned baseline) {
    snprintf(b, n, "[gate] %s=%g: its default before epoch %u, which this game's baseline %u has not taken", g->key, g->old_default, g->epoch, baseline);
}
#endif
