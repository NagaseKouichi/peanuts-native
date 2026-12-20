// PEANUTS: a game profile's fixed-address row for Unreal's allocator (game.tsv ue_malloc; android/app/build.gradle ueMallocOf passes the rows as DM_UE_MALLOC; hle_uemalloc.c).
// For a main the rewriter cannot search (no FMallocBinned3 name: Unreal Engine 3), the profile names where the allocator object, its vtable and the rewriter's cut are, for one
// exact main build. Rows: "<main build>,<layout>,<obj>,<vtable>,<cut>,<cut_insn>", ';' between them. Plain C, no host state, so the tests build it on Linux
// (dm/tools/tests/test_ue_malloc_row.py, peanuts/tests/test_profile_ue_malloc.py)
#ifndef DM_UE_MALLOC_ROW_H
#define DM_UE_MALLOC_ROW_H
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// The slot layouts of hle_uemalloc.c (k_lay), by the names a profile row uses
enum { UE5, UE4_27, UE5_6, UE3, UE4_20, UE_NLAYOUT };   // PEANUTS(upstream-candidate): UE4_20
static const char *const uem_layout_name[UE_NLAYOUT] = { [UE5] = "UE5", [UE4_27] = "UE4_27", [UE5_6] = "UE5_6", [UE3] = "UE3", [UE4_20] = "UE4_20" };

struct uem_row { int layout; uint64_t obj, vtable, cut; uint32_t cut_insn; };
#define UEM_SPEC_SIZE 1024

static inline int uem_hex(const char *s, uint64_t *v) {   // 0x and 1 to 16 hex digits, nothing else
    size_t n = strlen(s);
    if (n < 3 || n > 18 || s[0] != '0' || s[1] != 'x') return 0;
    for (const char *p = s + 2; *p; p++) if (!strchr("0123456789abcdefABCDEF", *p)) return 0;
    errno = 0; char *end; *v = strtoull(s + 2, &end, 16);
    return !errno && !*end;
}

// The row of main build `build` from spec: 1 (out holds it), 0 (no row for this build; spec empty or other builds only), -1 (spec malformed: any row of it, or two rows
// for one build, whichever build asks). A malformed spec gives -1 whatever build it names, so a typo never passes as "not this build"
static inline int uem_parse(const char *spec, const char *build, struct uem_row *out) {
    struct uem_row got = {0}; int found = 0, nrows = 0;
    char seen[UEM_SPEC_SIZE / 40][33];   // the builds of the rows so far (a row is longer than 40 bytes): one row per build
    if (!spec || !*spec) return 0;
    char buf[UEM_SPEC_SIZE];
    if (strlen(spec) >= sizeof buf) return -1;
    strcpy(buf, spec);
    char *rs = NULL;
    for (char *row = strtok_r(buf, ";", &rs); row; row = strtok_r(NULL, ";", &rs)) {
        char *f[7]; int n = 0; char *p = row;
        for (;;) {   // split on ',' keeping empty fields, so "a,,b" is refused
            if (n == 7) return -1;
            f[n++] = p; char *c = strchr(p, ',');
            if (!c) break;
            *c = 0; p = c + 1;
        }
        if (n != 6 || strlen(f[0]) != 32) return -1;
        for (const char *q = f[0]; *q; q++) if (!strchr("0123456789abcdef", *q)) return -1;
        int L = -1;
        for (int k = 0; k < UE_NLAYOUT; k++) if (!strcmp(f[1], uem_layout_name[k])) L = k;
        uint64_t obj, vt, cut, insn;
        if (L < 0 || !uem_hex(f[2], &obj) || !uem_hex(f[3], &vt) || !uem_hex(f[4], &cut) || !uem_hex(f[5], &insn) || !insn || insn > UINT32_MAX) return -1;
        if (obj % 8 || vt % 8 || cut % 4) return -1;
        for (int k = 0; k < nrows; k++) if (!strcmp(seen[k], f[0])) return -1;
        if (nrows == (int)(sizeof seen / sizeof seen[0])) return -1;
        memcpy(seen[nrows++], f[0], 33);
        if (build && !strcmp(f[0], build)) {
            found = 1; got = (struct uem_row){ L, obj, vt, cut, (uint32_t)insn };
        }
    }
    if (found) *out = got;
    return found;
}

// Why the row does not fit main (NULL: it does): the cut inside main's code, the vtable (nslot words) past the code and the object (one word) in the data, all inside the image
static inline const char *uem_check(const struct uem_row *r, unsigned nslot, uint64_t text_end, uint64_t ro_off, uint64_t data_off, uint64_t size) {
    if (text_end < 4 || !ro_off || !data_off || text_end > size || data_off > size) return "main has no segment table from the rewriter";
    if (r->cut > text_end - 4) return "its cut is not in main's code";
    if (r->vtable < ro_off || r->vtable > size || (size - r->vtable) / 8 < nslot) return "its vtable is not in main's read-only or data segments";
    if (r->obj < data_off || r->obj > size - 8) return "its object is not in main's data";
    return NULL;
}

// The rewriter's cut of Unreal Engine 3's GMalloc setup (patch_nso.py ue3_gmalloc_sites; fixups UE3_GMALLOC_OBJ, UE3_GMALLOC_VT, UE3_GMALLOC_CUT) as a row of layout UE3 (out), checked
// as a profile's row is: aligned and inside main (uem_check). The host then reads main's word at the cut, which must be a b (uem_cut_is_b): the rule's, not the setup's own code
static inline const char *uem_rule_row(uint64_t obj, uint64_t vt, uint64_t cut, struct uem_row *out, unsigned nslot, uint64_t text_end, uint64_t ro_off, uint64_t data_off, uint64_t size) {
    *out = (struct uem_row){ UE3, obj, vt, cut, 0 };
    if (!obj || !vt || !cut || obj % 8 || vt % 8 || cut % 4) return "the rewriter's cut is not aligned";
    return uem_check(out, nslot, text_end, ro_off, data_off, size);
}
static inline int uem_cut_is_b(uint32_t w) { return w >> 26 == 0x05; }
#endif
