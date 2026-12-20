// direct_test: tests NSP Direct Stage 2 C APIs (nximport_extract_exefs and nximport_romfs_*) on Linux and Windows,
// using synthetic encrypted NSP / XCI / LZ4 / DLC dumps from nsp_fixture.h (no game data or console keys).
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "nximport.h"
#include "nx_internal.h"
#include "nsp_fixture.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("  FAIL "); } else printf("  ok   "); printf(__VA_ARGS__); printf("\n"); } while (0)

static int file_exists(const char *p) { struct stat st; return !stat(p, &st) && S_ISREG(st.st_mode); }
static int dir_exists(const char *p) { struct stat st; return !stat(p, &st) && S_ISDIR(st.st_mode); }

static char *read_text(const char *p) {
    FILE *f = fopen(p, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n < 0) { fclose(f); return NULL; }
    char *b = malloc((size_t)n + 1); if (!b) { fclose(f); return NULL; }
    if (n && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); fclose(f); return NULL; }
    b[n] = 0; fclose(f); return b;
}

static int verify_romfs_files(const char *spec, const FxFile *files, int nfiles) {
    NxRomfs *r = nximport_romfs_open(spec);
    if (!r) return 1;
    int bad = 0;
    uint8_t *buf = malloc(400000);
    for (int i = 0; i < nfiles; i++) {
        int64_t idx = nximport_romfs_find(r, files[i].path);
        if (idx < 0) { bad++; continue; }
        const NxRomfsEnt *e = nximport_romfs_entries(r);
        if (e[idx].is_dir || e[idx].size != files[i].size) { bad++; continue; }
        uint64_t off = 0;
        size_t step = 1 + (size_t)(i * 3571 % 16384);
        while (off < files[i].size) {
            int64_t got = nximport_romfs_read(r, (uint64_t)idx, off, buf, step);
            if (got <= 0 || memcmp(buf, files[i].data + off, (size_t)got)) { bad++; break; }
            off += (uint64_t)got;
        }
    }
    free(buf);
    nximport_romfs_close(r);
    return bad;
}

typedef struct { NxRomfs *r; const FxFile *f; int nf; int reads; int bad; uint64_t seed; } MtJob;
static void *mt_worker(void *arg) {
    MtJob *j = arg;
    uint64_t rng = j->seed;
    uint8_t *buf = malloc(65536);
    for (int i = 0; i < j->reads; i++) {
        rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
        const FxFile *f = &j->f[rng % (uint64_t)j->nf];
        if (!f->size) continue;
        int64_t idx = nximport_romfs_find(j->r, f->path);
        if (idx < 0) { j->bad++; continue; }
        rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
        uint64_t off = rng % f->size;
        size_t len = 1 + (size_t)(rng % 16384);
        if (off + len > f->size) len = (size_t)(f->size - off);
        int64_t got = nximport_romfs_read(j->r, (uint64_t)idx, off, buf, len);
        if (got != (int64_t)len || memcmp(buf, f->data + off, len)) j->bad++;
    }
    free(buf);
    return NULL;
}

