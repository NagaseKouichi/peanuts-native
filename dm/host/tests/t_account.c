// account::GetUserId copies the Uid of any handle, as the SDK's accessor does: the host's own handles and handles a game built itself, whatever their third word.
// account::LoadProfileImage gives a user without a picture the default one, a 256 x 256 baseline JPEG (#2046), a user with one its own file (the default when it is a
// file a game's JPEG decoder may refuse: not baseline, not 256 x 256, not 8-bit, not a JPEG, over 128 KiB), and an unknown user nothing.
#include "../hle_account.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void hle_signal_system_event(void *g) { (void)g; }
void dm_applet_enter(const char *name) { (void)name; }
void dm_applet_leave(void) {}

static void put(const char *path, const uint8_t *b, size_t n) { FILE *f = fopen(path, "wb"); assert(f && fwrite(b, 1, n, f) == n); fclose(f); }

int main(void) {
    UserHandle h; Uid out;
    assert(h_acc_TryOpenPre(&h));
    assert(h_acc_GetUserId(&out, &h) == RES_OK);
    assert(!memcmp(&out, &k_uid, sizeof out));
    // A handle the game built: EA SPORTS FC 27's second controller passes third word 0x2, the FC 26 patch reports 8
    const uint64_t third[] = {2, 8, 0, UINT64_MAX};
    for (unsigned i = 0; i < sizeof third / sizeof third[0]; i++) {
        h = (UserHandle){{0x7012222b20, 0x400000001, third[i]}};
        assert(h_acc_GetUserId(&out, &h) == RES_OK);
        assert(out.v[0] == 0x7012222b20 && out.v[1] == 0x400000001);
        assert(h.v[2] == third[i]);
        h.v[0] = h.v[1] = 0;
        assert(h_acc_GetUserId(&out, &h) == RES_OK);
        assert(out.v[0] == 0 && out.v[1] == 0);
    }

    // Profile pictures: no DM_USER_IMAGES, so the one user (k_uid) has none and gets the default picture
    unsetenv("DM_USER_IMAGES");
    static uint8_t img[USER_IMAGE_MAX]; uint64_t n = 0;
    assert(h_acc_LoadImage(&n, img, sizeof img, &k_uid) == RES_OK);
    assert(n == sizeof k_default_image && n <= USER_IMAGE_MAX);
    assert(img[0] == 0xff && img[1] == 0xd8 && img[n - 2] == 0xff && img[n - 1] == 0xd9);   // SOI ... EOI
    const uint8_t *sof = NULL;   // the frame header is baseline (SOF0), 256 x 256, three components, the luma 2 x 2 (4:2:0)
    for (uint64_t i = 2; i + 4 < n && !sof; i += 2 + ((img[i + 2] << 8) | img[i + 3])) { assert(img[i] == 0xff); if (img[i + 1] == 0xc0) sof = img + i; }
    assert(sof && sof[4] == 8 && ((sof[5] << 8) | sof[6]) == 256 && ((sof[7] << 8) | sof[8]) == 256 && sof[9] == 3 && sof[11] == 0x22);
    n = 0; memset(img, 0, 16);   // a buffer smaller than the picture gets its start, and the size is the whole picture's
    assert(h_acc_LoadImage(&n, img, 16, &k_uid) == RES_OK && n == sizeof k_default_image && !memcmp(img, k_default_image, 16));
    const Uid nobody = {{1, 2}};   // a user who is not one of DM_USERS gets nothing, as before
    n = 1; assert(h_acc_LoadImage(&n, img, sizeof img, &nobody) == RES_FAIL && n == 0);
    // A user with a picture in DM_USER_IMAGES gets that file, not the default: here the default's bytes with one byte of its scan changed, so it is told apart
    const char *tmp = getenv("TMPDIR"); if (!tmp || !*tmp) tmp = "/tmp";   // Android has no /tmp
    char dir[1024], hex[33], path[1100]; snprintf(dir, sizeof dir, "%s/t_account_XXXXXX", tmp); assert(mkdtemp(dir));
    uid_hex(&k_uid, hex); snprintf(path, sizeof path, "%s/%s.jpg", dir, hex);
    setenv("DM_USER_IMAGES", dir, 1);
    static uint8_t mine[sizeof k_default_image]; memcpy(mine, k_default_image, sizeof mine); mine[sizeof mine - 3] ^= 1;
    put(path, mine, sizeof mine);
    n = 0; assert(h_acc_LoadImage(&n, img, sizeof img, &k_uid) == RES_OK && n == sizeof mine && !memcmp(img, mine, sizeof mine));
    // A file a game's JPEG decoder may refuse gets the default picture instead (#2046: a game that does not check the decode aborts)
    static uint8_t bad[sizeof k_default_image]; size_t sof_at = (size_t)(sof - img);
    for (int k = 0; k < 6; k++) {
        size_t len = sizeof bad; memcpy(bad, k_default_image, sizeof bad);
        if (k == 0) bad[sof_at + 1] = 0xc2;                      // progressive
        if (k == 1) bad[sof_at + 1] = 0xc9;                      // arithmetic-coded
        if (k == 2) bad[sof_at + 8] = 0x80;                      // 256 x 128
        if (k == 3) bad[sof_at + 4] = 12;                        // 12-bit
        if (k == 4) { static const uint8_t png[] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0, 0x0d}; memcpy(bad, png, sizeof png); len = sizeof png; }
        if (k == 5) { static const uint8_t trunc[] = {0xff, 0xd8, 0xff, 0xe0, 1, 2, 3, 0xff, 0xd9}; memcpy(bad, trunc, sizeof trunc); len = sizeof trunc; }
        put(path, bad, len);
        n = 0; memset(img, 0, sizeof img);
        assert(h_acc_LoadImage(&n, img, sizeof img, &k_uid) == RES_OK && n == sizeof k_default_image && !memcmp(img, k_default_image, n));
    }
    // Larger than the console's 128 KiB: the default too
    { FILE *f = fopen(path, "wb"); assert(f); fwrite(k_default_image, 1, sizeof k_default_image, f); for (unsigned i = 0; i <= USER_IMAGE_MAX; i++) fputc(0, f); fclose(f); }
    n = 0; assert(h_acc_LoadImage(&n, img, sizeof img, &k_uid) == RES_OK && n == sizeof k_default_image && !memcmp(img, k_default_image, n));
    unlink(path); rmdir(dir); unsetenv("DM_USER_IMAGES");
    puts("t_account: OK");
    return 0;
}
