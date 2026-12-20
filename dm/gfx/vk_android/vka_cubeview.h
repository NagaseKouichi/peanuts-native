// PEANUTS(upstream-candidate): a cube view's layer range as Vulkan counts it (vka_tex.c cube_view_layers, used by view_of and storage_subres), free of Vulkan so the
// unit test (dm/host/tests/t_android_cubeview.c) can check it.
#ifndef VKA_CUBEVIEW_H
#define VKA_CUBEVIEW_H
#include <stdint.h>

// NVN's texture view counts a cube view's layers in cubes, as the hardware's texture header does (target CUBEMAP / CUBEMAP_ARRAY with layers 0 + 1 over a six-layer
// texture; "Cube views count their layers in cubes" in peanuts-docs/reference/rendering.md, the rule nvn_mtl.m tex_by_id applies for Metal); Vulkan counts faces (CUBE: 6 layers,
// CUBE_ARRAY: a multiple of 6). Only an explicit count that is not whole cubes of faces is read in cubes (a count of 6, 12, ... stays faces, as for Metal), and only over a
// cube-compatible image whose faces hold that many cubes:
// - a view whose NVN target is a cube: its first layer and count times 6 (1)
// - a view of another target that the shader samples as a cube: the six faces from its first layer, what the cube fetch reads there (2)
// Anything else is left as it was (0). set: the view sets its layers; m0, n: its first layer and count (0: the rest); cube_tgt: its NVN target is CUBEMAP or
// CUBEMAP_ARRAY; shader_cube: the shader declares a cube or cube array; compat: the image is cube-compatible; faces: the image's layers. *a0, *na: the range, set on 1 or 2
static inline int cube_view_range(int set, uint32_t m0, uint32_t n, int cube_tgt, int shader_cube, int compat, uint32_t faces, uint32_t *a0, uint32_t *na) {
    if (!set || !n || n % 6 == 0 || !compat) return 0;
    if (cube_tgt) { if ((uint64_t)(m0 + (uint64_t)n) * 6 > faces) return 0; *a0 = m0 * 6; *na = n * 6; return 1; }
    if (shader_cube && n < 6 && (uint64_t)m0 + 6 <= faces) { *a0 = m0; *na = 6; return 2; }
    return 0;
}
#endif
