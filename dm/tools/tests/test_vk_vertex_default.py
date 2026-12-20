"""Vertex shader inputs that no enabled attribute feeds read (0, 0, 0, 1) on the Android replay, as Maxwell gives an unfetched generic attribute
(dm/gfx/vk_android/vka_draw.c vin_build and vin_bind, run as they are in the production file, without a Vulkan device). Kirby and the Forgotten Land's
overworld trees multiply their albedo by attribute 7's w, which the game leaves disabled; with zeros they were drawn black. Reference: "Vertex inputs no
attribute feeds" in peanuts-docs/reference/rendering.md."""
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[3]
DRAW = REPO / 'dm/gfx/vk_android/vka_draw.c'

PRELUDE = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>
#include "dm/gfx/nvn/dmsh_abi_vk.h"
typedef uint64_t VkDeviceSize; typedef uintptr_t VkBuffer; typedef uintptr_t VkCommandBuffer; typedef int VkFormat;
enum { VK_FORMAT_UNDEFINED = 0, VK_FORMAT_R8G8B8A8_UNORM = 37, VK_FORMAT_R32G32B32A32_UINT = 107, VK_FORMAT_R32G32B32A32_SINT = 108,
       VK_FORMAT_R32G32B32A32_SFLOAT = 109, VK_VERTEX_INPUT_RATE_VERTEX = 0, VK_VERTEX_INPUT_RATE_INSTANCE = 1,
       VK_STRUCTURE_TYPE_VERTEX_INPUT_BINDING_DESCRIPTION_2_EXT = 1, VK_STRUCTURE_TYPE_VERTEX_INPUT_ATTRIBUTE_DESCRIPTION_2_EXT = 2 };
typedef struct { int sType; const void *pNext; uint32_t binding, stride; int inputRate; uint32_t divisor; } VkVertexInputBindingDescription2EXT;
typedef struct { int sType; const void *pNext; uint32_t location, binding; VkFormat format; uint32_t offset; } VkVertexInputAttributeDescription2EXT;
typedef struct { uint32_t fmt : 8, offset : 19, stream : 5; } va_st;
typedef struct { uint32_t stride, divisor; } vs_st;
typedef struct { uint64_t address, size; } NVNbufferRange;
typedef struct { va_st attr[16]; int nattr; vs_st stream[16]; NVNbufferRange vbuf[16]; } vka_dstate;
typedef struct { uint32_t vin_mask; uint64_t vin_types; } entry_t;
typedef struct { const entry_t *e; } vka_shader;
typedef struct { uint32_t vin_u, vin_s, vin_static; struct { uint32_t fmt, offset; uint8_t binding, used, pad[2]; } va[32];
                 struct { uint32_t stride, divisor; uint8_t used, pad[3]; } vb[33]; } vka_gkey;
typedef struct { VkBuffer buf; VkDeviceSize off; void *ptr; } vka_span;
static struct { uint32_t max_vin_bindings; int divisor, vin_dyn; } V = {32, 1, 1};
static VkCommandBuffer g_cb = 1; static int g_vb_filter = 1;
static vka_span g_zero = {11, 0, 0}, g_vdef = {22, 64, 0};
#define VRED(...) ((void)0)
#define VRED_ONCE(...) ((void)0)
#define UNPLACED(k, a) ((void)0)
#define VLOG(...) ((void)0)
#define VKA_VIN_CVT 16
static VkFormat vin_format(int f, int want, int *changed, int *retype, int *cvt) { (void)f; (void)want; (void)changed; (void)retype; (void)cvt; return VK_FORMAT_R8G8B8A8_UNORM; }
static uint64_t vka_gpu_addr_run(uint64_t a, uint64_t n, VkBuffer *b, VkDeviceSize *o) { *b = 33; *o = a; return n; }
static struct { VkBuffer b; VkDeviceSize o, sz; } bound[64]; static uint32_t nbound;
static void bind_vb(VkCommandBuffer cb, uint32_t first, uint32_t n, const VkBuffer *b, const VkDeviceSize *o, const VkDeviceSize *s, const void *st) {
    (void)cb; (void)st; for (uint32_t i = 0; i < n; i++) { bound[first + i].b = b[i]; bound[first + i].o = o[i]; bound[first + i].sz = s[i]; nbound++; } }
static void set_vin(VkCommandBuffer cb, uint32_t nb, const VkVertexInputBindingDescription2EXT *b, uint32_t na, const VkVertexInputAttributeDescription2EXT *a) {
    (void)cb; (void)nb; (void)b; (void)na; (void)a; }
static struct { void (*vkCmdBindVertexBuffers2)(VkCommandBuffer, uint32_t, uint32_t, const VkBuffer *, const VkDeviceSize *, const VkDeviceSize *, const void *);
                void (*vkCmdSetVertexInputEXT)(VkCommandBuffer, uint32_t, const VkVertexInputBindingDescription2EXT *, uint32_t, const VkVertexInputAttributeDescription2EXT *); }
    vk = {bind_vb, set_vin};
