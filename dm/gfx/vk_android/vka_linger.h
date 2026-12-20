// PEANUTS: whether a texture object's image outlives the object (vka_tex.c linger_keep, "a GPU-drawn image outlives its texture object for two frames")
// A finalized texture object's image lingers for two frames so a texture of the same storage and shape initialized again takes it over: on the Switch the storage keeps
// its bytes. Before, only an image the GPU had already drawn (gpu_owned) lingered. The game thread runs ahead of the replay: Cult of the Lamb (issue #1499) finalizes and
// initializes again its dynamic-resolution scene targets in the frame that draws them, before the replay has recorded those draws, so the image was not GPU-drawn yet, went
// with its object, and the texture made again got a new, empty image: the scene read black for that frame (a one-frame black flash, the HUD still there).
// fresh: an image whose content is the GPU's (made ST_ZERO: a render target or copy destination) that was used this frame or the last lingers too
#pragma once
#include <stdint.h>
static inline int vkln_keep(int on, int has_mem, int gpu_owned, int refs, int lingering, int fresh, int gpu_content, uint64_t cur_frame, uint64_t last_frame) {
    if (!on || !has_mem || refs != 1 || lingering) return 0;
    if (gpu_owned) return 1;
    return fresh && gpu_content && last_frame && cur_frame <= last_frame + 1;
}
