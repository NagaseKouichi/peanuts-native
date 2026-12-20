// Save write and save transaction unit test (takes seconds): includes hle_fs.c directly and calls its static implementation; pwrite is replaced by a scriptable fake.
// All expected values are hand-written from the semantics, not computed by calling the implementation under test:
//   (1) pwrite returns 0 (can happen when the disk is full) -> WriteFile returns failure after one call (it used to loop forever here);
//   (2) pwrite writes in pieces (3 bytes first, then the rest) -> success and the file content is complete;
//   (3) transaction: the failure in (1) causes this transaction's Commit to be rejected and the working directory to return to the committed version; the next transaction writes in the working directory, the committed directory is still the old version before Commit and the new version after Commit;
//   (4) DM_TEST_FS_FAIL=write:N:errno makes only the Nth save write fail, with writes before and after proceeding normally; that transaction's Commit is rejected, the committed version is unchanged, and the front end receives one notification;
//      the next transaction commits normally, and the final save = the content of the next transaction;
//   (5) remounting discards uncommitted content;
//   (8) a save folder that cannot clone (ENOTSUP: HFS+, exFAT) mounts read-only and tells the front end; recursive deletes unlink symlinks and never empty their targets.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>   // PEANUTS: concurrent image read/size/close test
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <sys/clonefile.h>                // declared before the define, so only hle_fs.c's calls go to the fake
static ssize_t fake_pwrite(int fd, const void *buf, size_t n, off_t off);
static ssize_t fake_pread(int fd, void *buf, size_t n, off_t off);   // PEANUTS: #1444 ReadFile EFAULT retry tests
static int fake_clonefile(const char *src, const char *dst, uint32_t flags);
#define pwrite fake_pwrite
#define pread fake_pread   // PEANUTS: #1444
#define clonefile fake_clonefile
#include "../hle_fs.c"
#undef pwrite
#undef pread   // PEANUTS: #1444
#undef clonefile
ssize_t pwrite(int, const void *, size_t, off_t);
ssize_t pread(int, void *, size_t, off_t);   // PEANUTS: #1444
static int g_clone_enotsup;                   // 1: clonefile fails as on HFS+ and exFAT (ENOTSUP), checked on disk images of both
static int fake_clonefile(const char *src, const char *dst, uint32_t flags) {
    if (g_clone_enotsup) { errno = ENOTSUP; return -1; }
    return clonefile(src, dst, flags);
}

struct dm_flags g_flag; uint64_t g_t0_ns; uint64_t now_ns(void) { return 0; }   // stubs for log timestamps and the read path (not used by the write path)
static int g_rmode, g_rcalls, g_rprep, g_rfaults, g_rstep_armed;   // PEANUTS: #1444 pread EFAULT fault-injection state
void dm_guest_write_prepare(void *a, size_t n) { (void)a; (void)n; g_rprep++; g_rstep_armed = 0; }   // PEANUTS: #1444
extern int g_nfail, g_lasterr;                                        // front-end notification count (the strong implementation in t_fs_stub.c replaces the weak one in hle_fs.c)
static int g_mode, g_calls;                   // 0 write normally; 1 always return 0; 2 write only 3 bytes the first time
static ssize_t fake_pwrite(int fd, const void *buf, size_t n, off_t off) {
    g_calls++;
    if (g_mode == 1) { if (g_calls > 1000) { printf("  ✗ pwrite retried over 1000 times after returning 0 (endless loop)\n"); exit(1); } return 0; }
    if (g_mode == 2 && g_calls == 1 && n > 3) n = 3;
    return pwrite(fd, buf, n, off);
}
// PEANUTS begin: #1444 pread EFAULT simulation (mode 1: 4 KiB progress then EFAULT until prepared; mode 2: persistent zero-progress EFAULT)
static ssize_t fake_pread(int fd, void *buf, size_t n, off_t off) {
    if (!g_rmode) return pread(fd, buf, n, off);
    g_rcalls++;
    if (g_rcalls > 1000) { printf("  ✗ pread retried over 1000 times (endless loop)\n"); exit(1); }
    if (g_rmode == 2) { errno = EFAULT; return -1; }
    if (g_rmode == 1) {
        if (g_rstep_armed) { g_rfaults++; errno = EFAULT; return -1; }
        size_t chunk = n > 4096 ? 4096 : n;
        ssize_t r = pread(fd, buf, chunk, off);
        if (r > 0 && (size_t)r < n) g_rstep_armed = 1;
        return r;
    }
    return pread(fd, buf, n, off);
}
// PEANUTS end
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("  ✗ "); } else printf("  ✓ "); printf(__VA_ARGS__); printf("\n"); } while (0)
static void put(const char *p, const char *s) { FILE *f = fopen(p, "w"); fputs(s, f); fclose(f); }
static int same(const char *p, const char *s) {
    char b[64] = {0}; FILE *f = fopen(p, "r"); if (!f) return 0; size_t k = fread(b, 1, sizeof b - 1, f); fclose(f);
    return k == strlen(s) && !memcmp(b, s, k);
}
static Result write_save(const char *path, const char *s) {           // open -> set size -> write -> close
    uint64_t h; Result r = h_fs_OpenFile(&h, path, MODE_WRITE); if (r) return r;
    h_fs_SetFileSize(h, (int64_t)strlen(s));
    r = h_fs_WriteFile(h, 0, s, strlen(s), NULL); h_fs_CloseFile(h); return r;
}
static int mnt_find(const char *name) { for (int i = 0; i < g_nmnt; i++) if (!strcmp(g_mnt[i].name, name)) return 1; return 0; }
static int read_fs(const char *path, char *out, size_t n) { uint64_t h; size_t got = 0; if (h_fs_OpenFile(&h, path, MODE_READ)) return 0; Result r = h_fs_ReadFile(&got, h, 0, out, n - 1); h_fs_CloseFile(h); out[got] = 0; return !r; }

