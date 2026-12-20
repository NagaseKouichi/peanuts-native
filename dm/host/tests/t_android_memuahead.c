// Whether the replay looks ahead for mesh draws (dm/gfx/vk_android/vka_memu_ahead.h)
#include <stdio.h>
#include "../../gfx/vk_android/vka_memu_ahead.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
    CHECK(!vka_memu_look_ahead(1, 0, 0), "no mesh draw recorded yet: no look-ahead");
    CHECK(vka_memu_look_ahead(1, 1, 0), "a mesh draw recorded: look ahead");
    CHECK(vka_memu_look_ahead(1, 0, 1), "DM_VK_MESH_SCAN_ALWAYS=1: look ahead anyway");
    CHECK(!vka_memu_look_ahead(0, 1, 1) && !vka_memu_look_ahead(0, 0, 0), "mesh draws through compute off: never");
    printf("t_android_memuahead: %s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
