// PEANUTS: whether uncompressed SPARSE textures in CPU-accessible plain pools are tracked and whether 2D_ARRAY / SPARSE plain-pool mip copies are mirrored (vka_tex.c storage_mode,
// mirror_mip_storage, vka_tex_mirror_mip), free of Vulkan so the host unit test (dm/host/tests/t_android_sparse_plain.c) can check it.
#ifndef VKA_SPARSE_PLAIN_H
#define VKA_SPARSE_PLAIN_H

// The profile's sparse_plain_all as DM_GAME_SPARSE_PLAIN_ALL (game.py): 0 not set (the replay's default, on for every game since 0.1.11), 1 on, 2 off.
// A profile.bin written before the default changed holds 0 for every game that did not set the key, so it takes the new default too.
enum { VKA_SPARSE_PLAIN_UNSET = 0, VKA_SPARSE_PLAIN_ON = 1, VKA_SPARSE_PLAIN_OFF = 2 };
// The default DM_VK_SPARSE_PLAIN_ALL falls back to (a set DM_VK_SPARSE_PLAIN_ALL=0 / 1 wins over it): on unless the profile says off.
static inline int sparse_plain_all_default(unsigned profile) {
    return profile != VKA_SPARSE_PLAIN_OFF ? 1 : 0;
}

// Whether a SPARSE texture in a CPU-accessible plain pool is tracked from its first use (storage_mode).
// all_on == 0 (sparse_plain_all off, or DM_VK_SPARSE_PLAIN_ALL=0): only block-compressed formats (DRAGON BALL Z: KAKAROT, #298), the default before 0.1.11.
// all_on != 0 (the default): uncompressed formats as well (Borderlands 3's BGRA8 landscape heightmaps / weightmaps, OCTOPATH TRAVELER's terrain heightmaps, #1047).
static inline int sparse_plain_track_format(int comp, int track_on, int all_on) {
    return track_on && (comp || all_on) ? 1 : 0;
}

// Whether a texture target may have its CopyTextureToTexture mip copy mirrored into guest storage (mirror_mip_storage).
// all_on == 0: 2D textures only. all_on != 0 (the default): 2D_ARRAY textures as well (per layer).
static inline int sparse_plain_mirror_target(int is_2d, int is_2d_array, int all_on) {
    return is_2d || (all_on && is_2d_array) ? 1 : 0;
}

// Whether an empty SPARSE plain-pool destination qualifies for mip-copy mirroring without tex_flush_upload (vka_tex_mirror_mip).
// all_on == 0: off (requires registration or prior storage tracking, as before 0.1.11). all_on != 0 (the default): enabled while track_on is set.
static inline int sparse_plain_mirror_dst(int sparse, int track_on, int all_on) {
    return all_on && sparse && track_on ? 1 : 0;
}
#endif
