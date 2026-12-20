// Mesh draws through compute: whether the replay looks ahead for mesh draws before a draw (vka_exec.c memu_before_draw). Before the game has recorded any mesh draw
// (hle_nvn.c nvn_mesh_recorded) none can be ahead, and the walk only stopped at the next barrier not kept, dispatch or copy: 4 % of the replay thread in Tears of the
// Kingdom, which has none. DM_VK_MESH_SCAN_ALWAYS=1 (live): look ahead anyway, as before. Plain C: dm/host/tests/t_android_memuahead.c
#ifndef VKA_MEMU_AHEAD_H
#define VKA_MEMU_AHEAD_H
static inline int vka_memu_look_ahead(int memu_on, int mesh_recorded, int always) { return memu_on && (mesh_recorded || always); }
#endif
