// How a texture-to-texture copy is done on Vulkan (vka_exec.c copy_t2t)
#ifndef VKA_T2TPATH_H
#define VKA_T2TPATH_H
#include <stdint.h>
enum {
    T2T_COPY = 1,     // vkCmdCopyImage: same size, no mirror, same block size and sample count
    T2T_BLIT,         // vkCmdBlitImage: scaled or mirrored, between formats of one kind
    T2T_DEPTH_DRAW,   // a full-viewport draw that samples the source and writes gl_FragDepth
    T2T_NONE,         // needs a draw the replay has not got: not done
};
// exact: a plain copy is possible; skind, dkind: vka_fmt.kind of the source and destination (0 float / unorm / snorm, 1 uint, 2 sint, 3 depth, 4 stencil, 5 depth-stencil);
// compressed: either is block-compressed; ms: either is multisampled; blit_dst: the destination's VkFormat has VK_FORMAT_FEATURE_BLIT_DST_BIT (optimal tiling).
// A blit into a format without BLIT_DST is invalid, and Vulkan does not require it for depth formats: Adreno 830's system driver has none for D16, D32, D24S8 or D32S8. A depth
// destination is then drawn; a stencil or depth-stencil one is not done (gl_FragDepth writes no stencil), nor is a colour one (no format of the games' needs it so far)
static inline int t2t_path(int exact, int skind, int dkind, int compressed, int ms, int blit_dst) {
    if (exact) return T2T_COPY;
    if (skind == 5 && dkind == 3 && !compressed && !ms) return T2T_DEPTH_DRAW;   // depth-stencil into depth: no copy or blit converts between depth formats; the draw samples the depth plane
    if (skind != dkind || (skind && skind < 3) || compressed || ms) return T2T_NONE;
    if (!blit_dst) return dkind == 3 ? T2T_DEPTH_DRAW : T2T_NONE;
    return T2T_BLIT;
}
// PEANUTS(upstream-candidate): clamp plain vkCmdCopyImage extents to both source and destination mip dimensions.
// NVN clips CopyTextureToTexture to the subresource extents; passing an oversized region to vkCmdCopyImage is undefined
// in Vulkan and overflows out of the destination image on Adreno. Returns 1 when a positive region remains, 0 otherwise.
static inline int t2t_clamp_extent(int sx, int sy, int dx, int dy, int w, int h,
                                   uint32_t sw, uint32_t sh, uint32_t dw, uint32_t dh,
                                   uint32_t *out_w, uint32_t *out_h) {
    if (sx < 0 || sy < 0 || dx < 0 || dy < 0 || w <= 0 || h <= 0) return 0;
    int64_t rw = w, rh = h;
    if (rw > (int64_t)sw - sx) rw = (int64_t)sw - sx;
    if (rw > (int64_t)dw - dx) rw = (int64_t)dw - dx;
    if (rh > (int64_t)sh - sy) rh = (int64_t)sh - sy;
    if (rh > (int64_t)dh - dy) rh = (int64_t)dh - dy;
    if (rw <= 0 || rh <= 0) return 0;
    *out_w = (uint32_t)rw;
    *out_h = (uint32_t)rh;
    return 1;
}
#endif
