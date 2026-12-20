// The DRAGON BALL FighterZ mod library's entry (dm/host/dm_mod.h): the gate it serves, and its init, which keeps the host's table and registers the gate
#include "dbfz.h"

const dm_mod_host_t *dbfz_host;

__attribute__((visibility("default"))) const int dm_mod_gates[] = {OBS_DBFZ_RES, 0};

__attribute__((visibility("default"))) int dm_mod_init(const dm_mod_host_t *host) {
    if (!host || host->abi != DM_MOD_ABI || host->size < sizeof(dm_mod_host_t)) return -1;   // (main_build, frame, vertex_hook and vp_adjust: the table's last fields)
    dbfz_host = host;
    if (dbfz_aspect_attach() != 0) return -1;   // the gate refused: the init fails, so the host says the mod did not load
    return 0;
}
