// Which finalized texture object's image lingers (dm/gfx/vk_android/vka_linger.h, vka_tex.c linger_keep): Cult of the Lamb (issue #1499) finalizes and initializes
// again its scene targets in the frame that draws them, before the replay has drawn them; the image went and the scene read black for a frame
#include <stdio.h>
#include "../../gfx/vk_android/vka_linger.h"
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
int main(void) {
    CHECK(vkln_keep(1, 1, 1, 1, 0, 1, 1, 500, 100), "a GPU-drawn image lingers, however long ago it was used");
    CHECK(vkln_keep(1, 1, 0, 1, 0, 1, 1, 8258, 8258), "a render target used this frame, not drawn by the replay yet, lingers (the black flash)");
    CHECK(vkln_keep(1, 1, 0, 1, 0, 1, 1, 8259, 8258), "used the frame before: lingers");
    CHECK(!vkln_keep(1, 1, 0, 1, 0, 1, 1, 8260, 8258), "not drawn and unused for two frames: goes");
    CHECK(!vkln_keep(1, 1, 0, 1, 0, 1, 0, 8258, 8258), "content from the storage (not the GPU's): goes, the storage makes it again");
    CHECK(!vkln_keep(1, 1, 0, 1, 0, 0, 1, 8258, 8258), "DM_VK_TEX_LINGER_FRESH=0: only GPU-drawn images, as before");
    CHECK(!vkln_keep(1, 1, 0, 1, 0, 1, 1, 8258, 0), "never used: goes");
    CHECK(!vkln_keep(0, 1, 1, 1, 0, 1, 1, 8258, 8258), "DM_VK_TEX_LINGER=0: nothing lingers");
    CHECK(!vkln_keep(1, 0, 1, 1, 0, 1, 1, 8258, 8258), "no storage: goes");
    CHECK(!vkln_keep(1, 1, 1, 2, 0, 1, 1, 8258, 8258), "another texture still holds it: not this object's to keep");
    CHECK(!vkln_keep(1, 1, 1, 1, 1, 1, 1, 8258, 8258), "already lingering");
    printf("%s\n", fails ? "FAILED" : "ok"); return fails != 0;
}