// ---------- NUP container (nup_image.h, peanuts-docs/development/android/NUP.md) ----------
// A .nup written here from SPEC.md's layout, independently of dm/tools/nup_pack.py: four packages (base, two updates, an add-on), raw, empty and
// zstd files, and one extent shared by two files (dedup)
#include "nup_fixture_zst.h"
static void nup_fixture_text(char *out) { for (int i = 0; i < 3000; i++) out += sprintf(out, "line %05d of the compressed file\n", i); }
enum { NUP_ND = 10, NUP_NF = 8 };
static size_t nup_fixture(uint8_t *o) {   // returns the file's size; o has room for 8 KiB
    static const struct { const char *name; int kids[3], nk; } D[NUP_ND] = {
        {"", {1}, 1}, {"romfs", {2, 10 + 0}, 2}, {"data", {10 + 1, 10 + 2, 10 + 3}, 3},          // base: romfs/{data/{a,e,z}, top.txt}
        {"", {4}, 1}, {"romfs", {5}, 1}, {"data", {10 + 4, 10 + 5}, 2},                          // update 65536: romfs/data/{a,z}
        {"", {7}, 1}, {"romfs", {10 + 6}, 1},                                                     // update 131072: romfs/v2.txt
        {"", {9}, 1}, {"romfs", {10 + 7}, 1}};                                                    // add-on 040074a01bf13001: romfs/d.txt
    static const struct { const char *name, *data; int zstd, share; } F[NUP_NF] = {
        {"top.txt", "base-top"}, {"a", "hello"}, {"e", ""}, {"z", NULL, 1}, {"a", "HELLO"}, {"z", NULL, 1, 3}, {"v2.txt", "two"}, {"d.txt", "dlc"}};
    static const struct { uint64_t tid; uint32_t root, romfs, ver; uint8_t kind; } P[4] = {
        {0x040074A01BF12000ull, 0, 1, 0, 0}, {0x040074A01BF12000ull, 3, 4, 65536, 1}, {0x040074A01BF12000ull, 6, 7, 131072, 1}, {0x040074a01bf13001ull, 8, 9, 0, 2}};
    uint8_t toc[4096] = {0}; char pool[256]; size_t pl = 0, no[NUP_ND + NUP_NF];
    for (int i = 0; i < NUP_ND + NUP_NF; i++) { const char *n = i < NUP_ND ? D[i].name : F[i - NUP_ND].name; no[i] = pl; memcpy(pool + pl, n, strlen(n)); pl += strlen(n); }
    size_t o_pk = 0x30, o_dir = o_pk + 4 * 0x40, o_file = o_dir + NUP_ND * 0x18, o_kids = o_file + NUP_NF * 0x50, nkids = 0;
    for (int i = 0; i < NUP_ND; i++) nkids += D[i].nk;
    size_t o_pool = o_kids + 4 * nkids, toc_size = o_pool + pl, blob = (0x80 + toc_size + 15) & ~(size_t)15, at = blob;
    #define W32(b, off, v) do { uint32_t _v = (uint32_t)(v); memcpy((b) + (off), &_v, 4); } while (0)
    #define W64(b, off, v) do { uint64_t _v = (uint64_t)(v); memcpy((b) + (off), &_v, 8); } while (0)
    memcpy(toc, "TOC\x01", 4); W32(toc, 4, 4); W64(toc, 8, NUP_ND); W64(toc, 0x10, NUP_NF); W64(toc, 0x18, o_pool); W64(toc, 0x20, pl);
    for (int i = 0; i < 4; i++) { uint8_t *p = toc + o_pk + 0x40 * i; W64(p, 0, P[i].tid); W32(p, 8, P[i].root); W32(p, 0xC, NUP_NONE); W32(p, 0x10, P[i].romfs); W32(p, 0x14, P[i].ver); p[0x18] = P[i].kind; }
    size_t slot = 0;
    for (int i = 0; i < NUP_ND; i++) { uint8_t *d = toc + o_dir + 0x18 * i; W32(d, 0, no[i]); W32(d, 4, strlen(D[i].name)); W32(d, 8, slot); W32(d, 12, D[i].nk);
        for (int j = 0; j < D[i].nk; j++) W32(toc, o_kids + 4 * slot++, D[i].kids[j]); }
    uint64_t xo[NUP_NF] = {0};
    for (int i = 0; i < NUP_NF; i++) {
        uint8_t *r = toc + o_file + 0x50 * i; size_t size = F[i].zstd ? 102000 : strlen(F[i].data), stored = F[i].zstd ? nup_zst_len : size;
        if (F[i].share) xo[i] = xo[F[i].share];
        else if (stored) { xo[i] = at; memcpy(o + at, F[i].zstd ? (const char *)nup_zst : F[i].data, stored); at = (at + stored + 15) & ~(size_t)15; }
        W32(r, 0, no[NUP_ND + i]); W32(r, 4, strlen(F[i].name)); W64(r, 8, size); W64(r, 0x10, stored ? xo[i] : 0); W64(r, 0x18, stored); r[0x40] = (uint8_t)F[i].zstd;
    }
    memcpy(toc + o_pool, pool, pl);
    size_t fsize = at;   // the last extent's padding is part of the file here (SPEC: gaps are zero padding)
    uint8_t *s = o; memset(s, 0, 0x80); memcpy(s, "NUP\x01", 4); s[4] = 0x80; s[6] = 1; W64(s, 8, 0x80); W64(s, 0x10, toc_size);
    plat_sha256(toc, toc_size, s + 0x18); W64(s, 0x38, blob); W64(s, 0x40, fsize); W32(s, 0x48, 4);
    memcpy(o + 0x80, toc, toc_size);
    #undef W32
    #undef W64
    return fsize;
}
static void nup_write(const char *p, const uint8_t *b, size_t n) { FILE *f = fopen(p, "wb"); fwrite(b, 1, n, f); fclose(f); }
static void nup_tests(const char *root) {
    printf("NUP container\n");
    static uint8_t b[8192]; static char want[102001], got[102001];
    size_t n = nup_fixture(b); nup_fixture_text(want);
    char np[1100], spec[1200]; snprintf(np, sizeof np, "%s/game.nup", root); nup_write(np, b, n);
    unsetenv("DM_ROMFS_OVERLAY"); unsetenv("DM_NUP_CACHE_MB"); g_nmnt = 0;
    setenv("DM_ROMFS", np, 1);
    CHECK(h_fs_MountRom("rom", NULL, 0) == RES_OK && g_mnt[0].img, "a .nup with no selector mounts");
    CHECK(read_fs("rom:/v2.txt", got, sizeof got) && !strcmp(got, "two"), "with no selector the RomFS is the newest update's (131072)");
    { uint64_t h; CHECK(h_fs_OpenFile(&h, "rom:/data/a", MODE_READ) == RES_PATH_NOT_FOUND, "the older update's files are not in it"); }
    g_nmnt = 0;
    snprintf(spec, sizeof spec, "%s:update/65536/romfs", np); setenv("DM_ROMFS", spec, 1);
    CHECK(h_fs_MountRom("rom", NULL, 0) == RES_OK && read_fs("rom:/data/a", got, sizeof got) && !strcmp(got, "HELLO"), "update/65536/romfs selects that update");
    {   uint64_t h; int64_t sz = 0; size_t r1 = 0, r2 = 0, r3 = 0;
        CHECK(h_fs_OpenFile(&h, "rom:/data/z", MODE_READ) == RES_OK && h_fs_GetFileSize(&sz, h) == RES_OK && sz == 102000, "a zstd file opens with its uncompressed size (%lld)", (long long)sz);
        CHECK(h_fs_ReadFile(&r1, h, 0, got, 40000) == RES_OK && h_fs_ReadFile(&r2, h, 40000, got + 40000, 70000) == RES_OK && r1 == 40000 && r2 == 62000 && !memcmp(got, want, 102000),
              "a zstd file reads in pieces, the last one cut at its end (%zu + %zu)", r1, r2);
        CHECK(h_fs_ReadFile(&r3, h, 102000, got, 10) == RES_OK && r3 == 0, "a read at the end gives 0 bytes");
        nup_aux *a = g_mnt[0].img->aux;
        CHECK(a->nz == 1 && a->z[0].refs == 1 && a->held == 102000, "the open holds the decompressed bytes (refs %u, held %llu)", a->z[0].refs, (unsigned long long)a->held);
        h_fs_CloseFile(h);
        CHECK(a->z[0].refs == 0 && a->z[0].buf, "closed, the bytes stay cached within the budget");
    }
    g_nmnt = 0; setenv("DM_NUP_CACHE_MB", "0", 1);
    snprintf(spec, sizeof spec, "%s:base", np); setenv("DM_ROMFS", spec, 1);
    CHECK(h_fs_MountRom("rom", NULL, 0) == RES_OK && read_fs("rom:/top.txt", got, sizeof got) && !strcmp(got, "base-top"), ":base selects the base");
    CHECK(read_fs("rom:/data/e", got, sizeof got) && !got[0], "an empty file reads as empty");
    CHECK(read_fs("rom:/data/z", got, sizeof got) && !memcmp(got, want, 102000), "the file sharing the zstd extent reads the same bytes");
    { nup_aux *a = g_mnt[0].img->aux; CHECK(!a->z[0].buf && !a->held, "with DM_NUP_CACHE_MB=0 nothing stays cached after close"); }
    { int t = -1; CHECK(h_fs_GetEntryType(&t, "rom:/data") == RES_OK && t == ENT_DIR, "a directory is a directory"); }
    unsetenv("DM_NUP_CACHE_MB");
    // a large compressed file (here: DM_NUP_DISK_MB of 0.05 MiB, the 102,000-byte file is "large") is decompressed into a temporary file and mapped: the same bytes,
    // not in the cache's budget, kept after close
    g_nmnt = 0; setenv("DM_NUP_DISK_MB", "0.05", 1); setenv("TMPDIR", root, 1);
    snprintf(spec, sizeof spec, "%s:update/65536/romfs", np); setenv("DM_ROMFS", spec, 1);
    {   uint64_t h; size_t r1 = 0, r2 = 0; memset(got, 0, sizeof got);
        CHECK(h_fs_MountRom("rom", NULL, 0) == RES_OK && h_fs_OpenFile(&h, "rom:/data/z", MODE_READ) == RES_OK, "a large zstd file opens");
        CHECK(h_fs_ReadFile(&r1, h, 0, got, 50000) == RES_OK && h_fs_ReadFile(&r2, h, 50000, got + 50000, 60000) == RES_OK && r1 == 50000 && r2 == 52000 && !memcmp(got, want, 102000),
              "a large zstd file reads its bytes from the temporary file (%zu + %zu)", r1, r2);
        nup_aux *a = g_mnt[0].img->aux;
        CHECK(a->z[0].mapped && a->held == 0, "it is mapped from a temporary file, outside the cache's budget (mapped %d, held %llu)", a->z[0].mapped, (unsigned long long)a->held);
        h_fs_CloseFile(h);
        CHECK(a->z[0].buf && a->ndec == 1, "closed, the map stays: no second decompression at the next open");
        char tl[1200]; snprintf(tl, sizeof tl, "%s/nup-", root); DIR *d = opendir(root); int left = 0; struct dirent *de;
        while (d && (de = readdir(d))) if (!strncmp(de->d_name, "nup-", 4)) left++;
        if (d) closedir(d);
        CHECK(!left, "the temporary file is unlinked (%d left in %s)", left, root); (void)tl;
    }
    g_nmnt = 0; unsetenv("DM_NUP_DISK_MB"); unsetenv("TMPDIR");
    {   char aocd[1100], ln[1200]; size_t cache = 0; snprintf(aocd, sizeof aocd, "%s/aocnup", root); mkdir(aocd, 0755);
        snprintf(ln, sizeof ln, "%s/1.nup", aocd); unlink(ln); CHECK(!symlink(np, ln), "link 1.nup to the .nup"); setenv("DM_AOC_DIR", aocd, 1);
        CHECK(h_fs_QueryAocCache(&cache, 1) == RES_OK && cache > 0x30, "the add-on reports a table size (%zu)", cache);
        CHECK(h_fs_MountAoc("aocn", 1, NULL, 0) == RES_OK && read_fs("aocn:/d.txt", got, sizeof got) && !strcmp(got, "dlc"), "add-on 1 mounts from the addon package whose title ID ends in 001");
        CHECK(h_fs_MountAoc("aocm", 2, NULL, 0) == RES_TARGET_NOT_FOUND, "an index with no link is not found");
        // Forgejo #30: a link to a .nup that has no add-on of that index (the launcher linked the game's own .nup for a pack's aoc row), a link to nothing and a cut-off
        // image are not usable (aoc_load leaves them out with a [RED] line), and mounting one anyway answers "target not found" instead of a FATAL
        CHECK(dm_aoc_usable(1), "add-on 1 in the .nup is usable");
        snprintf(ln, sizeof ln, "%s/2.nup", aocd); unlink(ln); CHECK(!symlink(np, ln), "link 2.nup to the .nup, which has no add-on 2");
        CHECK(!dm_aoc_usable(2), "a .nup without that add-on is not usable");
        CHECK(h_fs_MountAoc("aocx", 2, NULL, 0) == RES_TARGET_NOT_FOUND && !mnt_find("aocx"), "mounting it answers target not found, no FATAL, no mount");
        snprintf(ln, sizeof ln, "%s/3.nup", aocd); unlink(ln); CHECK(!symlink("/nonexistent/Game.nup", ln), "link 3.nup to nothing");
        CHECK(!dm_aoc_usable(3) && h_fs_MountAoc("aocy", 3, NULL, 0) == RES_TARGET_NOT_FOUND, "a link to nothing is not usable, and not found");
        snprintf(ln, sizeof ln, "%s/4.img", aocd); { FILE *f = fopen(ln, "wb"); fwrite("DMROMFS1", 1, 8, f); fclose(f); }
        CHECK(!dm_aoc_usable(4) && h_fs_MountAoc("aocz", 4, NULL, 0) == RES_TARGET_NOT_FOUND, "a cut-off image is not usable, and its mount is not found");
        CHECK(h_fs_MountAoc("aocn", 1, NULL, 0) == RES_OK && read_fs("aocn:/d.txt", got, sizeof got) && !strcmp(got, "dlc"), "the readable add-on still reads");
        {   char ovd[1200], of[1300]; snprintf(ovd, sizeof ovd, "%s/aocmod", root); mkdir(ovd, 0755);   // PEANUTS: a mod's files for add-on 1 (#633)
            snprintf(of, sizeof of, "%s/d.txt", ovd); FILE *f = fopen(of, "wb"); fputs("mod", f); fclose(f);
            setenv("DM_AOC_OVERLAY_2", "/nonexistent", 1); setenv("DM_AOC_OVERLAY_1", ovd, 1);
            CHECK(h_fs_MountAoc("aoco", 1, NULL, 0) == RES_OK && read_fs("aoco:/d.txt", got, sizeof got) && !strcmp(got, "mod"), "add-on 1 reads its mod's file first (got %s)", got);
            unsetenv("DM_AOC_OVERLAY_1"); unsetenv("DM_AOC_OVERLAY_2");
            CHECK(h_fs_MountAoc("aocp", 1, NULL, 0) == RES_OK && read_fs("aocp:/d.txt", got, sizeof got) && !strcmp(got, "dlc"), "without it, the add-on's own file");
            unlink(of); rmdir(ovd);
        }
        for (int i = 2; i <= 4; i++) { snprintf(ln, sizeof ln, "%s/%d.%s", aocd, i, i == 4 ? "img" : "nup"); unlink(ln); }
        unsetenv("DM_AOC_DIR");
    }
    // fd:<n>/<name> in place of the path (a .nup picked with Android's file picker: the launcher's descriptor, nup_image.h nup_fd_spec)
    {   int fd = open(np, O_RDONLY); CHECK(fd >= 0, "open the .nup for its descriptor");
        snprintf(spec, sizeof spec, "fd:%d/Game Name.nup:update/65536/romfs", fd); setenv("DM_ROMFS", spec, 1); g_nmnt = 0;
        CHECK(h_fs_MountRom("rom", NULL, 0) == RES_OK && read_fs("rom:/data/a", got, sizeof got) && !strcmp(got, "HELLO"), "fd:<n>/<name>.nup:update/65536/romfs mounts that update");
        CHECK(read_fs("rom:/data/z", got, sizeof got) && !memcmp(got, want, 102000), "a zstd file reads through the descriptor");
        CHECK(lseek(fd, 0, SEEK_CUR) == 0, "the descriptor's own position is not moved (pread of a duplicate)");
        g_nmnt = 0;
        {   char aocd[1100], ln[1200], tgt[64]; snprintf(aocd, sizeof aocd, "%s/aocfd", root); mkdir(aocd, 0755);
            snprintf(ln, sizeof ln, "%s/1.nup", aocd); unlink(ln); snprintf(tgt, sizeof tgt, "fd:%d/Game Name.nup", fd);
            CHECK(!symlink(tgt, ln), "link 1.nup to fd:<n>/<name>"); setenv("DM_AOC_DIR", aocd, 1);
            CHECK(h_fs_MountAoc("aocf", 1, NULL, 0) == RES_OK && read_fs("aocf:/d.txt", got, sizeof got) && !strcmp(got, "dlc"), "add-on 1 mounts through a link to the descriptor");
            unsetenv("DM_AOC_DIR");
        }
        close(fd);
        snprintf(spec, sizeof spec, "fd:%d/Game Name.nup:base", fd); CHECK(!img_open(spec), "a descriptor that is not open is refused");
        g_nmnt = 0;
    }
    snprintf(spec, sizeof spec, "%s:addon/040074a01bf13001", np); { romfs_img *m = img_open(spec); CHECK(m && m->n == 2, "addon/<title ID> selects the add-on"); romfs_image_close(m); }
    snprintf(spec, sizeof spec, "%s:update/1", np); CHECK(!img_open(spec), "an update that is not there is refused");
    snprintf(spec, sizeof spec, "%s:patch", np); CHECK(!img_open(spec), "an unknown selector is refused");
    {   char bp[1100]; snprintf(bp, sizeof bp, "%s/bad.nup", root);
        uint8_t c[8192]; memcpy(c, b, n); c[0x80 + 0x40] ^= 1; nup_write(bp, c, n); CHECK(!img_open(bp), "a changed TOC byte fails its SHA-256");
        nup_write(bp, b, n - 16); CHECK(!img_open(bp), "a cut-off .nup is refused (file size)");
        memcpy(c, b, n); c[0x4C] = 1; nup_write(bp, c, n); CHECK(!img_open(bp), "unknown superblock flags are refused");
    }
    g_nmnt = 0; unsetenv("DM_ROMFS");
}

