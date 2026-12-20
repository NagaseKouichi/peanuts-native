// The present's pin (DM_VK_PRESENT_BY_STORAGE, vka_tex.c vka_tex_acquire_tex): a texture whose serial has an image is presented as before, by its serial on the present
// thread, with no pin; only a serial with no image searches the live images over the same storage and shape (search), and what it finds is the pin.
// Header only: dm/host/tests/t_android_presentpin.c tests it
#ifndef VKA_PRESENTPIN_H
#define VKA_PRESENTPIN_H
#include <stddef.h>

static inline void *vka_present_pin(const void *by_serial, void *(*search)(void *ctx), void *ctx) { return by_serial ? NULL : search(ctx); }
#endif
