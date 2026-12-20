// A command handle the game submits (nvnQueueSubmitCommands), or a JUMP / CALL target in the records, that cannot be a record. Every handle the host makes is a record
// pointer: nvnCommandBufferEndRecording returns the recording's first record (hle_nvn.c), records are 8-byte aligned (cmd_alloc_keep), and they lie in the game's command memory or
// in a segment the host lent (malloc). A value in the zero page, one that is not 8-byte aligned, or one in memory the guest has not mapped (dm_guest_unmapped) is none, and the
// replay's first read of its header faults: Assassin's Creed Revelations on Qualcomm's driver once submitted a handle of value 1, and the host stopped with SIGSEGV at address 0x1
// in fence_syncs (vka_worker.c). Such a handle is left out of the submission with a red line; a list stops at such a target. This does not prove the other values are records: an
// aligned pointer outside the guest's regions (dm_guest_unmapped knows only the alias region and the heap) still passes. Who wrote the 1 is not known: this keeps the process
// alive, and the list left out also leaves out its fences and signals. Tested by dm/host/tests/t_android_cmdhandle.c
#ifndef VKA_CMDHANDLE_H
#define VKA_CMDHANDLE_H
#include <stddef.h>
#include <stdint.h>

uint64_t dm_guest_unmapped(uintptr_t a, size_t n);   // hle_svc.c: 4 KiB pages of [a, a+n) the guest has not mapped (0 outside the alias region and the heap)

static inline int vka_cmd_bad(const void *p) {   // 1: p names no record (see above)
    uintptr_t a = (uintptr_t)p;
    return a < 0x1000 || (a & 7) || dm_guest_unmapped(a, 8);
}
// Leaves the handles of h[0..n) that name no record out, in order: the count kept. *bad: how many were left out; *bi, *bv: the index and value of the first one
static inline int vka_cmd_keep(const uint8_t **h, int n, int *bad, int *bi, const uint8_t **bv) {
    int k = 0; *bad = 0; *bi = -1; *bv = NULL;
    for (int i = 0; i < n; i++) {
        if (!vka_cmd_bad(h[i])) { h[k++] = h[i]; continue; }
        if (!(*bad)++) { *bi = i; *bv = h[i]; }
    }
    return k;
}
#endif
