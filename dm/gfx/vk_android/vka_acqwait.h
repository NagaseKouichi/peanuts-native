// Acquires of the swapchain that time out, one after another (vka_present.c present_one). A frame whose acquire fails is dropped before its present, and a FIFO image comes
// back only when the presentation engine retires a present, so once the engine holds every image and stops giving them back, every later acquire waits its full second too:
// Assassin's Creed Brotherhood on Qualcomm's driver 676.53 played at 1 fps for the rest of the run after 647 s, with no other error. The host makes a new swapchain after
// VKA_ACQ_TIMEOUTS of them in a row, as it does for VK_ERROR_OUT_OF_DATE_KHR: the old one is destroyed (the host holds none of its images) and the new one has its own buffers.
// Tested by dm/host/tests/t_android_acqwait.c
#ifndef VKA_ACQWAIT_H
#define VKA_ACQWAIT_H

enum { VKA_ACQ_TIMEOUTS = 3 };

// After an acquire: timed_out is 1 when it returned VK_TIMEOUT. *n counts those in a row. 1: make a new swapchain now (*n starts again)
static inline int vka_acq_timeout(int *n, int timed_out) {
    if (!timed_out) { *n = 0; return 0; }
    if (++*n < VKA_ACQ_TIMEOUTS) return 0;
    *n = 0;
    return 1;
}
#endif
