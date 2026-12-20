"""dm/host/ue_malloc_row.h, the parser of a profile's ue_malloc rows (DM_UE_MALLOC, hle_uemalloc.c), compiled under UBSan: the exact build gate, the known layouts, strict fields,
one row per build, and the bounds check that keeps the host from writing outside main. A malformed spec gives -1 for any build, so the host logs [RED] and writes nothing."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]

SOURCE = r'''
#include <assert.h>
#include <stdio.h>
#include "ue_malloc_row.h"
#define B "feae83dc9e9fb34c77d0a62f1fa9ae9f"
#define C "0123456789abcdef0123456789abcdef"
int main(void) {
    struct uem_row r = { .layout = -7 };
    // the row of the running build, exactly
    assert(uem_parse(B ",UE3,0x51818c0,0x329a408,0x192ec14,0x140004a4", B, &r) == 1);
    assert(r.layout == UE3 && r.obj == 0x51818c0 && r.vtable == 0x329a408 && r.cut == 0x192ec14 && r.cut_insn == 0x140004a4);
    // another build's row, or nothing: 0 and out untouched
    r.layout = -7;
    assert(uem_parse(B ",UE3,0x51818c0,0x329a408,0x192ec14,0x140004a4", C, &r) == 0 && r.layout == -7);
    assert(uem_parse("", B, &r) == 0 && uem_parse(NULL, B, &r) == 0 && r.layout == -7);
    assert(uem_parse(B ",UE3,0x51818c0,0x329a408,0x192ec14,0x140004a4", NULL, &r) == 0);
    // several builds: the matching one
    assert(uem_parse(C ",UE5,0x10,0x20,0x30,0xd503201f;" B ",UE4_20,0x18,0x28,0x34,0x1", B, &r) == 1 && r.layout == UE4_20 && r.obj == 0x18 && r.cut_insn == 1);
    assert(uem_parse(C ",UE5_6,0x10,0x20,0x30,0xd503201f", C, &r) == 1 && r.layout == UE5_6);
    assert(uem_parse(C ",UE4_27,0x10,0x20,0x30,0xd503201f", C, &r) == 1 && r.layout == UE4_27);
    // malformed: -1 whichever build asks
    static const char *bad[] = {
        B ",UE3,0x51818c0,0x329a408,0x192ec14",                       // a field short
        B ",UE3,0x51818c0,0x329a408,0x192ec14,0x140004a4,0x1",        // a field more
        B ",UE3,0x51818c0,,0x192ec14,0x140004a4",                     // an empty field
        B ",ue3,0x51818c0,0x329a408,0x192ec14,0x140004a4",            // layout names are exact
        B ",UE9,0x51818c0,0x329a408,0x192ec14,0x140004a4",
        "FEAE83DC9E9FB34C77D0A62F1FA9AE9F,UE3,0x51818c0,0x329a408,0x192ec14,0x140004a4",   // build IDs are lower case
        "feae83dc9e9fb34c77d0a62f1fa9ae9,UE3,0x51818c0,0x329a408,0x192ec14,0x140004a4",    // 31 digits
        B ",UE3,51818c0,0x329a408,0x192ec14,0x140004a4",              // not 0x
        B ",UE3,0x,0x329a408,0x192ec14,0x140004a4",
        B ",UE3,0x51818g0,0x329a408,0x192ec14,0x140004a4",
        B ",UE3,0x51818c0 ,0x329a408,0x192ec14,0x140004a4",
        B ",UE3,0x10000000000000000,0x329a408,0x192ec14,0x140004a4",  // wider than 64 bits
        B ",UE3,0x51818c0,0x329a408,0x192ec14,0x1140004a4",           // an instruction wider than 32 bits
        B ",UE3,0x51818c0,0x329a408,0x192ec14,0x0",                   // no instruction
        B ",UE3,0x51818c4,0x329a408,0x192ec14,0x140004a4",            // object not 8-aligned
        B ",UE3,0x51818c0,0x329a40c,0x192ec14,0x140004a4",            // vtable not 8-aligned
        B ",UE3,0x51818c0,0x329a408,0x192ec16,0x140004a4",            // cut not 4-aligned
        B ",UE3,0x51818c0,0x329a408,0x192ec14,0x140004a4;" B ",UE3,0x51818c0,0x329a408,0x192ec14,0x140004a4",   // two rows for one build
        C ",UE3,0x51818c0,0x329a408,0x192ec14,0x140004a4;garbage",   // a bad row beside another build's good one
    };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        if (uem_parse(bad[i], B, &r) != -1) { printf("accepted: %s\n", bad[i]); return 1; }
        if (uem_parse(bad[i], C, &r) != -1) { printf("accepted for another build: %s\n", bad[i]); return 1; }
    }
    char huge[UEM_SPEC_SIZE + 1]; memset(huge, 'a', sizeof huge - 1); huge[sizeof huge - 1] = 0;
    assert(uem_parse(huge, B, &r) == -1);
    // inside main: text [0, 0x1000), ro from 0x1000, data from 0x2000, image 0x3000
    struct uem_row ok = { UE3, 0x2000, 0x1000, 0xffc, 1 };
    assert(!uem_check(&ok, 25, 0x1000, 0x1000, 0x2000, 0x3000));
    struct uem_row t = ok; t.cut = 0x1000; assert(uem_check(&t, 25, 0x1000, 0x1000, 0x2000, 0x3000));      // cut past the code
    t = ok; t.vtable = 0xff8; assert(uem_check(&t, 25, 0x1000, 0x1000, 0x2000, 0x3000));                  // vtable in the code
    t = ok; t.vtable = 0x3000 - 24 * 8; assert(uem_check(&t, 25, 0x1000, 0x1000, 0x2000, 0x3000));        // vtable past the image end
    t = ok; t.vtable = 0x3000 - 25 * 8; assert(!uem_check(&t, 25, 0x1000, 0x1000, 0x2000, 0x3000));       // the last 25 words: fits
    t = ok; t.vtable = UINT64_MAX - 7; assert(uem_check(&t, 25, 0x1000, 0x1000, 0x2000, 0x3000));          // no wrap
    t = ok; t.obj = 0x1ff8; assert(uem_check(&t, 25, 0x1000, 0x1000, 0x2000, 0x3000));                     // object in read-only data
    t = ok; t.obj = 0x2ff8; assert(!uem_check(&t, 25, 0x1000, 0x1000, 0x2000, 0x3000));
    t = ok; t.obj = 0x3000; assert(uem_check(&t, 25, 0x1000, 0x1000, 0x2000, 0x3000));                     // past the image
    t = ok; t.obj = UINT64_MAX - 7; assert(uem_check(&t, 25, 0x1000, 0x1000, 0x2000, 0x3000));
    assert(uem_check(&ok, 25, 0, 0, 0, 0x3000));                                                          // no segment table
    assert(uem_check(&ok, 25, 0x1000, 0x1000, 0x4000, 0x3000));
    // the rewriter's UE3 GMalloc cut (fixups UE3_GMALLOC_OBJ / _VT / _CUT) as a layout UE3 row: the same bounds, aligned, none of the three 0
    assert(!uem_rule_row(0x2000, 0x1000, 0xffc, &t, 25, 0x1000, 0x1000, 0x2000, 0x3000) && t.layout == UE3 && t.obj == 0x2000 && t.vtable == 0x1000 && t.cut == 0xffc);
    assert(uem_rule_row(0x2004, 0x1000, 0xffc, &t, 25, 0x1000, 0x1000, 0x2000, 0x3000));   // object not 8-aligned
    assert(uem_rule_row(0x2000, 0x1004, 0xffc, &t, 25, 0x1000, 0x1000, 0x2000, 0x3000));   // vtable not 8-aligned
    assert(uem_rule_row(0x2000, 0x1000, 0xffe, &t, 25, 0x1000, 0x1000, 0x2000, 0x3000));   // cut not 4-aligned
    assert(uem_rule_row(0x2000, 0x1000, 0, &t, 25, 0x1000, 0x1000, 0x2000, 0x3000));       // no cut
    assert(uem_rule_row(0x2000, 0x1000, 0x1000, &t, 25, 0x1000, 0x1000, 0x2000, 0x3000));  // cut past the code
    assert(uem_rule_row(0x1ff8, 0x1000, 0xffc, &t, 25, 0x1000, 0x1000, 0x2000, 0x3000));   // object in read-only data
    // the word at the cut: the rule's b (Batman: Arkham Knight 1.0.5: a4040014), not the setup's own adrp (68cb0090)
    assert(uem_cut_is_b(0x140004a4) && uem_cut_is_b(0x17ffffff) && !uem_cut_is_b(0x9000cb68) && !uem_cut_is_b(0x940004a4) && !uem_cut_is_b(0xd503201f));
    puts("ok");
    return 0;
}
'''


@unittest.skipUnless(shutil.which('cc'), 'needs a C compiler')
class UeMallocRow(unittest.TestCase):
    def test_parser_and_bounds(self):
        with tempfile.TemporaryDirectory() as tmp:
            src, exe = pathlib.Path(tmp, 'row.c'), pathlib.Path(tmp, 'row')
            src.write_text(SOURCE)
            subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined,address', '-fno-sanitize-recover=all',
                            '-I', str(ROOT / 'dm/host'), str(src), '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
