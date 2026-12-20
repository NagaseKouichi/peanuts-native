// A submitted command handle that names no record is left out of the submission, in order, and a JUMP / CALL target that names none is not followed
// (dm/gfx/vk_android/vka_cmdhandle.h; vka_worker.c mtl_sub_commit and fence_syncs, vka_exec.c exec). Assassin's Creed Revelations once submitted a handle of value 1, and the
// host stopped with SIGSEGV at 0x1 in fence_syncs
#include <stdio.h>
#include <stdint.h>
#include "../../gfx/vk_android/vka_cmdhandle.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// The guest's memory here: one region of 4 pages whose third page it has not mapped (the alias region's bitmap in hle_svc.c)
static _Alignas(4096) uint8_t region[4 * 4096];
uint64_t dm_guest_unmapped(uintptr_t a, size_t n) {
    uintptr_t lo = (uintptr_t)region, hole = lo + 2 * 4096;
    if (a + n <= lo || a >= lo + sizeof region) return 0;   // outside the guest's regions: mapped
    return a < hole + 4096 && a + n > hole;
}

int main(void) {
    uint64_t host_seg[4] = {0};   // a segment the host lent (malloc'd memory, outside the guest's regions)
    const uint8_t *rec0 = region, *rec1 = region + 4096 + 64, *lent = (const uint8_t *)host_seg;
    CHECK(!vka_cmd_bad(rec0) && !vka_cmd_bad(rec1), "a record in mapped command memory was taken for no record");
    CHECK(!vka_cmd_bad(lent), "a record in a segment the host lent was taken for no record");
    CHECK(vka_cmd_bad((const void *)(uintptr_t)1), "the handle of value 1 (Revelations) was taken for a record");
    CHECK(vka_cmd_bad(NULL), "a null handle was taken for a record");
    CHECK(vka_cmd_bad((const void *)(uintptr_t)0xff8), "an aligned value in the zero page was taken for a record");
    CHECK(vka_cmd_bad(rec1 + 4), "a handle that is not 8-byte aligned was taken for a record");
    CHECK(vka_cmd_bad(region + 2 * 4096 + 8), "a handle in a page the guest has not mapped was taken for a record");

    // A submission of 6 handles: the 2nd is 1, the 4th in the page the guest has not mapped
    const uint8_t *h[6] = {rec0, (const uint8_t *)(uintptr_t)1, rec1, region + 2 * 4096 + 16, lent, rec0};
    int bad = -1, bi = -2; const uint8_t *bv = NULL;
    int n = vka_cmd_keep(h, 6, &bad, &bi, &bv);
    CHECK(n == 4, "kept %d handles, not 4", n);
    CHECK(bad == 2, "left out %d handles, not 2", bad);
    CHECK(bi == 1 && bv == (const uint8_t *)(uintptr_t)1, "the first handle left out is %d (%p), not 1 (0x1)", bi, (const void *)bv);
    CHECK(h[0] == rec0 && h[1] == rec1 && h[2] == lent && h[3] == rec0, "the handles kept are not the good ones in their order");

    const uint8_t *g[2] = {rec0, rec1};
    n = vka_cmd_keep(g, 2, &bad, &bi, &bv);
    CHECK(n == 2 && bad == 0 && bi == -1 && bv == NULL, "a submission of good handles changed (kept %d, left out %d, first %d)", n, bad, bi);
    n = vka_cmd_keep(g, 0, &bad, &bi, &bv);
    CHECK(n == 0 && bad == 0 && bi == -1, "an empty submission changed");
    printf("%s: %s\n", __FILE__, fails ? "FAILED" : "ok");
    return fails != 0;
}
