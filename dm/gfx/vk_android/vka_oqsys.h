// PEANUTS: occlusion queries in system memory on a tiler (DM_VK_OQ_SYSMEM, vka_draw.c draw_body, vka_exec.c vka_oq_will_begin). Header only, no Vulkan headers:
// dm/host/tests/t_android_oqsys.c tests it.
// On Adreno 7xx (the sample-count events of CP_EVENT_WRITE7) Turnip's autotuner counts each render pass's samples with its own pair of ZPASS_DONE events around the
// pass, and an occlusion query begun inside the pass puts its pair inside that one. Mesa's current tu_autotune.cc and tu_query_pool.cc add a closing event to each pair
// for that case, "preventing firmware from misbehaving due to nested events"; a Turnip build without that change may read such queries wrong (Batman: Arkham Knight
// read 0 samples for about 9.5 of 10.7 reports a frame, peanuts-docs/reference/rendering.md). Turnip skips the autotuner, and renders in system memory, for a pass in which
// the attachment feedback loop is announced (rp.disable_gmem), so the pass where a query begins announces it once, on the draw that begins the query.
// Whether this is the cause of the zero counts is not established: the switch is off unless set, for an A/B (the counted reports that read 0, DM_VK_STATS).
#ifndef VKA_OQSYS_H
#define VKA_OQSYS_H

enum { VKA_OQS_COLOR = 1, VKA_OQS_DEPTH = 2, VKA_OQS_TURNIP = 18 };   // VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, VK_DRIVER_ID_MESA_TURNIP

// The feedback loop aspect a draw adds for its pass's occlusion query (0: none). mode: DM_VK_OQ_SYSMEM (0 off, 1 on Turnip, 2 on any driver); fb_loop: the device
// announces feedback loops (V.fb_loop); begins: this draw begins an occlusion query (vka_oq_will_begin); done: an earlier draw of the pass announced it already (once
// is enough: the driver keeps the pass out of tile memory); has_color / has_depth: the pass has a colour / depth attachment (the aspect named must be one it has)
static inline unsigned vka_oq_sysmem_aspect(int mode, int driver_id, int fb_loop, int begins, int done, int has_color, int has_depth) {
    if (!(mode == 2 || (mode == 1 && driver_id == VKA_OQS_TURNIP)) || !fb_loop || !begins || done) return 0;
    return has_color ? VKA_OQS_COLOR : has_depth ? VKA_OQS_DEPTH : 0;
}

#endif
