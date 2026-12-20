// The DRAGON BALL FighterZ mod library (libpn_mod_dbfz.so): the game at the picture's shape (dbfz_aspect.c), behind the observation gate of that game's
// patches.tsv. The host opens it only when the loaded modules name its gate (dm/host/hle_mod.c); it reaches the host only through the table dm_mod_init is
// given (dm/host/dm_mod.h).
#pragma once
#include "dm_mod.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The gate number of the game's patches.tsv rows (0x25, and 0x125 with the parameter 1), pinned in peanuts/obs-gates.tsv: a pack keeps the numbers it was rewritten with
enum { OBS_DBFZ_RES = 37 };

extern const dm_mod_host_t *dbfz_host;   // mod_dbfz.c (the tests give their own)
#define LOG(...) dbfz_host->log(__VA_ARGS__)
#define dm_main_build() dbfz_host->main_build()
#define vka_frame() dbfz_host->frame()

int dbfz_aspect_attach(void);    // dbfz_aspect.c: its gate (0, or -1 when the host refused it)