static int export_fixture(const char *dir) {
    char keys[600], tid[17], out[600], exp_tsv[600];
    snprintf(keys, sizeof keys, "%s/prod.keys", dir);
    FxKeys k; fx_keys_make(&k, keys);
    if (nximport_keys(keys)) return 1;
    const uint64_t TID = 0x0100AAAA0000B000ull;
    snprintf(tid, sizeof tid, "%016llx", (unsigned long long)TID);
    FxGame plain, comp, card;
    fx_game(&k, dir, "plain", TID, 0, 0, &plain);
    fx_game(&k, dir, "lz4", TID, 1, 0, &comp);
    fx_game(&k, dir, "card", TID, 0, 1, &card);
    FxAddon dlc1;
    fx_addon(&k, dir, "dlc1", TID, 1, FX_TIK_COMMON, 3, &dlc1);
    const char *in_plain[3] = { plain.base, plain.upd, dlc1.path };
    snprintf(out, sizeof out, "%s/direct_plain", dir);
    if (nximport_extract_exefs(out, in_plain, 3, tid, NULL, NULL)) return 2;
    const char *in_lz4[2] = { comp.base, comp.upd };
    snprintf(out, sizeof out, "%s/direct_lz4", dir);
    if (nximport_extract_exefs(out, in_lz4, 2, tid, NULL, NULL)) return 3;
    const char *in_card[2] = { card.base, card.upd };
    snprintf(out, sizeof out, "%s/direct_card", dir);
    if (nximport_extract_exefs(out, in_card, 2, tid, NULL, NULL)) return 4;
    // Write raw expected bytes for Python parity verification
    snprintf(exp_tsv, sizeof exp_tsv, "%s/expected.tsv", dir);
    FILE *ef = fopen(exp_tsv, "wb");
    if (!ef) return 5;
    struct { const char *tag; const FxFile *f; int n; } sets[4] = {
        { "plain", plain.uf, plain.nuf },
        { "lz4", comp.uf, comp.nuf },
        { "card", card.uf, card.nuf },
        { "dlc1", dlc1.f, dlc1.nf },
    };
    for (int s = 0; s < 4; s++) {
        for (int i = 0; i < sets[s].n; i++) {
            char bin[700];
            snprintf(bin, sizeof bin, "%s/exp_%s_%d.bin", dir, sets[s].tag, i);
            FILE *bf = fopen(bin, "wb");
            if (!bf) { fclose(ef); return 6; }
            if (sets[s].f[i].size) fwrite(sets[s].f[i].data, 1, sets[s].f[i].size, bf);
            fclose(bf);
            fprintf(ef, "%s\t%s\t%zu\t%s\n", sets[s].tag, sets[s].f[i].path, sets[s].f[i].size, bin);
        }
    }
    fclose(ef);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--export-fixture")) return export_fixture(argv[2]);
    char dir[512];
#ifdef _WIN32
    const char *td = getenv("TEMP"); if (!td || !*td) td = ".";
    snprintf(dir, sizeof dir, "%s/nx_direct_test_%lu", td, (unsigned long)GetCurrentProcessId());
    _mkdir(dir);
#else
    const char *td = getenv("TMPDIR"); if (!td || !*td) td = "/tmp";
    snprintf(dir, sizeof dir, "%s/nx_direct_test-XXXXXX", td);
    if (!mkdtemp(dir)) { perror(dir); return 2; }
#endif
    char keys[600], tid[17];
    snprintf(keys, sizeof keys, "%s/prod.keys", dir);
    FxKeys k; fx_keys_make(&k, keys);
    CHECK(!nximport_keys(keys), "keys load");

    const uint64_t TID = 0x0100AAAA0000B000ull;
    snprintf(tid, sizeof tid, "%016llx", (unsigned long long)TID);

    FxGame plain, comp, card;
    fx_game(&k, dir, "plain", TID, 0, 0, &plain);
    fx_game(&k, dir, "lz4", TID, 1, 0, &comp);
    fx_game(&k, dir, "card", TID, 0, 1, &card);

    FxAddon dlc1, dlc_pers, dlc_xts;
    fx_addon(&k, dir, "dlc1", TID, 1, FX_TIK_COMMON, 3, &dlc1);
    fx_addon(&k, dir, "dlc_pers", TID, 2, FX_TIK_PERSONAL, 3, &dlc_pers);
    fx_addon(&k, dir, "dlc_xts", TID, 3, 0, 2, &dlc_xts);

    // 1. nximport_extract_exefs with base + update + DLC
    char out1[600], p[700];
    snprintf(out1, sizeof out1, "%s/direct_plain", dir);
    const char *in1[3] = { plain.base, plain.upd, dlc1.path };
    CHECK(!nximport_extract_exefs(out1, in1, 3, tid, NULL, NULL), "extract_exefs plain + update + dlc (%s)", nximport_last_error());
    snprintf(p, sizeof p, "%s/updates/131072/exefs/main", out1);
    CHECK(file_exists(p), "updates/131072/exefs/main extracted");
    snprintf(p, sizeof p, "%s/updates/131072/exefs/main.npdm", out1);
    CHECK(file_exists(p), "updates/131072/exefs/main.npdm extracted");
    snprintf(p, sizeof p, "%s/updates/131072/romfs", out1);
    CHECK(!dir_exists(p), "no romfs folder extracted on disk (zero RomFS copy)");
    snprintf(p, sizeof p, "%s/nsp-direct.tsv", out1);
    char *man = read_text(p);
    CHECK(man && strstr(man, "format\t1\n") && strstr(man, "title_id\t0100AAAA0000B000\n") && strstr(man, "version\t131072\n")
          && strstr(man, "base\t") && strstr(man, "update\t") && strstr(man, "aoc\t1\t0100AAAA0000C001\t"),
          "nsp-direct.tsv has expected format, title_id, version, base, update, and aoc rows");
    free(man);

    // Re-extracting base-only (v0) cleans stale updates/ and writes base/exefs/; the new version is staged first, and a staging folder a crash left goes
    snprintf(p, sizeof p, "%s/.staging", out1);
    nx_mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/.staging/left", out1);
    FILE *lf = fopen(p, "wb"); if (lf) fclose(lf);
    const char *in_base[1] = { plain.base };
    CHECK(!nximport_extract_exefs(out1, in_base, 1, tid, NULL, NULL), "re-extract base-only succeeds (%s)", nximport_last_error());
    CHECK(!file_exists(p), "the staging folder is gone after the extract");
    snprintf(p, sizeof p, "%s/updates/131072/exefs/main", out1);
    CHECK(!file_exists(p), "stale updates/ cleaned when switching back to base");
    snprintf(p, sizeof p, "%s/base/exefs/main", out1);
    CHECK(file_exists(p), "base/exefs/main present");

    // The staged folder moved into place where a folder cannot be renamed (issue #2524): entry by entry, and by copy where a file cannot be renamed either
    for (int how = NX_MOVE_ANY; how <= NX_MOVE_COPY; how++) {
        char src[700], dst[700], q[800];
        snprintf(src, sizeof src, "%s/mv_src_%d", dir, how); snprintf(dst, sizeof dst, "%s/mv_dst_%d", dir, how);
        snprintf(q, sizeof q, "%s/exefs", src); nx_mkdir(src, 0755); nx_mkdir(q, 0755);
        static uint8_t big[300000];
        for (size_t i = 0; i < sizeof big; i++) big[i] = (uint8_t)(i * 131 + (size_t)how);
        snprintf(q, sizeof q, "%s/exefs/main", src); FILE *f = fopen(q, "wb"); if (f) { fwrite(big, 1, sizeof big, f); fclose(f); }
        snprintf(q, sizeof q, "%s/exefs/empty", src); f = fopen(q, "wb"); if (f) fclose(f);
        snprintf(q, sizeof q, "%s/control.nacp", src); f = fopen(q, "wb"); if (f) { fputs("nacp", f); fclose(f); }
        if (how != NX_MOVE_ANY) {   // something of an earlier try is there: the folder is used, the file replaced
            snprintf(q, sizeof q, "%s/exefs", dst); nx_mkdir(dst, 0755); nx_mkdir(q, 0755);
            snprintf(q, sizeof q, "%s/exefs/main", dst); f = fopen(q, "wb"); if (f) { fputs("old", f); fclose(f); }
        }
        CHECK(!nx_move_tree(src, dst, how), "move a folder, how %d (%s)", how, nximport_last_error());
        snprintf(q, sizeof q, "%s/exefs/main", dst);
        char *got = NULL; long n = -1;
        f = fopen(q, "rb"); if (f) { got = malloc(sizeof big + 1); n = got ? (long)fread(got, 1, sizeof big + 1, f) : -1; fclose(f); }
        CHECK(n == (long)sizeof big && !memcmp(got, big, sizeof big), "how %d: the large file arrived whole (%ld bytes)", how, n);
        free(got);
        snprintf(q, sizeof q, "%s/exefs/empty", dst); CHECK(file_exists(q), "how %d: the empty file arrived", how);
        snprintf(q, sizeof q, "%s/control.nacp", dst); char *t = read_text(q); CHECK(t && !strcmp(t, "nacp"), "how %d: the file beside the folder arrived", how); free(t);
        snprintf(q, sizeof q, "%s/exefs/main.partial", dst); CHECK(!file_exists(q), "how %d: no .partial left", how);
        CHECK(!dir_exists(src), "how %d: the source folder is gone", how);
    }
    {
        char q[700], r[700];
        snprintf(q, sizeof q, "%s/mv_none", dir); snprintf(r, sizeof r, "%s/mv_none_dst", dir);
        CHECK(nx_move_tree(q, r, NX_MOVE_ANY) != 0 && strstr(nximport_last_error(), "cannot move"), "a source that is not there is an error (%s)", nximport_last_error());
    }
    {   // a folder in the way (the earlier version's, not removed) is not a refused rename: the move fails as before, and no file is mixed into it
        char src[700], dst[700], q[800];
        snprintf(src, sizeof src, "%s/mv_busy", dir); snprintf(dst, sizeof dst, "%s/mv_busy_dst", dir);
        nx_mkdir(src, 0755); nx_mkdir(dst, 0755);
        snprintf(q, sizeof q, "%s/main", src); FILE *f = fopen(q, "wb"); if (f) { fputs("new", f); fclose(f); }
        snprintf(q, sizeof q, "%s/subsdk1", dst); f = fopen(q, "wb"); if (f) { fputs("old", f); fclose(f); }
        CHECK(nx_move_tree(src, dst, NX_MOVE_ANY) != 0 && strstr(nximport_last_error(), "rename"), "a folder in the way stops the move (%s)", nximport_last_error());
        snprintf(q, sizeof q, "%s/main", dst); CHECK(!file_exists(q), "nothing was moved into the folder in the way");
        snprintf(q, sizeof q, "%s/main", src); CHECK(file_exists(q), "the source is left whole");
    }

    // 2. Direct RomFS reads: plain, LZ4, XCI, DLC, and one-shot read_file
    char spec[1400];
    snprintf(spec, sizeof spec, "nsp:%s|%s", plain.base, plain.upd);
    CHECK(!verify_romfs_files(spec, plain.uf, plain.nuf), "plain base+update: every file matches fixture");
    snprintf(spec, sizeof spec, "nsp:%s|%s", comp.base, comp.upd);
    CHECK(!verify_romfs_files(spec, comp.uf, comp.nuf), "LZ4 base+update: every file matches fixture");
    snprintf(spec, sizeof spec, "nsp:%s|%s", card.base, card.upd);
    CHECK(!verify_romfs_files(spec, card.uf, card.nuf), "XCI base+NSP update: every file matches fixture");
    snprintf(spec, sizeof spec, "nsp:%s|aoc/1", dlc1.path);
    CHECK(!verify_romfs_files(spec, dlc1.f, dlc1.nf), "DLC add-on 1: every file matches fixture");

    // Multithreaded concurrent reads over LZ4 compressed RomFS
    snprintf(spec, sizeof spec, "nsp:%s|%s", comp.base, comp.upd);
    NxRomfs *mr = nximport_romfs_open(spec);
    CHECK(mr != NULL, "LZ4 RomFS opens for multithreaded test");
    if (mr) {
        pthread_t th[4]; MtJob jobs[4]; int mt_bad = 0;
        for (int i = 0; i < 4; i++) {
            jobs[i] = (MtJob){ mr, comp.uf, comp.nuf, 1000, 0, 0x9E3779B97F4A7C15ull * (uint64_t)(i + 1) };
            pthread_create(&th[i], NULL, mt_worker, &jobs[i]);
        }
        for (int i = 0; i < 4; i++) { pthread_join(th[i], NULL); mt_bad += jobs[i].bad; }
        CHECK(!mt_bad, "4 threads x 1000 random ranges over LZ4 RomFS: 0 mismatches");
        nximport_romfs_close(mr);
    }

    // One-shot read_file (for RomfsCheck JNI)
    {
        uint8_t small[64];
        snprintf(spec, sizeof spec, "nsp:%s|%s", plain.base, plain.upd);
        const FxFile *f = NULL;
        for (int i = 0; i < plain.nuf; i++) if (plain.uf[i].size >= 64) { f = &plain.uf[i]; break; }
        CHECK(f != NULL, "found non-empty fixture file for read_file");
        if (f) {
            int64_t got = nximport_romfs_read_file(spec, f->path, small, sizeof small);
            CHECK(got == (int64_t)sizeof small && !memcmp(small, f->data, sizeof small), "nximport_romfs_read_file reads %s (%lld bytes)", f->path, (long long)got);
        }
        CHECK(nximport_romfs_read_file(spec, "no/such/file.txt", small, sizeof small) < 0, "nximport_romfs_read_file fails cleanly on missing file");
    }

    // 3. Refusal cases
    {
        char out_bad[600]; snprintf(out_bad, sizeof out_bad, "%s/direct_bad", dir);
        // NSZ refused (both .nsz and renamed to .nsp)
        FxNca n; memset(&n, 0, sizeof n); n.sec[0].present = 1; n.sec[0].fs_type = NX_FS_ROMFS; n.sec[0].crypt = 3; fx_put(&n.sec[0].body, NULL, 0x400);
        char nsz[600]; snprintf(nsz, sizeof nsz, "%s/packed.nsz", dir);
        fx_title(&k, nsz, TID, TID, 0, 0, &n, 0, 1, 0);
        const char *in_nsz[1] = { nsz };
        CHECK(nximport_extract_exefs(out_bad, in_nsz, 1, tid, NULL, NULL) != 0 && strstr(nximport_last_error(), "NSZ"), "NSZ refused (%s)", nximport_last_error());
        char nsz_as_nsp[600]; snprintf(nsz_as_nsp, sizeof nsz_as_nsp, "%s/renamed_nsz.nsp", dir);
        fx_title(&k, nsz_as_nsp, TID, TID, 0, 0, &n, 0, 1, 0);
        const char *in_nsz_nsp[2] = { plain.base, nsz_as_nsp };
        CHECK(nximport_extract_exefs(out_bad, in_nsz_nsp, 2, tid, NULL, NULL) != 0 && strstr(nximport_last_error(), ".ncz"),
              "renamed-NSZ .nsp refused with .ncz (%s)", nximport_last_error());
        // Personalized DLC refused
        const char *in_pers[2] = { plain.base, dlc_pers.path };
        CHECK(nximport_extract_exefs(out_bad, in_pers, 2, tid, NULL, NULL) != 0 && strstr(nximport_last_error(), "personalized"), "personalized ticket refused (%s)", nximport_last_error());
        // AES-XTS DLC refused
        const char *in_xts[2] = { plain.base, dlc_xts.path };
        CHECK(nximport_extract_exefs(out_bad, in_xts, 2, tid, NULL, NULL) != 0 && strstr(nximport_last_error(), "AES-XTS"), "AES-XTS refused (%s)", nximport_last_error());
        // Update without base refused
        const char *in_upd[1] = { plain.upd };
        CHECK(nximport_extract_exefs(out_bad, in_upd, 1, tid, NULL, NULL) != 0 && strstr(nximport_last_error(), "base"), "update without base refused (%s)", nximport_last_error());
        // Pipe in path refused
        const char *in_pipe[1] = { "bad|name.nsp" };
        CHECK(nximport_extract_exefs(out_bad, in_pipe, 1, tid, NULL, NULL) != 0 && strstr(nximport_last_error(), "'|'"), "pipe in path refused (%s)", nximport_last_error());
    }

    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