// PEANUTS begin: worker for lock-free image I/O test
typedef struct { uint64_t h; int ok; } io_arg;
static void *io_worker(void *vp) {
    io_arg *a = vp; int64_t sz = 0; size_t nr = 0; char b[16] = {0};
    if (h_fs_GetFileSize(&sz, a->h) == RES_OK && sz == 5 &&
        h_fs_ReadFile(&nr, a->h, 0, b, sizeof b - 1) == RES_OK && nr == 5 && !strcmp(b, "only1")) {
        h_fs_CloseFile(a->h);
        a->ok = 1;
    }
    return NULL;
}
// PEANUTS end
int main(void) {
    char root[1024], save[1100], work[1200], p[1200];
    const char *sp = getenv("TMPDIR"); snprintf(root, sizeof root, "%s/t_fs.XXXXXX", sp ? sp : "/private/tmp");
    if (!mkdtemp(root)) { perror("mkdtemp"); return 1; }
    char rom[1100], overlay[1100], rdata[1200], odata[1200], fn[1300], got[64];
    snprintf(rom, sizeof rom, "%s/rom", root); snprintf(overlay, sizeof overlay, "%s/overlay", root); snprintf(rdata, sizeof rdata, "%s/data", rom); snprintf(odata, sizeof odata, "%s/data", overlay);
    mkdir(rom, 0755); mkdir(overlay, 0755); mkdir(rdata, 0755); mkdir(odata, 0755);
    snprintf(fn, sizeof fn, "%s/same", rdata); put(fn, "base"); snprintf(fn, sizeof fn, "%s/same", odata); put(fn, "overlay"); snprintf(fn, sizeof fn, "%s/base", rdata); put(fn, "only-base"); snprintf(fn, sizeof fn, "%s/over", odata); put(fn, "only-overlay");
    setenv("DM_ROMFS", rom, 1); setenv("DM_ROMFS_OVERLAY", overlay, 1); CHECK(h_fs_MountRom("rom", NULL, 0) == RES_OK, "mount RomFS with two layers (base + overlay)");
    CHECK(read_fs("rom:/data/same", got, sizeof got) && !strcmp(got, "overlay"), "the overlay file wins"); CHECK(read_fs("rom:/data/base", got, sizeof got) && !strcmp(got, "only-base"), "falls back to the base when the overlay lacks the file");
    uint64_t rh; CHECK(h_fs_OpenFile(&rh, "rom:/data/same", MODE_WRITE) == RES_FAIL, "the two-layer mount refuses writes");
    CHECK(read_fs("rom:\\data\\over", got, sizeof got) && !strcmp(got, "only-overlay") && read_fs("rom:\\data\\base", got, sizeof got) && !strcmp(got, "only-base"), "backslashes separate as slashes do, in both layers");
    CHECK(h_fs_OpenFile(&rh, "rom:/data/base", MODE_READ) == RES_OK && rh && !(rh & 15), "a folder file's handle is 16-byte aligned, as a Horizon FileAccessor pointer is (%#llx)", (unsigned long long)rh); h_fs_CloseFile(rh);
    g_nmnt = 0;
    unsetenv("DM_ROMFS_OVERLAY");
    {   // game files that are neither a folder nor a file (a stale path, a fifo) stop the rom mount with a FATAL line, in a child so the abort does not end this test
        char gone[1200], fifo[1200], out[1200]; snprintf(gone, sizeof gone, "%s/RomFS", root); snprintf(fifo, sizeof fifo, "%s/fifo", root); snprintf(out, sizeof out, "%s/fatal.txt", root);
        mkfifo(fifo, 0644);
        const char *paths[2] = {gone, fifo};
        for (int i = 0; i < 2; i++) {
            fflush(NULL); pid_t pid = fork();
            if (!pid) { freopen(out, "w", stderr); setenv("DM_ROMFS", paths[i], 1); h_fs_MountRom("rom", NULL, 0); _exit(0); }
            int st = 0; waitpid(pid, &st, 0);
            char line[512] = {0}; FILE *f = fopen(out, "r"); if (f) { fread(line, 1, sizeof line - 1, f); fclose(f); }
            CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGABRT && strstr(line, "FATAL the game files") && strstr(line, paths[i]), "%s game files stop the rom mount", i ? "a fifo as the" : "missing");
        }
    }

    printf("RomFS image\n");   // written by hand in romfs_image.py's layout: /data/a = "hello", /data/b empty directory, /data/c = "xy"
    {   uint8_t img[32 + 7 + 5 * 24 + 7] = {0}; uint64_t hd[3] = {39, 5 * 24 + 7, 5};
        img_ent e[5] = {{1, 1, 0, 0, 0, 0}, {2, 3, 0, 4, 0, 0}, {32, 5, 4, 1, 1, 0}, {5, 0, 5, 1, 0, 0}, {37, 2, 6, 1, 1, 0}};
        memcpy(img, "DMROMFS1", 8); memcpy(img + 8, hd, sizeof hd); memcpy(img + 32, "helloxy", 7); memcpy(img + 39, e, sizeof e); memcpy(img + 39 + sizeof e, "dataabc", 7);
        char ip[1100]; snprintf(ip, sizeof ip, "%s/rom.img", root); FILE *f = fopen(ip, "wb"); fwrite(img, 1, sizeof img, f); fclose(f);
        setenv("DM_ROMFS", ip, 1); unsetenv("DM_ROMFS_OVERLAY"); CHECK(h_fs_MountRom("rom", NULL, 0) == RES_OK, "mount the image");
        CHECK(read_fs("rom:/data/a", got, sizeof got) && !strcmp(got, "hello"), "reads a file"); CHECK(read_fs("rom:/data/../data/c", got, sizeof got) && !strcmp(got, "xy"), "reads the next file, through ..");
        uint64_t h; size_t n = 0; int64_t sz = 0; char b[16] = {0};
        CHECK(h_fs_OpenFile(&h, "rom:/data/a", MODE_READ) == RES_OK && h_fs_ReadFile(&n, h, 3, b, 10) == RES_OK && n == 2 && !memcmp(b, "lo", 2), "a read stops at the end of the file (got %zu)", n);
        CHECK(h_fs_GetFileSize(&sz, h) == RES_OK && sz == 5 && h_fs_GetFileOpenMode(h) == MODE_READ, "size 5, open for reading"); h_fs_CloseFile(h);
        // entry 4: its index has low bits set, which Metroid Prime 4's file device masks off (handle & ~7) as it may of a Horizon pointer
        CHECK(h_fs_OpenFile(&h, "rom:/data/c", MODE_READ) == RES_OK && !(h & 15) && h_fs_ReadFile(&n, h & ~7ull, 0, b, 10) == RES_OK && n == 2 && !memcmp(b, "xy", 2), "entry 4 still reads after its handle's low bits are masked off (%#llx)", (unsigned long long)h);
        CHECK(h_fs_GetFileSize(&sz, h & ~7ull) == RES_OK && sz == 2, "and is 2 bytes"); h_fs_CloseFile(h & ~7ull);
        CHECK(read_fs("rom:\\data\\c", got, sizeof got) && !strcmp(got, "xy") && read_fs("rom:\\data\\..\\data\\a", got, sizeof got) && !strcmp(got, "hello"), "backslash paths, also through ..");
        CHECK(h_fs_OpenFile(&h, "rom:/data/x", MODE_READ) == RES_PATH_NOT_FOUND, "a missing file is not found");
        CHECK(h_fs_OpenFile(&h, "rom:/data/A", MODE_READ) == RES_PATH_NOT_FOUND, "names are case-sensitive");
        CHECK(h_fs_OpenFile(&h, "rom:/data/b", MODE_READ) == RES_PATH_NOT_FOUND, "a directory does not open as a file");
        CHECK(h_fs_OpenFile(&h, "rom:/data/a", MODE_WRITE) == RES_FAIL && h_fs_CreateFile("rom:/data/a", 1) == RES_PATH_EXISTS, "refuses writes; create answers \"exists\"");
        int32_t t = -1; CHECK(h_fs_GetEntryType(&t, "rom:/data/b") == RES_OK && t == ENT_DIR && h_fs_GetEntryType(&t, "rom:/data/c") == RES_OK && t == ENT_FILE, "entry types");
        DirectoryEntry de[4]; int64_t cnt = 0;
        CHECK(h_fs_OpenDirectory(&h, "rom:/data", DIRMODE_DIR | DIRMODE_FILE) == RES_OK && h_fs_DirCount(&cnt, h) == RES_OK && cnt == 3, "a directory of 3 entries (%lld)", (long long)cnt);
        CHECK(h_fs_ReadDirectory(&cnt, de, h, 4) == RES_OK && cnt == 3 && !strcmp(de[0].name, "a") && de[0].size == 5 && de[1].type == ENT_DIR && !strcmp(de[2].name, "c"), "lists a, b, c"); h_fs_CloseDirectory(h);
        CHECK(h_fs_OpenDirectory(&h, "rom:/", DIRMODE_FILE) == RES_OK && h_fs_ReadDirectory(&cnt, de, h, 4) == RES_OK && cnt == 0, "the file filter hides directories"); h_fs_CloseDirectory(h);
        CHECK(h_fs_OpenDirectory(&h, "rom:/data/b", DIRMODE_DIR | DIRMODE_FILE) == RES_OK && h_fs_DirCount(&cnt, h) == RES_OK && cnt == 0, "an empty directory"); h_fs_CloseDirectory(h);
        g_nmnt = 0;
        char ov[1100], ovd[1200]; snprintf(ov, sizeof ov, "%s/imgov", root); snprintf(ovd, sizeof ovd, "%s/data", ov); mkdir(ov, 0755); mkdir(ovd, 0755);
        snprintf(fn, sizeof fn, "%s/a", ovd); put(fn, "mod"); snprintf(fn, sizeof fn, "%s/new", ovd); put(fn, "added");
        setenv("DM_ROMFS_OVERLAY", ov, 1); CHECK(h_fs_MountRom("rom", NULL, 0) == RES_OK, "mount the image with an overlay folder");
        CHECK(read_fs("rom:/data/a", got, sizeof got) && !strcmp(got, "mod"), "the overlay file wins over the image");
        CHECK(read_fs("rom:/data/c", got, sizeof got) && !strcmp(got, "xy") && read_fs("rom:/data/new", got, sizeof got) && !strcmp(got, "added"), "image files and overlay-only files both read");
        CHECK(h_fs_OpenDirectory(&h, "rom:/data", DIRMODE_DIR | DIRMODE_FILE) == RES_OK && h_fs_ReadDirectory(&cnt, de, h, 4) == RES_OK && cnt == 4, "the listing merges both, once each (%lld)", (long long)cnt);
        int seen = 0; for (int i = 0; i < cnt; i++) { if (!strcmp(de[i].name, "a")) seen += de[i].size == 3; if (!strcmp(de[i].name, "b")) seen += de[i].type == ENT_DIR; if (!strcmp(de[i].name, "c")) seen += de[i].size == 2; if (!strcmp(de[i].name, "new")) seen += de[i].size == 5; }
        CHECK(seen == 4, "with the right types and sizes"); h_fs_CloseDirectory(h);
        CHECK(read_fs("rom:\\data\\a", got, sizeof got) && !strcmp(got, "mod") && read_fs("rom:\\data\\c", got, sizeof got) && !strcmp(got, "xy"), "backslash paths reach the overlay folder and the image");
        h = 0; cnt = -1; CHECK(h_fs_OpenDirectory(&h, "rom:\\data", DIRMODE_DIR | DIRMODE_FILE) == RES_OK && h_fs_DirCount(&cnt, h) == RES_OK && cnt == 4, "and list the merged directory (%lld)", (long long)cnt); h_fs_CloseDirectory(h);
        unsetenv("DM_ROMFS_OVERLAY"); g_nmnt = 0;
        snprintf(fn, sizeof fn, "%s/2.img", root); CHECK(!link(ip, fn), "stage a DLC image"); setenv("DM_AOC_DIR", root, 1);
        size_t cache = 0;
        CHECK(h_fs_QueryAocCache(&cache, 2) == RES_OK && cache == 176, "DLC image reports Horizon table size (176, got %zu)", cache);
        CHECK(h_fs_MountAoc("aoc", 2, NULL, 0) == RES_OK && read_fs("aoc:/data/a", got, sizeof got) && !strcmp(got, "hello"), "DLC mounts and reads directly from its image");
        unsetenv("DM_AOC_DIR"); g_nmnt = 0;
        {   // a file the image marks damaged (IMG_ENT_DAMAGED) still reads, and the mount counts it and the first open names it once
            romfs_img *clean = img_open(ip); CHECK(clean && !clean->damaged, "a clean image has no damaged files"); romfs_image_close(clean);
            e[2].flags = IMG_ENT_DAMAGED; memcpy(img + 39, e, sizeof e);
            f = fopen(ip, "wb"); fwrite(img, 1, sizeof img, f); fclose(f);
            CHECK(h_fs_MountRom("rom", NULL, 0) == RES_OK && g_mnt[0].img && g_mnt[0].img->damaged == 1, "a damaged file mounts, and is counted");
            CHECK(g_mnt[0].img->e[2].flags == IMG_ENT_DAMAGED, "not named before its first open");
            CHECK(read_fs("rom:/data/c", got, sizeof got) && !strcmp(got, "xy") && g_mnt[0].img->e[4].flags == 0, "opening a clean file names nothing");
            CHECK(read_fs("rom:/data/a", got, sizeof got) && !strcmp(got, "hello") && g_mnt[0].img->e[2].flags == (IMG_ENT_DAMAGED | IMG_ENT_REPORTED), "the damaged file reads as written, and is named");
            CHECK(read_fs("rom:/data/a", got, sizeof got) && !strcmp(got, "hello"), "and reads again");
            g_nmnt = 0;
            e[2].flags = 2; memcpy(img + 39, e, sizeof e); f = fopen(ip, "wb"); fwrite(img, 1, sizeof img, f); fclose(f);
            CHECK(!img_open(ip), "an unknown flag on a file is refused");
            e[2].flags = 0; e[1].flags = IMG_ENT_DAMAGED; memcpy(img + 39, e, sizeof e); f = fopen(ip, "wb"); fwrite(img, 1, sizeof img, f); fclose(f);
            CHECK(!img_open(ip), "a damaged flag on a directory is refused");
            e[1].flags = 0; memcpy(img + 39, e, sizeof e);
        }
        f = fopen(ip, "wb"); fwrite(img, 1, 39 + 50, f); fclose(f);   // cut off inside the index, as a copy stopped partway
        CHECK(!img_open(ip), "a cut-off image is refused");
    }
    nup_tests(root);
    snprintf(save, sizeof save, "%s/save", root); snprintf(work, sizeof work, "%s.work", save);
    mkdir(save, 0755); snprintf(p, sizeof p, "%s/a", save); put(p, "old");
    setenv("DM_SAVE", save, 1); setenv("DM_TEST_FS_FAIL", "write:5:28", 1);   // the 5th save write fails, errno 28 = ENOSPC
    CHECK(h_fs_MountSave("save", NULL) == RES_OK, "mount the save");

    // Save write count: (1)=1st (2)=2nd (3)=3rd (4)=4th/5th/6th/7th (5)=8th
    printf("① pwrite returns 0\n");
    g_mode = 1; g_calls = 0;
    CHECK(write_save("save:/a", "xyz") == RES_FAIL, "WriteFile returns failure 0x2A2");
    CHECK(g_calls == 1, "pwrite called only once (actually %d times; it used to retry forever)", g_calls);

    printf("② pwrite writes in pieces\n");
    g_mode = 2; g_calls = 0;
    CHECK(write_save("save:/a", "abcdefg") == RES_OK, "WriteFile succeeds");
    CHECK(g_calls == 2, "pwrite called twice (3 bytes + 4 bytes; actually %d)", g_calls);
    snprintf(p, sizeof p, "%s/a", work); CHECK(same(p, "abcdefg"), "the work directory holds the complete abcdefg");
    g_mode = 0;

    printf("③ transaction\n");
    CHECK(h_fs_Commit("save") == RES_FAIL && g_nfail == 1 && g_lasterr == ENOSPC, "the Commit of the transaction holding ①② is refused, front end notified once errno=ENOSPC (actually %d times errno=%d)", g_nfail, g_lasterr);
    snprintf(p, sizeof p, "%s/a", work); CHECK(same(p, "old"), "work directory discarded, back to the committed version old");
    CHECK(write_save("save:/a", "new") == RES_OK, "next transaction: write new");
    snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "old"), "before Commit the committed directory is still old");
    CHECK(h_fs_Commit("save") == RES_OK, "Commit");
    CHECK(same(p, "new"), "after Commit the committed directory is new");
    snprintf(p, sizeof p, "%s.new", save); CHECK(access(p, F_OK) != 0, "the swapped-out old version is deleted (no .new left)");

    printf("④ DM_TEST_FS_FAIL=write:5:28\n");
    CHECK(write_save("save:/b", "4") == RES_PATH_NOT_FOUND, "(b does not exist: open fails, not counted as a write)");
    h_fs_CreateFile("save:/b", 0);
    CHECK(write_save("save:/b", "4") == RES_OK, "4th write succeeds");
    errno = 0; CHECK(write_save("save:/b", "5") == RES_FAIL && errno == 28, "5th write fails errno=28 (actually errno=%d)", errno);
    CHECK(write_save("save:/b", "6") == RES_OK, "6th write succeeds");
    CHECK(h_fs_Commit("save") == RES_FAIL && g_nfail == 2 && g_lasterr == 28, "that transaction's Commit is refused, front end notified errno=28 (%d times in total)", g_nfail);
    snprintf(p, sizeof p, "%s/b", save); CHECK(access(p, F_OK) != 0, "committed directory unchanged (no b)");
    snprintf(p, sizeof p, "%s/b", work); CHECK(access(p, F_OK) != 0, "work directory discarded (no b)");
    snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "new"), "committed directory a is still new");
    h_fs_CreateFile("save:/b", 0);
    CHECK(write_save("save:/b", "7") == RES_OK && h_fs_Commit("save") == RES_OK, "next transaction: write b=7, Commit succeeds");
    snprintf(p, sizeof p, "%s/b", save); CHECK(same(p, "7"), "final committed b = 7 (the next transaction's content)");
    CHECK(g_nfail == 2, "a successful transaction sends no notification (still %d times in total)", g_nfail);

    printf("⑤ remounting discards uncommitted content\n");
    CHECK(write_save("save:/a", "v9") == RES_OK, "write a=v9 without committing");
    g_nmnt = 0;                                                        // simulate a process restart: clear the mount table
    CHECK(h_fs_MountSave("save", NULL) == RES_OK, "remount");
    snprintf(p, sizeof p, "%s/a", work); CHECK(same(p, "new"), "work directory a is back to the committed version new");
    snprintf(p, sizeof p, "%s/b", work); CHECK(same(p, "7"), "work directory b = the committed 7");

    printf("⑥ failed writes are handled without exiting (DM_TEST_FS_FAILAT)\n");
    unsetenv("DM_TEST_FS_FAIL");
    // 6a Recloning after a refused commit fails: do not exit, the work directory is untouched and the committed version unchanged; the next commit is refused again and the reclone succeeds; the transaction after that commits normally
    setenv("DM_TEST_FS_FAILAT", "reclone:1", 1);
    CHECK(write_save("save:/a", "bad") == RES_OK, "write a=bad");
    save_poison(ENOSPC); int nf0 = g_nfail;   // a save write of this transaction failed
    CHECK(h_fs_Commit("save") == RES_FAIL && g_nfail == nf0 + 1, "this transaction is refused (injected reclone failure), the process is still alive, front end notified once");
    snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "new"), "committed directory a is still new");
    snprintf(p, sizeof p, "%s/a", work); CHECK(same(p, "bad"), "work directory not deleted (a is still bad)");
    CHECK(h_fs_Commit("save") == RES_FAIL && g_nfail == nf0 + 2, "still tainted: the next commit is refused too");
    snprintf(p, sizeof p, "%s/a", work); CHECK(same(p, "new"), "this time the reclone works: work directory a is back to new");
    snprintf(p, sizeof p, "%s.re", work); CHECK(access(p, F_OK) != 0, "no .re left");
    CHECK(write_save("save:/a", "good") == RES_OK && h_fs_Commit("save") == RES_OK, "next transaction writes a=good, commit succeeds");
    snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "good"), "committed a = good");
    // 6b Writing the guest name after a rename fails and the rollback fails too: do not exit; the file is in a transactional save, so this transaction's commit is refused and the committed version is unchanged; after recloning everything works
    setenv("DM_TEST_FS_FAILAT", "guestname:1,renameback:1", 1);
    h_fs_CreateFile("save:/c", 0); CHECK(write_save("save:/c", "c") == RES_OK, "write c");
    CHECK(h_fs_RenameFile("save:/c", "save:/d") != RES_OK, "rename c → d returns failure (both steps injected to fail), the process is still alive");
    nf0 = g_nfail; CHECK(h_fs_Commit("save") == RES_FAIL && g_nfail == nf0 + 1, "this transaction's commit is refused");
    snprintf(p, sizeof p, "%s/c", save); CHECK(access(p, F_OK) != 0, "committed directory has no c");
    snprintf(p, sizeof p, "%s/d", save); CHECK(access(p, F_OK) != 0, "committed directory has no d");
    snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "good"), "committed a is still good");
    CHECK(write_save("save:/a", "ok2") == RES_OK && h_fs_Commit("save") == RES_OK, "the next transaction commits as usual");
    // 6c Cloning the work directory at mount fails: do not exit; mount the committed directory read-only instead. Reads work, writes fail, commits are no-ops, the committed version is unchanged, and the front end is notified once; the next normal mount works as before
    setenv("DM_TEST_FS_FAILAT", "mountclone:1", 1); g_nmnt = 0; nf0 = g_nfail;
    snprintf(p, sizeof p, "rm -rf '%s'", work); system(p);
    CHECK(h_fs_MountSave("save", NULL) == RES_OK && g_nfail == nf0 + 1, "mount returns success, front end notified once (actually %d times)", g_nfail - nf0);
    CHECK(read_fs("save:/a", got, sizeof got) && !strcmp(got, "ok2"), "the read-only mount reads the committed a=ok2 (read %s)", got);
    CHECK(write_save("save:/a", "zzz") != RES_OK, "writes fail");
    CHECK(h_fs_Commit("save") == RES_OK, "commit is a no-op");
    snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "ok2"), "committed a is still ok2");
    unsetenv("DM_TEST_FS_FAILAT"); g_nmnt = 0;
    CHECK(h_fs_MountSave("save", NULL) == RES_OK && write_save("save:/a", "ok3") == RES_OK && h_fs_Commit("save") == RES_OK, "remount without injection: transactional as usual, writing a=ok3 and committing succeed");
    snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "ok3"), "committed a = ok3");

    printf("⑦ backslash paths on a save\n");
    {   uint64_t h; DirectoryEntry de[4]; int64_t cnt = 0; int32_t t = -1;
        CHECK(h_fs_CreateDirectory("save:\\dir") == RES_OK && h_fs_CreateFile("save:\\dir\\f", 0) == RES_OK && write_save("save:\\dir\\f", "bs") == RES_OK, "create and write save:\\dir\\f");
        CHECK(read_fs("save:/dir/f", got, sizeof got) && !strcmp(got, "bs"), "it is save:/dir/f");
        CHECK(h_fs_RenameFile("save:\\dir\\f", "save:\\dir\\g") == RES_OK && h_fs_GetEntryType(&t, "save:/dir/g") == RES_OK && t == ENT_FILE, "rename by backslash path");
        h = 0; CHECK(h_fs_OpenDirectory(&h, "save:\\dir", DIRMODE_FILE) == RES_OK && h_fs_ReadDirectory(&cnt, de, h, 4) == RES_OK && cnt == 1 && !strcmp(de[0].name, "g"), "the directory lists g, not a name with backslashes (%s)", cnt ? de[0].name : "-"); h_fs_CloseDirectory(h);
    }

    printf("⑧ a save folder that cannot clone, and symlinks in recursive deletes\n");
    {   g_nmnt = 0; g_clone_enotsup = 1; int nf1 = g_nfail;
        CHECK(h_fs_MountSave("save", NULL) == RES_OK && g_mnt[0].ro && g_nfail == nf1 + 1, "clonefile ENOTSUP: the committed save mounts read-only and the front end is told once");
        CHECK(read_fs("save:/a", got, sizeof got) && !strcmp(got, "ok3"), "the committed save still reads (a = %s)", got);
        CHECK(write_save("save:/a", "lost") != RES_OK, "a write is refused");
        snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "ok3"), "committed a is still ok3");
        g_clone_enotsup = 0; g_nmnt = 0;
        CHECK(h_fs_MountSave("save", NULL) == RES_OK && !g_mnt[0].ro, "with cloning back, the save mounts writable");
        char victim[1100], vf[1200], lnk[1200];
        snprintf(victim, sizeof victim, "%s/victim", root); mkdir(victim, 0755); snprintf(vf, sizeof vf, "%s/keep", victim); put(vf, "keep");
        CHECK(h_fs_CreateDirectory("save:/d") == RES_OK, "create save:/d");
        snprintf(lnk, sizeof lnk, "%s/d/lnk", work); CHECK(symlink(victim, lnk) == 0, "a symlink to a directory outside the save inside save:/d");
        CHECK(h_fs_DeleteDirRec("save:/d") == RES_OK && access(lnk, F_OK) && same(vf, "keep"), "DeleteDirectoryRecursively removes the symlink, not its target's files");
        CHECK(h_fs_CreateDirectory("save:/d") == RES_OK && symlink(victim, lnk) == 0, "the same again in a new save:/d");
        CHECK(h_fs_CleanDirRec("save:/d") == RES_OK && access(lnk, F_OK) && same(vf, "keep"), "CleanDirectoryRecursively removes the symlink, not its target's files");
        snprintf(lnk, sizeof lnk, "%s/lnk2", root); symlink(victim, lnk); errno = 0;
        CHECK(rm_tree(lnk) == -1 && errno == ENOTDIR && same(vf, "keep"), "rm_tree of a symlink to a directory refuses it (ENOTDIR) and leaves the target alone");
    }

    printf("⑨ Unmount: with one user it keeps the save's entry and lets its name be mounted again; with more, a save's entry is freed and the next save mount takes it\n");
    {   extern int g_test_users; g_nmnt = 0;
        CHECK(h_fs_MountSave("save", NULL) == RES_OK && write_save("save:/a", "keep") == RES_OK, "one user: mount, write a=keep without committing");
        // the name is held until Unmount, as on Horizon: DOOM Eternal's save jobs retry their mount until it fails no more, one job at a time
        CHECK(h_fs_MountSave("save", NULL) == RES_MOUNT_NAME_EXISTS && h_fs_MountDeviceSave("save") == RES_MOUNT_NAME_EXISTS && g_nmnt == 1, "one user: a second mount of the held name fails with 0x7802 (MountNameAlreadyExists)");
        h_fs_Unmount("save");
        CHECK(g_nmnt == 1 && !strcmp(g_mnt[0].name, "save") && read_fs("save:/a", got, sizeof got) && !strcmp(got, "keep"), "one user: Unmount leaves the mount and its uncommitted write (a = %s)", got);
        CHECK(h_fs_MountSave("save", NULL) == RES_OK && g_nmnt == 1 && read_fs("save:/a", got, sizeof got) && !strcmp(got, "keep"), "one user: after Unmount the name mounts again, the same entry with its write (a = %s)", got);
        CHECK(h_fs_MountSave("save", NULL) == RES_MOUNT_NAME_EXISTS, "and is held again");
        CHECK(h_fs_Commit("save") == RES_OK, "commit a=keep");
        g_test_users = 2; int i = 0;
        for (; i < MAX_MOUNT + 8; i++) { h_fs_Unmount("save"); if (h_fs_MountSave("save", NULL) != RES_OK) break; }
        CHECK(i == MAX_MOUNT + 8 && g_nmnt == 1 && g_mnt[0].txn_root == 0, "two users: %d Unmount + mount cycles keep one entry (table holds %d)", MAX_MOUNT + 8, g_nmnt);
        CHECK(h_fs_MountSave("save", NULL) == RES_MOUNT_NAME_EXISTS && g_nmnt == 1, "two users: a second mount of the held name fails with 0x7802");
        CHECK(write_save("save:/a", "drop") == RES_OK, "write a=drop without committing"); h_fs_Unmount("save");
        CHECK(!g_mnt[0].name[0], "Unmount frees the save's name");
        CHECK(h_fs_MountSave("save", NULL) == RES_OK && g_nmnt == 1 && read_fs("save:/a", got, sizeof got) && !strcmp(got, "keep"), "the mount after Unmount starts from the committed save, in the same entry (a = %s)", got);
        // an entry whose transaction another mounted name still shares is not taken: that name's pending writes live in it
        CHECK(h_fs_MountSave("alias", NULL) == RES_OK && g_nmnt == 2 && g_mnt[1].txn_root == 0, "an alias shares entry 0's transaction");
        CHECK(write_save("alias:/a", "pending") == RES_OK, "write a=pending through the alias"); h_fs_Unmount("save");
        CHECK(h_fs_MountSave("save", NULL) == RES_OK && g_nmnt == 3 && g_mnt[2].txn_root == 0, "a new mount of the save appends (entry 0 is the alias's transaction) and shares it (table holds %d)", g_nmnt);
        CHECK(read_fs("save:/a", got, sizeof got) && !strcmp(got, "pending") && h_fs_Commit("alias") == RES_OK, "and sees the alias's pending write (a = %s), which commits", got);
        snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "pending"), "committed a = pending");
        g_test_users = 1;
    }

    // PEANUTS begin: Unmount of add-on content, detached image slots, generation numbers, duplicate mounts, and lock-free image I/O
    printf("⑩ Unmount of add-on content (multi-DLC): folder, RomFS image, slot reuse, and open handles\n");
    {   extern int g_test_users; g_test_users = 1; g_nmnt = 0;
        char aocd[1100], d1[1200], d2[1200], f[1300];
        snprintf(aocd, sizeof aocd, "%s/aocd", root); mkdir(aocd, 0755);
        snprintf(d1, sizeof d1, "%s/1", aocd); mkdir(d1, 0755);
        snprintf(d2, sizeof d2, "%s/2", aocd); mkdir(d2, 0755);
        snprintf(f, sizeof f, "%s/dlc1.txt", d1); put(f, "one");
        snprintf(f, sizeof f, "%s/shared.txt", d1); put(f, "from1");
        snprintf(f, sizeof f, "%s/dlc2.txt", d2); put(f, "two");
        snprintf(f, sizeof f, "%s/shared.txt", d2); put(f, "from2");
        setenv("DM_AOC_DIR", aocd, 1);

        CHECK(h_fs_MountAoc("aoc", 1, NULL, 0) == RES_OK, "mount add-on 1 folder as aoc:");
        CHECK(read_fs("aoc:/dlc1.txt", got, sizeof got) && !strcmp(got, "one"), "reads add-on 1's file");
        CHECK(read_fs("aoc:/shared.txt", got, sizeof got) && !strcmp(got, "from1"), "reads add-on 1's shared file");
        h_fs_Unmount("aoc");
        CHECK(!h_fs_IsMounted("aoc"), "Unmount frees aoc: even with one user");
        CHECK(h_fs_MountAoc("aoc", 2, NULL, 0) == RES_OK && g_nmnt == 1, "mount add-on 2 folder as aoc:, reusing slot 0");
        CHECK(read_fs("aoc:/dlc2.txt", got, sizeof got) && !strcmp(got, "two"), "reads add-on 2's file");
        CHECK(read_fs("aoc:/shared.txt", got, sizeof got) && !strcmp(got, "from2"), "reads add-on 2's shared file");
        uint64_t fh = 0;
        CHECK(h_fs_OpenFile(&fh, "aoc:/dlc1.txt", MODE_READ) != RES_OK, "add-on 1's file is no longer on aoc:");
        h_fs_Unmount("aoc");

        // RomFS images 1.img (/a="dlc1", /u="only1") and 2.img (/a="dlc2", /u="only2")
        char aoci[1100], ip1[1200], ip2[1200], ip3[1200];
        snprintf(aoci, sizeof aoci, "%s/aoci", root); mkdir(aoci, 0755);
        snprintf(ip1, sizeof ip1, "%s/1.img", aoci); snprintf(ip2, sizeof ip2, "%s/2.img", aoci); snprintf(ip3, sizeof ip3, "%s/3.img", aoci);
        {   uint8_t img[32 + 9 + 3 * 24 + 2] = {0}; uint64_t hd[3] = {41, 3 * 24 + 2, 3};
            img_ent e[3] = {{1, 2, 0, 0, 0, 0}, {32, 4, 0, 1, 1, 0}, {36, 5, 1, 1, 1, 0}};
            memcpy(img, "DMROMFS1", 8); memcpy(img + 8, hd, sizeof hd); memcpy(img + 32, "dlc1only1", 9); memcpy(img + 41, e, sizeof e); memcpy(img + 41 + sizeof e, "au", 2);
            FILE *fp = fopen(ip1, "wb"); fwrite(img, 1, sizeof img, fp); fclose(fp);
            memcpy(img + 32, "dlc2only2", 9);
            fp = fopen(ip2, "wb"); fwrite(img, 1, sizeof img, fp); fclose(fp);
            fp = fopen(ip3, "wb"); fwrite("DMROMFS1", 1, 8, fp); fclose(fp);
        }
        setenv("DM_AOC_DIR", aoci, 1); g_nmnt = 0;
        int cycles = 0;
        for (; cycles < MAX_MOUNT + 8; cycles++) {
            int idx = (cycles & 1) ? 2 : 1;
            if (h_fs_MountAoc("aoc", idx, NULL, 0) != RES_OK) break;
            if (!read_fs("aoc:/a", got, sizeof got) || strcmp(got, idx == 1 ? "dlc1" : "dlc2")) break;
            h_fs_Unmount("aoc");
            if (g_mnt[0].img != NULL) break;
        }
        CHECK(cycles == MAX_MOUNT + 8 && g_nmnt == 1 && !g_mnt[0].img, "%d image mount/unmount cycles reuse slot 0 and close each image", MAX_MOUNT + 8);

        // Open file handle kept across Unmount("aoc") + MountAoc("aoc", 2): mount slot 0 is freed immediately while detached image slot stays alive
        CHECK(h_fs_MountAoc("aoc", 1, NULL, 0) == RES_OK, "mount add-on 1 image");
        int si1 = g_mnt[0].img_slot;
        uint64_t h1 = 0; CHECK(h_fs_OpenFile(&h1, "aoc:/u", MODE_READ) == RES_OK && h1, "open aoc:/u on add-on 1");
        h_fs_Unmount("aoc");
        CHECK(!g_mnt[0].name[0] && g_mnt[0].img == NULL && g_imgs[si1].img != NULL && g_imgs[si1].closing, "unmounted with an open file: mount slot freed, detached image kept alive");
        CHECK(h_fs_MountAoc("aoc", 2, NULL, 0) == RES_OK && g_nmnt == 1 && g_mnt[0].img_slot != si1, "mount add-on 2 reuses mount slot 0 immediately with a new image slot");
        CHECK(read_fs("aoc:/a", got, sizeof got) && !strcmp(got, "dlc2"), "aoc: now reads add-on 2");
        size_t nread = 0; memset(got, 0, sizeof got);
        CHECK(h_fs_ReadFile(&nread, h1, 0, got, sizeof got - 1) == RES_OK && nread == 5 && !strcmp(got, "only1"), "the open handle from add-on 1 still reads add-on 1 (%s)", got);
        h_fs_CloseFile(h1);
        CHECK(g_imgs[si1].img == NULL && !g_imgs[si1].in_use, "closing the last open handle closes the detached unmounted image and frees its image slot");
        h_fs_Unmount("aoc");

        // Duplicate mount + single unmount, and conflicting duplicate mount (0x7802)
        CHECK(h_fs_MountAoc("aoc", 1, NULL, 0) == RES_OK, "duplicate mount test: first mount aoc 1");
        CHECK(h_fs_MountAoc("aoc", 1, NULL, 0) == RES_OK && g_mnt[0].mount_refs == 2, "duplicate mount of same target increments mount_refs");
        CHECK(h_fs_MountAoc("aoc", 2, NULL, 0) == RES_MOUNT_NAME_EXISTS, "duplicate mount of different target under same name returns 0x7802");
        h_fs_Unmount("aoc");
        CHECK(h_fs_IsMounted("aoc") && read_fs("aoc:/a", got, sizeof got) && !strcmp(got, "dlc1"), "single Unmount keeps mount alive while mount_refs > 0");
        h_fs_Unmount("aoc");
        CHECK(!h_fs_IsMounted("aoc"), "second Unmount frees mount when mount_refs reaches 0");

        // Handle generation mismatch after image slot reuse
        CHECK(h_fs_MountAoc("aoc", 1, NULL, 0) == RES_OK, "generation test: mount add-on 1");
        int gsi = g_mnt[0].img_slot; uint16_t gen1 = g_imgs[gsi].gen;
        uint64_t stale_h = 0; CHECK(h_fs_OpenFile(&stale_h, "aoc:/u", MODE_READ) == RES_OK && stale_h, "open handle on add-on 1");
        h_fs_CloseFile(stale_h);
        h_fs_Unmount("aoc");
        CHECK(h_fs_MountAoc("aoc", 2, NULL, 0) == RES_OK && g_mnt[0].img_slot == gsi && g_imgs[gsi].gen != gen1, "reusing image slot increments generation");
        uint64_t h2 = 0; CHECK(h_fs_OpenFile(&h2, "aoc:/u", MODE_READ) == RES_OK && atomic_load(&g_imgs[gsi].refs) == 1, "open handle on add-on 2 (refs=1)");
        int64_t stale_sz = -1;
        CHECK(h_fs_ReadFile(&nread, stale_h, 0, got, sizeof got - 1) != RES_OK, "stale handle ReadFile fails after slot reuse");
        CHECK(h_fs_GetFileSize(&stale_sz, stale_h) != RES_OK, "stale handle GetFileSize fails after slot reuse");
        h_fs_CloseFile(stale_h);
        CHECK(atomic_load(&g_imgs[gsi].refs) == 1, "stale handle CloseFile does not unbalance new image's refcount (refs=%d)", atomic_load(&g_imgs[gsi].refs));
        CHECK(h_fs_ReadFile(&nread, h2, 0, got, sizeof got - 1) == RES_OK && nread == 5 && !strcmp(got, "only2"), "new handle still reads add-on 2");
        h_fs_CloseFile(h2);
        h_fs_Unmount("aoc");

        // Failed soft add-on mount cleans up slot without leaking
        CHECK(h_fs_MountAoc("aoc", 3, NULL, 0) == RES_TARGET_NOT_FOUND && !h_fs_IsMounted("aoc"), "failed soft add-on mount returns target not found and does not leave mount");
        CHECK(h_fs_MountAoc("aoc", 1, NULL, 0) == RES_OK && g_nmnt == 1, "subsequent mount reuses slot cleanly after failed soft mount");

        // Image ReadFile / GetFileSize / CloseFile do not block on g_path_lock (simulating Android save commit/copy)
        uint64_t ch = 0; CHECK(h_fs_OpenFile(&ch, "aoc:/u", MODE_READ) == RES_OK && ch, "open handle for lock-free I/O test");
        h_fs_Unmount("aoc");
        pthread_mutex_lock(&g_path_lock);
        io_arg arg = {ch, 0};
        pthread_t th; pthread_create(&th, NULL, io_worker, &arg);
        pthread_join(th, NULL);
        pthread_mutex_unlock(&g_path_lock);
        CHECK(arg.ok, "image GetFileSize, ReadFile, and CloseFile complete while g_path_lock is held");

        // Multi-user save slot with open save fd is not reused by non-save mount until fd closes
        g_nmnt = 0; g_test_users = 2;
        CHECK(h_fs_MountSave("save", NULL) == RES_OK, "multi-user: mount save in slot 0");
        uint64_t sfh = 0; CHECK(h_fs_OpenFile(&sfh, "save:/a", MODE_WRITE) == RES_OK && sfh, "open save file on slot 0");
        h_fs_Unmount("save");
        CHECK(h_fs_MountAoc("aoc", 1, NULL, 0) == RES_OK && g_nmnt == 2 && !strcmp(g_mnt[1].name, "aoc"), "non-save mount skips slot 0 while save fd is open");
        h_fs_Unmount("aoc");
        h_fs_CloseFile(sfh);
        CHECK(h_fs_MountAoc("aoc", 1, NULL, 0) == RES_OK && g_nmnt == 2 && !strcmp(g_mnt[0].name, "aoc"), "once save fd closes, slot 0 can be reused");
        h_fs_Unmount("aoc");
        g_test_users = 1;
        unsetenv("DM_AOC_DIR");

        // ReadFile EFAULT retry behavior (#1444): >8 EFAULTs with forward progress succeed; persistent zero-progress EFAULT fails after 8 retries
        printf("ReadFile EFAULT retries (#1444)\n");
        enum { EF_SZ = 52 * 1024 };   // 13 x 4 KiB chunks -> 12 EFAULTs across the read (> 8)
        char ef_dir[1100], ef_file[1200]; snprintf(ef_dir, sizeof ef_dir, "%s/ef_rom", root); mkdir(ef_dir, 0755);
        snprintf(ef_file, sizeof ef_file, "%s/big.bin", ef_dir);
        uint8_t *ef_want = malloc(EF_SZ), *ef_got = calloc(1, EF_SZ);
        for (size_t i = 0; i < EF_SZ; i++) ef_want[i] = (uint8_t)((i * 31u + 7u) & 0xffu);
        { FILE *f = fopen(ef_file, "wb"); fwrite(ef_want, 1, EF_SZ, f); fclose(f); }
        g_nmnt = 0; setenv("DM_ROMFS", ef_dir, 1); unsetenv("DM_ROMFS_OVERLAY");
        CHECK(h_fs_MountRom("efrom", NULL, 0) == RES_OK, "mount folder for ReadFile EFAULT tests");
        uint64_t efh = 0; CHECK(h_fs_OpenFile(&efh, "efrom:/big.bin", MODE_READ) == RES_OK && efh, "open 52 KiB file for EFAULT tests");
        size_t efgot = 0;
        g_rmode = 1; g_rcalls = 0; g_rprep = 0; g_rfaults = 0; g_rstep_armed = 0;
        Result efr = h_fs_ReadFile(&efgot, efh, 0, ef_got, EF_SZ);
        g_rmode = 0;
        CHECK(efr == RES_OK && efgot == EF_SZ && !memcmp(ef_got, ef_want, EF_SZ) && g_rfaults == 12 && g_rprep == 13,
              "ReadFile survives 12 forward-progress EFAULTs across 52 KiB (got=%zu faults=%d preps=%d)", efgot, g_rfaults, g_rprep);
        efgot = 0;
        g_rmode = 2; g_rcalls = 0; g_rprep = 0; g_rfaults = 0; g_rstep_armed = 0;
        Result efz = h_fs_ReadFile(&efgot, efh, 0, ef_got, EF_SZ);
        g_rmode = 0;
        CHECK(efz != RES_OK && g_rcalls == 9 && g_rprep == 9,
              "ReadFile fails cleanly after 8 zero-progress EFAULT retries (rcalls=%d preps=%d)", g_rcalls, g_rprep);
        h_fs_CloseFile(efh);
        h_fs_Unmount("efrom");
        free(ef_want); free(ef_got);
    }
    // PEANUTS end

    printf("⑪ Read-only mount of this program's save data (MountSaveDataReadOnly, IsSaveDataExisting)\n");
    {   g_nmnt = 0;
        CHECK(h_fs_SaveExisting(DM_GAME_PROGRAM_ID, NULL) == 1, "IsSaveDataExisting answers yes for this program");
        CHECK(h_fs_SaveExisting(0, NULL) == 1, "IsSaveDataExisting treats app=0 as this program");
        CHECK(h_fs_SaveExisting(DM_GAME_PROGRAM_ID + 1, NULL) == 0, "IsSaveDataExisting answers no for another program");
        CHECK(h_fs_MountSaveRO("ro_other", DM_GAME_PROGRAM_ID + 1, NULL) == RES_TARGET_NOT_FOUND && !mnt_find("ro_other"), "MountSaveDataReadOnly refuses another program and leaves no mount");
        CHECK(h_fs_MountSaveRO("savero", DM_GAME_PROGRAM_ID, NULL) == RES_OK && read_fs("savero:/a", got, sizeof got) && !strcmp(got, "pending"), "MountSaveDataReadOnly mounts this program's committed save read-only (a = %s)", got);
        CHECK(write_save("savero:/a", "nope") != RES_OK, "writing through the read-only save mount fails");
        h_fs_Unmount("savero");
        CHECK(!mnt_find("savero"), "Unmount releases the read-only save mount");
        CHECK(h_fs_MountSaveRO("savero0", 0, NULL) == RES_OK && read_fs("savero0:/a", got, sizeof got) && !strcmp(got, "pending"), "MountSaveDataReadOnly treats app=0 as this program");
        h_fs_Unmount("savero0");
    }

    char cmd[1200]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", root); system(cmd);
    printf("== %d checks, %d failed ==\n", checks, fails);
    return fails != 0;
}