'''

MAIN = r'''
static const VkVertexInputAttributeDescription2EXT *attr_at(uint32_t loc) { for (uint32_t i = 0; i < VI.na; i++) if (VI.a[i].location == loc) return &VI.a[i]; return NULL; }
static const VkVertexInputBindingDescription2EXT *binding_of(uint32_t b) { for (uint32_t i = 0; i < VI.nb; i++) if (VI.b[i].binding == b) return &VI.b[i]; return NULL; }
int main(void) {
    float one; memcpy(&one, &g_vdef_words[3], 4);
    assert(g_vdef_words[0] == 0 && g_vdef_words[1] == 0 && g_vdef_words[2] == 0 && one == 1.0f);   // (0, 0, 0, 1)

    // Kirby's tree draw: attributes 0, 1, 6, 9, 13 enabled on stream 0; the shader also reads 7 (disabled: format 0) and 14 (past the count)
    vka_dstate d = {0}; d.nattr = 14; d.stream[0].stride = 32; d.vbuf[0].address = 0x405c0770c8ull; d.vbuf[0].size = 0x33e0;
    int on[] = {0, 1, 6, 9, 13}; for (int i = 0; i < 5; i++) { d.attr[on[i]].fmt = 0x22; d.attr[on[i]].offset = (uint32_t)(4 * i); }
    entry_t e = {.vin_mask = 1u << 0 | 1u << 1 | 1u << 6 | 1u << 7 | 1u << 9 | 1u << 13 | 1u << 14, .vin_types = (uint64_t)DMSH_VK_TYPE_UINT << (2 * 14)};
    vka_shader vs = {&e}; vka_gkey k = {0};
    vin_build(&d, &vs, &k);
    assert(VI.zero && VI.zb == 31);
    const VkVertexInputAttributeDescription2EXT *a7 = attr_at(7), *a14 = attr_at(14), *a6 = attr_at(6);
    assert(a7 && a7->binding == VI.zb && a7->offset == 0 && a7->format == VK_FORMAT_R32G32B32A32_SFLOAT);
    assert(a14 && a14->binding == VI.zb && a14->offset == 0 && a14->format == VK_FORMAT_R32G32B32A32_UINT);   // an integer input: the same 16 bytes
    assert(a6 && a6->binding == 0 && a6->format == VK_FORMAT_R8G8B8A8_UNORM);
    const VkVertexInputBindingDescription2EXT *zb = binding_of(VI.zb);
    assert(zb && zb->stride == 0 && zb->inputRate == VK_VERTEX_INPUT_RATE_VERTEX);   // every vertex and instance reads the same element

    vin_bind(&d);
    assert(bound[VI.zb].b == g_vdef.buf && bound[VI.zb].o == g_vdef.off && bound[VI.zb].sz == sizeof g_vdef_words);   // not the zero buffer
    assert(bound[0].b == 33 && bound[0].o == d.vbuf[0].address);

    // A stream with no buffer still reads zeros (Maxwell): only inputs without an attribute read the default
    vka_dstate d2 = d; d2.vbuf[0].address = 0; d2.vbuf[0].size = 0; VB.valid = 0; memset(bound, 0, sizeof bound);
    vin_build(&d2, &vs, &k); vin_bind(&d2);
    assert(bound[0].b == g_zero.buf && bound[VI.zb].b == g_vdef.buf);

    // Every input fed: no default binding at all
    entry_t e2 = {.vin_mask = 1u << 0 | 1u << 6}; vka_shader vs2 = {&e2};
    vin_build(&d, &vs2, &k); assert(!VI.zero && !binding_of(VI.zb));
    puts("ok"); return 0;
}
'''


class VertexDefault(unittest.TestCase):
    @unittest.skipUnless(shutil.which('cc'), 'C compiler required')
    def test_unfed_inputs_read_0001(self):
        src = DRAW.read_text()
        words = src[src.index('static const uint32_t g_vdef_words[4]'):]
        words = words[:words.index('\n') + 1]
        body = src[src.index('static struct { VkVertexInputBindingDescription2EXT b[33];'):]
        body = body[:body.index('    VB.valid = 1;\n}\n') + len('    VB.valid = 1;\n}\n')]
        with tempfile.TemporaryDirectory() as td:
            c = Path(td, 't.c'); exe = Path(td, 't')
            c.write_text(PRELUDE + words + body + MAIN)
            r = subprocess.run(['cc', '-std=c11', '-Wall', '-Wno-unused-function', '-Wno-unused-variable', '-I', str(REPO), str(c), '-o', str(exe)],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            r = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, 'ok'), r.stderr)

    def test_words_are_float_one_in_w(self):
        src = DRAW.read_text()
        line = src[src.index('static const uint32_t g_vdef_words[4]'):]
        vals = [int(v.strip().rstrip('u'), 0) for v in line[line.index('{') + 1:line.index('}')].split(',')]
        self.assertEqual(vals[:3], [0, 0, 0])
        self.assertEqual(struct.unpack('<f', struct.pack('<I', vals[3]))[0], 1.0)


if __name__ == '__main__':
    unittest.main()
