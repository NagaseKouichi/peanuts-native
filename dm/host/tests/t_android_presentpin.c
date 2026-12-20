// The present's pin (dm/gfx/vk_android/vka_presentpin.h, DM_VK_PRESENT_BY_STORAGE): a serial that has an image takes no pin and searches nothing (the present thread
// takes the image by serial, as before); a serial with no image searches the storage once, and the pin is what the search found (or nothing)
#include <stdio.h>
#include "../../gfx/vk_android/vka_presentpin.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct { int searches; void *found; } ctx;
static void *search(void *c) { ctx *x = c; x->searches++; return x->found; }

int main(void) {
    int serial_img = 0, storage_img = 0;

    // serial hit: no storage search, no pin
    ctx a = {0, &storage_img};
    CHECK(vka_present_pin(&serial_img, search, &a) == NULL, "a serial hit takes no pin");
    CHECK(a.searches == 0, "a serial hit searched the storage %d times", a.searches);

    // serial miss: one storage search, its image is the pin
    ctx b = {0, &storage_img};
    CHECK(vka_present_pin(NULL, search, &b) == &storage_img, "a serial miss pins the image over the same storage");
    CHECK(b.searches == 1, "a serial miss searched the storage %d times", b.searches);

    // serial miss, nothing over the storage: no pin
    ctx c = {0, NULL};
    CHECK(vka_present_pin(NULL, search, &c) == NULL, "a miss with nothing over the storage takes no pin");
    CHECK(c.searches == 1, "searched %d times", c.searches);

    if (fails) { printf("t_android_presentpin: %d failed\n", fails); return 1; }
    printf("t_android_presentpin: ok\n");
    return 0;
}
