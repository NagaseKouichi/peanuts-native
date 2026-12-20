// NVN textures as Vulkan images, and the texture / sampler pools as update-after-bind descriptor arrays.
// An image lives in its own device memory, not over the pool: Vulkan's optimal tiling is not the Tegra block-linear layout. A texture the CPU filled (packaged data, WriteTexels,
// a CPU write the dirty tracker saw: mtl_tex_cpu_written) is deswizzled from its pool storage (nvn_tex.c layout, tex/nvn_deswizzle.c) into scratch memory and copied in;
// every other texture starts cleared to zero and is GPU content from then on (render targets, copy destinations), as nvn_mtl.m's private textures are.
// Images are found by the texture's serial (the game copies texture objects by value). A texture over the same storage and shape as a live one shares its image, so a clear through
// one object and a present through another meet. Every image stays in VK_IMAGE_LAYOUT_GENERAL after its first use: no layout tracking until the draw path needs it
#if defined(__ANDROID__)
#include "vka.h"
#include "vka_poolslot.h"
#include "../nvn/nvn_mtl.h"
#include "../tex/nvn_deswizzle.h"
#include "../nvn/dmsh_abi_vk.h"
#include "../nvn/nvn_dirty.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "vka_zshare.h"
#include "vka_gml.h"
#include "vka_texlimit.h"
#include "vka_linger.h"   // PEANUTS
#include "vka_spvpatch.h"
#include "game_profile.h"
#include "vka_texown.h"
#include "vka_presentpin.h"   // PEANUTS(upstream-candidate): the present's pin only on a serial miss (dm/host/tests/t_android_presentpin.c)
#include "vka_sampfilter.h"   // PEANUTS
#include "vka_tbuf.h"   // PEANUTS: which GPU writes keep a texel buffer from being read through the CPU's copy
#include "vka_spanix.h"   // PEANUTS: the address indexes over g_gw (dm/host/tests/t_android_spanix.c)
#include "vka_texcontent.h"   // PEANUTS: which first-sampled textures take their content from their storage, NVN2 and NVN1 (dm/host/tests/t_android_texcontent.c)
#include "vka_texfollow.h"   // the follow rule: CPU-written textures for every game, kept off GPU-written storage (dm/host/tests/t_android_texfollow.c)
#include "vka_wbfollow.h"
#include "vka_raw32.h"   // PEANUTS: profile image_raw32 (id_view)
#include "vka_cubeview.h"   // PEANUTS(upstream-candidate): a cube view's layers, NVN cubes as Vulkan faces (view_of, storage_subres)
#include "vka_relist.h"   // a sampled view in a format the image's list lacks: the image remade with it (img_relist; dm/host/tests/t_android_relist.c)
#include "vka_sparse_plain.h"   // PEANUTS: profile sparse_plain_all, on by default (storage_mode, mirror_mip_storage, vka_tex_mirror_mip)
#include "vka_block_linear_spv.h"   // PEANUTS: the block-linear write-back shader (block_linear.comp)
#include "../nvn/nvn_tex.h"
#include "vka_imgfam.h"   // image families: live resolution variants share one allocation (DM_VK_IMG_FAMILY)
_Static_assert(VKIF_NVN_TARGET_2D == NVN_TEXTURE_TARGET_2D && VKIF_NVN_FLAGS == (NVN_TEXTURE_FLAGS_IMAGE | NVN_TEXTURE_FLAGS_COMPRESSIBLE)
               && VKIF_NVN_POOL_CPU_NO_ACCESS == NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS, "vka_imgfam.h's NVN values");

__attribute__((weak)) int dm_codec_is_video_mem(const void *mem, uint64_t size, uint32_t *stride) { (void)mem; (void)size; (void)stride; return 0; }
__attribute__((weak)) uint64_t dm_codec_video_gen(const void *mem) { (void)mem; return 0; }
__attribute__((weak)) uint64_t dm_codec_video_epoch(void) { return 1; }    // (no codec: no video pool, ever)
__attribute__((weak)) uint64_t dm_codec_video_writes(void) { return 0; }
__attribute__((weak)) int dm_movie_playing(void) { return 0; }
uint64_t vka_frame(void);

// ---------- Formats ----------
typedef struct { VkFormat vk; uint8_t kind, srgb; } fmt_ent;
static fmt_ent fmt_ent_of(int f) {
#define C(v) (fmt_ent){VK_FORMAT_##v, 0, 0}
#define U(v) (fmt_ent){VK_FORMAT_##v, 1, 0}
#define S(v) (fmt_ent){VK_FORMAT_##v, 2, 0}
#define SRGB(v) (fmt_ent){VK_FORMAT_##v, 0, 1}
    if (f >= 0x79 && f <= 0x86) return (fmt_ent){(VkFormat)(VK_FORMAT_ASTC_4x4_UNORM_BLOCK + 2 * (f - 0x79)), 0, 0};   // the 14 ASTC block sizes are in the same order in both enums
    if (f >= 0x87 && f <= 0x94) return (fmt_ent){(VkFormat)(VK_FORMAT_ASTC_4x4_UNORM_BLOCK + 2 * (f - 0x87)), 0, 1};
    switch (f) {
    case 0x01: case 0x51: case 0x52: return f == 0x01 ? C(R8_UNORM) : f == 0x51 ? U(R8_UINT) : S(R8_SINT);
    case 0x02: return C(R8_SNORM); case 0x03: return U(R8_UINT); case 0x04: return S(R8_SINT);
    case 0x05: return C(R16_SFLOAT); case 0x06: return C(R16_UNORM); case 0x07: return C(R16_SNORM); case 0x08: case 0x53: return U(R16_UINT); case 0x09: case 0x54: return S(R16_SINT);
    case 0x0A: return C(R32_SFLOAT); case 0x0B: case 0x55: return U(R32_UINT); case 0x0C: case 0x56: return S(R32_SINT);
    case 0x0D: return C(R8G8_UNORM); case 0x0E: return C(R8G8_SNORM); case 0x0F: case 0x57: return U(R8G8_UINT); case 0x10: case 0x58: return S(R8G8_SINT);
    case 0x11: return C(R16G16_SFLOAT); case 0x12: return C(R16G16_UNORM); case 0x13: return C(R16G16_SNORM); case 0x14: case 0x59: return U(R16G16_UINT); case 0x15: case 0x5A: return S(R16G16_SINT);
    case 0x16: return C(R32G32_SFLOAT); case 0x17: case 0x5B: return U(R32G32_UINT); case 0x18: case 0x5C: return S(R32G32_SINT);
    case 0x22: return C(R32G32B32_SFLOAT); case 0x23: case 0x61: return U(R32G32B32_UINT); case 0x24: case 0x62: return S(R32G32B32_SINT);
    case 0x25: case 0x6D: return C(R8G8B8A8_UNORM); case 0x26: case 0x6E: return C(R8G8B8A8_SNORM); case 0x27: case 0x6F: case 0x63: return U(R8G8B8A8_UINT); case 0x28: case 0x70: case 0x64: return S(R8G8B8A8_SINT);
    case 0x29: case 0x71: return C(R16G16B16A16_SFLOAT); case 0x2A: case 0x72: return C(R16G16B16A16_UNORM); case 0x2B: case 0x73: return C(R16G16B16A16_SNORM);
    case 0x2C: case 0x74: case 0x65: return U(R16G16B16A16_UINT); case 0x2D: case 0x75: case 0x66: return S(R16G16B16A16_SINT);
    case 0x2E: case 0x76: return C(R32G32B32A32_SFLOAT); case 0x2F: case 0x77: case 0x67: return U(R32G32B32A32_UINT); case 0x30: case 0x78: case 0x68: return S(R32G32B32A32_SINT);
    case 0x31: return (fmt_ent){VK_FORMAT_S8_UINT, 4, 0};
    case 0x32: return (fmt_ent){VK_FORMAT_D16_UNORM, 3, 0};
    case 0x33: return (fmt_ent){VK_FORMAT_X8_D24_UNORM_PACK32, 3, 0};
    case 0x34: return (fmt_ent){VK_FORMAT_D32_SFLOAT, 3, 0};
    case 0x35: return (fmt_ent){VK_FORMAT_D24_UNORM_S8_UINT, 5, 0};
    case 0x36: return (fmt_ent){VK_FORMAT_D32_SFLOAT_S8_UINT, 5, 0};
    case 0x37: case 0x38: return SRGB(R8G8B8A8_UNORM);
    case 0x39: return C(A4B4G4R4_UNORM_PACK16);   // Maxwell's packed formats start with R in the low bits
    case 0x3A: case 0x3B: return C(A1B5G5R5_UNORM_PACK16);
    case 0x3C: return C(B5G6R5_UNORM_PACK16); case 0x95: return C(R5G6B5_UNORM_PACK16);
    case 0x97: return C(A1R5G5B5_UNORM_PACK16);   // PEANUTS: BGR5A1, blue in the low bits and alpha in the top one (Naruto x Boruto Ultimate Ninja Storm Connections)
    case 0x3D: return C(A2B10G10R10_UNORM_PACK32); case 0x3E: case 0x6B: return U(A2B10G10R10_UINT_PACK32); case 0x69: return C(A2B10G10R10_SNORM_PACK32); case 0x6A: case 0x6C: return S(A2B10G10R10_SINT_PACK32);
    case 0x3F: return C(B10G11R11_UFLOAT_PACK32); case 0x40: return C(E5B9G9R9_UFLOAT_PACK32);
    case 0x41: return C(BC1_RGB_UNORM_BLOCK); case 0x42: return C(BC1_RGBA_UNORM_BLOCK); case 0x43: return C(BC2_UNORM_BLOCK); case 0x44: return C(BC3_UNORM_BLOCK);
    case 0x45: return SRGB(BC1_RGB_UNORM_BLOCK); case 0x46: return SRGB(BC1_RGBA_UNORM_BLOCK); case 0x47: return SRGB(BC2_UNORM_BLOCK); case 0x48: return SRGB(BC3_UNORM_BLOCK);
    case 0x49: return C(BC4_UNORM_BLOCK); case 0x4A: return C(BC4_SNORM_BLOCK); case 0x4B: return C(BC5_UNORM_BLOCK); case 0x4C: return C(BC5_SNORM_BLOCK);
    case 0x4D: return C(BC7_UNORM_BLOCK); case 0x4E: return SRGB(BC7_UNORM_BLOCK); case 0x4F: return C(BC6H_SFLOAT_BLOCK); case 0x50: return C(BC6H_UFLOAT_BLOCK);
    case 0x99: case 0x9A: return C(B8G8R8A8_UNORM); case 0x9B: case 0x9C: return SRGB(B8G8R8A8_UNORM);
    }
#undef C
#undef U
#undef S
#undef SRGB
    return (fmt_ent){VK_FORMAT_UNDEFINED, 0, 0};
}
static VkFormat srgb_twin(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8G8B8A8_UNORM: return VK_FORMAT_R8G8B8A8_SRGB; case VK_FORMAT_B8G8R8A8_UNORM: return VK_FORMAT_B8G8R8A8_SRGB;
    case VK_FORMAT_BC1_RGB_UNORM_BLOCK: return VK_FORMAT_BC1_RGB_SRGB_BLOCK; case VK_FORMAT_BC1_RGBA_UNORM_BLOCK: return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
    case VK_FORMAT_BC2_UNORM_BLOCK: return VK_FORMAT_BC2_SRGB_BLOCK; case VK_FORMAT_BC3_UNORM_BLOCK: return VK_FORMAT_BC3_SRGB_BLOCK; case VK_FORMAT_BC7_UNORM_BLOCK: return VK_FORMAT_BC7_SRGB_BLOCK;
    default: return f >= VK_FORMAT_ASTC_4x4_UNORM_BLOCK && f <= VK_FORMAT_ASTC_12x12_SRGB_BLOCK ? (VkFormat)(f + 1) : f;
    }
}
static VkFormat raw_unorm_twin(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8G8B8A8_SRGB: return VK_FORMAT_R8G8B8A8_UNORM;
    case VK_FORMAT_B8G8R8A8_SRGB: return VK_FORMAT_B8G8R8A8_UNORM;
    case VK_FORMAT_A8B8G8R8_SRGB_PACK32: return VK_FORMAT_A8B8G8R8_UNORM_PACK32;
    default: return f;
    }
}
static VkFormatFeatureFlags feats(VkFormat f) {
    static struct { VkFormat f; VkFormatFeatureFlags ff; } cache[128]; static int n; static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < n; i++) if (cache[i].f == f) { VkFormatFeatureFlags ff = cache[i].ff; pthread_mutex_unlock(&mu); return ff; }
    VkFormatProperties p; vk.vkGetPhysicalDeviceFormatProperties(V.pd, f, &p);
    if (n < 128) cache[n++].f = f, cache[n - 1].ff = p.optimalTilingFeatures;
    pthread_mutex_unlock(&mu);
    return p.optimalTilingFeatures;
}
static int fmt_of_slow(int nf, vka_fmt *o);
// By NVN format, answered once (the draws ask for every target and texture view: ~3% of the replay thread in format lookups and the feature cache's lock)
int vka_fmt_of(int nf, vka_fmt *o) {
    static _Atomic uint8_t st[512]; static vka_fmt memo[512];   // st: 0 unknown, 1 has a format (memo), 2 none
    if (nf >= 0 && nf < 512) {
        int k = atomic_load_explicit(&st[nf], memory_order_acquire);
        if (k == 1) { *o = memo[nf]; return 1; }
        if (k == 2) return 0;
        vka_fmt f; int ok = fmt_of_slow(nf, &f);
        if (ok) { memo[nf] = f; *o = f; }
        atomic_store_explicit(&st[nf], ok ? 1 : 2, memory_order_release);
        return ok;
    }
    return fmt_of_slow(nf, o);
}
static int fmt_of_slow(int nf, vka_fmt *o) {
    fmt_ent e = fmt_ent_of(nf); int bw, bh, bpb = nvn_fmt_bpb(nf, &bw, &bh);
    if (e.vk == VK_FORMAT_D24_UNORM_S8_UINT && !(feats(e.vk) & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) e.vk = VK_FORMAT_D32_SFLOAT_S8_UINT;
    if (e.vk == VK_FORMAT_X8_D24_UNORM_PACK32 && !(feats(e.vk) & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) e.vk = VK_FORMAT_D32_SFLOAT;
    if (e.vk == VK_FORMAT_UNDEFINED || !bpb || !(feats(e.vk) & (VK_FORMAT_FEATURE_TRANSFER_DST_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT))) {
        static uint64_t logged[4]; unsigned b = (unsigned)nf & 255;
        if (!(__atomic_fetch_or(&logged[b >> 6], 1ull << (b & 63), __ATOMIC_RELAXED) >> (b & 63) & 1)) VRED("NVN format %#x has no Vulkan format on this device (VkFormat %d)", nf, e.vk);
        return 0;
    }
    *o = (vka_fmt){e.vk, e.srgb ? srgb_twin(e.vk) : e.vk, e.kind, e.srgb, (uint8_t)bpb, (uint8_t)bw, (uint8_t)bh};
    return 1;
}
static VkImageAspectFlags aspect_of(int kind) { return kind == 3 ? VK_IMAGE_ASPECT_DEPTH_BIT : kind == 4 ? VK_IMAGE_ASPECT_STENCIL_BIT : kind == 5 ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_COLOR_BIT; }
static int compressed(const vka_fmt *f) { return f->bw > 1 || f->bh > 1; }

uint64_t vka_n_bar;    // full barriers recorded (vka_exec.c replay statistics)
uint64_t vka_n_sbar;   // PEANUTS: stage-scoped barriers recorded (vka_exec.c replay statistics)
// DM_VK_XP_TS=mask (experiment, live): a bottom-of-pipe timestamp (Turnip: a wait for idle) at chosen sites, to find which one the Turnip LRZ hang needs
// (peanuts-docs/reference/rendering.md "Turnip hangs in the first 3D frame of a cold run"): 1 after a pass end's barrier, 2 at an upload batch's end, 4 before a depth pass begins,
// 8 after every other full barrier
void vka_xp_ts(VkCommandBuffer cb, int site) {
    static PFN_vkCmdWriteTimestamp wr; static PFN_vkCmdResetQueryPool rs; static VkQueryPool qp; static int ok = -1; static _Atomic uint32_t qi;
    if (!(VKA_ENV("DM_VK_XP_TS", 0) & site) || !cb) return;
    if (ok < 0) {
        ok = 0; wr = (PFN_vkCmdWriteTimestamp)vk.vkGetDeviceProcAddr(V.dev, "vkCmdWriteTimestamp"); rs = (PFN_vkCmdResetQueryPool)vk.vkGetDeviceProcAddr(V.dev, "vkCmdResetQueryPool");
        PFN_vkCreateQueryPool cr = (PFN_vkCreateQueryPool)vk.vkGetDeviceProcAddr(V.dev, "vkCreateQueryPool");
        VkQueryPoolCreateInfo ci = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 4096};
        if (wr && rs && cr && !cr(V.dev, &ci, NULL, &qp)) ok = 1; else VRED("DM_VK_XP_TS: no timestamp query pool");
    }
    if (!ok) return;
    uint32_t q = atomic_fetch_add(&qi, 1) % 4096;
    if (cb == vka_rp_cb()) vka_enc_sync();
    rs(cb, qp, q, 1); wr(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, q);
}
void vka_barrier_at(VkCommandBuffer cb, const char *file, int line) {
    vka_n_bar++;
    { extern uint64_t vka_disp_cleared; VkCommandBuffer p = cb; if (cb && atomic_compare_exchange_strong(&vka_disp_pend, &p, VK_NULL_HANDLE)) vka_disp_cleared++; }   // this barrier also orders the dispatches before it (vka_disp_settle)
    VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    if (vka_gp_active) vka_gp_mark(cb, file, line);
    vka_xp_ts(cb, 8);
}
// PEANUTS begin: stage-scoped memory barrier (avoids ALL_COMMANDS -> ALL_COMMANDS drain when src/dst are narrower)
// DM_VK_BAR_SCOPED=0 (live): the full barrier instead, at every site (the pass end, clears outside a pass, the dispatch settle, inline uniform copies, transform
// feedback copies), as before #505/#562; the two sites that had no barrier before (the copies' first barrier, transform feedback's) get a full one too
int vka_bar_scoped(void) { return VKA_ENV("DM_VK_BAR_SCOPED", 1) != 0; }
void vka_barrier_stages_at(VkCommandBuffer cb, VkPipelineStageFlags src, VkAccessFlags src_acc, VkPipelineStageFlags dst, VkAccessFlags dst_acc, const char *file, int line) {
    if (!vka_bar_scoped()) { vka_barrier_at(cb, file, line); return; }
    vka_n_sbar++;
    if ((src & VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT) && (src_acc & VK_ACCESS_SHADER_WRITE_BIT) &&
        dst == VK_PIPELINE_STAGE_ALL_COMMANDS_BIT && (dst_acc & (VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT)) == (VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT)) {
        extern uint64_t vka_disp_cleared; VkCommandBuffer p = cb;
        if (cb && atomic_compare_exchange_strong(&vka_disp_pend, &p, VK_NULL_HANDLE)) vka_disp_cleared++;
    }
    VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = src_acc, .dstAccessMask = dst_acc};
    vk.vkCmdPipelineBarrier(cb, src, dst, 0, 1, &mb, 0, NULL, 0, NULL);
    if (vka_gp_active) vka_gp_mark(cb, file, line);
    vka_xp_ts(cb, 8);
}
// PEANUTS end
void vka_img_barrier(VkCommandBuffer cb, VkImage img, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
        .oldLayout = from, .newLayout = to, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = img,
        .subresourceRange = {aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS}};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &b);
}

// ---------- Images by serial ----------
typedef struct view_ent { struct view_ent *next; VkImageView v; VkFormat f; VkImageViewType t; VkImageAspectFlags asp; uint32_t l0, nl, a0, na; VkComponentMapping swz; } view_ent;
#define VKA_SMAP_IM vka_img
#include "vka_smap.h"
static vksm g_smap;   // (under g_tmu) texture serial -> image; the entry's im NULL = a texture that has no image (format refused)
static vka_img **g_live; static int g_nlive, g_livecap; static uint64_t g_live_gen;   // g_live_gen: raised when an image joins or leaves g_live (vka_tex_prepare's sorted list)
// Live images (2026-11-10): the list (g_live), each image's place in it and chains by storage address (vka_livemap.h). A new texture looked for an image of its storage and
// shape (vka_tex_get, same_shape) and for a GPU-written image over its storage (gpu_image_over) by walking every live image, and an image that went was looked for in the list
// the same way: Mario Kart World's race starts make 750-1,100 textures in one frame beside 2,600 live images, 2-6 million image reads, in frames where the replay thread
// spent 160-217 ms of its own CPU time (phone, Adreno 840 at a heat-capped 2.2 GHz; the walks' share was not measured: the [longframe] line's "new images" says it now)
#define VKA_LIVE_T vka_img
#include "vka_livemap.h"
static vkl_index g_lvx;   // (under g_tmu)
static void live_add(vka_img *im) { if (vkl_add(&g_live, &g_nlive, &g_livecap, &g_lvx, im)) g_live_gen++; }   // caller holds g_tmu
static void live_del(vka_img *im) { if (vkl_del(g_live, &g_nlive, &g_lvx, im)) g_live_gen++; }                // caller holds g_tmu; nothing when im is not live
static vka_img *live_first(const uint8_t *mem, int *k) { return vkl_first(g_live, g_nlive, &g_lvx, mem, k); }   // the live images whose storage starts at mem: the first, then live_next
static vka_img *live_next(const vka_img *im, const uint8_t *mem, int *k) { return vkl_next(g_live, g_nlive, &g_lvx, im, mem, k); }
static vksm g_cpuw;   // (under g_tmu) serials the CPU wrote before their image existed (a set: vksm with no images)
static pthread_mutex_t g_tmu = PTHREAD_MUTEX_INITIALIZER;
// Texture follow (vka_texfollow.h): DM_VK_TEX_FOLLOW, the GPU-written ranges, the GPU-write epoch and the rule's counters. g_tfcpuw: serials g_cpuw holds through the
// follow rule's flush mark (their image follows with the rule's checks: vka_img.tf). All under g_tmu except the mode
static vksm g_tfcpuw; static vka_gwr g_tfgw; static uint64_t g_tf_epoch, g_tf_n[VKA_TF_N];
static _Thread_local int g_tf_first, g_tf_empty, g_tf_rule, g_tf_rkey;   // storage_mode's answer for the texture it decided: tracked by the follow rule's first-use path / its storage all zero then /
                                                                         // tracked by the rule alone (vka_tf_takes: vka_img.tf) / the profile key the rule stood in for is set (vka_img.tf_key)
int nvn_tex_follow(void) { return vka_tf_mode(VKA_ENV("DM_VK_TEX_FOLLOW", 1)); }   // on for every game (0: the old path, the profile keys alone; hle_nvn.c reads it too: its weak default says 0 on the other hosts)
// Mode 0's own paths (a key's or WriteTexels' CPU-write mark, a CPU write over a live image, WriteTexels ending its tracking) take a texture back from the rule: from then on it
// is mode 0's, so the rule decides neither its uploads nor its write-back (vka_tf_wb_tracked). Caller holds g_tmu
static void tf_mark_mode0(uint64_t serial) { vksm_del(&g_tfcpuw, serial); }   // a mark in g_cpuw of mode 0's own: no longer the rule's alone
static void tf_img_mode0(vka_img *im) { if (im->par) im = im->par; im->tf = 0; }   // tracked through mode 0's path from now on (vka_img.tf_key no longer needed)
static void tf_img_untracked(vka_img *im) { im->tf = im->tf_key = 0; }   // no longer tracked, as in mode 0
// PEANUTS: highest fence whose recording has begun, under g_tmu. An upload or region copy at prepare can use
// an image without a draw updating last_fence, even when the copy drops its last reference. Neither its image
// nor its views may be destroyed before that command buffer finishes.
static uint64_t g_recorded_fence;
static void rb_created_locked(vka_img *im);   // PEANUTS: texture readback (vka_readback.inc, included below)
static uint64_t g_img_bytes;
// Since start, for the diagnostics (`ctl stats`, the `image cache pressure` line): what the cache made and what it took back. An eviction a scene undoes by asking for the same
// texture again is the cost the whole limit exists to weigh, so both sides are counted
static uint64_t g_img_made_n, g_img_made_b, g_img_evict_n, g_img_evict_b;
static vksoft_set g_soft_hard; static uint64_t g_soft_n, g_soft_bytes, g_soft_made, g_soft_whole;   // (under g_tmu) soft textures ("Soft textures" below): live, the storage bytes left out, made, made whole
static int g_zwant;   // (under g_tmu) img_create_ may make a zero-shared image: vka_tex_get's new image whose content is ST_ZERO ("Zero-shared images" below)
static int g_rswant;   // PEANUTS: (under g_tmu) img_create_ makes the image at DM_RES_SCALE times the texture's size (vka_resscale.inc rs_set_locked)

// The images' memory for the stats line: all of it, and the part whose content the GPU wrote (render targets, copy and storage destinations); the rest was filled from the
// texture's storage in guest memory, which stays in its memory pool, so those bytes are held twice
uint64_t vka_tex_mem_nolock(int *n) { if (n) *n = g_nlive; return g_img_bytes + vka_imem_zbytes_nolock(); }   // (zero-shared allocations counted once each)
uint64_t vka_tex_mem(int *n, uint64_t *gpu_written) {
    pthread_mutex_lock(&g_tmu); uint64_t all = g_img_bytes + vka_imem_zbytes(), gw = 0;
    for (int i = 0; i < g_nlive; i++) if (g_live[i]->gpu_owned) gw += g_live[i]->bytes;
    if (n) *n = g_nlive; if (gpu_written) *gpu_written = gw;
    pthread_mutex_unlock(&g_tmu); return all;
}
// The images' bytes by where their content came from, and the part whose memory requirements would let it live on its texture's storage in the pool (the memory type the
// pools use, a size within the storage, the storage's offset aligned as the image needs): what binding images onto pool memory could give back. Only measured: an image over
// its storage would overwrite the guest's block-linear bytes with the driver's layout, so a texture the CPU rewrites in part (streamed mip levels) would re-upload garbage;
// only content no CPU write follows is a candidate (peanuts-docs/reference/rendering.md "Images filled from pool storage hold texture bytes twice on the Vulkan replay")
void vka_tex_alias_stats(char *b, size_t n) {
    uint64_t by[3][2] = {{0}}, gw = 0; int cnt[3] = {0};
    pthread_mutex_lock(&g_tmu);
    for (int i = 0; i < g_nlive; i++) { const vka_img *im = g_live[i]; if (im->gpu_owned) { gw += im->bytes; continue; }
        int m = im->mode < 3 ? im->mode : 0; by[m][0] += im->bytes; cnt[m]++; if (im->pool_fit) by[m][1] += im->bytes; }
    pthread_mutex_unlock(&g_tmu);
    snprintf(b, n, "images not GPU-written: cleared %.0f MB (%d, %.0f MB would fit their storage), filled once %.0f MB (%d, %.0f MB fit), tracked %.0f MB (%d, %.0f MB fit); GPU-written %.0f MB",
             by[0][0] / 1e6, cnt[0], by[0][1] / 1e6, by[1][0] / 1e6, cnt[1], by[1][1] / 1e6, by[2][0] / 1e6, cnt[2], by[2][1] / 1e6, gw / 1e6);
}
// PEANUTS(upstream-candidate): a removed mapping invalidates the memo entries for its serial's bucket.
// Image replacement and retirement still invalidate every bucket, since an image can have several serials.
static vksm_epochs g_tmap_gen;
static _Atomic uint32_t g_tgen, *g_tver, *g_sver;   // the recording thread's view memo: see unref_locked
static _Atomic uint8_t *g_tisbuf;                   // per texture ID: registered as a buffer texture (vka_tex_id_is_buffer)
static smap_ent *map_get(uint64_t s) { return vksm_get(&g_smap, s); }
static void map_put(uint64_t s, vka_img *im) { vksm_put(&g_smap, s, im); }   // (no memory for a new key: the texture has no entry, so its next lookup makes its image again; the old image goes when its refs do)
static void map_del(uint64_t s) {   // PEANUTS(upstream-candidate)
    vksm_del_scoped(&g_smap, g_tmap_gen, s);
}
static void map_del_im(vka_img *im) { if (im && vksm_del_im(&g_smap, im)) atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release); }
static int cpuw_take(uint64_t s, int add) {   // add: insert; else: remove and say whether it was there
    if (add) { vksm_put(&g_cpuw, s, NULL); return 0; }
    return vksm_del(&g_cpuw, s);
}

static void img_destroy(void *arg) {
    vka_img *im = arg;
    if (im->par) {   // a level child: its views only (the image and its memory are its parent's)
        for (view_ent *v = im->views, *n; v; v = n) { n = v->next; vk.vkDestroyImageView(V.dev, v->v, NULL); free(v); }
        free(im->snap); free(im->sb_ph); free(im); return; }
    if (im->zold) { img_destroy(im->zold); im->zold = NULL; }   // (the zero-shared image it left: no holder is left either)
    for (view_ent *v = im->views, *n; v; v = n) { n = v->next; vk.vkDestroyImageView(V.dev, v->v, NULL); free(v); }
    if (im->rs) { vks_free(im->rs); vks_va_give(im->va); }   // (its binds dropped or run first)
    if (im->img) vk.vkDestroyImage(V.dev, im->img, NULL);
    vka_imem_free(&im->m);   // after the image: its run or allocation (vka_after: the GPU is done with it)
    free(im->snap); free(im->sb_ph); free(im);
}
static inline void im_unhold_locked(vka_img *im) {
    if (!im) return;
    if (im->holds > 0) im->holds--;
    if (!im->holds && im->zold) {
        vka_after(vka_fence_last() + 1, img_destroy, im->zold);
        im->zold = NULL;
    }
}
#define VIEWS(im) (*(view_ent **)&(im)->views)

// The recording thread's memo of texture ID -> view (vka_tex_id_view_rec) and sampler ID -> sampler (vka_samp_id_rec): an entry holds while the ID was not registered
// again (g_tver / g_sver, per ID) and the mapping bucket and image epochs still match (g_tmap_gen / g_tgen).   // PEANUTS(upstream-candidate)
static vka_img *g_big[64]; static int g_nbig;   // large images (DM_VK_BIGIMG_MB), for the storage overlap check (big_note)
static vka_img *g_lrz_prev;   // PEANUTS: the depth image of the last pass that had one (vka_lrz_touch), under g_tmu
static vka_img *g_linger[32]; static int g_nlinger;   // PEANUTS: GPU-drawn images kept past their last texture object (linger_keep below), under g_tmu
static void linger_prune_locked(void); static void linger_take(vka_img *im);   // PEANUTS
static void redo_add_locked(vka_img *im), redo_forget_locked(vka_img *im);   // PEANUTS(upstream-candidate): (the re-read queue, "The CPU wrote the texture's storage")
// Remakes of images with a view format their list lacks, pending until a draw outside a pass (img_relist, below). Under g_tmu
static vkrl g_rl;
static _Atomic int g_rl_npend;   // g_rl.npend, read without the lock (0: nothing pending, the common case costs one load)
static int relist_waits(const vka_img *im, VkFormat v) {   // im waits to be remade with v in its list
    const vkrl_ent *e = g_rl.npend ? vkrl_find(&g_rl, im, im->serial, (uint32_t)v) : NULL; return e && e->state == VKRL_PENDING;
}
static void relist_forget_locked(vka_img *im) {   // im is freed: its entries go with it (unref_locked)
    vkrl_forget(&g_rl, im); atomic_store_explicit(&g_rl_npend, g_rl.npend, memory_order_relaxed);
}
static void unref_locked(vka_img *im) {
    if (--im->refs) return;
    atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release);   // PEANUTS(upstream-candidate): dropping a reference to a live image does not retire its views
    if (g_lrz_prev == im) g_lrz_prev = NULL;   // PEANUTS: (vka_lrz_touch)
    if (im->linger) { for (int i = 0; i < g_nlinger; i++) if (g_linger[i] == im) { g_linger[i] = g_linger[--g_nlinger]; break; } im->linger = 0; }   // PEANUTS: (an evicted lingering image)
    map_del_im(im);
    relist_forget_locked(im);   // (its pending remakes: vka_relist.h)
    uint64_t f = vto_retire_fence(im->last_fence, g_recorded_fence);   // PEANUTS: cover recorded uses not represented by the image's last draw
    if (im->tf_in) { vka_gwr_drop(&g_tfgw, im); im->tf_in = 0; }   // (texture follow: no longer GPU content over its storage)
    if (im->par) {   // a level child: destroyed after its last use, then its reference on the parent let go (the parent's image outlives the child's views' use)
        vka_img *p = im->par;   // PEANUTS: image retirement covers the recording submission
        p->nkids--; if (f > p->last_fence) p->last_fence = f;
        vka_after(f, img_destroy, im);
        unref_locked(p); return; }
    if (im->cpu_dirty) redo_forget_locked(im);   // PEANUTS(upstream-candidate): the re-read queue holds images by pointer: this one leaves it before it is freed
    live_del(im);
    // PEANUTS begin: release strictly block-aligned interior pages of a destroyed tracked texture when no other live tracked image covers them,
    // so streaming pool allocators reusing freed texture slots do not fault and trigger fault_run re-uploads on live neighbors.
    if (im->track && !im->pdead && im->mem && !im->vpool && im->L.size >= 4096) {
        size_t blk = nvn_dirty_block_bytes();
        if (!blk) blk = (size_t)getpagesize();
        uintptr_t a = ((uintptr_t)im->mem + blk - 1) & ~(uintptr_t)(blk - 1);
        uintptr_t e = ((uintptr_t)im->mem + im->L.size) & ~(uintptr_t)(blk - 1);
        if (e > a) {
            int overlap = 0;
            for (int i = 0; i < g_nlive; i++) {
                vka_img *o = g_live[i];
                if (!o->track || o->gpu_owned || o->pdead || !o->mem || o->vpool) continue;
                uintptr_t oa = (uintptr_t)o->mem, oe = oa + o->L.size;
                if (oe > a && oa < e) { overlap = 1; break; }
            }
            if (!overlap) nvn_dirty_unprotect_unused((const void *)a, (size_t)(e - a));
        }
    }
    // PEANUTS end
    for (int i = 0; i < g_nbig; i++) if (g_big[i] == im) { g_big[i] = g_big[--g_nbig]; break; }
    g_img_bytes -= im->bytes;
    if (im->soft) { g_soft_n--; g_soft_bytes -= im->soft_saved; }
    vka_after(f, img_destroy, im);   // PEANUTS: image retirement covers the recording submission (f above)
}

// Textures of one memory and shape share an image (one storage, many texture objects: a clear through one and a present through another meet), and so do ones of another
// uncompressed colour format of the same texel size whose formats (storage and view) the image's format list takes: they see the image through views in their own format.
// A texture whose format the list lacks gets its own image of its format, and the pair is learned (Learned view formats, below), so the images made from then on, and in
// the next runs from their first use, take it and are shared. Shared without the format, its views fell back to the image's format (vka_view): DKB's R11G11B10 HDR target
// over an RGBA8 texture's memory was drawn and sampled as RGBA8 UNORM, and a colour attachment view in another format than the pipeline's rendering format breaks a valid
// usage rule. The split loses a bit-for-bit reinterpretation between the two formats through the memory in that run, which the format list never allowed anyway; it stays
// for the run without DM_TEMP's file, once the table is full, or under DM_VK_VIEW_LEARN=0. Not compressed textures of another format: a view takes only a format of the image's own compatibility class (BC1 and BC4 blocks have one size, as BC3, BC5, BC7 and ASTC 4x4 blocks have, but no view
// reinterprets one as the other), and view learning takes uncompressed pairs only, so a BC4 texture over a BC1 image's memory was sampled through the BC1 view: garbage.
// Such a texture gets its own image, filled from its own storage; what it loses is GPU content passing between the two through the memory, which compressed textures
// (never render targets) do not have
static int img_lists(const vka_img *a, VkFormat v) {   // the image's format list takes views in v (img_create)
    return vkfl_has(&a->fl, a->f.vk, v);
}
static int vl_learn(VkFormat a, VkFormat b, uint32_t w, uint32_t h);
// PEANUTS: a pair a declared-format view learns (vka_tex_id_view_decl) holds for this run only: kept in the file, it made every image of that format take the word format in its
// list under every driver, and on Qualcomm's driver, which takes no such view, the images lost UBWC and drew in strips (the file is the game's, whichever driver runs it)
static _Thread_local int t_vl_run;
static pthread_mutex_t g_vlmu;
static int same_shape(const vka_img *a, const tex_t *t, const vka_fmt *f, int learn) {   // learn = 0: a diagnostic's question (vka_cap_shared), nothing learned or logged
    if (a->mem != t->mem || a->d.target != t->d.target || a->d.width != t->d.width || a->d.height != t->d.height || a->d.depth != t->d.depth || a->d.levels != t->d.levels || a->d.samples != t->d.samples) return 0;
    if (a->f.vk == f->vk) return 1;
    if (!(a->f.kind <= 2 && f->kind <= 2 && a->f.bpb == f->bpb && !compressed(&a->f) && !compressed(f))) return 0;
    int lv = img_lists(a, f->vk), lw = img_lists(a, f->view);
    if (lv && lw) return 1;
    if (!learn) return 0;
    pthread_mutex_lock(&g_vlmu);   // (under g_tmu: the order vka_view takes them in)
    uint32_t lw_ = a->rsc ? (uint32_t)a->d.width : a->w, lh_ = a->rsc ? (uint32_t)a->d.height : a->h;   // PEANUTS: learned by the texture's size, which a scaled image's (DM_RES_SCALE) is not
    int learned = (!lv && vl_learn(a->f.vk, f->vk, lw_, lh_)) | (!lw && f->view != f->vk && vl_learn(a->f.vk, f->view, lw_, lh_));   // PEANUTS: lw_, lh_
    pthread_mutex_unlock(&g_vlmu);
    static struct { VkFormat a, b; } seen[16]; static int ns; int k = 0;   // (under g_tmu)
    while (k < ns && !(seen[k].a == a->f.vk && seen[k].b == f->vk)) k++;
    if (k == ns && ns < 16) { seen[ns].a = a->f.vk; seen[ns++].b = f->vk;
        VLOG("textures of VkFormat %d and %d over the same memory (%ux%u): separate images, the first's format list cannot take the second%s", a->f.vk, f->vk, a->w, a->h,
             learned ? " (learned: images of the first format and this size made from now on, and in the next runs, take it and are shared)" : ""); }
    return 0;
}

// ---------- Learned view formats ----------
// Textures of one memory and shape share one image (same_shape) when the image's format list takes their formats: content passes between them through it, whatever the
// operation (draws, copies, clears, presents, write-back). Images keep Adreno's compression with a short format list (own format, sRGB twin) instead of a bare
// MUTABLE_FORMAT, and an image cannot take a new format once made, so the formats are learned: a texture of another format over the memory (same_shape), or a view asked
// in a format outside the list (vka_view: a texture view's own format), records the pair (image format, other format, size), and every image made from then on with that
// format and size takes the other format in its list (MUTABLE_FORMAT; that image loses UBWC). The pairs are kept in $DM_TEMP/vk_view_formats.txt, so the next run makes
// the image right from its first use. Meanwhile the texture gets its own image (same_shape), and a view keeps the fallback to the image's own format ([RED]) for the life
// of an image made before the pair was learned (its views are in use; replacing it would mean rebinding every view and descriptor); so it stays in a run without DM_TEMP,
// once the table is full (64 pairs) or with VL_PER_IMAGE formats learned for that image format and size.
// A pair is taken (learned, or read from the file) only when both formats are uncompressed colour formats (kind 0) of one texel size: a format list may hold only formats
// compatible with the image's, and a bad pair in the file (an older build's, a hand edit) would break that rule on every image of its format in every run. The file is
// written whole (a temporary file renamed over it), so a run that ends while writing leaves the old one. DM_VK_VIEW_LEARN=0: nothing learned or read (views in the image's
// own format, as before)
typedef struct { VkFormat a, b; uint32_t w, h; uint8_t run; } vlearn;   // PEANUTS: run: learned for this run only, not written (vka_tex_id_view_decl)
enum { NVL = 64 };
static vlearn g_vl[NVL]; static int g_nvl, g_vl_loaded; static char g_vl_path[1024]; static pthread_mutex_t g_vlmu = PTHREAD_MUTEX_INITIALIZER;
enum { VL_PER_IMAGE = VKFL_MAX };   // learned formats one image takes at most (vka_img.fl.x)   // under g_vlmu
static int vl_bytes(VkFormat v) {   // bytes per texel of an uncompressed colour (kind 0..2) format of the textures (an image's own format or its sRGB view format), else 0
    for (int nf = 1; nf < 0x100; nf++) {
        fmt_ent e = fmt_ent_of(nf); int bw = 0, bh = 0, bpb;
        if (e.vk == VK_FORMAT_UNDEFINED || !(e.vk == v || (e.srgb && srgb_twin(e.vk) == v) || raw_unorm_twin(e.vk) == v)) continue;
        return e.kind <= 2 && (bpb = nvn_fmt_bpb(nf, &bw, &bh)) && bw == 1 && bh == 1 ? bpb : 0;
    }
    return 0;
}
static int vl_pair_ok(VkFormat a, VkFormat b) { int n = vl_bytes(a); return n && a != b && n == vl_bytes(b); }
static void vl_save(void) {   // caller holds g_vlmu
    if (!g_vl_path[0]) return;
    char tmp[1100]; snprintf(tmp, sizeof tmp, "%s.%d.tmp", g_vl_path, (int)getpid());
    FILE *f = fopen(tmp, "we"); if (!f) { VRED("learned view formats: cannot write %s (errno %d): the pairs learned now are not kept", tmp, errno); return; }
    for (int i = 0; i < g_nvl; i++) if (!g_vl[i].run) fprintf(f,"%u %u %u %u\n", (unsigned)g_vl[i].a, (unsigned)g_vl[i].b, g_vl[i].w, g_vl[i].h);   // PEANUTS: run-only pairs (vka_tex_id_view_decl) are not written to the learned-formats file
    int bad = fflush(f) != 0 || ferror(f); bad |= fclose(f) != 0;
    if (bad || rename(tmp, g_vl_path)) { VRED("learned view formats: cannot write %s (errno %d): the pairs learned now are not kept", g_vl_path, errno); unlink(tmp); }
}
static void vl_load(void) {   // caller holds g_vlmu
    if (g_vl_loaded) return; g_vl_loaded = 1;
    const char *t = getenv("DM_TEMP"); if (!t || !*t) return;
    snprintf(g_vl_path, sizeof g_vl_path, "%s/vk_view_formats.txt", t);
    FILE *f = fopen(g_vl_path, "re"); if (!f) return;
    char ln[128]; int dropped = 0;
    while (g_nvl < NVL && fgets(ln, sizeof ln, f)) {
        unsigned a, b, w, h; char more;
        if (sscanf(ln, "%u %u %u %u %c", &a, &b, &w, &h, &more) != 4 || (!w) != (!h) || !vl_pair_ok((VkFormat)a, (VkFormat)b)) { dropped++; continue; }
        int dup = 0, same = 0;
        for (int i = 0; i < g_nvl; i++) { dup |= g_vl[i].a == (VkFormat)a && g_vl[i].b == (VkFormat)b && g_vl[i].w == w && g_vl[i].h == h; same += g_vl[i].a == (VkFormat)a && g_vl[i].w == w && g_vl[i].h == h; }
        if (dup || same >= VL_PER_IMAGE) { dropped++; continue; }
        g_vl[g_nvl++] = (vlearn){(VkFormat)a, (VkFormat)b, w, h};
    }
    fclose(f);
    if (g_nvl || dropped) VLOG("learned view formats %s: %d pairs (images of those formats and sizes take the second format in their format list)%s", g_vl_path, g_nvl,
                               dropped ? "; dropped lines that are not a pair of uncompressed colour formats of one texel size, duplicates and those past 4 for one format and size (the file is written again without them)" : "");
    if (dropped) vl_save();
}
// img: the texture has image intent (NVN_TEXTURE_FLAGS_IMAGE, or bound to an image slot): it also takes the pairs learned from shader-image views, which are kept for every
// size (w = h = 0 in the table). Those come from a texture view in another format of the same texel size that a compute pass binds as a storage image (Ocarina of Time binds
// its RGBA8, R11G11B10 and RGB9E5 targets as r32ui images for atomics and packed writes), and dynamic resolution gives the target a new size every few frames: a pair keyed
// by the size missed at each one, and the pass read and wrote through the target's own format (or nothing)
static int vl_formats(VkFormat a, uint32_t w, uint32_t h, int img, VkFormat *out, int max) {   // caller holds g_vlmu
    if (!VKA_ENV("DM_VK_VIEW_LEARN", 1)) return 0;
    vl_load(); int n = 0;
    for (int i = 0; i < g_nvl && n < max; i++) if (g_vl[i].a == a && ((g_vl[i].w == w && g_vl[i].h == h) || (img && !g_vl[i].w && !g_vl[i].h))) { int dup = 0; for (int k = 0; k < n; k++) dup |= out[k] == g_vl[i].b; if (!dup) out[n++] = g_vl[i].b; }   // (vl_learn and vl_load keep at most VL_PER_IMAGE a format and size)
    return n;
}
static int vl_learn(VkFormat a, VkFormat b, uint32_t w, uint32_t h) {   // caller holds g_vlmu; 1 = new
    if (!VKA_ENV("DM_VK_VIEW_LEARN", 1) || !vl_pair_ok(a, b)) return 0;
    vl_load();
    int same = 0;
    for (int i = 0; i < g_nvl; i++) { if (g_vl[i].a == a && g_vl[i].b == b && g_vl[i].w == w && g_vl[i].h == h) return 0; same += g_vl[i].a == a && g_vl[i].w == w && g_vl[i].h == h; }
    if (g_nvl == NVL || same >= VL_PER_IMAGE) {
        static int nr; if (nr++ < 4) VRED("learned view formats: VkFormat %d as a view of VkFormat %d (%ux%u) not learned: %s", b, a, w, h, same >= VL_PER_IMAGE ? "that image format and size has its most already" : "the table is full (64 pairs)");
        return 0;
    }
    g_vl[g_nvl++] = (vlearn){a, b, w, h, (uint8_t)t_vl_run};   // PEANUTS: t_vl_run
    if (!t_vl_run) vl_save();
    return 1;
}

static VkImageViewType view_type(int target, uint32_t layers) {
    switch (target) {
    case NVN_TEXTURE_TARGET_1D: return VK_IMAGE_VIEW_TYPE_2D; case NVN_TEXTURE_TARGET_1D_ARRAY: return VK_IMAGE_VIEW_TYPE_2D_ARRAY;   // one-row 2D images (img_create)
    case NVN_TEXTURE_TARGET_3D: return VK_IMAGE_VIEW_TYPE_3D;
    case NVN_TEXTURE_TARGET_2D_ARRAY: case NVN_TEXTURE_TARGET_2D_MULTISAMPLE_ARRAY: return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    case NVN_TEXTURE_TARGET_CUBEMAP: return layers >= 6 ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    case NVN_TEXTURE_TARGET_CUBEMAP_ARRAY: return layers >= 12 ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY : VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    default: return VK_IMAGE_VIEW_TYPE_2D;
    }
}

uint64_t nvn_pool_live(const void *pool, unsigned *flags, int *sparse); void nvn_pool_use(int on);   // hle_nvn.c: the replay reads a texture's pool only through it (the game may have finalized it)
uint64_t nvn_pool_fin(void);
static int pool_sparse(const void *pool) { int sp = 0; return pool && nvn_pool_live(pool, NULL, &sp) && sp; }
static unsigned pool_flags(const void *pool) { unsigned f = 0; nvn_pool_live(pool, &f, NULL); return f; }
// Image families (vka_imgfam.h): DM_VK_IMG_FAMILY=1 (read once, restart; default 1 for every game since the owner decision of 2026-12-07, 0 each image its own memory) records the live descriptions of the family's shape (mtl_tex_init) and binds a
// family's images to one allocation (img_create_). g_ifam: under g_tmu
static vkif_census g_ifam;
static int ifam_on(void) { static int on = -1; if (on < 0) on = VKA_ENV("DM_VK_IMG_FAMILY", 1) != 0; return on; }
static int ifam_shape(const tex_t *t) {
    const nvn_texdesc *d = &t->d;
    if (!t->pool || !vkif_shape(d->target, d->flags, d->depth, d->levels, d->samples, d->stride, t->has_layout, 1, 0xffffffffu, 0)) return 0;   // (the cheap checks first)
    int sp = 0; unsigned fl = 0; if (!nvn_pool_live(t->pool, &fl, &sp)) return 0;
    return vkif_shape(d->target, d->flags, d->depth, d->levels, d->samples, d->stride, t->has_layout, 1, fl, sp);
}
uint64_t nvn_sparse_gen(void); uint64_t nvn_sparse_copy(const void *pool, void *dst, uint64_t a, uint64_t n);   // hle_nvn.c: sparse virtual pools
int nvn_sparse_since(const void *pool, uint64_t a, uint64_t n, uint64_t gen, uint64_t stamp); void nvn_sparse_protect(const void *pool, uint64_t a, uint64_t n);
int nvn_sparse_any(const void *pool, uint64_t a, uint64_t n); int nvn_sparse_mapped(const void *pool, uint64_t a, uint64_t n);
static void upload(vka_img *im, const tex_t *t, VkCommandBuffer cb);
static uint64_t g_rows_up;   // bytes of partial row re-uploads (upload_rows_tracked)

// ---------- Sparse textures: images of their mapped levels ----------
// A sampled texture of a sparse virtual pool holds what the physical pages mapped behind it hold (hle_nvn.c), and games map only part of it: Mario Kart World's 8192x8192 x 68-layer
// ASTC 8x8 arrays (1.45 GB each, 12 levels) have 25 to 130 MB mapped at the title, its levels from 2048 or 1024 texels down; 45 such textures were 8.8 GB uploaded in one frame
// ("Sparse texture arrays made at their full size" in peanuts-docs/reference/nvn-objects.md). Vulkan's answer, sparse residency, does not fit them on the Adreno 840: its 3 GiB of sparse
// address space is under the 6.8 GB these textures span. So the image holds only the levels where pages are mapped: image level 0 is the texture's finest level with a mapped
// page in any layer (base), the finer ones are left out. A view or a target of a left-out level starts at the image's level 0 (the finest data there is). Sampling with an
// implicit level of detail picks the same texels as with the whole chain (normalized coordinates on an image 2^base times smaller: the level of detail is base lower, which is
// the level the image numbers from 0), except that the levels finer than base read base; an explicit level of detail, a texel fetch with a level or a size query sees the image's
// numbering (open, nvn-objects.md). Each level and layer is uploaded from the page table only when its pages or mappings change, unmapped pages as zero texels; when a finer level
// is mapped the image is made again with it (rebase), and when the finest mapped level becomes two or more levels coarser it is made again without the finer ones, which frees them.
static int sparse_sampled(const tex_t *t, const vka_fmt *f) {   // a sparse pool's texture whose content is its storage (storage_mode ST_SPARSE)
    const nvn_texdesc *d = &t->d;
    return t->mem && t->pool && pool_sparse(t->pool) && d->samples <= 1 && f->kind < 3 && d->target != NVN_TEXTURE_TARGET_BUFFER
        && !(d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET | NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_IMAGE));
}
// A sparse pool's SPARSE texture whose content is the GPU's (a render target or shader image: COMPRESSIBLE or IMAGE, which sparse_sampled leaves out): on the Switch only
// its mapped 64 KB pages have memory. Mario Kart World 1.8.0 makes ten of them after its first frames (16384x16384 R8, 8192x8192 RG16 / R16 terrain render targets, kartnative's
// note: 8-26 MB mapped each), 3.4 GB as dense images. A residency image from level 0 (the game renders into it), its tiles bound behind the mapped pages and nothing uploaded (sparse_bind)
static int sparse_gpu(const tex_t *t, const vka_fmt *f) {
    const nvn_texdesc *d = &t->d;
    return t->mem && t->pool && (d->flags & NVN_TEXTURE_FLAGS_SPARSE) && (d->flags & (NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_IMAGE)) && pool_sparse(t->pool) && d->samples <= 1
        && f->kind < 3 && (d->target == NVN_TEXTURE_TARGET_2D || d->target == NVN_TEXTURE_TARGET_2D_ARRAY) && !(d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET));
}
static void sub_range(const nvn_texdesc *d, const nvn_texlayout *L, uint32_t lv, uint32_t ly, uint64_t *off, uint64_t *len) {   // level lv of layer ly in the storage
    uint32_t n = d->levels ? d->levels : 1;
    uint64_t o = nvn_tex_level_offset(d, lv), e = lv + 1 < n ? nvn_tex_level_offset(d, lv + 1) : L->layer_size;
    *off = (uint64_t)ly * L->layer_size + o; *len = e > o ? e - o : 0;
}
// The finest level with a mapped page in any layer (the image's base); the coarsest level when nothing is mapped. 3D textures keep every level (their depth halves with the level too).
// *vmin: the finest level from which every level of every layer is wholly mapped (the coarsest when none is), where views start (nvn_mtl.m sparse_view: the translator drops
// TEX's level-of-detail clamp and residency predicate, so a game that clamps its samples to the mapped levels would read the unmapped tiles of a partly mapped level as zeros)
static uint32_t sparse_base(const void *pool, const uint8_t *mem, const nvn_texdesc *d, const nvn_texlayout *L, uint32_t *vmin) {
    uint32_t n = d->levels ? d->levels : 1, layers = L->layers ? L->layers : 1, b = n - 1, r = n;
    if (vmin) *vmin = 0;
    if (d->target == NVN_TEXTURE_TARGET_3D) return 0;
    for (uint32_t lv = 0; lv + 1 < n && b == n - 1; lv++)
        for (uint32_t ly = 0; ly < layers; ly++) { uint64_t o, l; sub_range(d, L, lv, ly, &o, &l); if (l && nvn_sparse_any(pool, (uint64_t)(uintptr_t)mem + o, l)) { b = lv; break; } }
    for (int full = 1; r > b && full; ) {
        for (uint32_t ly = 0; ly < layers && full; ly++) { uint64_t o, l; sub_range(d, L, r - 1, ly, &o, &l); full = !l || nvn_sparse_mapped(pool, (uint64_t)(uintptr_t)mem + o, l); }
        if (full) r--;
    }
    if (vmin) *vmin = r < n ? r : n - 1;
    return b;
}
// A sparse residency image (vka_sparse.c) instead of a dense one: a sampled sparse pool texture, 2D or 2D array, single-sampled, with NVN tiled levels from base on, whose dense
// image from base would take DM_VK_SPARSE_RES res_mb= (default 32) or more; or a GPU-written one (sparse_gpu) from level 0. Smaller ones stay dense (the tiles' bookkeeping and binds cost more than they save)
static int res_candidate(const tex_t *t, const vka_fmt *f, uint32_t base) {
    const nvn_texdesc *d = &t->d; uint32_t tw, th, td;
    if (!vks_on() || !(sparse_sampled(t, f) || (base == 0 && sparse_gpu(t, f))) || (d->target != NVN_TEXTURE_TARGET_2D && d->target != NVN_TEXTURE_TARGET_2D_ARRAY) || d->samples > 1) return 0;
    if (nvn_tex_sparse_tiles(d, &tw, &th, &td) <= (int)base || td != 1) return 0;
    uint64_t lo = nvn_tex_level_offset(d, base), ly = t->L.layer_size > lo ? t->L.layer_size - lo : 0;
    return (double)ly * (t->L.layers ? t->L.layers : 1) >= VKA_ENV_OPT("DM_VK_SPARSE_RES", "res_mb", 32.0) * 1048576.0;
}
static vka_img *img_create_(const tex_t *t, const vka_fmt *f, uint32_t base, int res, int *why, uint64_t *need);
// A sparse texture with no residency image (its format has no sparse residency, or the residency image was refused) is a dense image from base: Mario Kart World's 8192x8192 x68
// terrain arrays are 1.45 GB of ASTC 8x8 and 6.08 GB of BC6H each that way, of which the game maps 3-12%. The Adreno 840 gives sparse residency to no block-compressed format
// (probe 2026-11-03: vkGetPhysicalDeviceSparseImageFormatProperties returns no properties for any BC, ETC2 or ASTC format, with any usage, flags or format list; RGBA8 and
// RGBA16F have 128x128 / 128x64 tiles), and an uncompressed residency image would take 16x (ASTC 8x8 to RGBA8) or 8x (BC6H to RGBA16F) the bytes of each mapped tile and more
// sparse address space than the device has (4 GiB). So a dense image of a sparse texture starts at the finest level from base whose levels take at most DM_VK_SPARSE_RES dense_mb=
// (default 128; NVN storage bytes, which the Vulkan image's size is close to; 0: no cap): its finer levels are left out and sampled from that level, as for the address space (bfloor). A platform limit, logged
static uint64_t dense_bytes(const nvn_texdesc *d, const nvn_texlayout *L, uint32_t b) {
    uint64_t lo = nvn_tex_level_offset(d, b); return (L->layer_size > lo ? L->layer_size - lo : 0) * (L->layers ? L->layers : 1);
}
static uint32_t dense_floor(const nvn_texdesc *d, const nvn_texlayout *L, uint32_t b) {
    double cap = VKA_ENV_OPT("DM_VK_SPARSE_RES", "dense_mb", 128.0) * 1048576.0; uint32_t n = d->levels ? d->levels : 1;
    if (cap <= 0 || d->target == NVN_TEXTURE_TARGET_3D) return b;
    while (b + 1 < n && (double)dense_bytes(d, L, b) > cap) b++;
    return b;
}
// The image of texture t from level base: a sparse residency image when it is one (res_candidate). One that does not fit the sparse address space starts at a coarser level
// (bfloor: its finer levels are left out, sampled from the coarser one; a platform limit, logged), down to where it is no candidate any more, then dense from there
static vka_img *img_create(const tex_t *t, const vka_fmt *f, uint32_t base) {
    uint32_t b = base; uint64_t need = 0; int wlast = 0;   // (the address space the last finer level asked for and did not get: once that much is free, a finer start is tried again, sparse_refresh)
    for (; res_candidate(t, f, b); b++) {
        int why = 0; vka_img *im = img_create_(t, f, b, 1, &why, &need); wlast = why;
        if (im) {
            im->bfloor = b > base ? b : 0; im->bneed = need;   // (0: nothing left out; a later rebase may go finer)
            if (b > base) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16) { char st[256]; vks_stats(st, sizeof st);
                VRED("sparse texture serial %llu %ux%u layers %u format %#x: levels %u-%u left out, the sparse address space is full (%s)", (unsigned long long)t->serial, t->d.width, t->d.height,
                     im->layers, t->d.format, base, b - 1, st); } }
            return im;
        }
        if (why != 1 || !sparse_sampled(t, f)) { b = base; break; }   // refused for another reason (3: the format has no sparse residency at this shape), or a GPU-written one (drawn into at level 0: no coarser start): dense from base
    }
    uint32_t bd = sparse_sampled(t, f) ? dense_floor(&t->d, &t->L, b) : b;   // (at most DM_VK_SPARSE_RES dense_mb= from there)
    if (bd > b) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16)
        VRED("sparse texture serial %llu %ux%u layers %u format %#x: no residency image; dense from level %u (levels %u-%u left out: %.0f MiB from level %u, %.0f MiB from level %u, DM_VK_SPARSE_RES dense_mb=)",
             (unsigned long long)t->serial, t->d.width, t->d.height, t->L.layers, t->d.format, bd, b, bd - 1, dense_bytes(&t->d, &t->L, b) / 1048576.0, b, dense_bytes(&t->d, &t->L, bd) / 1048576.0, bd); }
    int capped = bd > b; b = bd;
    vka_img *im = img_create_(t, f, b, 0, NULL, NULL);
    // dcap only when residency is not to be tried again (a transient refusal, 2, retries it at the next finer start: sparse_refresh does not clamp it)
    if (im) { im->bfloor = b > base ? b : 0; im->bneed = need; im->dcap = (uint8_t)(capped && wlast != 2); }
    if (im && b > base && !capped) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16)
        VRED("sparse texture serial %llu %ux%u format %#x: dense from level %u (levels %u-%u left out: the sparse address space is full)", (unsigned long long)t->serial, t->d.width, t->d.height, t->d.format, b, base, b - 1); }
    return im;
}
// res: a sparse residency image; *why (with res, on NULL): 1 = the sparse address space is full, 2 = refused otherwise (a dense one may be made), 3 = the format has no sparse
// residency at this shape (a dense one may be made)
static VkFormat class_twin(VkFormat v, int cls);
// PEANUTS: DM_VK_UBWC_RAWVIEW (default 1, every game; found on Xenoblade Chronicles: Definitive Edition): raw uint views of packed 4-byte formats (class_twin) and uncompressed
// images that hold one (img_create_ rawv). 0: both as before. Read once with the device (restart)
static int rawview_on(void) { return VKA_ENV("DM_VK_UBWC_RAWVIEW", 1); }
static vka_img *img_create_(const tex_t *t, const vka_fmt *f, uint32_t base, int res, int *why, uint64_t *need) {
    const nvn_texdesc *d = &t->d;
    // PEANUTS(upstream-candidate): buffer textures as 2D row-wrapped images (Three Houses' KTGL decal/light lists); general fix, not Peanuts-specific. Threads through this
    // function, upload_rows_tracked/upload_bands_tracked/upload_/tbuf_rows_copy and storage_mode below (all its `tbuf`/TARGET_BUFFER checks are this same feature).
    // A buffer texture (TARGET_BUFFER) is a 2D image of NVN_TBUF_ROW-element rows over its elements: the shape the translator reads every 1D integer fetch in, (x & 0x3FFF, x >> 14)
    // (InstEmitTexture.cs, nvn_mtl.m tbuf_as_2d; KTGL's light and decal lists, Three Houses: 1,052,640 RGBA32F elements, 65 rows). Metal views the pool memory itself; here the
    // rows are copied from the storage as a linear texture's are (tbuf_rows_copy: at first use, then the rows the CPU wrote), the last row ending at the storage's end
    int tbuf = d->target == NVN_TEXTURE_TARGET_BUFFER; uint32_t tbw = 0, tbh = 0, tbrow = 0;
    if (tbuf && !VKA_ENV("DM_VK_TBUF", 1)) { VRED_ONCE("texture buffers are off (DM_VK_TBUF=0; first: serial %llu)", (unsigned long long)t->serial); return NULL; }   // the comparison switch
    if (tbuf && (f->kind >= 3 || compressed(f) || !nvn_tbuf_rows(d->width, f->bpb, 1, &tbw, &tbh, &tbrow) || tbw > V.props.limits.maxImageDimension2D || tbh > V.props.limits.maxImageDimension2D)) {
        VRED_ONCE("buffer texture serial %llu: %u elements of format %#x have no 2D-row image (first case)", (unsigned long long)t->serial, d->width, d->format); return NULL; }
    vka_img *im = calloc(1, sizeof *im);
    im->serial = t->serial; im->mem = t->mem; im->d = *d; im->L = t->L; im->f = *f; im->refs = 1;
    im->last_frame = vka_frame();
    im->last_fence = vka_fence_last();
    int is3d = d->target == NVN_TEXTURE_TARGET_3D, is1d = d->target == NVN_TEXTURE_TARGET_1D || d->target == NVN_TEXTURE_TARGET_1D_ARRAY;
    im->w = tbuf ? tbw : d->width ? d->width : 1; im->h = tbuf ? tbh : is1d ? 1 : d->height ? d->height : 1; im->depth = is3d ? (d->depth ? d->depth : 1) : 1;   // PEANUTS: tbuf (see above)
    uint32_t vstride = 0;
    int is_vid = dm_codec_is_video_mem(im->mem, im->L.size, &vstride);
    if (is_vid) {
        im->is_video = 1;
        im->d.flags |= NVN_TEXTURE_FLAGS_LINEAR;
        if (!im->d.stride) im->d.stride = vstride ? vstride : 7680;
        VLOG("video texture serial %llu %ux%u: mem=%p size=%llu is_vid=%d vstride=%u flags=%#x",
             (unsigned long long)im->serial, im->w, im->h, (const void *)im->mem, (unsigned long long)im->L.size, is_vid, im->d.stride, im->d.flags);
    }
    if (t->pool && pool_sparse(t->pool)) im->vpool = t->pool;
    im->pool = t->pool; im->pfin = nvn_pool_fin(); im->pgen = nvn_pool_live(t->pool, NULL, NULL);   // (the count first: a pool event in between is seen at the next check)
    // 1D and 1D-array textures are one-row 2D / 2D-array images, as nvn_mtl.m makes them: the translator declares every such read as a 2D one (no Dim1D in any DKB module),
    // and Vulkan has no 2D view of a 1D image, so a 1D image read as unbound
    im->layers = is3d || tbuf ? 1 : t->L.layers ? t->L.layers : 1; im->levels = tbuf ? 1 : d->levels ? d->levels : 1; im->samples = d->samples > 1 ? (uint32_t)d->samples : 1;   // PEANUTS: tbuf (see above)
    if (base >= im->levels || is3d) base = 0;
    im->base = base; im->levels -= base; im->w = im->w >> base ? im->w >> base : 1; im->h = im->h >> base ? im->h >> base : 1;
    im->aspect = aspect_of(f->kind);
    VkFormatFeatureFlags ff = feats(f->vk);
    VkImageUsageFlags u = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (ff & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) u |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if ((ff & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) && !compressed(f)) u |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (ff & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) u |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if ((ff & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) && (d->flags & NVN_TEXTURE_FLAGS_IMAGE)) u |= VK_IMAGE_USAGE_STORAGE_BIT;
    // Views in another format: only an 8-bit / BC / ASTC UNORM image as its sRGB twin (NVN sRGB formats are stored as UNORM, and UNORM textures have sRGB views; the
    // only reinterpretation DKB's level makes). A two-entry format list instead of a bare MUTABLE_FORMAT keeps Adreno's UBWC compression on the image; every other image
    // takes views of its own format only
    // DM_VK_UBWC=0: every colour image MUTABLE_FORMAT without a list, as before (any view format; no UBWC on Adreno)
    int ubwc = VKA_ENV("DM_VK_UBWC", 1);   // live: images made from now on
    VkFormat alt = f->kind == 0 && srgb_twin(f->vk) != f->vk ? srgb_twin(f->vk) :
                   f->kind == 0 && raw_unorm_twin(f->vk) != f->vk ? raw_unorm_twin(f->vk) : VK_FORMAT_UNDEFINED;
    im->fl = (vkfl){0};
    if (ubwc && f->kind <= 2) { VkFormat x[VKFL_MAX]; pthread_mutex_lock(&g_vlmu); im->fl.nx = vl_formats(f->vk, im->w, im->h, (d->flags & NVN_TEXTURE_FLAGS_IMAGE) != 0, x, VL_PER_IMAGE); pthread_mutex_unlock(&g_vlmu); for (int k = 0; k < im->fl.nx; k++) im->fl.x[k] = (uint32_t)x[k]; }   // learned view formats
    if (ubwc) im->fl.alt = (uint32_t)alt; else im->fl.any = f->kind <= 2;
    // PEANUTS: tbuf (see above). A buffer texture's integer format takes its float twin in the list, a float one its uint twin: the translator declares a fetched texture float
    // when it has no type answer, and KTGL takes the bits back with as_type<int> (nvn_mtl.m tbuf_view_format), so the view of the shader's class (class_twin) is there without waiting for the pair to be learned
    if (tbuf && ubwc && f->kind <= 2) { VkFormat tw = class_twin(f->vk, f->kind ? 0 : 1); if (tw && !vkfl_has(&im->fl, (uint32_t)f->vk, (uint32_t)tw) && im->fl.nx < VKFL_MAX) im->fl.x[im->fl.nx++] = (uint32_t)tw; }
    uint32_t fls[2 + VKFL_MAX]; int nfl = ubwc ? vkfl_entries(&im->fl, (uint32_t)f->vk, fls) : 0;   // (own format first, no UNDEFINED entry)
    // PEANUTS: a list with a view of another texel layout than the image's own (not its sRGB / raw UNORM twin: A2B10G10R10 with R32_UINT, a shader reading the raw bits)
    // is made uncompressed (VK_EXT_image_compression_control, below): Turnip on a7xx keeps UBWC whatever the view formats (ubwc_all_formats_compatible) and the R32_UINT
    // view read compressed blocks (Xenoblade Chronicles: Definitive Edition's Colony 9 roads, AYN Thor, Turnip v27; TU_DEBUG=noubwc drew them right). The learned
    // reinterpretations were meant to go without UBWC (DM_VK_VIEW_LEARN). On for every game; DM_VK_UBWC_RAWVIEW=0: compressed as the driver decides, as before
    int rawv = 0;
    if (nfl > 1 && f->kind <= 2 && rawview_on())
        for (int k = 0; k < nfl; k++) { VkFormat x = (VkFormat)fls[k]; if (x != f->vk && x != srgb_twin(f->vk) && x != raw_unorm_twin(f->vk) && srgb_twin(x) != f->vk) rawv = 1; }
    if (rawv && V.comp_ctl) {   // (the GPU cost to compare with DM_VK_UBWC_RAWVIEW=0: how many images go without UBWC, the first ones and then at each power of two)
        static _Atomic unsigned n_unc; unsigned c = atomic_fetch_add(&n_unc, 1) + 1;
        if (c <= 8 || !(c & (c - 1))) VLOG("UBWC_RAWVIEW: a %ux%u image of format %d made uncompressed (its view list holds another texel layout); %u so far", im->w, im->h, (int)f->vk, c);
    }
    VkImageCompressionControlEXT icc = {VK_STRUCTURE_TYPE_IMAGE_COMPRESSION_CONTROL_EXT, .flags = VK_IMAGE_COMPRESSION_DISABLED_EXT};
    VkImageFormatListCreateInfo fli = {VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, .pNext = rawv && V.comp_ctl ? &icc : NULL, .viewFormatCount = (uint32_t)nfl, .pViewFormats = (const VkFormat *)fls};
    VkImageCreateFlags fl = nfl || im->fl.any ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0;
    // A texture with image intent whose own format has no storage use (RGB9E5, R11G11B10 on some drivers) but a listed view format has (R32_UINT): storage use through
    // that view (EXTENDED_USAGE); views in formats without it leave storage out (vka_view)
    if (!(u & VK_IMAGE_USAGE_STORAGE_BIT) && (d->flags & NVN_TEXTURE_FLAGS_IMAGE) && ubwc && f->kind <= 2)
        for (int k = 0; k < im->fl.nx; k++) if (feats((VkFormat)im->fl.x[k]) & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) { u |= VK_IMAGE_USAGE_STORAGE_BIT; fl |= VK_IMAGE_CREATE_EXTENDED_USAGE_BIT; break; }
    if (!res && !is3d && !is1d && im->w == im->h && im->layers >= 6 && im->layers % 6 == 0 && im->samples == 1) fl |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    uint32_t rtw = 0, rth = 0, rtd = 0; int ntl = res ? nvn_tex_sparse_tiles(d, &rtw, &rth, &rtd) : 0;
    if (res) {   // the format takes sparse residency at this shape, with the usage it would have (storage use dropped: sampled sparse textures have none)
        VkImageFormatProperties sp = {0}; uint32_t nsp = 0;
        VkImageCreateFlags sfl = fl | VK_IMAGE_CREATE_SPARSE_BINDING_BIT | VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT;
        int gpu = !sparse_sampled(t, f);   // (sparse_gpu: drawn into, so its attachment and storage use stay, or no residency image)
        if (!gpu) u &= ~(VkImageUsageFlags)VK_IMAGE_USAGE_STORAGE_BIT;
        VkResult r1 = vk.vkGetPhysicalDeviceImageFormatProperties(V.pd, f->vk, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, u, sfl, &sp), r2 = r1;
        if (r1 && !gpu) { u &= ~(VkImageUsageFlags)VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT; r2 = vk.vkGetPhysicalDeviceImageFormatProperties(V.pd, f->vk, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, u, sfl, &sp); }
        if (!r2 && sp.maxArrayLayers >= im->layers && sp.maxMipLevels >= im->levels)
            vk.vkGetPhysicalDeviceSparseImageFormatProperties(V.pd, f->vk, VK_IMAGE_TYPE_2D, VK_SAMPLE_COUNT_1_BIT, u, VK_IMAGE_TILING_OPTIMAL, &nsp, NULL);
        if (!nsp || ntl <= (int)base) {   // logged once per VkFormat (up to 8 formats), with what refused it
            static _Atomic int seen[8]; int k = 0; for (; k < 8; k++) { int e = 0; if (atomic_compare_exchange_strong(&seen[k], &e, (int)f->vk) || e == (int)f->vk) break; }
            static _Atomic int logged[8]; if (k < 8 && !atomic_exchange(&logged[k], 1))
                VRED("VkFormat %d (serial %llu): no sparse residency at %ux%u x%u levels %u: format query %d/%d (layers %u levels %u), %u sparse format properties, usage %#x, flags %#x%s, NVN tiled levels %d from %u: dense images instead",
                     f->vk, (unsigned long long)t->serial, im->w, im->h, im->layers, im->levels, r1, r2, sp.maxArrayLayers, sp.maxMipLevels, nsp, u, sfl, nfl ? " (format list)" : "", ntl, base);
            *why = 3; free(im); return NULL; }
        fl = sfl;
    }
    // A 3D texture is drawn into slice by slice (NVN render target views of its slices, or all of them layered): 2D / 2D-array views of slices need this (Vulkan 1.1 maintenance1).
    // PEANUTS: also for a sampled or shader-image 3D texture, not only a render target: NVN's own TextureView of a 3D texture may itself override its target to 2D or
    // 2D_ARRAY, naming one or more depth slices (view_of below), as a compute pass reading or writing a volume one slice at a time does (an 8x8x8 3D texture read through
    // such a view: without this bit its 2D view was refused outright, "no view of shape 0x1", and it read as unbound)
    if (is3d && (u & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT))) fl |= VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT;
    // Zero-shared images (below): a large GPU-content image the caller makes (g_zwant: vka_tex_get, its content ST_ZERO) is made to alias the zeroed memory of its create info
    int zs = g_zwant && VKA_ENV("DM_VK_ZSHARE", 1) && vkz_candidate(t->L.size, (uint64_t)(4.0 * 1048576.0),
                                                                    vkz_max(f->kind >= 3, V.driver_id == VK_DRIVER_ID_MESA_TURNIP, (int64_t)VKA_ENVF("DM_VK_ZSHARE_MAX_MB", -1.0)), res, im->samples, is3d, compressed(f),
                                                                    (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET | NVN_TEXTURE_FLAGS_DISPLAY)) != 0);
    if (zs) fl |= VK_IMAGE_CREATE_ALIAS_BIT;
    if (g_rswant) { im->w = vkrs_dim(im->w, vka_rs_q); im->h = vkrs_dim(im->h, vka_rs_q); im->rsc = 1; zs = 0; fl &= ~(VkImageCreateFlags)VK_IMAGE_CREATE_ALIAS_BIT; }   // PEANUTS: a scaled render target (vka_resscale.inc): its format list above is the texture's own size's, so it shares as before
    VkImageType it = is3d ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    // Image families (vka_imgfam.h, DM_VK_IMG_FAMILY): an image of the shape whose (pool, offset, format) holds live descriptions of other sizes may be bound to the family's
    // allocation (below). Colour formats only, and only where VK_EXT_image_compression_control is on: such an image is made uncompressed, so its aliases of other sizes read
    // and write the same plain bytes. A compressed alias would read the metadata (Adreno's UBWC flags) another size left at those bytes, and re-initializing an alias when
    // another one wrote last would need every use of every image followed; without the extension each image keeps memory of its own, as before
    uint32_t flw = 0, flh = 0;
    int fcand = !zs && !res && !g_rswant && !tbuf && !is_vid && f->kind <= 2 && V.comp_ctl && ifam_on() && g_ifam.n && im->levels == 1 && im->layers == 1 && im->samples == 1 && !base && ifam_shape(t)
                && vkif_family(&g_ifam, (uint64_t)(uintptr_t)t->pool, t->off, d->format, im->w, im->h, &flw, &flh);
    VkImageCompressionControlEXT ficc = {VK_STRUCTURE_TYPE_IMAGE_COMPRESSION_CONTROL_EXT, .flags = VK_IMAGE_COMPRESSION_DISABLED_EXT};
    if (fcand && !(rawv && V.comp_ctl)) fli.pNext = &ficc;   // (a raw-view image is uncompressed already: icc)
    VkImageFormatProperties ip;
    for (int k = 0; k < 3 && vk.vkGetPhysicalDeviceImageFormatProperties(V.pd, f->vk, it, VK_IMAGE_TILING_OPTIMAL, u, fl, &ip); k++)
        u &= k == 0 ? ~(VkImageUsageFlags)VK_IMAGE_USAGE_STORAGE_BIT : ~(VkImageUsageFlags)(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    im->usage = u; im->cflags = fl; im->nvf = (uint32_t)nfl; memcpy(im->vf, fls, sizeof im->vf);   // (fls: 2 + VKFL_MAX entries, as vf)
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = nfl ? &fli : fcand ? (const void *)&ficc : NULL, .flags = fl, .imageType = it, .format = f->vk, .extent = {im->w, im->h, im->depth}, .mipLevels = im->levels,
        .arrayLayers = im->layers, .samples = (VkSampleCountFlagBits)im->samples, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = u, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    VkResult r = vk.vkCreateImage(V.dev, &ci, NULL, &im->img);
    if (r && fcand) { fcand = 0; fli.pNext = rawv && V.comp_ctl ? &icc : NULL; ci.pNext = nfl ? &fli : NULL; r = vk.vkCreateImage(V.dev, &ci, NULL, &im->img); }   // (uncompressed refused: no family, as before)
    if (r && res) { VRED_ONCE("sparse residency image of serial %llu: vkCreateImage %d: dense images instead", (unsigned long long)t->serial, r); *why = 2; free(im); return NULL; }
    if (r) { VRED("texture serial %llu %ux%ux%u format %#x (VkFormat %d) levels %u layers %u samples %u: vkCreateImage %d", (unsigned long long)t->serial, im->w, im->h, im->depth, d->format, f->vk, im->levels, im->layers, im->samples, r); free(im); return NULL; }
    VkMemoryRequirements mr; vk.vkGetImageMemoryRequirements(V.dev, im->img, &mr);
    uint32_t mt = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0); if (mt == UINT32_MAX) mt = vka_mem_type(mr.memoryTypeBits, 0, 0);
    if (res) {   // no memory of its own: tiles bound as the page table maps them (vks_tile), the rest now (vks_new)
        int ok = mt != UINT32_MAX && mr.alignment && 0x10000 % mr.alignment == 0;
        if (ok && !vks_va_take(mr.size)) { vk.vkDestroyImage(V.dev, im->img, NULL); free(im); *why = 1; *need = mr.size; return NULL; }
        if (ok && !(im->rs = vks_new(im->img, mt, im->w, im->h, im->levels, im->layers, rtw, rth, (uint32_t)ntl - base))) { vks_va_give(mr.size); ok = 0; }
        else if (!ok) VRED_ONCE("sparse residency image of serial %llu: memory alignment %llu, type %u: dense images instead", (unsigned long long)t->serial, (unsigned long long)mr.alignment, mt);
        if (!ok) { vk.vkDestroyImage(V.dev, im->img, NULL); free(im); *why = 2; return NULL; }
        im->va = mr.size; im->rs_tw = rtw; im->rs_th = rth; im->bytes = 0;
        static _Atomic int n; if (atomic_fetch_add(&n, 1) < 32) { char st[256]; vks_stats(st, sizeof st);
            VLOG("sparse residency image: serial %llu %ux%u layers %u levels %u+%u format %#x, tiles %ux%u, %u levels by tile, %.0f MiB of address space (%s)", (unsigned long long)t->serial, im->w, im->h,
                 im->layers, base, im->levels, d->format, rtw, rth, vks_tiled(im->rs), mr.size / 1048576.0, st); }
        return im;
    }
    int fresh = 0;
    if (zs && mt != UINT32_MAX) {   // the key: the whole create info (ALIAS_BIT in its flags), the format list, the memory type and requirements (images that may alias consistently)
        struct { VkImageCreateFlags fl; VkFormat f; VkImageType it; uint32_t w, h, dp, lv, ly, sm; VkImageUsageFlags u; uint32_t mt, nfl; VkFormat fls[6]; VkDeviceSize size, al; } k;
        memset(&k, 0, sizeof k);
        k.fl = fl; k.f = f->vk; k.it = it; k.w = im->w; k.h = im->h; k.dp = im->depth; k.lv = im->levels; k.ly = im->layers; k.sm = im->samples; k.u = u; k.mt = mt; k.size = mr.size; k.al = mr.alignment;
        if (ci.pNext) { k.nfl = (uint32_t)nfl; memcpy(k.fls, fls, (size_t)nfl * sizeof *fls); }
        if ((r = vka_imem_bind_zero(im->img, mt, &mr, &k, (uint32_t)sizeof k, &im->m, &fresh))) zs = 0;   // (refused: the image's own memory, as before)
        else if (!im->m.z) zs = 0;   // (the table had no room: the allocation is its own)
    } else zs = 0;
    // Image families (above): bound to the family's allocation, made at its first image as large as the largest of its descriptions (an image of that size asked for its
    // requirements, then destroyed). The key holds what makes the images alias consistently: the pool and its generation, offset, formats, usage, create flags, view
    // format list, compression and memory type
    int fam = 0, ffresh = 0; uint64_t fgrew = 0;
    if (fcand && !zs && mt != UINT32_MAX) {
        uint64_t cap = mr.size;
        if (flw != im->w || flh != im->h) {
            VkImageCreateInfo pci = ci; pci.extent.width = flw; pci.extent.height = flh; VkImage probe = VK_NULL_HANDLE;
            if (!vk.vkCreateImage(V.dev, &pci, NULL, &probe)) { VkMemoryRequirements pr; vk.vkGetImageMemoryRequirements(V.dev, probe, &pr); vk.vkDestroyImage(V.dev, probe, NULL);
                if ((pr.memoryTypeBits >> mt & 1) && pr.size > cap) cap = pr.size; }
        }
        struct { uint64_t pool, pgen; int64_t off; uint32_t nf, vf, u, fl, mt, nfl, unc, pad; VkFormat fls[6]; } k;
        memset(&k, 0, sizeof k); k.pool = (uint64_t)(uintptr_t)t->pool; k.pgen = im->pgen; k.off = t->off; k.nf = d->format; k.vf = (uint32_t)f->vk; k.u = u; k.fl = fl; k.mt = mt; k.unc = 1;
        if (nfl) { k.nfl = (uint32_t)nfl; memcpy(k.fls, fls, (size_t)(nfl < 6 ? nfl : 6) * sizeof *fls); }
        if (!vka_imem_bind_fam(im->img, mt, &mr, cap, &k, (uint32_t)sizeof k, &im->m, &ffresh, &fgrew) && im->m.fam) {
            fam = 1;
            static _Atomic int n; if (atomic_fetch_add(&n, 1) < 32)
                VLOG("image family: texture serial %llu %ux%u format %#x at pool %p + %#llx: %s (%.1f MiB; the family's largest description %ux%u; uncompressed) (DM_VK_IMG_FAMILY)", (unsigned long long)t->serial, im->w, im->h,
                     d->format, (const void *)t->pool, (unsigned long long)t->off, ffresh ? "made the family's allocation" : "bound to the family's allocation", (ffresh ? fgrew : mr.size) / 1048576.0, flw, flh);
        }
    }
    if (!im->m.dm && (r = vka_imem_bind(im->img, mt, &mr, &im->m))) {   // a run of a shared block, or a dedicated allocation (vka_imgmem.c)
        VRED("texture serial %llu: %llu bytes of image memory not allocated (%d; %.0f MiB in %d images, %llu image allocations, at most %u allocations)", (unsigned long long)t->serial,
             (unsigned long long)mr.size, r, g_img_bytes / 1048576.0, g_nlive, (unsigned long long)vka_imem_allocations(), V.props.limits.maxMemoryAllocationCount);
        vk.vkDestroyImage(V.dev, im->img, NULL); free(im); return NULL;
    }
    if (fam) { im->bytes = 0; if (fgrew) vka_mem_grew(fgrew); }   // its bytes are the family allocation's, counted once (vka_imem_zbytes); fgrew: the allocation made, as large as the family's largest
    else if (zs) {   // its bytes are the shared allocation's, counted once (vka_tex_mem)
        im->bytes = 0; if (fresh) vka_mem_grew(mr.size);
        static _Atomic int n; if (atomic_fetch_add(&n, 1) < 32)
            VLOG("zero-shared image: texture serial %llu %ux%u layers %u levels %u format %#x flags %#x: %.1f MiB of zeroed memory %s (memory of its own at its first write)", (unsigned long long)t->serial,
                 im->w, im->h, im->layers, im->levels, d->format, d->flags, mr.size / 1048576.0, fresh ? "made for its create info" : "shared with images of the same create info");
    } else { uint64_t own = fgrew ? fgrew : mr.size; im->bytes = own; g_img_bytes += own; vka_mem_grew(own); }   // (fgrew: a family allocation the table had no room for, this image's own)
    g_img_made_n++; g_img_made_b += im->bytes ? im->bytes : fresh ? mr.size : 0;   // (a zero-shared image's bytes are the shared allocation's: counted once, when it is made)
    if (mr.size >= (VkDeviceSize)(VKA_ENVF("DM_VK_BIGIMG_MB", 64.0) * 1048576.0)) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 32)   // large images, for memory walls
        VLOG("large image: texture serial %llu %ux%ux%u layers %u levels %u (base %u) samples %u format %#x target %d flags %#x: %.1f MiB of image memory (storage %.1f MiB at %p, pool flags %#x)",
             (unsigned long long)t->serial, im->w, im->h, im->depth, im->layers, im->levels, im->base, im->samples, t->d.format, t->d.target, t->d.flags, mr.size / 1048576.0,
             t->L.size / 1048576.0, (void *)t->mem, pool_flags(t->pool)); }
    { VkBuffer sb; VkDeviceSize so;   // could the image be bound on its storage's own pool memory (HANDOFF "pool-aliased images")? Measured only (vka_tex_alias_stats)
      im->pool_fit = t->mem && V.guest_type < 32 && (mr.memoryTypeBits >> V.guest_type & 1) && mr.size <= t->L.size && vka_addr((uintptr_t)t->mem, t->L.size ? t->L.size : 1, &sb, &so, NULL)
                     && mr.alignment && so % mr.alignment == 0; }
    if ((u & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) && im->w >= 1024 && im->levels == 1 && im->layers == 1) { static int n; if (n++ < 6)   // UBWC shows as room for its metadata
        VLOG("target %ux%u VkFormat %d%s: %llu bytes (%.2f a texel)", im->w, im->h, f->vk, nfl ? " (format list)" : fl ? " (mutable)" : "", (unsigned long long)mr.size, (double)mr.size / ((double)im->w * im->h)); }
    return im;
}

// Where a new image's content comes from (nvn_mtl.m tex_mtl_, tex_from_storage, tex_cpu_content, tex_init_fill, tex_linear). On the Switch a texture is its storage: the GPU reads
// what the pool holds, whoever wrote it. The replay keeps images in memory of their own, so content the CPU put into the storage is copied in:
//   ST_TRACK: uploaded now and again whenever the CPU writes its pages (write-protected after each upload, nvn_dirty.c; vka_tex_prepare re-uploads at the next submission):
//     a packaged layout (BNTX assets: the game loads the file into the pool and sets the layout; only compressed formats used to be uploaded, so every uncompressed asset
//     texture, font sheets among them, read zeros: Donkey Kong Bananza's menus had their panels but no text), CPU-written ones (WriteTexels, packaged data), linear textures in a
//     pool the CPU can write (Metal makes those on the pool buffer itself: SMBW's glyph cache, rasterized into an R8 linear texture by the CPU), and block-compressed textures
//     whose storage holds data at their first use (the GPU cannot render into them)
//   ST_FILL: uploaded once: what a CPU_NO_ACCESS or CPU_UNCACHED pool, or a range the CPU flushed before the first use, holds (the CPU cannot or did not say it would write it again)
//   ST_ZERO: GPU content (render targets, copy destinations): cleared
// PEANUTS(upstream-candidate): GPU-only writes end tracking. A streamed mip mirrored into guest storage is not GPU-only. DM_VK_TEX_TRACK=0 uploads ST_TRACK textures once (no write protection).
enum { ST_ZERO, ST_FILL, ST_TRACK, ST_SPARSE };
int nvn_flushed(const void *p, uint64_t n);   // hle_nvn.c
static int mem_any(const uint8_t *p, uint64_t n) { uint64_t i = 0, v; for (; i + 8 <= n; i += 8) { memcpy(&v, p + i, 8); if (v) return 1; } for (; i < n; i++) if (p[i]) return 1; return 0; }
static uint64_t g_st_up[4], g_reup;
// Time and bytes of uploads from guest memory (deswizzle / row copy into scratch and the copy commands), on the replay thread: the [longframe] line's "texture uploads ... MB / ms"
// (hle_nvn.c mtl_upload_ns_take, mtl_upload_bytes; stubs that said 0 until 2026-11-03)
static _Atomic uint64_t g_up_ns, g_up_bytes;
uint64_t mtl_upload_ns_take(void) { return atomic_exchange(&g_up_ns, 0); }
uint64_t mtl_upload_bytes(void) { return atomic_load(&g_up_bytes); }
// New images (vka_tex_get: the search for one to share, the cache's prune, the image, its memory and its first content, the uploads above included), cumulative: the
// [longframe] line's "new images" (vka_perf.c mtl_frame_extra), which tells a frame of many first texture uses from one of slow uploads
static _Atomic uint64_t g_new_ns, g_new_n;
void vka_tex_new_stats(uint64_t *n, uint64_t *ns) { *n = atomic_load_explicit(&g_new_n, memory_order_relaxed); *ns = atomic_load_explicit(&g_new_ns, memory_order_relaxed); }
// mem_any over guest storage: pages the guest has not mapped are skipped (inaccessible; they read as zeros: unmapped_content)
static int mem_any_mapped(const uint8_t *c, const tex_t *t) {
    if (c != t->mem || !dm_guest_unmapped((uintptr_t)c, t->L.size)) return mem_any(c, t->L.size);
    for (uintptr_t p = (uintptr_t)c, e = p + t->L.size; p < e; ) {
        uintptr_t q = (p & ~(uintptr_t)0xFFF) + 0x1000; if (q > e) q = e;
        uint8_t pg[0x1000];   // copied, not read in place: the guest may unmap the page after the check (dm_guest_read_mapped)
        if (!dm_guest_unmapped(p, 1) && (dm_guest_read_mapped(pg, p, q - p), mem_any(pg, q - p))) return 1;
        p = q;
    }
    return 0;
}
// Switch 2 (NVN2) memory is coherent: the driver's FlushMappedRange / FlushTexels are bare returns, so the GPU reads what the CPU stored, flushed or not. A texture whose first
// use is a sample (a texture ID written into the sampled table: write_tex / id_view, g_first_sampled) that the GPU has not written holds what its storage holds, whatever its
// format. So on NVN2 an uncompressed texture in a pool the CPU can write is taken from its storage (tracked: re-uploaded when the CPU writes its pages, flushed or uncached pools
// too) when its first use is a sample, unless an image the GPU drew into already lies over the same storage (a render target sampled through another texture object keeps the GPU's
// content; one drawn only later is not seen here, and its draw ends the tracking: gpu_owned). Storage still all zero is tracked too: a later texture object of the same shape over a
// reused slot shares this image (same_shape) and never has a first use of its own, so the CPU's later fill must reach it through the tracking. The sampled table's descriptors are
// written for every dirty registered ID at each submission (vka_tex_prepare → write_tex), so a render target registered for sampling counts as sampled first when its draw comes later:
// its stale storage is uploaded (what the Switch shows too) until its first draw makes it GPU content.
// Mario Kart World stores its terrain tiles (260x260 R16 height, RG8 material, RGBA8 and R11G11B10F colour, 68x68 RGBA16; MINIMAL_LAYOUT, one CPU_CACHED | GPU_CACHED pool,
// flags 0x24) into reused slots before nvnTextureInitialize and never flushes them: as zero images its ground beside the roads came out flat and untextured. A texture first used
// as an attachment, a copy destination or a shader image stays GPU content. The rule and the finding follow kartnative (pahorema/kartnative, MIT: "Switch 2: uncompressed storage
// the CPU wrote before a texture's first sample", nvn_mtl.m tex_cpu_content).
// PEANUTS(upstream-candidate) begin: the NVN1 arm of the first-sample storage rule (storage_sampled_content, vka_texcontent.h)
// Switch 1 (NVN1) runs the same rule with one more condition (measured 2026-11-20 on FINAL FANTASY XII THE ZODIAC AGE): its memory is not coherent, so the rule
// follows the storage only where it shows the CPU's work: data in the storage at the texture's first use (vka_texcontent.h). FFXII stores its target rings that way: a
// 128x128 RGBA8 texture (serial 1118, no packaged layout, no WriteTexels) in a CPU_CACHED | GPU_CACHED | COMPRESSIBLE pool (flags 0xa4), the storage holding data when
// the game first sampled it: the host made a zero image and every target circle and line drew transparent. An all-zero storage keeps the old behaviour (a Switch 1
// game with a reused slot's leftovers must not upload them: the game overwrites the texture on the GPU, which ends the tracking as gpu_owned). The game's texture
// carries NVN_TEXTURE_FLAGS_COMPRESSIBLE, as its whole UI pool does; the NVN1 arm takes it (a texture the CPU fills holds plain texels), the NVN2 arm keeps it out.
static _Thread_local int g_first_sampled;
static _Thread_local int g_first_copy_src;   // PEANUTS: a first use as a copy source (vka_tex_get_src: copy_t2t, texture → buffer), for tex_dirty_upload's first-use tracking (storage_mode)
static int img_pool_dead(vka_img *im);
static int gpu_image_over(const uint8_t *mem) {   // caller holds g_tmu; images of finalized pools do not count (a new pool may lie at the same address)
    int k; for (vka_img *im = mem ? live_first(mem, &k) : NULL; im; im = live_next(im, mem, &k)) if (im->mem == mem && im->gpu_owned && !img_pool_dead(im)) return 1;
    return 0;
}
// Texture follow (vka_texfollow.h): an image the GPU wrote is in g_tfgw with its storage range (added at its first GPU write while the rule is on: tf_gpu_wrote_locked);
// tf_gpu_over is the newest GPU-write epoch of those over [mem, mem + n), self and its level parent / children left out, and images of finalized pools not counted
static uint64_t tf_epoch_cb(const void *owner, void *ctx) {   // caller holds g_tmu
    vka_img *o = (vka_img *)owner, *q = ctx;
    if (q && (o == q || o->par == q || q->par == o)) return 0;
    if (!o->gpu_owned || img_pool_dead(o)) return 0;
    return o->tf_gpu ? o->tf_gpu : 1;
}
static uint64_t tf_gpu_over(const uint8_t *mem, uint64_t n, vka_img *self) {   // caller holds g_tmu
    if (!mem || !n) return 0;
    return vka_gwr_max(&g_tfgw, (uint64_t)(uintptr_t)mem, (uint64_t)(uintptr_t)mem + n, tf_epoch_cb, self);
}
static void tf_gpu_wrote_locked(vka_img *im) {   // caller holds g_tmu: a GPU write into im (draw, copy, clear, shader store)
    im->tf_gpu = ++g_tf_epoch;
    if (!im->tf_in && im->mem && im->L.size && nvn_tex_follow()) im->tf_in = (uint8_t)vka_gwr_add(&g_tfgw, (uint64_t)(uintptr_t)im->mem, (uint64_t)(uintptr_t)im->mem + im->L.size, im);
}
// A followed image (vka_img.tf) whose storage the CPU wrote again: uploaded unless a GPU-written image over its storage was written after its last upload (vka_tf_reupload_ok).
// Declined, it stops following with no upload: the GPU's content there is newer than anything the storage can say (1 = declined). Caller holds g_tmu
static int tf_skip_locked(vka_img *im) {
    uint64_t g = tf_gpu_over(im->mem, im->L.size, im);
    if (vka_tf_reupload_ok(g, im->tf_up)) { g_tf_n[VKA_TF_REUP]++; return 0; }
    im->track = 0; im->tf = 0;
    uint64_t k = g_tf_n[VKA_TF_SKIP_GPU]++;
    if (k < 8) VLOG("texture follow: serial %llu %ux%u format %#x: the CPU wrote its storage after a GPU write over it (epoch %llu, its upload %llu): not uploaded, no longer follows its storage (%llu so far)",
                    (unsigned long long)im->serial, im->w, im->h, im->d.format, (unsigned long long)g, (unsigned long long)im->tf_up, (unsigned long long)k + 1);
    return 1;
}
static int storage_sampled_content(const tex_t *t, const vka_fmt *f, unsigned pf, int sampled, const uint8_t *c) {
    int n2 = vka_nvn2();   // (vka_nvn2: captures too)
    // has_data 1: the header's NVN2 arm ignores it (coherent memory is tracked from zeros too, and reading the storage here would cost every texture made);
    // the NVN1 arm's data check is the mem_any below, at the first use only (vka_texcontent.h)
    if (!t->pool || !vka_tc_sampled_content(n2, t->d.flags, pf, t->has_layout, compressed(f), f->kind, sampled, 1)) return 0;
    if (!n2 && !mem_any_mapped(c, t)) return 0;
    return !gpu_image_over(t->mem);
}
static uint64_t g_nvn2_first[2];   // textures taken from their storage at a first sample (storage_sampled_content): [0] with data, [1] storage all zero (tracked from zeros, NVN2 only)
// PEANUTS(upstream-candidate) end
// rule_cpuw: cpuw came from the follow rule's flush mark alone (mtl_tex_flushed, g_tfcpuw): the mode-0 decisions run without it, so g_tf_rule says whether the rule alone tracked it
static int storage_mode(const tex_t *t, const uint8_t *c, const vka_fmt *f, int cpuw, int rule_cpuw, int sampled, int copy_src) {   // PEANUTS: copy_src (vka_tex_get_src). c: the storage's content as the GPU will see it (t->mem or gw_content's copy)
    const nvn_texdesc *d = &t->d;
    if (!t->mem || d->samples > 1 || f->kind >= 3) return ST_ZERO;   // PEANUTS: TARGET_BUFFER dropped from this early-out (buffer textures tracked below)
    // A sparse virtual pool's texture (nvn_mtl.m tex_from_storage): a sampled one holds what the CPU wrote into the physical pages mapped behind it (streamed textures), read
    // through the page table and uploaded again when its mappings or those pages change (ST_SPARSE); render targets and images are GPU content. Its address is reserved, inaccessible
    // memory where nothing is mapped (no host alias on Android), so mem_any and the other checks below must not read it
    int sp = 0; unsigned pf = 0; if (t->pool && !nvn_pool_live(t->pool, &pf, &sp)) return ST_ZERO;   // a finalized pool: its memory may be unmapped (treg_dead)
    if (sp) return sparse_sampled(t, f) ? ST_SPARSE : ST_ZERO;
    int linear = (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) != 0, comp = compressed(f);
    int is_vid = t->mem && dm_codec_is_video_mem(t->mem, t->L.size, NULL);
    // PEANUTS begin: profile tex_dirty_upload on Android. hle_nvn.c ft_add write-protected every texture it registered at nvnTextureInitialize, and nvn_ft_poll found the CPU's
    // writes at each submission; Tears of the Kingdom faulted about 102,000 times on pages the CPU was still filling before any first use. Its pages are protected here instead,
    // at the first use that reads the storage (a sample, or a copy source: vka_tex_get_src), which uploads what the CPU wrote until then and follows later writes (ST_TRACK).
    // A texture first used as a GPU write (target, copy destination, shader image) is GPU content, as nvn_ft_poll left it (mtl_tex_gpu_owned). ST_FILL keeps its place:
    // taking a CPU_UNCACHED or flushed texture into tracking here as well cost Tears of the Kingdom 1.8 million faults and 11,000 re-uploads on a walk in the Depths (AYN Thor).
    // Tears of the Kingdom standing still: about 4,000 faults instead of 102,000, 0.4 GB less memory, the same frame rate
    // Texture follow (vka_texfollow.h): with DM_VK_TEX_FOLLOW the same shape is tracked for every game whose profile key is not in force (follow_first), unless a GPU-written
    // image of a live pool lies anywhere over the storage (not only at its start, as gpu_image_over asks)
    int tfm = nvn_tex_follow(), shape = vka_tf_first_shape(d->flags, pf, t->pool != NULL, t->has_layout, sampled, copy_src);
    int dirty_first = vka_tf_key(tfm, DM_GAME_TEX_DIRTY_UPLOAD) && shape && !gpu_image_over(t->mem);
    int follow_first = 0;
    if (vka_tf_follow(tfm, DM_GAME_TEX_DIRTY_UPLOAD) && shape) {
        if (gpu_image_over(t->mem) || tf_gpu_over(t->mem, t->L.size, NULL)) g_tf_n[VKA_TF_FIRST_GPU]++;
        else follow_first = 1;
    }
    int by_df = 0;   // the first-use path decided the mode (not data in the storage)
    // PEANUTS end
    int want = ST_ZERO;
    if ((cpuw && !rule_cpuw) || t->has_layout) want = ST_TRACK;
    else if (linear && t->pool) want = ST_TRACK;
    else if (d->target == NVN_TEXTURE_TARGET_BUFFER && t->pool) want = ST_TRACK;   // PEANUTS: a buffer texture's rows (img_create_): its elements as the CPU writes them, like a linear texture's rows
    else if (is_vid) want = ST_TRACK;
    else if (comp && !(d->flags & (NVN_TEXTURE_FLAGS_IMAGE | NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_SPARSE))
             && (mem_any_mapped(c, t) || ((dirty_first || follow_first) && (by_df = 1)))) want = ST_TRACK;   // PEANUTS: dirty_first, a block-compressed texture still empty at its first use (follow_first: the follow rule's)
    // PEANUTS: a SPARSE texture outside a sparse pool (those returned above) is plain storage that the CPU fills: Unreal Engine 4 streams its levels into
    // CPU_UNCACHED pools (flags 0xe2) and samples the texture before they arrive, in storage that held another object's bytes or zeros. Taken once (ST_FILL, or ST_ZERO when empty),
    // the image kept those bytes: DRAGON BALL Z: KAKAROT's 256x256 BC1 inputs read back as float data while their storage held the right blocks, and Raditz, Gohan and the foliage
    // came out as noise or black (GitHub issue #298). Uncompressed non-IMAGE, non-COMPRESSIBLE SPARSE textures in plain pools are tracked as well, for every game since 0.1.11
    // (Borderlands 3's BGRA8 landscape heightmaps / weightmaps and OCTOPATH TRAVELER's terrain heightmaps stayed zero/stale: stretched terrain walls, #1047); the profile key
    // sparse_plain_all off or DM_VK_SPARSE_PLAIN_ALL=0 keeps them to block-compressed formats, as before (vka_sparse_plain.h sparse_plain_all_default).
    // A GPU write into the image (a copy, a clear, a bc_alias_match sync) sets gpu_owned, which ends tracking, and an image written at the same address first (gpu_image_over) keeps the old path.
    // DM_VK_SPARSE_PLAIN_TRACK=0 turns tracking off for both compressed and uncompressed formats.
    else if ((d->flags & NVN_TEXTURE_FLAGS_SPARSE) && sparse_plain_track_format(comp, VKA_ENV("DM_VK_SPARSE_PLAIN_TRACK", 1) != 0, VKA_ENV("DM_VK_SPARSE_PLAIN_ALL", sparse_plain_all_default(DM_GAME_SPARSE_PLAIN_ALL)) != 0)
             && !(d->flags & (NVN_TEXTURE_FLAGS_IMAGE | NVN_TEXTURE_FLAGS_COMPRESSIBLE)) && t->pool && (sampled || copy_src)
             && !(pf & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_VIRTUAL)) && !gpu_image_over(t->mem)) {
        want = ST_TRACK;
        static _Atomic int nsp[2]; if (atomic_fetch_add(&nsp[!comp], 1) < 4)   // four lines each for block-compressed and uncompressed ones, so a run shows whether the uncompressed path is taken
            VLOG("sparse-flagged texture serial %llu %ux%u format %#x%s in a plain pool (flags %#x), storage %s at its first use: tracked", (unsigned long long)t->serial, d->width, d->height, d->format,
                 comp ? "" : " (uncompressed)", pf, mem_any_mapped(c, t) ? "with data" : "empty");
    }
    else if (storage_sampled_content(t, f, pf, sampled, c)) {   // PEANUTS(upstream-candidate): the rule's two arms, NVN2 and NVN1
        int any = mem_any_mapped(c, t); uint64_t k = g_nvn2_first[!any]++; want = ST_TRACK;
        if (any && k < 4) VLOG("texture serial %llu %ux%ux%u format %#x pool flags %#x: written by the CPU before its first use, a sample (%s): uploaded from its storage, re-uploaded when it changes (%llu so far, %llu more with empty storage)",
                               (unsigned long long)t->serial, d->width, d->height, d->depth, d->format, pf, vka_nvn2() ? "NVN2" : "NVN1", (unsigned long long)k + 1, (unsigned long long)g_nvn2_first[1]);
    }
    else if (!(d->flags & NVN_TEXTURE_FLAGS_COMPRESSIBLE) && t->pool && ((pf & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_CPU_UNCACHED)) || nvn_flushed(t->mem, t->L.size))
             && mem_any_mapped(c, t)) want = ST_FILL;
    else if (dirty_first || follow_first) { want = ST_TRACK; by_df = 1; }   // PEANUTS: tex_dirty_upload, tracked from its first use (above)
    if (by_df && want == ST_TRACK) {   // which path took it, for the counters and vka_img.tf (vka_tex_get); a following refused below (no tracked range) stays a fill
        if (follow_first) { g_tf_first = 1; g_tf_empty = !mem_any_mapped(c, t); } else g_tf_n[VKA_TF_FIRST_KEY]++;
    }
    // Texture follow: the rule's flush mark tracks it whatever the decisions above said (as tex_flush_upload's mark did); the image is the rule's alone only where
    // the mode-0 decisions (above, without the rule's first-use path) would not track it, and only then does the rule decide its write-back (vka_tf_wb_tracked)
    int rule_first = by_df && follow_first && want == ST_TRACK, base_track = want == ST_TRACK && !rule_first, rule_mark = rule_cpuw && want != ST_TRACK;
    if (rule_mark) want = ST_TRACK;
    g_tf_rule = vka_tf_takes(want == ST_TRACK, base_track, rule_first, rule_mark);
    g_tf_rkey = g_tf_rule && ((rule_first && DM_GAME_TEX_DIRTY_UPLOAD) || (rule_mark && DM_GAME_TEX_FLUSH_UPLOAD));
    // No later CPU writes to follow: a pool the CPU cannot access, a virtual pool (its pages are not the storage's), storage outside every tracked pool, or tracking off
    int trk = VKA_ENV("DM_VK_TEX_TRACK", 1) != 0;   // live: textures made from now on
    if (want == ST_TRACK && !is_vid && (!trk || (pf & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_VIRTUAL)) || !nvn_dirty_span(t->mem, t->L.size))) want = ST_FILL;
    if (want != ST_TRACK) g_tf_first = g_tf_rule = g_tf_rkey = 0;   // (texture follow: a fill does not follow)
    // Diagnostic DM_VK_ZEROLOG=<n>: the first n textures made as zero images whose storage holds data (virtual pools left out: their range may be reserved, inaccessible memory) (what they are, and whether their first use was a sample)
    { int zl = VKA_ENV("DM_VK_ZEROLOG", 0); static _Atomic int nz;
      if (zl > 0 && want == ST_ZERO && !(pf & NVN_MEMORY_POOL_FLAGS_VIRTUAL) && atomic_load(&nz) < zl && mem_any_mapped(c, t) && atomic_fetch_add(&nz, 1) < zl)
          VLOG("zero image over data: serial %llu %ux%ux%u levels %u format %#x target %d flags %#x pool flags %#x layout %d sampled %d cpuw %d gpu over %d",
               (unsigned long long)t->serial, d->width, d->height, d->depth, d->levels, d->format, d->target, d->flags, pf, t->has_layout, sampled, cpuw, gpu_image_over(t->mem)); }
    return want;
}
static uint64_t mem_hash(const uint8_t *p, uint64_t n) { uint64_t h = 1469598103934665603ull, v; uint64_t i = 0; for (; i + 8 <= n; i += 8) { memcpy(&v, p + i, 8); h = (h ^ v) * 1099511628211ull; } for (; i < n; i++) h = (h ^ p[i]) * 1099511628211ull; return h; }
// GPU writes into guest memory. On the Switch a texture is its storage, so a copy, fill or inline update into that memory (or a shader's store into a storage buffer over it)
// changes what the texture reads from then on, in GPU order. Here a texture is an image of its own, which the CPU uploads from the storage when the replay records its first use
// (or again after a CPU write the dirty tracker saw). A GPU write is not a CPU write: it does not fault, and the CPU sees its bytes only when the submission holding it completes.
// Donkey Kong Bananza streams textures that way (a buffer copy into the pool, then the first draw with the texture, in the same submission): the image got the bytes the storage held
// before the copy (an earlier texture's or zeros; ASTC blocks of another block size or all zero decode to NaN on the Adreno 840, so its lamps, rocks and signs rendered as black
// cores with white bloom), and kept them, since no fault ever came. So each GPU write is kept here, in recording order (seq), with its submission's fence:
//   - an upload reads the storage as the GPU will see it at that point: the copies, fills and inline updates not yet done are applied over a copy of the storage (gw_content);
//   - once a write's fence is done, the images over its range whose upload did not include it (gw_seen) are uploaded again (vka_tex_prepare): writes whose bytes the host cannot
//     know at recording (shader stores, texture → buffer copies), and images first used before the write
// Images whose content is the GPU's (gpu_owned: render targets, copy destinations) keep it, as for CPU writes
enum { GW_COPY, GW_FILL, GW_UPDATE, GW_OPAQUE };
typedef struct { uint64_t lo, hi, src, seq, fence; uint32_t kind, value; uint8_t *data; uint8_t queued; } gw_t;   // PEANUTS: queued (vka_tex_gw_part)
static gw_t *g_gw; static int g_ngw, g_gwcap; static uint64_t g_gwseq = 1, g_gw_over, g_gw_late;
static _Atomic uint64_t g_gwseq_atom = 1; static _Atomic int g_ngw_atom;   // PEANUTS: lock-free mirrors of g_gwseq and g_ngw (updated under g_tmu)
// PEANUTS begin: lock-free 64-KiB chunk bloom filter + 16-entry wide-range table for g_gw (g_gwf) and storage-texel-buffer writes (g_gwtbf)
enum { GW_BM_BITS = 4096, GW_BM_WORDS = GW_BM_BITS / 64, GW_WIDE_MAX = 16, GW_WIDE_BYTES = 4u << 20 };
typedef struct {
    _Atomic uint64_t bm[GW_BM_WORDS];
    uint64_t wlo[GW_WIDE_MAX], whi[GW_WIDE_MAX];
    _Atomic int nwide, ovf;
} gw_filt;
static gw_filt g_gwf, g_gwtbf;
static void gwf_add(gw_filt *f, uint64_t lo, uint64_t hi) {   // caller holds g_tmu
    if (hi <= lo) return;
    if (hi - lo <= GW_WIDE_BYTES) {
        uint64_t c0 = lo >> 16, c1 = (hi - 1) >> 16;
        for (uint64_t c = c0; c <= c1; c++) {
            unsigned b = (unsigned)(c & (GW_BM_BITS - 1));
            uint64_t w = atomic_load_explicit(&f->bm[b >> 6], memory_order_relaxed) | (1ull << (b & 63));
            atomic_store_explicit(&f->bm[b >> 6], w, memory_order_release);
        }
    } else {
        int nw = atomic_load_explicit(&f->nwide, memory_order_relaxed);
        for (int i = 0; i < nw; i++) if (f->wlo[i] <= lo && f->whi[i] >= hi) return;
        if (nw < GW_WIDE_MAX) { f->wlo[nw] = lo; f->whi[nw] = hi; atomic_store_explicit(&f->nwide, nw + 1, memory_order_release); }
        else atomic_store_explicit(&f->ovf, 1, memory_order_release);
    }
}
static void gwf_clear(gw_filt *f) {   // caller holds g_tmu
    for (int i = 0; i < GW_BM_WORDS; i++) atomic_store_explicit(&f->bm[i], 0, memory_order_relaxed);
    atomic_store_explicit(&f->nwide, 0, memory_order_relaxed);
    atomic_store_explicit(&f->ovf, 0, memory_order_release);
}
static int gwf_may_hit(const gw_filt *f, uint64_t addr, uint64_t n) {
    if (!n || n > GW_WIDE_BYTES || atomic_load_explicit(&f->ovf, memory_order_acquire)) return 1;
    int nw = atomic_load_explicit(&f->nwide, memory_order_acquire);
    uint64_t end = addr + n;
    for (int i = 0; i < nw; i++) if (f->wlo[i] < end && addr < f->whi[i]) return 1;
    uint64_t c0 = addr >> 16, c1 = (end - 1) >> 16;
    for (uint64_t c = c0; c <= c1; c++) {
        unsigned b = (unsigned)(c & (GW_BM_BITS - 1));
        if (atomic_load_explicit(&f->bm[b >> 6], memory_order_acquire) & (1ull << (b & 63))) return 1;
    }
    return 0;
}
// PEANUTS end
// PEANUTS begin: address indexes over g_gw (vka_spanix.h, 4 KiB cells, spans over 256 KiB in the wide list), kept in step with it under g_tmu, so a lookup visits the
// writes near its range instead of every pending one (a game that rewrites its constants with inline updates keeps thousands pending a frame, and each uniform buffer
// read walked them all): every entry (GWIX_ALL); a storage texel buffer's stores (GWIX_TB)
enum { GWIX_ALL, GWIX_TB, GWIX_N };
static vksx g_gwix[GWIX_N] = {{.shift = 12, .max_cells = 64}, {.shift = 12, .max_cells = 64}};
static uint64_t *g_gwbits[2];   // the candidates of a lookup, and of one made inside its walk (sized with g_gw: gw_grow)
static vksx_cover g_gwcov;   // (vka_tex_gw_overlay)
static int gwix_in(const gw_t *w, int k) { return k == GWIX_ALL || (w->kind == GW_OPAQUE && w->value); }
static void gwix_unindex_from(int from) {   // before the entries from `from` on move or change
    for (int j = from; j < g_ngw; j++) for (int k = 0; k < GWIX_N; k++) if (gwix_in(&g_gw[j], k)) vksx_remove(&g_gwix[k], (uint32_t)j, g_gw[j].lo, g_gw[j].hi);
}
static void gwix_index_from(int from) {
    for (int j = from; j < g_ngw; j++) for (int k = 0; k < GWIX_N; k++) if (gwix_in(&g_gw[j], k)) vksx_insert(&g_gwix[k], (uint32_t)j, g_gw[j].lo, g_gw[j].hi);
}
static const uint64_t *gwix_query(int k, int depth, uint64_t a, uint64_t b) { vksx_query(&g_gwix[k], a, b, (uint32_t)g_ngw, g_gwbits[depth]); return g_gwbits[depth]; }
static void gw_grow(void) {
    if (g_ngw < g_gwcap) return;
    g_gwcap = g_gwcap ? 2 * g_gwcap : 256; g_gw = realloc(g_gw, (size_t)g_gwcap * sizeof *g_gw);
    for (int d = 0; d < 2; d++) g_gwbits[d] = realloc(g_gwbits[d], (size_t)(g_gwcap + 63) / 64 * sizeof *g_gwbits[d]);
}
// PEANUTS end
static uint64_t g_gw_done;   // PEANUTS: (under g_tmu) vka_done() as the last vka_tex_prepare read it for the done writes it dropped (vka_tex_gw_tbuf_pending)
static _Atomic int g_gw_tb;   // PEANUTS: the entries of g_gw that are a storage texel buffer's stores (GW_OPAQUE with value 1: vka_tex_gw_tbuf), so vka_tex_gw_tbuf_pending need not look when there is none. Changed under g_tmu
static _Atomic uint64_t g_gw_other;   // PEANUTS: writes to g_gw that are not inline updates (copies, fills, opaque writes, raw global stores): a shadow of a uniform buffer made before one is stale (vka_ub_defer.h memo)
uint64_t vka_tex_gw_other(void) { return atomic_load_explicit(&g_gw_other, memory_order_relaxed); }
int vka_tex_gw_has(void) { return atomic_load_explicit(&g_ngw_atom, memory_order_acquire) != 0; }   // PEANUTS
static void gw_add(int kind, uint64_t dst, uint64_t n, uint64_t src, uint32_t value, const void *data) {
    if (kind != GW_UPDATE) atomic_fetch_add_explicit(&g_gw_other, 1, memory_order_relaxed);
    if (!n) return;
    vka_tbuf_wrote(dst, n);   // (images of buffer textures over it are copied again at their next use)
    pthread_mutex_lock(&g_tmu);
    gw_grow();   // PEANUTS: (g_gwbits)
    if (kind == GW_OPAQUE)   // the same range again in this submission (a storage buffer bound by draw after draw): one entry, at the newest place
        for (int i = g_ngw - 1; i >= 0 && i >= g_ngw - 16 && !g_gw[i].fence; i--) if (g_gw[i].kind == GW_OPAQUE && g_gw[i].lo == dst && g_gw[i].hi == dst + n) {
            gwix_unindex_from(i);   // PEANUTS
            gw_t w = g_gw[i]; memmove(&g_gw[i], &g_gw[i + 1], (size_t)(g_ngw - 1 - i) * sizeof *g_gw); w.seq = g_gwseq++; atomic_store_explicit(&g_gwseq_atom, g_gwseq, memory_order_release); /* PEANUTS */ if (value && !w.value) { atomic_fetch_add_explicit(&g_gw_tb, 1, memory_order_relaxed); gwf_add(&g_gwtbf, dst, dst + n); } w.value |= value; /* PEANUTS: a storage texel buffer's flag stays (vka_tex_gw_tbuf), counted in g_gw_tb */ g_gw[g_ngw - 1] = w;
            gwix_index_from(i); pthread_mutex_unlock(&g_tmu); return; }   // PEANUTS: gwix_index_from
    if (kind == GW_UPDATE)   // the same inline update range again in this submission (Splatoon Raiders' 1,550 occlusion queries: 11,010 updates to 7 ranges): overwrite in place
        for (int i = g_ngw - 1; i >= 0 && i >= g_ngw - 16 && !g_gw[i].fence; i--) {
            if (g_gw[i].kind == GW_COPY) break;
            if (g_gw[i].kind == GW_UPDATE && g_gw[i].lo == dst && g_gw[i].hi == dst + n && g_gw[i].data) {
                memcpy(g_gw[i].data, data, (size_t)n);
                gwix_unindex_from(i);   // PEANUTS
                gw_t w = g_gw[i]; memmove(&g_gw[i], &g_gw[i + 1], (size_t)(g_ngw - 1 - i) * sizeof *g_gw); w.seq = g_gwseq++; atomic_store_explicit(&g_gwseq_atom, g_gwseq, memory_order_release); /* PEANUTS */ g_gw[g_ngw - 1] = w;
                gwix_index_from(i);   // PEANUTS
                pthread_mutex_unlock(&g_tmu); return;
            }
            if (g_gw[i].lo < dst + n && dst < g_gw[i].hi) break;
        }
    uint8_t *cp = NULL; if (kind == GW_UPDATE && (cp = malloc(n))) memcpy(cp, data, n); else if (kind == GW_UPDATE) kind = GW_OPAQUE;
    g_gw[g_ngw++] = (gw_t){dst, dst + n, src, g_gwseq++, 0, (uint32_t)kind, value, cp};
    gwf_add(&g_gwf, dst, dst + n); gwix_index_from(g_ngw - 1);   // PEANUTS
    if (kind == GW_OPAQUE && value) { gwf_add(&g_gwtbf, dst, dst + n); atomic_fetch_add_explicit(&g_gw_tb, 1, memory_order_relaxed); }   // PEANUTS: (g_gw_tb)
    atomic_store_explicit(&g_gwseq_atom, g_gwseq, memory_order_release); atomic_store_explicit(&g_ngw_atom, g_ngw, memory_order_release);   // PEANUTS
    pthread_mutex_unlock(&g_tmu);
}
void vka_tex_gw_copy(uint64_t src, uint64_t dst, uint64_t n) { gw_add(GW_COPY, dst, n, src, 0, NULL); }
void vka_tex_gw_fill(uint64_t dst, uint64_t n, uint32_t value) { gw_add(GW_FILL, dst, n, 0, value, NULL); }
void vka_tex_gw_update(uint64_t dst, uint64_t n, const void *data) { gw_add(GW_UPDATE, dst, n, 0, 0, data); }
void vka_tex_gw_opaque(uint64_t dst, uint64_t n) { gw_add(GW_OPAQUE, dst, n, 0, 0, NULL); }
// PEANUTS begin: stores through a storage texel buffer (vka_draw.c tbuf_view): an opaque write like any other (the textures over it are uploaded again once it is done),
// with value 1 so that a read-only texel buffer over the range is not read through the CPU's copy while the write is not done (vka_tbuf.h; Final Fantasy Resonance's
// particle instance counts, read from leftover memory in a scene's first frame: a GPU timeout)
void vka_tex_gw_tbuf(uint64_t dst, uint64_t n) { gw_add(GW_OPAQUE, dst, n, 0, 1, NULL); }
int vka_tex_gw_tbuf_pending(uint64_t addr, uint64_t n) {
    int r = 0;
    // (none kept: nothing to look for. Most games never store through a texel buffer, and this is asked for every read-only texel buffer of every draw. The stores
    // are recorded by the thread that asks, so a count read as 0 here is 0)
    if (!atomic_load_explicit(&g_gw_tb, memory_order_relaxed)) return 0;
    if (!gwf_may_hit(&g_gwtbf, addr, n)) return 0;   // PEANUTS: lock-free chunk filter
    pthread_mutex_lock(&g_tmu);
    // The newest completed fence as this submission's prepare read it (g_gw_done), not as it is now: the fence watcher raises it at any moment, and an answer that
    // went from 1 to 0 while a submission was recorded sent a draw to bytes that are uploaded again only at the next prepare (where the write is dropped and the
    // textures over it are re-uploaded). So the answer changes at a prepare, or by a store this thread records
    uint64_t done = g_gw_done;
    const uint64_t *cand = gwix_query(GWIX_TB, 0, addr, addr + n);   // PEANUTS: the storage texel buffers' stores alone (gwix)
    for (int i = vksx_prev(cand, g_ngw - 1); i >= 0 && !r; i = vksx_prev(cand, i - 1)) r = vka_tbuf_gw_pending(g_gw[i].lo, g_gw[i].hi, g_gw[i].fence, g_gw[i].kind == GW_OPAQUE && g_gw[i].value, addr, addr + n, done);
    pthread_mutex_unlock(&g_tmu);
    return r;
}
// The newest write's sequence number now, and whether a write recorded after `seq` (not done) overlaps [addr, addr + n): a copy of the range taken at `seq` is still what the
// GPU will read (vka_draw.c tbuf_view's copy kept for the submission)
uint64_t vka_tex_gw_seq(void) { return atomic_load_explicit(&g_gwseq_atom, memory_order_acquire) - 1; }   // PEANUTS: lock-free
int vka_tex_gw_since(uint64_t addr, uint64_t n, uint64_t seq) {
    // PEANUTS: skip mutex when no write was recorded since seq (or g_gw is empty or chunk filter misses); stop early because g_gw[].seq is strictly increasing
    if (atomic_load_explicit(&g_gwseq_atom, memory_order_acquire) - 1 <= seq || !atomic_load_explicit(&g_ngw_atom, memory_order_acquire) || !gwf_may_hit(&g_gwf, addr, n)) return 0;
    int r = 0;
    pthread_mutex_lock(&g_tmu);
    const uint64_t *cand = gwix_query(GWIX_ALL, 0, addr, addr + n);   // (gwix)
    for (int i = vksx_prev(cand, g_ngw - 1); i >= 0 && !r; i = vksx_prev(cand, i - 1)) {
        if (g_gw[i].seq <= seq) break;
        r = g_gw[i].lo < addr + n && addr < g_gw[i].hi;
    }
    pthread_mutex_unlock(&g_tmu);
    return r;
}
// PEANUTS end
// Stores through raw global memory (an address the shader loaded: dmsh_abi.h DMSH_GMEM_LOG_*) land where only the GPU knows: each draw or dispatch with such stores gets a write
// log of its own, read once its submission is done; its pools (or, in an older ABI's page-hash log, its pages) become writes of unknown bytes, done (the images over them are
// uploaded again). The log's format is the playing library's (vka_gml.h, vka_shader_lib_differs): each buffer holds either, each log is bound at its format's size
enum { GML_N = 256 };
static struct { vka_span s; uint64_t fence; int used; unsigned differs; } g_gml[GML_N]; static int g_gml_init; static uint64_t g_gml_pages, g_gml_full, g_gml_none;
int vka_tex_gml_take(VkDescriptorBufferInfo *bi) {   // 0 = no log free (the caller binds an unread one)
    unsigned differs = vka_shader_lib_differs(); uint32_t n = vka_gml_bytes(differs);
    pthread_mutex_lock(&g_tmu);
    if (!g_gml_init) { g_gml_init = 1; for (int i = 0; i < GML_N; i++) if (!vka_static(VKA_GML_MAX_BYTES, V.sb_align, &g_gml[i].s)) break; }
    for (int i = 0; i < GML_N; i++) if (!g_gml[i].used && g_gml[i].s.ptr) {
        g_gml[i].used = 1; g_gml[i].fence = 0; g_gml[i].differs = differs; memset(g_gml[i].s.ptr, 0, n);
        *bi = (VkDescriptorBufferInfo){g_gml[i].s.buf, g_gml[i].s.off, n}; pthread_mutex_unlock(&g_tmu); return 1; }
    g_gml_none++; pthread_mutex_unlock(&g_tmu);
    VRED_ONCE("more than %d raw global memory write logs in flight: stores of later draws are not followed into textures", GML_N);
    return 0;
}
static int img_by_mem(const void *a, const void *b) { uintptr_t x = (uintptr_t)(*(vka_img *const *)a)->mem, y = (uintptr_t)(*(vka_img *const *)b)->mem; return x < y ? -1 : x > y; }
typedef struct { uint64_t fence, lo[DMSH_GMEM_MAP_ENTRIES], hi[DMSH_GMEM_MAP_ENTRIES], bda[DMSH_GMEM_MAP_ENTRIES]; int nchunks; } gml_ctx;
static void gml_entry(void *arg, int k) {   // the bitmap: table entry k (1 + the chunk's index, as gmem_map numbers them) was written through
    gml_ctx *c = arg;
    if (c->nchunks < 0) c->nchunks = vka_mem_chunks(c->lo, c->hi, c->bda, DMSH_GMEM_MAP_ENTRIES - 1);
    if (k - 1 >= c->nchunks) return;
    uint64_t a = c->lo[k - 1], b = c->hi[k - 1];
    for (int j = g_ngw - 1; j >= 0 && j >= g_ngw - 32; j--) if (g_gw[j].kind == GW_OPAQUE && g_gw[j].lo <= a && g_gw[j].hi >= b) return;
    // PEANUTS: deferred uniform updates keep several shadows (vka_ub_defer.h)
    atomic_fetch_add_explicit(&g_gw_other, 1, memory_order_relaxed);
    gw_grow(); g_gw[g_ngw++] = (gw_t){a, b, 0, g_gwseq++, c->fence, GW_OPAQUE, 0, NULL}; g_gml_pages += (b - a) >> 12;
    gwf_add(&g_gwf, a, b); gwix_index_from(g_ngw - 1); atomic_store_explicit(&g_gwseq_atom, g_gwseq, memory_order_release); atomic_store_explicit(&g_ngw_atom, g_ngw, memory_order_release);   // PEANUTS
}
static void gml_page(void *arg, uint64_t a) {   // the page-hash set of an older ABI: the 4 KiB page at a was written
    gml_ctx *c = arg;
    // PEANUTS: deferred uniform updates keep several shadows (vka_ub_defer.h)
    atomic_fetch_add_explicit(&g_gw_other, 1, memory_order_relaxed);
    gw_grow(); g_gw[g_ngw++] = (gw_t){a, a + 4096, 0, g_gwseq++, c->fence, GW_OPAQUE, 0, NULL}; g_gml_pages++;
    gwf_add(&g_gwf, a, a + 4096); gwix_index_from(g_ngw - 1); atomic_store_explicit(&g_gwseq_atom, g_gwseq, memory_order_release); atomic_store_explicit(&g_ngw_atom, g_ngw, memory_order_release);   // PEANUTS
}
static void gml_poll(void) {   // caller holds g_tmu
    uint64_t done = vka_done();
    static gml_ctx c; c.nchunks = -1;   // (the chunks are read once a poll, at the first entry: gmem_map's numbering of this moment)
    for (int i = 0; i < GML_N; i++) {
        if (!g_gml[i].used || !g_gml[i].fence || g_gml[i].fence > done) continue;
        c.fence = g_gml[i].fence;
        int full = vka_gml_walk((const uint32_t *)g_gml[i].s.ptr, g_gml[i].differs, gml_entry, gml_page, &c); g_gml_full += full;
        if (full) VRED_ONCE("a raw global memory write log ran out of slots: some stores are not followed into textures");
        g_gml[i].used = 0;
    }
}
// DM_VK_NANSCAN storage watch: the first 64 bytes of every tracked texture's storage, checked at each submission; a change the dirty tracker did not see (no CPU fault) is logged
// with the compute shaders the submissions since its upload dispatched (a GPU writer)
enum { WD_N = 4096 }; static struct { uint64_t fence, key; } g_wd[WD_N]; static uint64_t g_nwd;
void vka_tex_watch_dispatch(uint64_t key) {
    uint64_t f = vka_fence_last() + 1;
    for (uint64_t i = g_nwd > 64 ? g_nwd - 64 : 0; i < g_nwd; i++) if (g_wd[i % WD_N].fence == f && g_wd[i % WD_N].key == key) return;
    g_wd[g_nwd % WD_N].fence = f; g_wd[g_nwd % WD_N].key = key; g_nwd++;
}
uint64_t vka_frame(void);
// The GPU's view of the same bytes: copied out of the pool's buffer in this submission, compared with what the CPU reads once it is done
typedef struct { vka_span s; const uint8_t *mem; uint64_t serial; } gv_t;
static void gview_report(void *arg) {
    gv_t *g = arg; char a[40], b[40]; for (int j = 0; j < 16; j++) { snprintf(a + 2 * j, 3, "%02x", g->s.ptr[j]); snprintf(b + 2 * j, 3, "%02x", g->mem[j]); }
    char sd[400]; void vka_mem_describe(uint64_t, char *, size_t); vka_mem_describe((uint64_t)(uintptr_t)g->mem, sd, sizeof sd);
    char mp_[200] = ""; { FILE *f = fopen("/proc/self/maps", "re"); char ln[512]; uintptr_t ad = (uintptr_t)g->mem;
        while (f && fgets(ln, sizeof ln, f)) { unsigned long lo, hi; if (sscanf(ln, "%lx-%lx", &lo, &hi) == 2 && ad >= lo && ad < hi) { ln[strcspn(ln, "\n")] = 0; snprintf(mp_, sizeof mp_, "%.120s", ln); break; } } if (f) fclose(f); }
    VLOG("NaN scan: watch: serial %llu at %p: the GPU reads %s, the CPU reads %s (%s); %s; maps %s", (unsigned long long)g->serial, (const void *)g->mem, a, b, memcmp(g->s.ptr, g->mem, 256) ? "DIFFERENT memory" : "the same", sd, mp_);
}
static void gview(VkCommandBuffer cb, const vka_img *im) {
    static gv_t g[16]; static int n; if (n >= 16 || !cb) return;
    VkBuffer b; VkDeviceSize o; if (!vka_addr((uint64_t)(uintptr_t)im->mem, 256, &b, &o, NULL)) return;
    gv_t *x = &g[n]; if (!vka_static(256, 16, &x->s)) return; n++;
    x->mem = im->mem; x->serial = im->serial;
    vka_barrier(cb); VkBufferCopy c = {o, x->s.off, 256}; vk.vkCmdCopyBuffer(cb, b, x->s.buf, 1, &c); vka_barrier(cb);
    vka_after(vka_fence_last() + 1, gview_report, x);
}
// DM_VK_NANSCAN: placed memory against mprotect, once. Six 4 KB pages of a placed pool: each written by the CPU, some protected read-only and back as the dirty tracker
// does, then copied by the GPU into a buffer; when the submission is done the GPU's bytes are compared with what the CPU reads
static uint8_t *g_pt; static vka_span g_pt_out;
static void ptest_report(void *arg) {
    (void)arg; static const char *what[6] = {"written, untouched", "written, then read-only, then read-write", "written, then read-only (still read-only)", "read-only then read-write, then written",
                                             "written, read-only, read-write, written again", "written, read-only and back 64 times"};
    for (int p = 0; p < 6; p++) { const uint8_t *c = g_pt + 4096 * p, *g = g_pt_out.ptr + 4096 * p; int d = 0; for (int i = 0; i < 4096; i++) d += c[i] != g[i];
        VLOG("NaN scan: placed memory test: page %d (%s): %d of 4096 bytes differ between the CPU (%02x%02x%02x%02x) and the GPU (%02x%02x%02x%02x)", p, what[p], d, c[0], c[1], c[2], c[3], g[0], g[1], g[2], g[3]); }
}
static void ptest(VkCommandBuffer cb) {
    static int done; if (done || !cb) return; done = 1;
    uint8_t *m = mmap(NULL, 1 << 16, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); if (m == MAP_FAILED) return;
    memset(m, 0x11, 1 << 16);
    mtl_pool_add(m, 1 << 16);
    VkBuffer b; VkDeviceSize o; if (!vka_addr((uint64_t)(uintptr_t)m, 6 * 4096, &b, &o, NULL) || !vka_static(6 * 4096, 16, &g_pt_out)) { VLOG("NaN scan: placed memory test: not placed"); return; }
    g_pt = m; uint8_t *P[6]; for (int i = 0; i < 6; i++) P[i] = m + 4096 * i;
    memset(P[0], 0xa0, 4096);
    memset(P[1], 0xa1, 4096); mprotect(P[1], 4096, PROT_READ); mprotect(P[1], 4096, PROT_READ | PROT_WRITE);
    memset(P[2], 0xa2, 4096); mprotect(P[2], 4096, PROT_READ);
    mprotect(P[3], 4096, PROT_READ); mprotect(P[3], 4096, PROT_READ | PROT_WRITE); memset(P[3], 0xa3, 4096);
    memset(P[4], 0x44, 4096); mprotect(P[4], 4096, PROT_READ); mprotect(P[4], 4096, PROT_READ | PROT_WRITE); memset(P[4], 0xa4, 4096);
    memset(P[5], 0xa5, 4096); for (int k = 0; k < 64; k++) { mprotect(P[5], 4096, PROT_READ); mprotect(P[5], 4096, PROT_READ | PROT_WRITE); }
    vka_barrier(cb); VkBufferCopy c = {o, g_pt_out.off, 6 * 4096}; vk.vkCmdCopyBuffer(cb, b, g_pt_out.buf, 1, &c); vka_barrier(cb);
    vka_after(vka_fence_last() + 1, ptest_report, NULL);
}
// An image whose texture's pool was finalized since the image was made (or is another pool now): the game may have unmapped its storage, so it is not read again (re-uploads,
// scans); the image keeps its content. Caller holds g_tmu and nvn_pool_use from this check until it is done reading the storage. Cheap: the table is looked up only when a
// pool was finalized since the image's last check
static int img_pool_dead(vka_img *im) {
    if (im->pdead) return 1;
    if (!im->pool || !im->pgen) return 0;
    uint64_t f = nvn_pool_fin(); if (f == im->pfin) return 0;
    im->pfin = f;
    if (nvn_pool_live(im->pool, NULL, NULL) == im->pgen) return 0;
    im->pdead = 1; im->track = 0;   // (vtrack stays: view_of's level cut follows it; every loop that refreshes checks pdead first)
    static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VLOG("texture serial %llu (storage %p): its pool %p was finalized: its image keeps its content, its storage is not read again", (unsigned long long)im->serial, (void *)im->mem, im->pool);
    return 1;
}
static void watch_scan(VkCommandBuffer cb) {   // caller holds g_tmu and nvn_pool_use
    ptest(cb);
    static int nlog;
    if (nlog >= 24) return;
    for (int i = 0; i < g_nlive && nlog < 24; i++) {
        vka_img *im = g_live[i];
        if (!im->track || im->gpu_owned || !im->mem || !im->up_fence || img_pool_dead(im)) continue;
        uint64_t h = mem_hash(im->mem, im->L.size < 64 ? im->L.size : 64);
        if (h == im->head) continue;
        im->head = h;
        if (nvn_dirty_since_span(im->span, im->mem, im->L.size, im->stamp)) continue;   // a CPU write the tracker saw
        char keys[300] = ""; size_t o = 0; int nk = 0;
        for (uint64_t j = g_nwd > WD_N ? g_nwd - WD_N : 0; j < g_nwd && nk < 12; j++) if (g_wd[j % WD_N].fence >= im->up_fence) { o += (size_t)snprintf(keys + o, sizeof keys - o, " %016llx@%llu", (unsigned long long)g_wd[j % WD_N].key, (unsigned long long)g_wd[j % WD_N].fence); nk++; }
        nlog++;
        char why[600], mp_[160] = ""; nvn_dirty_debug(im->span, im->mem, im->L.size, im->stamp, why, sizeof why);
        { FILE *f = fopen("/proc/self/maps", "re"); char ln[512]; uintptr_t a = (uintptr_t)im->mem; int nv = 0;
          while (f && fgets(ln, sizeof ln, f)) { nv++; unsigned long lo, hi; if (!mp_[0] && sscanf(ln, "%lx-%lx", &lo, &hi) == 2 && a >= lo && a < hi) { ln[strcspn(ln, "\n")] = 0; snprintf(mp_, sizeof mp_, "%.100s", ln); } }
          if (f) fclose(f); size_t k = strlen(mp_); snprintf(mp_ + k, sizeof mp_ - k, " (%d mappings)", nv); }
        char df[200] = ""; if (im->snap) { size_t n = im->L.size < 256 ? im->L.size : 256, k = 0; while (k < n && im->snap[k] == im->mem[k]) k++; k &= ~(size_t)15;
            size_t o = (size_t)snprintf(df, sizeof df, "first change at +%#zx: ", k); for (size_t j = k; j < k + 16 && j < n; j++) o += (size_t)snprintf(df + o, sizeof df - o, "%02x", im->snap[j]);
            o += (size_t)snprintf(df + o, sizeof df - o, " -> "); for (size_t j = k; j < k + 16 && j < n; j++) o += (size_t)snprintf(df + o, sizeof df - o, "%02x", im->mem[j]);
            memcpy(im->snap, im->mem, n); }
        VLOG("NaN scan: watch: %s; frame %llu", df, (unsigned long long)vka_frame());
        gview(cb, im);
        VLOG("NaN scan: watch: storage of texture serial %llu (%p+%#llx, format %#x %ux%u) changed with no CPU fault; uploaded in submission %llu, now %llu done / %llu recorded; compute since:%s; %s; maps: %s",
             (unsigned long long)im->serial, (const void *)im->mem, (unsigned long long)im->L.size, im->d.format, im->w, im->h, (unsigned long long)im->up_fence, (unsigned long long)vka_done(), (unsigned long long)vka_fence_last(), keys, why, mp_);
    }
}
// PEANUTS(upstream-candidate): a part of a long submission (vka_exec.c chunk) goes to the queue before the submission is committed: the writes recorded so far are on the GPU,
// which may have made them by the time a later part's upload reads the storage, though they have no fence yet (marked queued)
void vka_tex_gw_part(void) {
    pthread_mutex_lock(&g_tmu);
    for (int i = g_ngw - 1; i >= 0 && !g_gw[i].fence && !g_gw[i].queued; i--) g_gw[i].queued = 1;
    pthread_mutex_unlock(&g_tmu);
}
// PEANUTS(upstream-candidate): whether the source [s, s + n) of the pending copy at i may already hold a later write's bytes: a write after it in recording order over its
// source that is on the GPU (queued in a part, or in a submission not known done) may have run, and with it the copy, so the copy cannot be made again from memory
// (it would move bytes twice). LEGO CITY UNDERCOVER's texture heap defragmenter moves a run of textures up in 16 KiB copies, highest first, each one's source the next
// one's destination; a texture made at its new place in a later part of the same submission was uploaded with every copy made twice: its menu boxes were cut short
static int gw_src_overwritten(int i, uint64_t s, uint64_t n, uint64_t done) {
    const uint64_t *cand = gwix_query(GWIX_ALL, 1, s, s + n);   // PEANUTS: (gwix; called inside a walk of depth 0)
    for (int j = vksx_next(cand, g_ngw, i + 1); j >= 0; j = vksx_next(cand, g_ngw, j + 1)) {
        const gw_t *x = &g_gw[j];
        if (x->fence ? x->fence <= done : !x->queued) continue;   // done (memory has it, and the copy before it too), or not on the GPU yet (memory has neither)
        if (x->lo < s + n && x->hi > s) return 1;
    }
    return 0;
}
void vka_tex_gw_commit(uint64_t fence) {   // the writes recorded since the last commit belong to this submission
    pthread_mutex_lock(&g_tmu);
    for (int i = g_ngw - 1; i >= 0 && !g_gw[i].fence; i--) g_gw[i].fence = fence;
    for (int i = 0; i < GML_N; i++) if (g_gml[i].used && !g_gml[i].fence) g_gml[i].fence = fence;
    pthread_mutex_unlock(&g_tmu);
}
// The storage [mem, mem + n) as the GPU sees it after the writes recorded so far: NULL = memory as it is (no pending write over it), else a malloc'd copy with the pending writes
// applied in order. *seen = the newest write the content includes with every older one (the writes not done and not applied, opaque ones, cap it). Caller holds g_tmu
static uint8_t *gw_content(const uint8_t *mem, uint64_t n, uint64_t *seen) {
    uint64_t a = (uint64_t)(uintptr_t)mem, b = a + n, done = vka_done(), cap = g_gwseq - 1; uint8_t *c = NULL;
    const uint64_t *cand = gwix_query(GWIX_ALL, 0, a, b);   // PEANUTS: (gwix)
    for (int i = vksx_next(cand, g_ngw, 0); i >= 0; i = vksx_next(cand, g_ngw, i + 1)) {
        gw_t *w = &g_gw[i];
        if (w->fence && w->fence <= done) continue;   // landed: memory has it
        if (w->hi <= a || w->lo >= b) continue;
        if (w->kind == GW_OPAQUE) { if (w->seq - 1 < cap) cap = w->seq - 1; continue; }
        if (!c) { if (!(c = malloc(n))) { cap = 0; break; } dm_guest_read_mapped(c, (uintptr_t)mem, n); }
        uint64_t lo = w->lo > a ? w->lo : a, hi = w->hi < b ? w->hi : b;
        if (w->kind == GW_FILL) { for (uint64_t k = lo; k < hi; k++) { uint32_t v = w->value; c[k - a] = ((const uint8_t *)&v)[(k - w->lo) & 3]; } }
        else if (w->kind == GW_UPDATE) memcpy(c + (lo - a), w->data + (lo - w->lo), hi - lo);
        else {   // a copy: its source as the GPU will read it, which an earlier pending write over the source would change (then the write lands later: re-uploaded)
            const uint8_t *s = (const uint8_t *)(uintptr_t)(w->src + (lo - w->lo));
            const uint64_t *before = gwix_query(GWIX_ALL, 1, w->src + (lo - w->lo), w->src + (hi - w->lo));   // PEANUTS: (gwix)
            for (int j = vksx_next(before, i, 0); j >= 0; j = vksx_next(before, i, j + 1)) { const gw_t *x = &g_gw[j]; if ((!x->fence || x->fence > done) && x->lo < w->src + (hi - w->lo) && x->hi > w->src + (lo - w->lo)) { if (w->seq - 1 < cap) cap = w->seq - 1; break; } }
            // PEANUTS(upstream-candidate): its source maybe moved on already by a later write on the GPU: left as memory holds it, and uploaded again once the copy is done
            if (gw_src_overwritten(i, w->src + (lo - w->lo), hi - lo, done)) { if (w->seq - 1 < cap) cap = w->seq - 1; continue; }
            memmove(c + (lo - a), s, hi - lo);
        }
    }
    *seen = cap;
    return c;
}
// PEANUTS begin: apply pending gw_t writes over guest bytes already read into out (or validate readability when out is NULL), with a lock-free fast path when g_ngw == 0 or chunk filter misses.
// Through the index (gwix), newest first: a byte takes the newest pending write over it, so a write skips the bytes newer ones have covered, a write they cover entirely
// does not count whatever its kind, and the walk stops once [addr, addr + n) is covered. The range is unknown (0) when an opaque write, or a copy whose source a pending
// write changes, still shows in it. A game that rewrites one uniform buffer with inline updates draw after draw keeps thousands over its range, and each read of it
// applied them all oldest first
static void gw_put(const gw_t *w, uint8_t *c, uint64_t a, uint64_t lo, uint64_t hi) {   // w's bytes over [lo, hi) into c, which holds [a, ...)
    if (w->kind == GW_COPY) {
        if (!vka_cpu_read_gpu(w->src + (lo - w->lo), hi - lo, c + (lo - a))) dm_guest_read_mapped(c + (lo - a), (uintptr_t)(w->src + (lo - w->lo)), (size_t)(hi - lo));   // PEANUTS: resolve virtual pool bytes
    } else if (w->kind == GW_FILL) {
        for (uint64_t k = lo; k < hi; k++) { uint32_t v = w->value; c[k - a] = ((const uint8_t *)&v)[(k - w->lo) & 3]; }
    } else if (w->kind == GW_UPDATE) {
        memcpy(c + (lo - a), w->data + (lo - w->lo), (size_t)(hi - lo));
    }
}
int vka_tex_gw_overlay(uint64_t addr, uint64_t n, void *out) {
    if (!n || !atomic_load_explicit(&g_ngw_atom, memory_order_acquire) || !gwf_may_hit(&g_gwf, addr, n)) return 1;
    pthread_mutex_lock(&g_tmu);
    { extern uint64_t g_ubs_ov_calls, g_ubs_ov_scan; g_ubs_ov_calls++; g_ubs_ov_scan += (uint64_t)g_ngw; }   // PEANUTS: DM_VK_UB_STATS (vka_draw.c)
    uint64_t a = addr, b = a + n, done = vka_done(); uint8_t *c = out; int ok = 1;
    const uint64_t *cand = gwix_query(GWIX_ALL, 0, a, b);
    g_gwcov.n = 0;
    for (int i = vksx_prev(cand, g_ngw - 1); i >= 0; i = vksx_prev(cand, i - 1)) {
        const gw_t *w = &g_gw[i];
        if ((w->fence && w->fence <= done) || w->hi <= a || w->lo >= b) continue;
        uint64_t lo = w->lo > a ? w->lo : a, hi = w->hi < b ? w->hi : b;
        if (vksx_covers(&g_gwcov, lo, hi)) continue;   // newer writes hide all of it
        if (w->kind == GW_OPAQUE) { ok = 0; break; }
        if (w->kind == GW_COPY) {
            const uint64_t *before = gwix_query(GWIX_ALL, 1, w->src + (lo - w->lo), w->src + (hi - w->lo));
            for (int j = vksx_next(before, i, 0); j >= 0; j = vksx_next(before, i, j + 1)) {
                const gw_t *x = &g_gw[j];
                if ((!x->fence || x->fence > done) && x->lo < w->src + (hi - w->lo) && x->hi > w->src + (lo - w->lo)) { ok = 0; break; }
            }
            if (!ok || gw_src_overwritten(i, w->src + (lo - w->lo), hi - lo, done)) { ok = 0; break; }   // PEANUTS(upstream-candidate): (gw_src_overwritten)
        }
        if (c) for (uint64_t p = lo, q; vksx_uncovered(&g_gwcov, &p, hi, &q); p = q) gw_put(w, c, a, p, q);
        if (!vksx_cover_add(&g_gwcov, lo, hi)) { ok = 0; break; }   // (out of memory: older writes would overwrite this one's bytes)
        if (vksx_covers(&g_gwcov, a, b)) break;
    }
    pthread_mutex_unlock(&g_tmu);
    return ok;
}
// PEANUTS end
// Guest range [addr, addr + n) as the GPU sees it after the writes recorded so far (for a uniform buffer shadowed in scratch while inline updates are deferred in an open pass):
// 1 = known and written to out (or, when out is NULL, known without reading), 0 = an uncompleted opaque write or a copy from a range with a pending write shows in [addr, addr + n) (newer writes do not cover all its bytes there)
int vka_tex_gw_read(uint64_t addr, uint64_t n, void *out) {
    if (!n) return 1;
    if (out) {
        if (!vka_cpu_read_gpu(addr, n, out)) dm_guest_read_mapped(out, (uintptr_t)addr, (size_t)n);   // PEANUTS: resolve virtual pool bytes
    } else if (!vka_cpu_read_gpu(addr, n, NULL) && dm_guest_unmapped((uintptr_t)addr, n)) return 0;
    return vka_tex_gw_overlay(addr, n, out);   // PEANUTS
}
// Storage the guest has not mapped (all or part of it): its content as zeros, in a copy (NULL: all mapped). A memory pool is placed memory only once the GPU gets an address
// in it (vka_mem.c mtl_pool_need); before, placing mapped the whole pool read-write, and Mario Kart World 1.8.0 uploads a texture of a CPU_NO_ACCESS pool whose pages its
// SDK has not mapped (SIGSEGV in the deswizzle at 0x4074003000, phone m22)
static uint8_t *unmapped_content(const tex_t *t) {
    uint64_t u = dm_guest_unmapped((uintptr_t)t->mem, t->L.size); if (!u) return NULL;
    uint8_t *c = malloc(t->L.size); if (!c) return NULL;
    dm_guest_read_mapped(c, (uintptr_t)t->mem, t->L.size);
    static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("texture serial %llu: %llu of its %llu storage pages at %p are not mapped by the guest: read as zeros", (unsigned long long)t->serial,
                                                              (unsigned long long)u, (unsigned long long)((t->L.size + 4095) >> 12), (const void *)t->mem);
    return c;
}
static uint64_t ft_hash(uintptr_t lo, uintptr_t hi) {
    const uint8_t *p = (const uint8_t *)lo; size_t n = hi - lo, i = 0; uint64_t h = 0x9e3779b97f4a7c15ull ^ n, w;
    for (; i + 8 <= n; i += 8) { memcpy(&w, p + i, 8); h ^= w * 0x87c37b91114253d5ull; h = ((h << 31) | (h >> 33)) * 0x4cf5ad432745937full; }
    for (; i < n; i++) h = (h ^ p[i]) * 0x100000001b3ull;
    return h ^ (h >> 29);
}
static void img_edges_take(vka_img *im) {
    if (!im) return;
    im->edged = 0;
    if (im->vpool || !im->span || !im->mem) return;
    if (dm_guest_unmapped((uintptr_t)im->mem, im->L.size)) return;   // the edges are read in place: a page the guest has not mapped would fault
    uintptr_t pg = nvn_dirty_block_bytes(); if (!pg) pg = (uintptr_t)getpagesize();
    uintptr_t r[2][2], ia, ie;
    uintptr_t a = (uintptr_t)im->mem, e = a + im->L.size;
    ia = (a + pg - 1) & ~(pg - 1); ie = e & ~(pg - 1);
    if (ie <= ia) { r[0][0] = a; r[0][1] = e; r[1][0] = r[1][1] = 0; }
    else { r[0][0] = a; r[0][1] = ia; r[1][0] = ie; r[1][1] = e; }
    for (int i = 0; i < 2; i++) im->edge_h[i] = r[i][1] > r[i][0] ? ft_hash(r[i][0], r[i][1]) : 0;
    im->edged = !nvn_dirty_since_span(im->span, im->mem, im->L.size, im->stamp);
}
static int img_edges_clean(vka_img *im) {
    if (!im || !im->edged || im->vpool || !im->span || !im->mem) return 0;
    if (dm_guest_unmapped((uintptr_t)im->mem, im->L.size)) return 0;
    uintptr_t pg = nvn_dirty_block_bytes(); if (!pg) pg = (uintptr_t)getpagesize();
    uintptr_t r[2][2], ia, ie;
    uintptr_t a = (uintptr_t)im->mem, e = a + im->L.size;
    ia = (a + pg - 1) & ~(pg - 1); ie = e & ~(pg - 1);
    if (ie <= ia) { r[0][0] = a; r[0][1] = e; r[1][0] = r[1][1] = 0; ia = ie = 0; }
    else { r[0][0] = a; r[0][1] = ia; r[1][0] = ie; r[1][1] = e; }
    uint64_t st = nvn_dirty_now();
    nvn_dirty_protect(im->mem, im->L.size);
    int in_dirty = (ie > ia && nvn_dirty_since_span(im->span, (const void *)ia, ie - ia, im->stamp));
    int h0_bad = (r[0][1] > r[0][0] && ft_hash(r[0][0], r[0][1]) != im->edge_h[0]);
    int h1_bad = (r[1][1] > r[1][0] && ft_hash(r[1][0], r[1][1]) != im->edge_h[1]);
    if (in_dirty || h0_bad || h1_bad) return 0;
    im->stamp = st;
    img_edges_take(im);
    static uint64_t g_edge_skips;
    if (++g_edge_skips <= 8) VLOG("texture serial %llu %ux%u format %#x: only shared pages written beside it, re-upload skipped (%llu so far)",
                                  (unsigned long long)im->serial, im->w, im->h, im->d.format, (unsigned long long)g_edge_skips);
    return 1;
}
static void upload_tracked(vka_img *im, const tex_t *t, VkCommandBuffer cb) {   // stamp, protect, then read (nvn_mtl.m pkg_upload): a write during the copy is seen at the next check
    im->stamp = nvn_dirty_now(); nvn_dirty_protect(t->mem, t->L.size);
    im->tf_up = g_tf_epoch;   // (texture follow: GPU writes over the storage after this one win over a later CPU write, vka_tf_reupload_ok)
    img_edges_take(im);
    if (vka_nan_on()) im->hash = mem_hash(t->mem, t->L.size);
    uint8_t *c = im->vpool ? NULL : gw_content(t->mem, t->L.size, &im->gw_seen);   // (a sparse pool's storage is read through its page table: upload_)
    if (!c && !im->vpool) c = unmapped_content(t);
    if (c) { tex_t tc = *t; tc.mem = c; upload(im, &tc, cb); free(c); g_gw_over++; } else upload(im, t, cb);
    if (vka_nan_on()) { im->head = mem_hash(t->mem, t->L.size < 64 ? t->L.size : 64); im->up_fence = vka_fence_last() + 1;
        if (!im->snap) im->snap = malloc(256); if (im->snap) memcpy(im->snap, t->mem, t->L.size < 256 ? t->L.size : 256); }
}
static void upload_fill(vka_img *im, const tex_t *t, VkCommandBuffer cb) {   // the same without tracking (ST_FILL)
    im->tf_up = g_tf_epoch;
    uint8_t *c = im->vpool ? NULL : gw_content(t->mem, t->L.size, &im->gw_seen);
    if (!c && !im->vpool) c = unmapped_content(t);
    if (c) { tex_t tc = *t; tc.mem = c; upload(im, &tc, cb); free(c); g_gw_over++; } else upload(im, t, cb);
}
// PEANUTS: tbuf (see img_create_ above). A buffer texture's image (img_create_: 2D rows of NVN_TBUF_ROW elements, back to back in the storage as the wrapped fetch assumes): rows [r0, r1) copied from the storage through
// scratch memory, in pieces of at most 4 MiB; the part of the last row past the storage's end is zeros (the storage holds exactly the elements, nothing past it is read).
// *nbytes (may be NULL): the bytes copied, added. 0 = no scratch, or no command buffer after a GPU hang (vka_up_point)
static int tbuf_rows_copy(vka_img *im, const tex_t *t, VkCommandBuffer cb, uint32_t r0, uint32_t r1, uint64_t *nbytes) {
    size_t pitch = (size_t)im->w * im->f.bpb, size = t->L.size; uint32_t step = pitch ? (uint32_t)((4u << 20) / pitch) : 0; if (!step) step = 1;
    if (r1 > im->h) r1 = im->h;
    for (uint32_t y0 = r0; y0 < r1; y0 += step) {
        uint32_t y1 = y0 + step < r1 ? y0 + step : r1; size_t piece = pitch * (y1 - y0);
        vka_span s; if (!vka_scratch(piece, 16, &s)) return 0;
        for (uint32_t y = y0; y < y1; y++) {
            size_t o = (size_t)y * pitch, n = o < size ? (size - o < pitch ? size - o : pitch) : 0;
            if (n) memcpy(s.ptr + (size_t)(y - y0) * pitch, t->mem + o, n);
            if (n < pitch) memset(s.ptr + (size_t)(y - y0) * pitch + n, 0, pitch - n);
        }
        VkBufferImageCopy c = {s.off, im->w, y1 - y0, {im->aspect, 0, 0, 1}, {0, (int32_t)y0, 0}, {im->w, y1 - y0, 1}};
        vk.vkCmdCopyBufferToImage(cb, s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
        if (nbytes) *nbytes += piece;
        if (!(cb = vka_up_point(cb))) return 0;
    }
    return 1;
}
// A linear 2D texture of one level and layer whose pages the CPU wrote between byte lo and hi of its storage: only those rows again (Donkey Kong Bananza's glyph cache,
// 1024x8192 R8: the whole 8 MB was deswizzled and copied each time a glyph was rasterized into it). 0 = not such a texture (the caller uploads all of it).
// PEANUTS: a buffer texture's rows (img_create_) the same way: one row of pitch bytes each, through tbuf_rows_copy (its last row ends at the storage's end)
static int upload_rows_tracked(vka_img *im, const tex_t *t, VkCommandBuffer cb, size_t lo, size_t hi) {
    const nvn_texdesc *d = &t->d; const vka_fmt *f = &im->f; int tbuf = d->target == NVN_TEXTURE_TARGET_BUFFER;   // PEANUTS: tbuf (see above)
    if (!(im->is_video || tbuf || (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET))) || im->levels > 1 || im->layers > 1 || im->depth > 1 || f->kind >= 3) return 0;
    uint32_t bx = (im->w + f->bw - 1) / f->bw, by = (im->h + f->bh - 1) / f->bh; size_t pitch = (size_t)bx * f->bpb, st = tbuf ? pitch : im->d.stride ? im->d.stride : nvn_tex_linear_stride(d, &t->L, pitch);
    if (st < pitch) return 0;
    uint32_t r0 = (uint32_t)(lo / st), r1 = (uint32_t)((hi + st - 1) / st); if (r1 > by) r1 = by;
    if (r0 >= r1) r0 = 0, r1 = by;
    im->stamp = nvn_dirty_now(); nvn_dirty_protect(t->mem, t->L.size);   // stamp, protect, then read (upload_tracked)
    img_edges_take(im);
    if (tbuf) { tbuf_rows_copy(im, t, cb, r0, r1, &g_rows_up); return 1; }   // PEANUTS: tbuf (see above)
    vka_span s; if (!vka_scratch(pitch * (r1 - r0), 16, &s)) return 1;
    for (uint32_t y = r0; y < r1; y++) memcpy(s.ptr + (size_t)(y - r0) * pitch, t->mem + (size_t)y * st, pitch);
    uint32_t y0 = r0 * f->bh, y1 = r1 * f->bh > im->h ? im->h : r1 * f->bh;
    VkBufferImageCopy c = {s.off, bx * f->bw, (r1 - r0) * f->bh, {im->aspect, 0, 0, 1}, {0, (int32_t)y0, 0}, {im->w, y1 - y0, 1}};
    vk.vkCmdCopyBufferToImage(cb, s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    g_rows_up += pitch * (r1 - r0);
    return 1;
}
// A dense block-linear 2D texture whose pages the CPU wrote since im->stamp (old): only the bands (one row of GOB blocks, one range of the storage) with a written page
// (within lo..hi) are deswizzled and copied, runs of them through scratch memory, as upload_sparse_parts does. Splatoon Raiders keeps an 8192x8192 BC5 texture (85.3 MiB with its levels)
// in memory beside data the CPU writes every frame: the whole texture was deswizzled and copied 9-10 times a frame (850 MB, 255 ms) for a few 64 KiB blocks. DM_VK_BANDS=0 = whole
// texture again. 0 = not such a texture, or content the GPU has pending writes over (the caller uploads all of it)
static int upload_bands_tracked(vka_img *im, const tex_t *t, VkCommandBuffer cb, size_t lo, size_t hi, uint64_t old) {
    const nvn_texdesc *d = &t->d; const vka_fmt *f = &im->f;
    if (!VKA_ENV("DM_VK_BANDS", 1) || im->vpool || im->m.z || im->is_video || vka_nan_on() || f->kind >= 3 || d->target == NVN_TEXTURE_TARGET_3D || d->target == NVN_TEXTURE_TARGET_BUFFER /* PEANUTS: tbuf */ || im->depth > 1 ||
        (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) || im->L.size < (1u << 20)) return 0;
    uint64_t seen; uint8_t *c = gw_content(t->mem, t->L.size, &seen);
    if (c) { free(c); return 0; }
    if ((c = unmapped_content(t))) { free(c); return 0; }
    im->gw_seen = seen;
    im->stamp = nvn_dirty_now(); nvn_dirty_protect(t->mem, t->L.size);   // stamp, protect, then read (upload_tracked)
    img_edges_take(im);
    uint64_t up = 0;
    uint8_t *bst = NULL; uint32_t bst_cap = 0;
    for (uint32_t lv = 0; lv < im->levels; lv++) {
        uint32_t w = im->w >> lv ? im->w >> lv : 1, h = im->h >> lv ? im->h >> lv : 1;
        uint32_t bx = (w + f->bw - 1) / f->bw, by = (h + f->bh - 1) / f->bh; size_t pitch = (size_t)bx * f->bpb;
        uint32_t tl = lv + im->base;   // (the texture's level: image level lv is texture level lv + base, a soft texture's)
        uint32_t band_rows = by; uint64_t band_bytes = 0;
        if (nvn_deswizzle_block_rows(d, tl) != (int)by || nvn_deswizzle_bands(d, tl, &band_rows, &band_bytes)) band_rows = by, band_bytes = 0;
        for (uint32_t ly = 0; ly < im->layers; ly++) {
            uint64_t off, len; sub_range(d, &im->L, tl, ly, &off, &len);
            if (!len || off + len <= lo || off >= hi) continue;
            uint32_t nb = band_bytes ? (by + band_rows - 1) / band_rows : 1;
            if (bst_cap < nb) { free(bst); bst_cap = nb; if (!(bst = malloc(bst_cap))) { bst_cap = 0; return 0; } }
            int any = 0;
            for (uint32_t k = 0; k < nb; k++) {
                uint64_t bo = band_bytes ? (uint64_t)k * band_bytes : 0, bl = band_bytes ? (bo < len ? (len - bo < band_bytes ? len - bo : band_bytes) : 0) : len;
                if (!bl || off + bo + bl <= lo || off + bo >= hi) { bst[k] = 0; continue; }
                bst[k] = nvn_dirty_since_span(im->span, t->mem + off + bo, bl, old); any |= bst[k];
            }
            if (!any) continue;
            for (uint32_t k = 0, k1; k < nb; k = k1) {
                k1 = k + 1;
                if (!bst[k]) continue;
                size_t maxrun = 16u << 20; if (maxrun < (size_t)band_rows * pitch) maxrun = (size_t)band_rows * pitch;
                while (k1 < nb && (size_t)(k1 + 1 - k) * band_rows * pitch <= maxrun && bst[k1]) k1++;
                if (!band_bytes) k1 = nb;
                uint32_t y0 = k * band_rows, y1 = k1 * band_rows < by ? k1 * band_rows : by;
                size_t sz = (size_t)(y1 - y0) * pitch;
                vka_span s; if (!vka_scratch(sz, 16, &s)) { free(bst); return 0; }
                if (nvn_deswizzle_rows(d, tl, ly, t->mem, s.ptr - (size_t)y0 * pitch, pitch, y0, y1)) {
                    VRED_ONCE("texture serial %llu format %#x target %d: no CPU deswizzle", (unsigned long long)t->serial, d->format, d->target); free(bst); return 0; }
                uint32_t py0 = y0 * f->bh, py1 = y1 * f->bh > h ? h : y1 * f->bh;
                VkBufferImageCopy cp = {s.off, bx * f->bw, (y1 - y0) * f->bh, {im->aspect, lv, ly, 1}, {0, (int32_t)py0, 0}, {w, py1 - py0, 1}};
                vk.vkCmdCopyBufferToImage(cb, s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &cp);
                up += sz;
                if (!(cb = vka_up_point(cb))) { free(bst); return 0; }
            }
        }
    }
    free(bst);
    atomic_fetch_add_explicit(&g_up_bytes, up, memory_order_relaxed);
    return 1;
}
// A zero texel block: zeros, except ASTC, whose all-zero block is a reserved mode (the error colour): a void-extent block of colour (0, 0, 0, 0) there
static int is_astc(VkFormat v) { return v >= VK_FORMAT_ASTC_4x4_UNORM_BLOCK && v <= VK_FORMAT_ASTC_12x12_SRGB_BLOCK; }
static const uint8_t k_astc_zero[16] = {0xFC, 0xFD, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static void astc_zero_blocks(uint8_t *p, size_t n) {   // the zeros of unmapped pages, as zero texels
    for (size_t i = 0; i + 16 <= n; i += 16) { uint64_t a, b; memcpy(&a, p + i, 8); memcpy(&b, p + i + 8, 8); if (!(a | b)) memcpy(p + i, k_astc_zero, 16); }
}
// Zero texels without staging: a buffer of zero blocks (first half) and of ASTC's zero blocks (second half), the source of every unmapped part of a sparse texture
enum { ZHALF = 2 << 20 };
static VkBuffer g_zbuf; static int g_zstate;   // 0 not tried, 1 made, -1 failed
static int zero_src(void) {
    if (g_zstate) return g_zstate > 0;
    g_zstate = -1;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 2 * ZHALF, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    VkBuffer b; VkDeviceMemory m = VK_NULL_HANDLE; void *p = NULL;
    if (vk.vkCreateBuffer(V.dev, &bi, NULL, &b)) return 0;
    VkMemoryRequirements mr; vk.vkGetBufferMemoryRequirements(V.dev, b, &mr);
    uint32_t t = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = t};
    if (t == UINT32_MAX || vk.vkAllocateMemory(V.dev, &ai, NULL, &m) || vk.vkBindBufferMemory(V.dev, b, m, 0) || vk.vkMapMemory(V.dev, m, 0, VK_WHOLE_SIZE, 0, &p)) {
        VRED("zero texel buffer not made: unmapped parts of sparse textures go through scratch memory"); if (m) vk.vkFreeMemory(V.dev, m, NULL); vk.vkDestroyBuffer(V.dev, b, NULL); return 0; }
    memset(p, 0, ZHALF);
    for (size_t k = 0; k < ZHALF; k += 16) memcpy((uint8_t *)p + ZHALF + k, k_astc_zero, 16);
    vk.vkUnmapMemory(V.dev, m);
    g_zbuf = b; g_zstate = 1; return 1;
}
// Block rows [y0, y1) of image level i, layer ly (w x h texels, bx blocks a row, pitch bytes a row) as zero texels from the zero buffer: 0 = not done (no buffer, or a row wider
// than it), the caller zeroes them through scratch memory
static int zero_rows(vka_img *im, VkCommandBuffer cb, uint32_t i, uint32_t ly, uint32_t w, uint32_t h, uint32_t bx, size_t pitch, uint32_t y0, uint32_t y1) {
    const vka_fmt *f = &im->f; uint32_t per = (uint32_t)(ZHALF / pitch);
    if (!per || !zero_src()) return 0;
    VkBufferImageCopy rg[64]; uint32_t n = 0;
    for (uint32_t y = y0; y < y1; y += per) {
        uint32_t ye = y + per < y1 ? y + per : y1, py0 = y * f->bh, py1 = ye * f->bh > h ? h : ye * f->bh;
        rg[n++] = (VkBufferImageCopy){is_astc(f->vk) ? ZHALF : 0, bx * f->bw, 0, {im->aspect, i, ly, 1}, {0, (int32_t)py0, 0}, {w, py1 - py0, 1}};
        if (n == 64) { vk.vkCmdCopyBufferToImage(cb, g_zbuf, im->img, VK_IMAGE_LAYOUT_GENERAL, n, rg); n = 0; }
    }
    if (n) vk.vkCmdCopyBufferToImage(cb, g_zbuf, im->img, VK_IMAGE_LAYOUT_GENERAL, n, rg);
    return 1;
}
// Tiles across image level i of a sparse residency image (its tile width in texels from the format's granularity)
static uint32_t rs_ntx(const vka_img *im, uint32_t i) { uint32_t w = im->w >> i ? im->w >> i : 1; return (w + im->rs_tw - 1) / im->rs_tw; }
// Image level i is bound tile by tile, and its bands are its rows of 64 KB tiles (one band = one tile high, tiles across x 64 KB): 1. A tiled level whose bands are not that
// shape (never seen) has all its tiles bound and is uploaded as a dense one
static int res_level(vka_img *im, uint32_t i, uint32_t band_rows, uint64_t band_bytes) {
    if (!im->rs || i >= vks_tiled(im->rs)) return 0;
    uint32_t ntx = rs_ntx(im, i), h = im->h >> i ? im->h >> i : 1, nty = (h + im->rs_th - 1) / im->rs_th;
    if (band_rows * im->f.bh == im->rs_th && band_bytes == (uint64_t)ntx * 0x10000) return 1;
    VRED_ONCE("sparse texture serial %llu level %u: bands of %u block rows / %llu bytes are not rows of %ux%u tiles: the level is bound whole", (unsigned long long)im->serial, i + im->base,
              band_rows, (unsigned long long)band_bytes, im->rs_tw, im->rs_th);
    for (uint32_t ly = 0; ly < im->layers; ly++) for (uint32_t ty = 0; ty < nty; ty++) for (uint32_t tx = 0; tx < ntx; tx++) vks_tile(im->rs, i, ly, tx, ty, 1);
    return 0;
}
// The bound tiles of bands [k, k1) of image level i, layer ly from staging s (rows from block row y0 at pitch): one copy region per run of bound tiles in a band
static void copy_bound(vka_img *im, VkCommandBuffer cb, const vka_span *s, uint32_t i, uint32_t ly, uint32_t w, uint32_t h, size_t pitch, uint32_t band_rows, uint32_t k, uint32_t k1, uint32_t y0) {
    const vka_fmt *f = &im->f; uint32_t ntx = rs_ntx(im, i), bx = (w + f->bw - 1) / f->bw;
    VkBufferImageCopy rg[32]; uint32_t n = 0;
    for (uint32_t kk = k; kk < k1; kk++) {
        uint32_t r0 = kk * band_rows, py0 = r0 * f->bh; if (py0 >= h) break;
        uint32_t py1 = (r0 + band_rows) * f->bh > h ? h : (r0 + band_rows) * f->bh;
        for (uint32_t tx = 0, t1; tx < ntx; tx = t1 + 1) {
            for (t1 = tx; t1 < ntx && vks_tile_bound(im->rs, i, ly, t1, kk); t1++) {}
            if (t1 == tx) continue;
            uint32_t px0 = tx * im->rs_tw, px1 = t1 * im->rs_tw > w ? w : t1 * im->rs_tw;
            rg[n++] = (VkBufferImageCopy){s->off + (VkDeviceSize)(r0 - y0) * pitch + (VkDeviceSize)(px0 / f->bw) * f->bpb, bx * f->bw, (py1 - py0 + f->bh - 1) / f->bh * f->bh,
                                          {im->aspect, i, ly, 1}, {(int32_t)px0, (int32_t)py0, 0}, {px1 - px0, py1 - py0, 1}};
            if (n == 32) { vk.vkCmdCopyBufferToImage(cb, s->buf, im->img, VK_IMAGE_LAYOUT_GENERAL, n, rg); n = 0; }
        }
    }
    if (n) vk.vkCmdCopyBufferToImage(cb, s->buf, im->img, VK_IMAGE_LAYOUT_GENERAL, n, rg);
}
// Levels and layers of a sparse texture's image whose pages or mappings changed since (gen, stamp), or all of them, gathered from the page table and deswizzled by bands:
// a band is one row of GOB blocks (8 << block height block rows), which is one range of the storage. Bands with nothing mapped are zero texels from the zero buffer, bands that
// did not change (all = 0) are left alone, and runs of mapped bands go through scratch memory of at most 16 MiB a run, gathered from the page table (unmapped pages of a
// band as zero texels): the staging is about what is mapped, never a whole level (Mario Kart World 1.8.0's 6144x6144 RGBA8 array levels, 144 MiB each, have about half of
// their pages mapped at boot, and its 8192x8192 x68 arrays' levels a few MiB in all). 3D textures go by whole levels, as before. Each run is a point where the upload
// batch may go to the queue (vka_up_point)
static void upload_sparse_parts(vka_img *im, VkCommandBuffer cb, uint64_t gen, uint64_t stamp, int all, int bind_only) {
    const nvn_texdesc *d = &im->d; const vka_fmt *f = &im->f; uint64_t mem = (uint64_t)(uintptr_t)im->mem;
    uint8_t *part = NULL, *bst = NULL; uint64_t cap = 0, up = 0, mapped = 0, zeroed = 0; unsigned nsub = 0, nzero = 0; uint32_t bst_cap = 0;
    int is3d = d->target == NVN_TEXTURE_TARGET_3D;
    for (uint32_t i = 0; i < im->levels && cb; i++) {
        uint32_t lv = i + im->base, w = im->w >> i ? im->w >> i : 1, h = im->h >> i ? im->h >> i : 1;
        uint32_t bx = (w + f->bw - 1) / f->bw, by = (h + f->bh - 1) / f->bh;
        size_t pitch = (size_t)bx * f->bpb;
        // Bands: block rows and storage bytes of each (a 3D level: one band of all of it)
        uint32_t band_rows = by; uint64_t band_bytes = 0;
        if (is3d || nvn_deswizzle_block_rows(d, lv) != (int)by || nvn_deswizzle_bands(d, lv, &band_rows, &band_bytes)) band_rows = by, band_bytes = 0;
        for (uint32_t ly = 0; ly < im->layers && cb; ly++) {
            uint64_t off, len; sub_range(d, &im->L, lv, ly, &off, &len);
            if (!len || (!all && !nvn_sparse_since(im->vpool, mem + off, len, gen, stamp))) continue;
            uint32_t nb = band_bytes ? (by + band_rows - 1) / band_rows : 1;
            // Band k: 0 = left alone, 1 = zero texels, 2 = from the page table
            #define BAND_OFF(k) ((uint64_t)(k) * band_bytes)
            #define BAND_LEN(k) (band_bytes ? (BAND_OFF(k) < len ? (len - BAND_OFF(k) < band_bytes ? len - BAND_OFF(k) : band_bytes) : 0) : len)
            // (a band is redone only when it changed: unmapped since the last upload counts, so a run never mixes changed and unchanged bands)
            #define BAND_CHANGED(k) (all || nvn_sparse_since(im->vpool, mem + off + BAND_OFF(k), BAND_LEN(k), gen, stamp))
            #define BAND_STATE(k) (!BAND_LEN(k) ? all : !BAND_CHANGED(k) ? 0 : nvn_sparse_any(im->vpool, mem + off + BAND_OFF(k), BAND_LEN(k)) ? 2 : 1)
            int any = 0;
            // A sparse residency image's tiled level (vka_sparse.c): a band is one row of 64 KB tiles. Each changed tile is bound when a page of it is mapped and unbound when
            // none is; a band with a bound tile is gathered (2) and only its bound tiles copied, the rest is left alone (0: unbound tiles read 0, no zero texels)
            int rt = res_level(im, i, band_rows, band_bytes);
            if (bind_only && !rt) continue;   // (a GPU-written image's levels past the tiled ones are bound whole, vks_new; their content is the GPU's)
            if (bst_cap < nb) { free(bst); bst_cap = nb; if (!(bst = malloc(bst_cap))) { bst_cap = 0; VRED("sparse texture serial %llu: band states not allocated", (unsigned long long)im->serial); goto out; } }
            for (uint32_t k = 0; k < nb; k++) {
                if (!rt) { bst[k] = (uint8_t)BAND_STATE(k); continue; }
                int b2 = 0;
                if (BAND_CHANGED(k)) for (uint32_t tx = 0; tx < rs_ntx(im, i); tx++) {
                    uint64_t po = off + BAND_OFF(k) + (uint64_t)tx * 0x10000;
                    b2 |= vks_tile(im->rs, i, ly, tx, k, po < off + len && nvn_sparse_any(im->vpool, mem + po, 0x10000));
                }
                bst[k] = b2 ? 2 : 0;
            }
            if (bind_only) continue;
            for (uint32_t k = 0, k1; k < nb && cb; k = k1) {
                int st = bst[k]; k1 = k + 1;
                size_t maxrun = 16u << 20; if (maxrun < (size_t)band_rows * pitch) maxrun = (size_t)band_rows * pitch;
                while (k1 < nb && (size_t)(k1 + 1 - k) * band_rows * pitch <= maxrun && bst[k1] == st) k1++;
                if (!band_bytes) k1 = nb;
                uint32_t y0 = k * band_rows, y1 = k1 * band_rows < by ? k1 * band_rows : by;
                if (!st) continue;
                any = 1;
                size_t sz = (size_t)(y1 - y0) * pitch * (is3d ? (im->depth >> i ? im->depth >> i : 1) : 1);
                if (st == 1 && !is3d && zero_rows(im, cb, i, ly, w, h, bx, pitch, y0, y1)) { zeroed += sz; continue; }
                vka_span s; if (!vka_scratch(sz, 16, &s)) { VRED("sparse texture serial %llu: no scratch memory for level %u layer %u (%zu bytes)", (unsigned long long)im->serial, lv, ly, sz); goto out; }
                if (st == 1) { if (is_astc(f->vk)) for (size_t q = 0; q + 16 <= sz; q += 16) memcpy(s.ptr + q, k_astc_zero, 16); else memset(s.ptr, 0, sz); zeroed += sz; }
                else {
                    uint64_t so = off + BAND_OFF(k), sl = band_bytes ? BAND_OFF(k1) - BAND_OFF(k) : len;
                    if (so + sl > off + len) sl = off + len - so;
                    if (sl > cap) { free(part); cap = sl; if (!(part = malloc(cap))) { VRED("sparse texture serial %llu: copy of %llu bytes not allocated", (unsigned long long)im->serial, (unsigned long long)sl); goto out; } }
                    mapped += sl - nvn_sparse_copy(im->vpool, part, mem + so, sl);
                    if (is_astc(f->vk)) astc_zero_blocks(part, sl);
                    // the deswizzler reads level lv of layer ly at its offset in the whole storage, and writes row y at y * pitch: part holds just this run's bytes
                    if (nvn_deswizzle_rows(d, lv, ly, (const uint8_t *)((uintptr_t)part - (uintptr_t)so), s.ptr - (size_t)y0 * pitch, pitch, y0, y1)) {
                        VRED_ONCE("texture serial %llu format %#x target %d: no CPU deswizzle", (unsigned long long)im->serial, d->format, d->target); goto out; }
                    up += sz;
                }
                uint32_t py0 = y0 * f->bh, py1 = y1 * f->bh > h ? h : y1 * f->bh;
                uint32_t dz = is3d ? (im->depth >> i ? im->depth >> i : 1) : 1;
                VkBufferImageCopy c = {s.off, bx * f->bw, (y1 - y0) * f->bh, {im->aspect, i, ly, 1}, {0, (int32_t)py0, 0}, {w, py1 - py0, dz}};
                if (rt) copy_bound(im, cb, &s, i, ly, w, h, pitch, band_rows, k, k1, y0);   // only the bound tiles (an unbound one takes no write)
                else vk.vkCmdCopyBufferToImage(cb, s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
                cb = vka_up_point(cb);
            }
            #undef BAND_STATE
            #undef BAND_CHANGED
            #undef BAND_LEN
            #undef BAND_OFF
            nsub += any; if (any && !nvn_sparse_any(im->vpool, mem + off, len)) nzero++;
        }
    }
out:
    free(part); free(bst);
    static _Atomic int nl; if (nsub && atomic_fetch_add(&nl, 1) < 64)
        VLOG("sparse texture serial %llu %ux%u layers %u levels %u+%u of %u format %#x: %u levels x layers uploaded (%u with nothing mapped), %.1f MiB through staging, %.1f MiB of zero texels, %.1f MiB of pages mapped behind them%s",
             (unsigned long long)im->serial, im->d.width, im->d.height, im->layers, im->base, im->levels, im->base + im->levels, d->format, nsub, nzero, up / 1048576.0, zeroed / 1048576.0, mapped / 1048576.0, all ? "" : " (changed since the last upload)");
}
static void upload_sparse(vka_img *im, VkCommandBuffer cb, int all) {   // generation and stamp, protect the physical pages behind it, then read (nvn_mtl.m pkg_upload)
    uint64_t gen = im->vgen, stamp = im->stamp;
    im->vgen = nvn_sparse_gen(); im->stamp = nvn_dirty_now(); nvn_sparse_protect(im->vpool, (uint64_t)(uintptr_t)im->mem, im->L.size);
    upload_sparse_parts(im, cb, gen, stamp, all, 0);
}
// A GPU-written sparse texture's residency image (sparse_gpu): its tiles bound where pages are mapped and unbound where none is, nothing read (all: every tile; else those whose
// mappings changed since). Open: a tile bound again starts with what its memory slot held (the Switch keeps the physical page's content), not cleared
static void sparse_bind(vka_img *im, VkCommandBuffer cb, int all) {
    uint64_t gen = im->vgen, stamp = im->stamp;
    im->vgen = nvn_sparse_gen(); im->stamp = nvn_dirty_now();
    upload_sparse_parts(im, cb, gen, stamp, all, 1);
    static _Atomic int n; if (atomic_fetch_add(&n, 1) < 24)
        VLOG("sparse GPU-written texture serial %llu %ux%u layers %u levels %u format %#x: tiles bound %s, %.1f MiB bound of %.1f MiB of address space", (unsigned long long)im->serial, im->w, im->h, im->layers,
             im->levels, im->d.format, all ? "at its first use" : "again (its mappings changed)", vks_img_bytes(im->rs) / 1048576.0, im->va / 1048576.0);
}
static void dirty(int **list, int *n, int *cap, uint8_t **flag, int nslots, int id);
static int *g_tdirty, g_ntd, g_tdcap; static uint8_t *g_tdflag;
typedef struct { tex_t t; view_t v; uint8_t has_v, img; uint64_t pgen; } treg_ent;   // pgen: the texture's pool's Initialize serial at registration (nvn_pool_live)
#include "vka_treg.h"   // PEANUTS(upstream-candidate)
static int g_gpu_end;   // highest representable Vulkan pool slot registered, plus one
// The image made again from texture level base (caller holds g_tmu): the old image, its memory and views go when the GPU is done with them, and the texture IDs that name it
// are written again at this submission (vka_tex_prepare); then everything is uploaded
static uint64_t g_rebase;
static unsigned redirty_ids(vka_img *im) {   // the texture IDs registered with im's texture, written again at this submission (caller holds g_tmu)
    unsigned nid = 0;
    for (int i = 0; i < g_ntreg; i++) {   // PEANUTS(upstream-candidate)
        const treg_ent *t = treg_at(i); int id = treg_id(i);
        if (!t->t.serial || id >= TREG_GPU) continue;
        smap_ent *e = map_get(t->t.serial);
        if (e && e->im == im) { dirty(&g_tdirty, &g_ntd, &g_tdcap, &g_tdflag, TREG_GPU, id); nid++; }
    }
    return nid;
}
static int img_rebase(vka_img *im, uint32_t base, VkCommandBuffer cb) {
    tex_t t = {0}; t.serial = im->serial; t.d = im->d; t.L = im->L; t.mem = (uint8_t *)im->mem; t.pool = (pool_t *)im->vpool;   // (the pool: a sparse residency image again)
    if (im->usage & VK_IMAGE_USAGE_STORAGE_BIT) t.d.flags |= NVN_TEXTURE_FLAGS_IMAGE;   // (made with storage use, or upgraded to it: its storage use and learned formats stay)
    vka_img *n = img_create(&t, &im->f, base);
    if (!n) return 0;
    // Going finer but the address space (which still counts this image's own) did not take it: the image stays as it is, rather than one at a coarser level or dense
    // (and a sparse image is not swapped for a dense one from a finer level: a large memory jump when only the residency image was refused)
    if ((base < im->base && (n->base >= im->base || (im->rs && !n->rs))) || (n->base == im->base && n->levels == im->levels && !!n->rs == !!im->rs)) {
        int floored = base < im->base;
        uint64_t need = n->bneed > im->va ? n->bneed : im->va + 1;   // (a start finer than im->base asks for more than im itself: n's ask may be of a coarser level)
        if (n->dcap) im->dcap = 1;   // (its dense images are capped: sparse_refresh does not make this one again)
        g_img_bytes -= n->bytes; img_destroy(n);
        if (floored) { im->bfloor = im->base; im->bneed = need; }   // (tried again once what the finer level asked for is free)
        return 0;
    }
    vka_img *old = calloc(1, sizeof *old);
    if (!old) { g_img_bytes -= n->bytes; img_destroy(n); return 0; }
    old->img = im->img; old->m = im->m; old->views = im->views; old->rs = im->rs; old->va = im->va;
    uint32_t ob = im->base, ol = im->levels; uint64_t obytes = im->bytes;
    g_img_bytes -= im->bytes;
    im->img = n->img; im->m = n->m; im->views = NULL; im->usage = n->usage; im->cflags = n->cflags; im->nvf = n->nvf; memcpy(im->vf, n->vf, sizeof im->vf); im->w = n->w; im->h = n->h; im->levels = n->levels; im->base = n->base; im->bytes = n->bytes; im->fl = n->fl;
    im->rs = n->rs; im->va = n->va; im->rs_tw = n->rs_tw; im->rs_th = n->rs_th; im->bfloor = n->bfloor; im->bneed = n->bneed; im->dcap = n->dcap;   // (old's address space, still counted, goes back
                                                                                                                           // at its img_destroy: a finer start is tried again once enough is free)
    free(n);
    vka_after(vka_fence_last() + 1, img_destroy, old);
    atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release);   // PEANUTS: the old views go with old (img_destroy above): the recording memo must not hand them out again
    vka_img_barrier(cb, im->img, im->aspect, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    unsigned nid = redirty_ids(im);
    if (g_rebase++ < 32) VLOG("sparse texture serial %llu %ux%u format %#x: levels %u+%u → %u+%u (%.1f → %.1f MiB of image memory, %u texture IDs written again)", (unsigned long long)im->serial, im->d.width, im->d.height,
                              im->d.format, ob, ol, im->base, im->levels, obytes / 1048576.0, im->bytes / 1048576.0, nid);
    return 1;
}
// A sparse texture whose pages or mappings changed: its finest mapped level moved finer, or two or more levels coarser, → made again; else the changed parts uploaded
static void sparse_refresh(vka_img *im, VkCommandBuffer cb) {
    uint32_t vmin, b = sparse_base(im->vpool, im->mem, &im->d, &im->L, &vmin);
    if (b < im->bfloor && vks_va_free() < im->bneed) b = im->bfloor;   // (levels left out for the sparse address space; tried again once what the finer level asked for is free: a
                                                                          // rebase counts the old image's address space until it goes, vka_after, and a finer start must fit beside the current image)
    if (im->dcap && !im->rs) { uint32_t bd = dense_floor(&im->d, &im->L, b); if (bd > b) b = bd; }   // (a dense image under DM_VK_SPARSE_RES dense_mb=: no rebase to a start the cap moves back)
    if (vmin != im->vmin) {   // the views start elsewhere: the texture IDs that name it are written again
        if (g_rebase < 32) VLOG("sparse texture serial %llu %ux%u format %#x: sampled from level %u (was %u)", (unsigned long long)im->serial, im->d.width, im->d.height, im->d.format, vmin, im->vmin);
        im->vmin = vmin; redirty_ids(im);
        atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release);   // PEANUTS: views now start at another level (view_of cuts at im->vmin): the memo's views of the old range expire
    }
    // A new image (rebase): its barrier and its whole upload in the upload batch when cb is the replay's (nothing recorded before reads the new image)
    if (im->d.target != NVN_TEXTURE_TARGET_3D && (b < im->base || b >= im->base + 2)) {
        VkCommandBuffer ucb = cb && cb == vka_rp_cb() ? vka_up_begin() : VK_NULL_HANDLE;
        int made = img_rebase(im, b, ucb ? ucb : cb);
        if (made) upload_sparse(im, ucb ? ucb : cb, 1);
        if (ucb) vka_up_end();
        if (made) return;
    }
    upload_sparse(im, cb, 0);
}
// ---------- Large images (diagnostic, DM_VK_BIGIMG_MB) ----------
// For each image of at least DM_VK_BIGIMG_MB (default 64; memrun-style runs set 16): its first GPU write (vka_img_written_at: frame and site), the draws that bound it for sampling
// (id_view), and the other textures found over its storage (a texture of the same storage and shape shares the image, same_shape; one of another shape or format gets an image
// of its own, so content drawn through one is not in the other). The ctl stats add the largest ones the GPU has not written (vka_tex_big_stats). Caller holds g_tmu
static uint64_t big_min(void) { double mb = VKA_ENVF("DM_VK_BIGIMG_MB", 64.0); return mb > 0 ? (uint64_t)(mb * 1048576.0) : UINT64_MAX; }
static int ranges_meet(const uint8_t *a, uint64_t an, const uint8_t *b, uint64_t bn) { return a && b && a < b + bn && b < a + an; }
static void ovl_add(vka_img *big, uint64_t serial) { if (big->novl < 4) big->ovl[big->novl] = serial; big->novl++; }
static void big_note(vka_img *im, const tex_t *t) {   // a new image of texture t
    uint64_t mn = big_min(); static _Atomic int nl;
    if (!t->mem || mn == UINT64_MAX) return;
    for (int i = 0; i < g_nbig; i++) { vka_img *b = g_big[i];
        if (b == im || !ranges_meet(b->mem, b->L.size, t->mem, t->L.size)) continue;
        ovl_add(b, t->serial);
        if (atomic_fetch_add(&nl, 1) < 32) VLOG("large image serial %llu (%ux%u format %#x, storage %p+%#llx): texture serial %llu %ux%ux%u layers %u format %#x flags %#x target %d over its storage (%p+%#llx), an image of its own%s",
            (unsigned long long)b->serial, b->w, b->h, b->d.format, (const void *)b->mem, (unsigned long long)b->L.size, (unsigned long long)t->serial, t->d.width, t->d.height, t->d.depth, t->L.layers,
            t->d.format, t->d.flags, t->d.target, (const void *)t->mem, (unsigned long long)t->L.size, im->m.z ? " (zero-shared)" : ""); }
    if (im->m.size < mn) return;
    for (int i = 0; i < g_nlive; i++) { vka_img *o = g_live[i];
        if (o == im || !ranges_meet(o->mem, o->L.size, t->mem, t->L.size)) continue;
        ovl_add(im, o->serial);
        if (atomic_fetch_add(&nl, 1) < 32) VLOG("large image serial %llu (%ux%u format %#x, storage %p+%#llx): made over the storage of texture serial %llu %ux%u format %#x flags %#x (%p+%#llx, %s)",
            (unsigned long long)im->serial, im->w, im->h, im->d.format, (const void *)t->mem, (unsigned long long)t->L.size, (unsigned long long)o->serial, o->w, o->h, o->d.format, o->d.flags,
            (const void *)o->mem, (unsigned long long)o->L.size, o->gpu_owned ? "GPU-written" : "not GPU-written"); }
    if (g_nbig < 64) g_big[g_nbig++] = im;
}
static void big_share(vka_img *im, const tex_t *t) {   // texture t shares im (same storage and shape)
    if (im->m.size < big_min() || t->serial == im->serial) return;
    ovl_add(im, t->serial);
    static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16) VLOG("large image serial %llu (%ux%u format %#x): texture serial %llu (format %#x) of the same storage and shape shares it", (unsigned long long)im->serial,
                                                                  im->w, im->h, im->d.format, (unsigned long long)t->serial, t->d.format);
}
void vka_tex_big_stats(char *b, size_t n) {
    uint64_t mn = big_min(); if (n) b[0] = 0;
    if (mn == UINT64_MAX || !n) return;
    pthread_mutex_lock(&g_tmu);
    vka_img *top[8]; int nt = 0, all = 0;
    for (int i = 0; i < g_nlive; i++) { vka_img *im = g_live[i];
        if (im->gpu_owned || im->mode != ST_ZERO || im->from_mem || im->m.size < mn) continue;
        all++;
        int k = nt < 8 ? nt++ : 8; if (k == 8) { if (im->m.size <= top[7]->m.size) continue; k = 7; }
        while (k > 0 && top[k - 1]->m.size < im->m.size) { top[k] = top[k - 1]; k--; }
        top[k] = im; }
    size_t l = (size_t)snprintf(b, n, "large images the GPU has not written: %d", all);
    for (int i = 0; i < nt && l < n; i++) { vka_img *im = top[i];
        l += (size_t)snprintf(b + l, n - l, "; serial %llu %ux%u format %#x %.0f MiB%s, sampled by %u draws, %d refs, %u other textures over its storage", (unsigned long long)im->serial, im->w, im->h, im->d.format,
                              im->m.size / 1048576.0, im->m.z ? " zero-shared" : "", im->nsamp, im->refs, im->novl);
        for (uint32_t k = 0; k < im->novl && k < 4 && l < n; k++) { smap_ent *e = map_get(im->ovl[k]);
            l += (size_t)snprintf(b + l, n - l, "%s%llu%s", k ? " " : " (", (unsigned long long)im->ovl[k], !e || !e->im ? "?" : e->im == im ? "=" : e->im->gpu_owned ? "W" : "-"); }
        if (im->novl && l < n) l += (size_t)snprintf(b + l, n - l, ")"); }
    pthread_mutex_unlock(&g_tmu);
}

// ---------- Zero-shared images ----------
// A large image whose content is the GPU's (ST_ZERO: render targets, copy destinations, shader images) holds zeros until the GPU first writes it, and many engines make such
// targets long before they draw into them, or never: Mario Kart World 1.8.0 keeps four 16384² R8 terrain targets (341 MiB each, flags SPARSE | COMPRESSIBLE, no sparse
// residency for 8-bit formats on the Adreno 840) and about 300 MB of other cleared images that its scene never writes. On the Switch such a texture costs only its pool
// storage. So a new image of at least 4 MiB (NVN storage bytes) that is dense, single-sampled, not 3D, not block-compressed, not linear and not a display
// texture, made with ST_ZERO content, is created with VK_IMAGE_CREATE_ALIAS_BIT and bound at offset 0 of one zeroed allocation per identical create info (vka_imgmem.c
// vka_imem_bind_zero; Vulkan's "Memory Aliasing": images of identical create info with ALIAS_BIT bound at the same offset read the memory alike). Each image's first use clears
// it to zero behind a full barrier as before (zeros onto zeros, which also sets that image's layout and the driver's compression metadata). Before its first write (vka_tex_own:
// an attachment at render-pass begin, a clear, a copy or blit destination, a buffer-to-image copy, a shader image, a CPU re-upload) it gets memory of its own (img_own): a new
// image of the same texture, cleared to zero in the upload batch (nothing recorded before reads it), swapped in place as img_storage_upgrade does (every serial and view that
// shares it follows; the recording memo and the texture IDs that name it are made again), the old one destroyed after the submission, or once its holders let it go.
// A write that comes without it is logged [RED] (vka_img_written_at). DM_VK_ZSHARE=0 (live: images made from then on): every image has memory of its own, as before
static uint64_t g_zown;
// A depth / stencil image's first content (its zero clear at its first use, img_first_use, or with the memory of its own a zero-shared one gets, img_own) is recorded into
// the submission being recorded when no pass is open there, not into the upload batch: a clear has no staging for the batch to retire. On Turnip (Adreno 840, Mainline
// Turnip v32) a depth image first cleared in the upload batch (another command buffer, earlier on the queue) and then cleared and drawn into with LRZ by a pass right after a
// pass over another depth target lost the device (peanuts-docs/reference/rendering.md "Turnip hangs in the first 3D frame of a cold run"); with the clear in the pass's own command
// buffer it did not. No valid-usage rule of ours was found broken (queue order, a full barrier at the batch's end), so this is a workaround for the driver, whose cause is
// open; it holds for every driver
static int ds_here(const vka_img *im, VkCommandBuffer cb) { return im->f.kind >= 3 && cb && cb == vka_rp_cb() && !vka_rp_is_open(); }
static int img_own(vka_img *im, VkCommandBuffer cb) {   // caller holds g_tmu; 1 = im has memory of its own
    if (!im->m.z) return 1;
    tex_t t = {0}; t.serial = im->serial; t.mem = (uint8_t *)im->mem; t.d = im->d; t.L = im->L;
    if (im->usage & VK_IMAGE_USAGE_STORAGE_BIT) t.d.flags |= NVN_TEXTURE_FLAGS_IMAGE;   // (made with storage use, or upgraded to it)
    VkCommandBuffer ucb = !vka_scr_up && !ds_here(im, cb) && cb && cb == vka_rp_cb() ? vka_up_begin() : VK_NULL_HANDLE, rc = ucb ? ucb : cb;
    vka_img *n = rc ? img_create(&t, &im->f, im->base) : NULL;   // (g_zwant is 0: memory of its own)
    if (!n) { if (ucb) vka_up_end();
        static _Atomic int k; if (atomic_fetch_add(&k, 1) < 8) VRED("zero-shared image serial %llu %ux%u format %#x: no memory of its own (%.0f MiB%s): its writes go to the memory it shares", (unsigned long long)im->serial,
                                                                      im->w, im->h, im->d.format, im->m.size / 1048576.0, rc ? "" : ", no command buffer");
        return 0; }
    vka_img_barrier(rc, n->img, n->aspect, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    VkImageSubresourceRange rg = {n->aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    if (n->f.kind >= 3) { VkClearDepthStencilValue z = {0, 0}; vk.vkCmdClearDepthStencilImage(rc, n->img, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &rg); }
    else { VkClearColorValue z = {{0}}; vk.vkCmdClearColorImage(rc, n->img, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &rg); }
    vka_barrier(rc);
    if (ucb) vka_up_end();
    n->inited = 1;
    VkImage oi = im->img; vka_imem om = im->m; void *ov = im->views;
    im->img = n->img; im->m = n->m; im->views = NULL; im->usage = n->usage; im->bytes = n->bytes; im->fl = n->fl;
    n->img = oi; n->m = om; n->views = ov; n->bytes = 0;
    if (im->holds) { n->zold = im->zold; im->zold = n; }   // (a holder may read im->img unlocked: the old image stays until it lets go, vka_tex_drop)
    else vka_after(vka_fence_last() + 1, img_destroy, n);   // (after the submission being recorded, which may hold commands that read it)
    atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release);
    unsigned nid = redirty_ids(im);
    vka_imem_zowned();
    if (g_zown++ < 16) VLOG("zero-shared image serial %llu %ux%u layers %u format %#x: memory of its own at its first write (%.1f MiB, frame %llu, %u texture IDs written again)", (unsigned long long)im->serial,
                            im->w, im->h, im->layers, im->d.format, im->bytes / 1048576.0, (unsigned long long)vka_frame(), nid);
    return 2;
}
static void rewrite_pool_slots_now(vka_img *im);
void vka_tex_own(vka_img *im, VkCommandBuffer cb) {
    if (!im || !im->m.z) return;   // (m.z changes on the recording thread only)
    pthread_mutex_lock(&g_tmu);
    int r = img_own(im, cb);
    if (r == 2) im->holds++;
    pthread_mutex_unlock(&g_tmu);
    if (r == 2) {
        rewrite_pool_slots_now(im);
        pthread_mutex_lock(&g_tmu); im_unhold_locked(im); pthread_mutex_unlock(&g_tmu);
    }
}

// PEANUTS begin: Adreno's low-resolution depth (LRZ) across depth buffers, after nx2android's Vulkan backend (gfx_vk_exec.c lrz_touch / pass_commit, commits
// d8c685a and 79e7074): the driver applied the LRZ of the depth buffer used before in the binning of later passes on other depth images and culled whole triangles
// (Xenoblade Chronicles 3's cloud dome, 13 Sentinels' checkerboard of stale bins, DOOM's depth pass). vka_draw.c rp_begin calls this before a pass with a depth image
// when DM_VK_LRZ_TOUCH!=0 (live, default 0):
//   0 = off
//   1 = on a depth-buffer switch (prev != cur), write 1 texel back to prev and, if the new pass loads cur, read 1 texel from cur (stage-scoped barriers)
//   2 = also read 1 texel from cur on same-depth LOAD_OP_LOAD passes
// The image switched away from is kept to this submission (its last fence) so the copy never meets a freed image
static void lrz_copy(VkCommandBuffer cb, vka_img *im, int write) {
    if (!im || !im->img || !(im->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) || im->samples > 1) return;   // (a multisampled image cannot be copied to a buffer)
    vka_span s; if (!vka_scratch(16, 16, &s)) return;
    VkBufferImageCopy c = {s.off, 0, 0, {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1}, {0, 0, 0}, {1, 1, 1}};
    vka_barrier_stages(cb, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    vk.vkCmdCopyImageToBuffer(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, s.buf, 1, &c);
    if (write) {
        vka_barrier_stages(cb, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                           VK_ACCESS_TRANSFER_WRITE_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        vk.vkCmdCopyBufferToImage(cb, s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);   // the same texel back: unchanged
    }
    vka_barrier_stages(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                       VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                       VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
}
void vka_lrz_touch(VkCommandBuffer cb, vka_img *cur, int loads, int mode) {
    vka_img *prev = NULL;
    pthread_mutex_lock(&g_tmu);
    if (g_lrz_prev && g_lrz_prev != cur) { prev = g_lrz_prev; prev->last_fence = vto_retire_fence(prev->last_fence, g_recorded_fence); }   // PEANUTS: this recording, not another fence after it
    g_lrz_prev = cur;
    pthread_mutex_unlock(&g_tmu);
    if (prev) { lrz_copy(cb, prev, 1); if (loads) lrz_copy(cb, cur, 0); }
    else if (loads && mode >= 2) lrz_copy(cb, cur, 0);
}
// PEANUTS end

// ---------- Soft textures (vka_soft.h; profile tex_soft) ----------
// How many of the finest levels a soft texture leaves out: DM_VK_TEX_SOFT_LEVELS (live, 1 by default, 1 to 3), leaving at least two levels. Each level out quarters what
// is left: 1 keeps a quarter of the texture, 2 a sixteenth. For a game whose textures in use alone overrun memory (Mario Kart World on a 12 GB device: 3.9 GB of images in use)
static uint32_t soft_levels(uint32_t levels) {
    uint32_t n = (uint32_t)VKA_ENV("DM_VK_TEX_SOFT_LEVELS", 1); if (n < 1) n = 1; if (n > 3) n = 3;
    return levels > 2 && n > levels - 2 ? levels - 2 : n;
}
static uint32_t d_levels_of(const tex_t *t) { return t->d.levels ? (uint32_t)t->d.levels : 1; }
// A large block-compressed texture from the game's files (vksoft_candidate, with content from its storage: ST_TRACK / ST_FILL) is an image from texture level 1 (img_create's
// base, the mechanism a sparse texture's left-out levels use): uploads deswizzle texture level image level + base (upload_, upload_mt), views, render targets and copies map
// texture levels through vka_img_lv / vksoft_view, and a view of level 0 starts at level 1 while a copy of level 0 is skipped. What the game sees differently: softer texels
// where level 0 would be sampled, and a size query, an explicit level of detail or a texel fetch with a level in a shader sees the image's numbering (one level lower, half
// the size), as for sparse textures. A copy out of a soft texture, or into its level 0, makes it whole first (soft_harden: a new image from level 0, uploaded from its
// storage, swapped in place as img_own does), and its storage stays whole for every texture made over it from then on. Ported from plumber-racer-2 (MIT, copyright seedds:
// nvn_mtl.m tex_soft, tex_soft_level, soft_harden). Not ported: tex_soft_release / soft_sweep, which give the guest pages only level 0 holds back to the system. On Android
// a texture's pool is placed Vulkan memory once the GPU has an address in it (vka_mem.c): one VkDeviceMemory, committed when allocated, mapped at the pool's address, so
// dropping those pages (madvise) frees nothing; releasing them would take splitting the pool's allocation (open). DM_VK_TEX_SOFT=0 / 1 overrides the profile (live: images made from then on)
static int soft_on(void) {
    int on = VKA_ENV("DM_VK_TEX_SOFT", DM_GAME_TEX_SOFT) != 0;
    static _Atomic int logged; if (on && !atomic_exchange(&logged, 1)) VLOG("soft textures: large block-compressed textures from the game's files kept without their finest level (profile tex_soft; DM_VK_TEX_SOFT=0 turns it off)");
    return on;
}
static int soft_want(const tex_t *t, const vka_fmt *f, int mode) {   // caller holds g_tmu
    if (mode != ST_TRACK && mode != ST_FILL) return 0;
    const nvn_texdesc *d = &t->d;
    vksoft_tex c = {(uint32_t)d->width, (uint32_t)d->height, (uint32_t)d->levels, d->samples > 1 ? (uint32_t)d->samples : 1, f->bw, t->has_layout, t->mem != NULL,
                    d->target == NVN_TEXTURE_TARGET_2D || d->target == NVN_TEXTURE_TARGET_2D_ARRAY, t->pool && pool_sparse(t->pool),
                    (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) != 0};
    return f->kind < 3 && vksoft_candidate(&c) && !vksoft_has(&g_soft_hard, (uint64_t)(uintptr_t)t->mem) && soft_on();
}
static void soft_line(char *b, size_t n) {   // caller holds g_tmu
    snprintf(b, n, "soft textures: %llu now without their finest level, %.1f MiB of storage left out of their images (%llu made, %llu made whole again: the game copied from them)",
             (unsigned long long)g_soft_n, g_soft_bytes / 1048576.0, (unsigned long long)g_soft_made, (unsigned long long)g_soft_whole);
}
static void soft_note(vka_img *im, const tex_t *t) {   // a new soft image (caller holds g_tmu)
    if (!im->base) return;   // (img_create_ starts it at 0 when it could not; DM_VK_TEX_SOFT_LEVELS may start it at 2 or 3)
    im->soft = 1; im->soft_saved = vksoft_saved(nvn_tex_level_offset(&t->d, im->base ? im->base : 1), im->layers);
    g_soft_n++; g_soft_bytes += im->soft_saved; g_soft_made++;
    if (g_soft_made <= 4) VLOG("soft texture serial %llu %ux%u layers %u levels %u format %#x: an image of its levels %u-%u (%.1f MiB of storage left out)", (unsigned long long)t->serial,
                               t->d.width, t->d.height, im->layers, t->d.levels, t->d.format, im->base, t->d.levels - 1, im->soft_saved / 1048576.0);
    if (!(g_soft_made & (g_soft_made - 1)) || !(g_soft_made % 1024)) { char b[300]; soft_line(b, sizeof b); VLOG("%s", b); }   // (1, 2, 4, ... and every 1024th; the ctl stats print it too)
}
void vka_tex_soft_stats(char *b, size_t n) { pthread_mutex_lock(&g_tmu); soft_line(b, n); pthread_mutex_unlock(&g_tmu); }

// ---------- Where the image memory goes (diagnostic, the ctl stats) ----------
// The live images by content and by why the cache keeps them (vktl_evictable's reasons), and the largest ones: for a game whose images in use overrun memory (Mario Kart World,
// 3.9 GB on a 12 GB device) this says which lever helps - smaller texture assets (soft textures, compressed or resized), render targets (resolution), or images kept by a rule
static int g_psi_shrink;    // the pressure policy is pressed past its shrink mark at the last update: GPU-written images may go too (vktl_evictable)
static int g_img_pinned;    // DM_VK_IMG_LIMIT_MB is set: the pinned limit replaces the policy's rule, its working set and its guard (vktl_ws_active)
// The texture cache's switches (vka_texlimit.h): DM_VK_IMG_RESERVE_MB picks the RAM reserve's rule, DM_VK_IMG_PSI the pressure policy (and, as hold= / ease= / shrink= options, the three marks of its thresholds)
static vktl_cfg img_cfg(void) {
    vktl_cfg c = vktl_cfg_default();
    c.mb = VKA_ENV("DM_VK_IMG_RESERVE_MB", 0);
    c.psi = VKA_ENV("DM_VK_IMG_PSI", 1);
    c.hold = VKA_ENV_OPT("DM_VK_IMG_PSI", "hold", VKTL_PSI_HOLD);
    c.ease = VKA_ENV_OPT("DM_VK_IMG_PSI", "ease", VKTL_PSI_EASE);
    c.shrink = VKA_ENV_OPT("DM_VK_IMG_PSI", "shrink", VKTL_PSI_SHRINK);
    return vktl_cfg_check(c);   // (vktl_cfg_check: a hold mark at or under the ease mark flaps, so the defaults fill in for it)
}
enum { IK_GPU, IK_ZERO_SHARED, IK_BC, IK_RAW, IK_SPARSE, IK_CLEARED, IK_N };
static const char *const ik_name[IK_N] = {"GPU-written", "zero-shared, not yet written", "from storage, block-compressed", "from storage, uncompressed", "sparse", "cleared, never written"};
enum { IR_HELD, IR_NEW, IR_FENCE, IR_RECENT, IR_WS, IR_GPU_GRACE, IR_GPU_ONCE, IR_EVICTABLE, IR_N };
static const char *const ir_name[IR_N] = {"held", "never used", "GPU not done", "used in the last 2 frames", "in the working set", "GPU-written, kept", "GPU-drawn once, kept under pressure", "evictable"};
// PEANUTS: DM_VK_IMG_GPU_ONCE (live, default 1 behind a default gate, env_switches.tsv): under memory pressure only a GPU-written image the game redraws may go (vktl_gpu_redrawn); 0 = any unused for VKTL_GPU_FRAMES, as before.
// A level child's content is its parent's image, so the parent's writes count (a draw into the parent does not stamp the child). A GL texture's image (gl_ahb) keeps the age
// rule: its content is GL's AHardwareBuffer, which outlives the import, so the image made again from it (img_create_gl) loses nothing
static int gpu_once_guard(void) { return VKA_ENV("DM_VK_IMG_GPU_ONCE", 1) != 0; }
static int gpu_allow(const vka_img *im, int guard) { const vka_img *w = im->par ? im->par : im; return vktl_gpu_allow(g_psi_shrink, guard && !im->gl_ahb, im->last_frame, w->wr_last, w->wr_run); }
static _Thread_local int t_no_wr_stamp;   // PEANUTS: set around a vka_img_written that is not a GPU write of this frame (write_tex: a bindless slot written), so no redraw is counted
static uint64_t g_gpu_ev_n, g_gpu_ev_b, g_gpu_once_b; static int g_gpu_once_n;   // PEANUTS: GPU-written images evicted (since start); drawn-once ones the last pressed prune kept (vka_tex_prune_locked)
static int img_kind(const vka_img *im) {
    if (im->gpu_owned) return IK_GPU;
    if (im->m.z) return IK_ZERO_SHARED;
    if (im->mode == ST_SPARSE || im->rs) return IK_SPARSE;
    if (im->mode == ST_TRACK || im->mode == ST_FILL) return im->f.bw > 1 ? IK_BC : IK_RAW;
    return IK_CLEARED;
}
// Whether the prune would skip this image for the working set, with the switches in force: what makes IR_WS (vktl_skip_ws, the same predicate the prune loop calls)
static int ws_kept(uint64_t cur, uint64_t last) { vktl_cfg c = img_cfg(); return vktl_skip_ws(&c, g_img_pinned > 0, cur, last); }
static int img_keep_reason(const vka_img *im, uint64_t cur, uint64_t done, int ws) {   // ws: vktl_skip_ws says this image is the working set
    if (im->holds) return IR_HELD;
    if (!im->last_frame || cur <= im->last_frame) return IR_NEW;
    if (im->last_fence && done < im->last_fence) return IR_FENCE;
    uint64_t age = cur - im->last_frame;
    if (age < VKTL_KEEP_FRAMES) return IR_RECENT;
    if (ws) return IR_WS;
    if (im->gpu_owned && !(g_psi_shrink && age >= VKTL_GPU_FRAMES)) return IR_GPU_GRACE;
    if (im->gpu_owned && !gpu_allow(im, gpu_once_guard())) return IR_GPU_ONCE;   // PEANUTS
    return IR_EVICTABLE;
}
void vka_tex_kind_log(void) {
    pthread_mutex_lock(&g_tmu);
    uint64_t cur = vka_frame(), done = vka_done(), kb[IK_N] = {0}, rb[IR_N] = {0}, kr[IK_N][IR_N] = {{0}}, soft_b = 0, bc_big = 0;
    int kn[IK_N] = {0}, rn[IR_N] = {0}, soft_n = 0;
    enum { TOP = 16 }; vka_img *top[TOP]; int nt = 0;
    for (int i = 0; i < g_nlive; i++) {
        vka_img *im = g_live[i]; int k = img_kind(im), r = img_keep_reason(im, cur, done, ws_kept(cur, im->last_frame));
        kb[k] += im->bytes; kn[k]++; rb[r] += im->bytes; rn[r]++; kr[k][r] += im->bytes;
        if (im->soft) { soft_n++; soft_b += im->bytes; } else if (k == IK_BC && im->bytes >= 4 * 1048576ull) bc_big += im->bytes;
        int j = nt < TOP ? nt++ : TOP; if (j == TOP) { if (im->bytes <= top[TOP - 1]->bytes) continue; j = TOP - 1; }
        while (j > 0 && top[j - 1]->bytes < im->bytes) { top[j] = top[j - 1]; j--; }
        top[j] = im;
    }
    char b[1600]; size_t l = (size_t)snprintf(b, sizeof b, "ctl: images by content, frame %llu:", (unsigned long long)cur);
    for (int k = 0; k < IK_N && l < sizeof b; k++) {
        if (!kn[k]) continue;
        l += (size_t)snprintf(b + l, sizeof b - l, " %s %.0f MiB (%d;", ik_name[k], kb[k] / 1048576.0, kn[k]);
        for (int r = 0; r < IR_N && l < sizeof b; r++) if (kr[k][r]) l += (size_t)snprintf(b + l, sizeof b - l, " %s %.0f", ir_name[r], kr[k][r] / 1048576.0);
        if (l < sizeof b) l += (size_t)snprintf(b + l, sizeof b - l, ");");
    }
    VLOG("%s", b);
    l = (size_t)snprintf(b, sizeof b, "ctl: images by why they stay:");
    for (int r = 0; r < IR_N && l < sizeof b; r++) l += (size_t)snprintf(b + l, sizeof b - l, " %s %.0f MiB (%d);", ir_name[r], rb[r] / 1048576.0, rn[r]);
    if (l < sizeof b) snprintf(b + l, sizeof b - l, " soft textures %.0f MiB (%d); block-compressed from storage, 4 MiB or more and not soft, %.0f MiB", soft_b / 1048576.0, soft_n, bc_big / 1048576.0);
    VLOG("%s", b);
    for (int i = 0; i < nt; i++) {
        vka_img *im = top[i];
        VLOG("ctl: image %d: serial %llu %ux%ux%u layers %u levels %u (from %u) format %#x vk %d samples %u, %.1f MiB, %s, %s (last used %lld frames ago), %d holds, sampled by %u draws%s%s",
             i + 1, (unsigned long long)im->serial, im->w, im->h, im->depth, im->layers, im->levels, im->base, im->d.format, (int)im->f.vk, im->samples, im->bytes / 1048576.0,
             ik_name[img_kind(im)], ir_name[img_keep_reason(im, cur, done, ws_kept(cur, im->last_frame))], im->last_frame ? (long long)(cur - im->last_frame) : -1LL, im->holds, im->nsamp,
             im->soft ? ", soft" : "", im->is_video ? ", video" : "");
    }
    pthread_mutex_unlock(&g_tmu);
}
// The image of a soft texture made again from level 0 and uploaded whole from its storage, swapped in place (every serial and view that shares it follows; the texture IDs
// that name it are written again); the old image goes after the submission being recorded, or once its holders let it go. Caller holds nvn_pool_use and g_tmu; 1 = whole
static int soft_harden(vka_img *im, VkCommandBuffer cb, const char *why) {
    if (!im->soft) return 1;
    vksoft_add(&g_soft_hard, (uint64_t)(uintptr_t)im->mem);   // (textures made over this storage from now on are whole)
    if (img_pool_dead(im)) { static _Atomic int k; if (atomic_fetch_add(&k, 1) < 4) VRED("soft texture serial %llu %ux%u format %#x: %s, but its pool was finalized: its finest level cannot be read again (that copy of it is skipped)",
                                                                                   (unsigned long long)im->serial, im->d.width, im->d.height, im->d.format, why); return 0; }
    tex_t t = {0}; t.serial = im->serial; t.mem = (uint8_t *)im->mem; t.d = im->d; t.L = im->L;
    VkCommandBuffer ucb = !vka_scr_up && cb && cb == vka_rp_cb() ? vka_up_begin() : VK_NULL_HANDLE, rc = ucb ? ucb : cb;
    vka_img *n = rc ? img_create(&t, &im->f, 0) : NULL;
    if (!n) { if (ucb) vka_up_end();
        static _Atomic int k; if (atomic_fetch_add(&k, 1) < 4) VRED("soft texture serial %llu %ux%u format %#x: %s, but no whole image was made%s: its finest level stays out (that copy of it is skipped)",
                                                                  (unsigned long long)im->serial, im->d.width, im->d.height, im->d.format, why, rc ? "" : " (no command buffer)");
        return 0; }
    if (im->gpu_owned) { static _Atomic int k; if (atomic_fetch_add(&k, 1) < 4) VRED("soft texture serial %llu: %s after the GPU wrote it: made whole from its storage, which does not hold those writes (open)", (unsigned long long)im->serial, why); }
    VkImage oi = im->img; vka_imem om = im->m; void *ov = im->views; uint64_t ob = im->bytes; uint32_t ow = im->w, oh = im->h;
    im->img = n->img; im->m = n->m; im->views = NULL; im->usage = n->usage; im->bytes = n->bytes; im->w = n->w; im->h = n->h; im->levels = n->levels; im->base = 0;
    im->cflags = n->cflags; im->nvf = n->nvf; memcpy(im->vf, n->vf, sizeof im->vf); im->fl = n->fl; im->pool_fit = n->pool_fit;   // (the new image's format list, as img_storage_upgrade takes it)
    n->img = oi; n->m = om; n->views = ov; n->bytes = 0; g_img_bytes -= ob;
    if (im->holds) { n->zold = im->zold; im->zold = n; }   // (a holder may read im->img unlocked: the old image stays until it lets go, vka_tex_drop)
    else vka_after(vka_fence_last() + 1, img_destroy, n);   // (after the submission being recorded, which may hold commands that read it)
    im->soft = 0; g_soft_n--; g_soft_bytes -= im->soft_saved; g_soft_whole++;
    atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release);
    unsigned nid = redirty_ids(im);
    vka_img_barrier(rc, im->img, im->aspect, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    if (im->track) upload_tracked(im, &t, rc); else upload_fill(im, &t, rc);
    VkCommandBuffer ec = vka_up_cur(rc); if (ec) vka_barrier(ec);
    if (ucb) { vka_up_point(vka_up_cur(ucb)); vka_up_end(); }
    if (g_soft_whole <= 4 || !(g_soft_whole & (g_soft_whole - 1)))
        VLOG("soft texture serial %llu %ux%u layers %u format %#x: %s: made whole (%ux%u → %ux%u, %.1f → %.1f MiB, %u texture IDs written again; %llu so far)", (unsigned long long)im->serial,
             im->d.width, im->d.height, im->layers, im->d.format, why, ow, oh, im->w, im->h, ob / 1048576.0, im->bytes / 1048576.0, nid, (unsigned long long)g_soft_whole);
    return 1;
}
void vka_tex_soft_copy(vka_img *im, int dst_level, VkCommandBuffer cb) {
    if (!im || !im->soft || dst_level > 0) return;   // (soft changes on the recording thread only; a copy into level 1 or coarser goes into the image's levels: vka_img_lv)
    nvn_pool_use(1); pthread_mutex_lock(&g_tmu);   // (the upload reads guest storage: no pool is finalized under it; taken before g_tmu, as vka_tex_prepare does)
    soft_harden(im, cb, dst_level < 0 ? "the game copies from it" : "the game copies into its finest level");
    pthread_mutex_unlock(&g_tmu); nvn_pool_use(0);
}

// The content a new image of t starts with (storage_mode), decided before the image is made (vka_tex_get: a zero-shared image is made only for ST_ZERO)

// PEANUTS begin: subregion dirty tracking for BC alias sync (avoids copying an entire multi-MiB atlas like UE4's RVT physical pool when only one tile was written)
typedef struct { uint32_t lv, l0, nl, x, y, w, h; } bc_rect;
typedef struct { vka_img *im; uint8_t full, nrect; bc_rect r[8]; } bc_ent;
static bc_ent g_bc_sync[64];
static _Atomic int g_nbc_sync;   // PEANUTS: atomic: draws test it without g_tmu (vka_tex_bc_sync_any_pending)
static int treg_dead(int id, const treg_ent *e);   // PEANUTS
static void bc_cancel_locked(vka_img *im) {   // PEANUTS: caller holds g_tmu: the forced free in vka_tex_drop_pool drops the queue's reference
    for (int i = 0; i < g_nbc_sync; i++) if (g_bc_sync[i].im == im) g_bc_sync[i].im = NULL;   // PEANUTS
}
static int bc_alias_match(const vka_img *src, const vka_img *dst) {
    if (!src || !dst || src == dst || !src->mem || src->mem != dst->mem) return 0;
    if (compressed(&src->f) || !compressed(&dst->f) || src->f.bpb != dst->f.bpb) return 0;
    if (src->levels != dst->levels || src->layers != dst->layers) return 0;
    uint32_t bw = (dst->w + dst->f.bw - 1) / dst->f.bw, bh = (dst->h + dst->f.bh - 1) / dst->f.bh;
    return src->w == bw && src->h == bh;
}
// PEANUTS begin: which queued BC alias writes a draw or dispatch reads (PR #824)
static int bc_sync_src_matches_read_locked(vka_img *src, int id) {
    const treg_ent *te = treg_lookup(id);
    if (id <= 0 || !te->t.serial || te->t.mem != src->mem || treg_dead(id, te)) return 0;
    smap_ent *e = map_get(te->t.serial);
    return e && e->im && e->im->inited && !img_pool_dead(e->im) && bc_alias_match(src, e->im);
}
static int bc_sync_src_matches_reads_locked(vka_img *src, const int *ids, int n) {
    for (int i = 0; i < n; i++) if (bc_sync_src_matches_read_locked(src, ids[i])) return 1;
    return 0;
}
// A queued image that is one of the open render pass's colour targets (keep: R.cim, compared by the image that holds the memory) stays queued until the pass ends:
// a draw that samples its block-compressed view would otherwise end the pass, the target be queued again when the pass begins again, and the next draw end it again
static int bc_sync_kept_locked(const vka_img *src, vka_img *const *keep, int nkeep) {
    for (int i = 0; i < nkeep; i++) { const vka_img *k = keep[i]; while (k && k->par) k = k->par; if (k == src) return 1; }
    return 0;
}
int vka_tex_bc_sync_any_pending(void) { return atomic_load_explicit(&g_nbc_sync, memory_order_relaxed) != 0; }
// PEANUTS end
static void bc_sync_queue_rect_locked(vka_img *src, const bc_rect *rc) {
    if (!src || compressed(&src->f) || !src->mem || !src->refs) return;   // PEANUTS: !refs: an image dropped during the pass is not queued
    for (int i = 0; i < g_nbc_sync; i++) if (g_bc_sync[i].im == src) {
        if (!rc) { g_bc_sync[i].full = 1; return; }
        if (g_bc_sync[i].full) return;
        for (uint8_t k = 0; k < g_bc_sync[i].nrect; k++) {
            const bc_rect *e = &g_bc_sync[i].r[k];
            if (e->lv == rc->lv && e->l0 == rc->l0 && e->nl == rc->nl && e->x <= rc->x && e->y <= rc->y && e->x + e->w >= rc->x + rc->w && e->y + e->h >= rc->y + rc->h) return;
        }
        if (g_bc_sync[i].nrect < 8) g_bc_sync[i].r[g_bc_sync[i].nrect++] = *rc;
        else g_bc_sync[i].full = 1;
        return;
    }
    if (g_nbc_sync >= 64) { static _Atomic int full; if (!atomic_exchange(&full, 1)) VRED("bc alias sync: more than 64 images wait for a copy into their block-compressed alias; the rest are skipped until the queue drains"); return; }   // PEANUTS
    int has_dst = 0, lk;
    for (vka_img *o = live_first(src->mem, &lk); o; o = live_next(o, src->mem, &lk))
        if (bc_alias_match(src, o)) { has_dst = 1; break; }
    if (!has_dst) return;
    src->refs++;
    bc_ent *en = &g_bc_sync[g_nbc_sync++];
    en->im = src;
    if (rc) { en->full = 0; en->nrect = 1; en->r[0] = *rc; }
    else { en->full = 1; en->nrect = 0; }
}
static void bc_sync_queue_locked(vka_img *src) { bc_sync_queue_rect_locked(src, NULL); }
// PEANUTS begin: the queued BC alias writes copied, all at submission start or those a read needs (PR #824)
static void bc_sync_flush_locked(VkCommandBuffer cb, const int *ids, int nids, vka_img *const *keep, int nkeep, const char *where) {
    if (!g_nbc_sync || !cb) return;
    int any_bc = 0, nk = 0;
    for (int i = 0; i < g_nbc_sync; i++) {
        bc_ent ent = g_bc_sync[i];   // PEANUTS: dirty-rect BC alias sync entry
        vka_img *src = ent.im;
        if (!src) continue;   // cancelled by bc_cancel_locked (its pool was dropped)
        if (nids && (bc_sync_kept_locked(src, keep, nkeep) || !bc_sync_src_matches_reads_locked(src, ids, nids))) { g_bc_sync[nk++] = ent; continue; }
        if (src->inited && !img_pool_dead(src) && src->mem) {
            int lk_bc; for (vka_img *dst = live_first(src->mem, &lk_bc); dst; dst = live_next(dst, src->mem, &lk_bc)) {
                if (!dst->inited || img_pool_dead(dst) || !bc_alias_match(src, dst)) continue;
                if (!any_bc) { vka_barrier(cb); any_bc = 1; }
                VkImageCopy reg[16]; uint32_t nreg = 0;
                if (!ent.full && ent.nrect) {   // PEANUTS: copy only the updated subrects (e.g. RVT page tiles)
                    for (uint8_t k = 0; k < ent.nrect && nreg < 16; k++) {
                        const bc_rect *rc = &ent.r[k];
                        if (rc->lv >= src->levels || rc->lv >= dst->levels || rc->l0 + rc->nl > src->layers || rc->l0 + rc->nl > dst->layers || !rc->nl) continue;
                        uint32_t sw = src->w >> rc->lv ? src->w >> rc->lv : 1, sh = src->h >> rc->lv ? src->h >> rc->lv : 1;
                        uint32_t dw = dst->w >> rc->lv ? dst->w >> rc->lv : 1, dh = dst->h >> rc->lv ? dst->h >> rc->lv : 1;
                        if (sw != (dw + dst->f.bw - 1) / dst->f.bw || sh != (dh + dst->f.bh - 1) / dst->f.bh) continue;
                        if (rc->x >= sw || rc->y >= sh || !rc->w || !rc->h) continue;
                        uint32_t rw = rc->w, rh = rc->h;
                        if (rc->x + rw > sw) rw = sw - rc->x;
                        if (rc->y + rh > sh) rh = sh - rc->y;
                        reg[nreg++] = (VkImageCopy){
                            {src->aspect, rc->lv, rc->l0, rc->nl}, {(int32_t)rc->x, (int32_t)rc->y, 0},
                            {dst->aspect, rc->lv, rc->l0, rc->nl}, {(int32_t)(rc->x * dst->f.bw), (int32_t)(rc->y * dst->f.bh), 0},
                            {rw, rh, 1}
                        };
                    }
                } else {
                    for (uint32_t l = 0; l < src->levels && nreg < 16; l++) {
                        uint32_t sw = src->w >> l ? src->w >> l : 1, sh = src->h >> l ? src->h >> l : 1;
                        uint32_t dw = dst->w >> l ? dst->w >> l : 1, dh = dst->h >> l ? dst->h >> l : 1;
                        if (sw != (dw + dst->f.bw - 1) / dst->f.bw || sh != (dh + dst->f.bh - 1) / dst->f.bh) break;
                        reg[nreg++] = (VkImageCopy){ {src->aspect, l, 0, src->layers}, {0, 0, 0}, {dst->aspect, l, 0, dst->layers}, {0, 0, 0}, {sw, sh, 1} };
                    }
                }
                if (nreg) vk.vkCmdCopyImage(cb, src->img, VK_IMAGE_LAYOUT_GENERAL, dst->img, VK_IMAGE_LAYOUT_GENERAL, nreg, reg);
                dst->gpu_owned = 1; vktl_gpu_wrote(&dst->wr_last, &dst->wr_run, vka_frame()); tf_gpu_wrote_locked(dst);   // PEANUTS: (vktl_gpu_redrawn)
                static _Atomic int n_bc;
                if (atomic_fetch_add(&n_bc, 1) < 8)
                    VLOG("bc alias sync: %s (%s%u reg) src serial=%llu (%ux%u fmt=%d) -> dst serial=%llu (%ux%u fmt=%d) mem=%p",   // PEANUTS
                         where ? where : "ordered", !ent.full && ent.nrect ? "rect " : "full ", nreg, (unsigned long long)src->serial, src->w, src->h, src->f.vk,
                         (unsigned long long)dst->serial, dst->w, dst->h, dst->f.vk, (const void *)src->mem);
            }
        }
        unref_locked(src);   // copied, or its alias is gone
    }
    if (any_bc) vka_barrier(cb);
    g_nbc_sync = nk;
}
int vka_tex_bc_sync_reads_pending(const int *ids, int n, vka_img *const *keep, int nkeep) {
    if (!vka_tex_bc_sync_any_pending() || !ids || n <= 0) return 0;
    nvn_pool_use(1);
    pthread_mutex_lock(&g_tmu);
    int pending = 0;
    for (int i = 0; i < g_nbc_sync && !pending; i++)   // PEANUTS: (the pass's own targets first: a pointer compare, no registry lookups for them)
        pending = g_bc_sync[i].im && !bc_sync_kept_locked(g_bc_sync[i].im, keep, nkeep) && bc_sync_src_matches_reads_locked(g_bc_sync[i].im, ids, n);
    pthread_mutex_unlock(&g_tmu);
    nvn_pool_use(0);
    return pending;
}
void vka_tex_bc_sync_flush_reads(VkCommandBuffer cb, const int *ids, int n, vka_img *const *keep, int nkeep, const char *where) {
    if (!cb || !ids || n <= 0 || !vka_tex_bc_sync_any_pending()) return;
    nvn_pool_use(1);
    pthread_mutex_lock(&g_tmu);
    bc_sync_flush_locked(cb, ids, n, keep, nkeep, where);
    pthread_mutex_unlock(&g_tmu);
    nvn_pool_use(0);
}
void vka_tex_bc_sync_queue_rect(vka_img *im, uint32_t lv, uint32_t l0, uint32_t nl, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    if (!im || !w || !h || !nl) return;
    if (im->par) { vka_tex_bc_sync_queue_full(im); return; }   // PEANUTS: a level child (its callers give the parent's level already): the whole image, as before
    if (im->is_video || compressed(&im->f) || !im->mem) return;
    bc_rect rc = {lv, l0, nl, x, y, w, h};
    pthread_mutex_lock(&g_tmu);
    bc_sync_queue_rect_locked(im, &rc);
    pthread_mutex_unlock(&g_tmu);
}
void vka_tex_bc_sync_queue_full(vka_img *im) {
    if (!im) return;
    while (im->par) im = im->par;
    if (im->is_video || compressed(&im->f) || !im->mem) return;
    pthread_mutex_lock(&g_tmu);
    bc_sync_queue_locked(im);
    pthread_mutex_unlock(&g_tmu);
}
// PEANUTS end
static int first_mode(const tex_t *t, const vka_fmt *f, int cpu, int rule_cpu) {
    int samples = t->d.samples > 1 ? t->d.samples : 1, vpool = t->pool && pool_sparse(t->pool);
    uint64_t seen; uint8_t *c = samples == 1 && t->mem && !vpool ? gw_content(t->mem, t->L.size, &seen) : NULL;   // the content the mode's "holds data" checks look at
    g_tf_first = g_tf_empty = g_tf_rule = g_tf_rkey = 0;   // (texture follow: storage_mode sets them for this texture)
    int mode = samples == 1 ? storage_mode(t, c ? c : t->mem, f, cpu, cpu && rule_cpu, g_first_sampled, g_first_copy_src) : ST_ZERO;   // PEANUTS: g_first_copy_src
    free(c);
    return mode;
}
static void img_first_use(vka_img *im, const tex_t *t, VkCommandBuffer cb, int mode) {
    vka_img_barrier(cb, im->img, im->aspect, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    im->inited = 1;
    if (im->gl_ahb) return;   // PEANUTS: GL interop: GL draws its content (a linear buffer: the layout change keeps its bytes); nothing to clear or upload
    // An image family's image (vka_imgfam.h vkif_heap_use): the allocation is zeroed whole at the first use of any of its images, so no later image, the one that made
    // the allocation included, wipes what another drew; on the console a new description over the storage clears nothing. The image whose use came first takes its
    // content as before but no clear (the bytes are zero, and a family image is uncompressed); a later one keeps the family's bytes (a GPU-only pool's storage holds
    // nothing the CPU wrote: neither the clear nor the fill from storage). Without the buffer to zero it through, an image reaching past the bytes cleared so far is
    // cleared over its own extent
    // (content tracked from storage, ST_TRACK / ST_SPARSE, is uploaded as before, after the zeroing when its use is the first)
    if (im->m.fam && cb) {
        VkBuffer zb; uint64_t zn; int fuse = vka_imem_fam_use(&im->m, &zb, &zn);
        if (fuse == VKIF_USE_ALL) { vk.vkCmdFillBuffer(cb, zb, 0, zn, 0); vka_barrier(cb); }
        if ((fuse == VKIF_USE_KEEP && (mode == ST_ZERO || mode == ST_FILL)) || (fuse == VKIF_USE_ALL && mode == ST_ZERO)) { im->mode = (uint8_t)mode; g_st_up[mode]++; vka_barrier(cb); return; }
    }
    if (mode != ST_ZERO) im->from_mem = 1;
    im->mode = (uint8_t)mode;
    if (im->rs && mode == ST_ZERO && sparse_gpu(t, &im->f)) { im->vbind = 1; sparse_bind(im, cb, 1); }   // (a GPU-written sparse texture: its tiles bound before the clear below)
    // (an upload into the upload batch may send it and go on in the next one: vka_up_cur is where it ended; NULL: none could be begun after a GPU hang)
    if (mode == ST_TRACK) { im->track = 1; im->span = nvn_dirty_span(t->mem, t->L.size); upload_tracked(im, t, cb); g_st_up[mode]++; if ((cb = vka_up_cur(cb))) vka_barrier(cb); return; }
    if (mode == ST_SPARSE) { im->vtrack = 1; upload_sparse(im, cb, 1); g_st_up[mode]++; if ((cb = vka_up_cur(cb))) vka_barrier(cb); return; }
    if (mode == ST_FILL) { upload_fill(im, t, cb); g_st_up[mode]++; if ((cb = vka_up_cur(cb))) vka_barrier(cb); return; }   // the copy before the draw or copy that reads it
    g_st_up[ST_ZERO]++;
    VkImageSubresourceRange rg = {im->aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    if (im->f.kind >= 3) { VkClearDepthStencilValue z = {0, 0}; vk.vkCmdClearDepthStencilImage(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &rg); }
    else if (!compressed(&im->f)) { VkClearColorValue z = {{0}}; vk.vkCmdClearColorImage(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &rg); }
    else if (t->mem) { im->from_mem = 1; upload_fill(im, t, cb); cb = vka_up_cur(cb); }   // a compressed texture with no data yet: its storage (zeros) is a valid block pattern; Vulkan cannot clear it
    if (cb) vka_barrier(cb);
}

static void img_evict_locked(vka_img *im) {
    if (!im) return;
    redirty_ids(im);
    map_del_im(im);
    im->refs = 1;
    unref_locked(im);
}
// The texture cache's limit (vka_texlimit.h): measured from the device every 60 frames (15 under memory pressure), or DM_VK_IMG_LIMIT_MB. Images over it are evicted least recently
// used first, never one used in this frame or the last, and never one of the working set (the scene's own images, which evicting only makes the next frames upload again); a working
// set larger than the limit stays (logged), as uploading it again every frame costs far more than the memory
static uint64_t g_img_lim, g_lim_frame, g_prune_dry, g_img_ws;   // g_img_ws: the working set at the last limit update (vktl_in ws_bytes)
static vktl_psi g_psi;   // the pressure policy across updates (vktl_psi_update: hysteresis, so a spike does not flap the limit)
static _Atomic int g_psi_pub;   // g_psi.pressed as of the last limit update, for readers without g_tmu (vka_tex_join_mem)
static uint64_t meminfo_kb(const char *buf, const char *key) { const char *p = strstr(buf, key); return p ? strtoull(p + strlen(key), NULL, 10) : 0; }
// /proc/pressure/memory: the share of the last 10 s that some (full: every) task stalled on memory, in percent (-1 = not known). Android's lmkd decides by these, not by MemAvailable
static void psi_read(double *some, double *full) {   // either may be NULL
    if (some) *some = -1;
    if (full) *full = -1;
    int fd = open("/proc/pressure/memory", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    char b[256]; ssize_t n = read(fd, b, sizeof b - 1); close(fd);
    if (n <= 0) return;
    b[n] = 0;
    double sv = vktl_psi_field(b, VKTL_PSI_SOME), fv = vktl_psi_field(b, VKTL_PSI_FULL);
    if (some && sv >= 0.0) *some = sv;
    if (full && fv >= 0.0) *full = fv;
}
// The bytes of the images used in the last VKTL_WS_FRAMES frames: what the scene is drawing with, which evicting only makes it upload them again (vktl_pressure_limit)
static uint64_t img_ws_bytes(uint64_t cur_frame) {   // caller holds g_tmu
    if (!cur_frame) return 0;
    uint64_t ws = 0;
    for (int i = 0; i < g_nlive; i++) {
        const vka_img *im = g_live[i];
        if (im->last_frame && cur_frame >= im->last_frame && cur_frame - im->last_frame <= VKTL_WS_FRAMES) ws += im->bytes;
    }
    return ws;
}
// The `image cache pressure` line (DM_VK_MEMLOG img=<seconds>, 0 = off): the numbers the eviction policy decides on, and what it has cost so far. The `ctl stats` line prints the same
// state on demand, so a run needs this only to see it over time
static void img_diag(const vktl_in *in, uint64_t lim, uint64_t imgs, const vktl_cfg *c, int pressed) {   // caller holds g_tmu
    double secs = VKA_ENV_OPT("DM_VK_MEMLOG", "img", 0.0);
    if (secs <= 0) return;
    static uint64_t next; static uint64_t last_n, last_b, last_en, last_eb;
    uint64_t now = now_ns();
    if (now < next) return;
    next = now + (uint64_t)(secs * 1e9);
    double full = -1; if (c->psi) { double some = in->psi_some10; psi_read(&some, &full); }
    VLOG("image cache pressure: limit %.0f MiB, images %.0f MiB (working set %.0f MiB in %d frames), MemAvailable %.0f MiB of %.0f MiB (reserve %.0f), PSI some avg10 %.1f %% / full %.1f %%; %s; since the last line made %llu images (%.0f MiB), evicted %llu (%.0f MiB); GPU-written: evicted %llu (%.0f MiB) since start, drawn once and kept at the last pressed prune %d (%.0f MiB)",
         lim / 1048576.0, imgs / 1048576.0, in->ws_bytes / 1048576.0, VKTL_WS_FRAMES, in->mem_avail / 1048576.0, in->mem_total / 1048576.0, vktl_reserve(in->mem_total, c, pressed) / 1048576.0,
         in->psi_some10 < 0 ? 0 : in->psi_some10, full < 0 ? 0 : full, !c->psi ? "pressure term off (DM_VK_IMG_PSI=0)" : pressed ? "under memory pressure: an eighth of RAM reserved, what is not the working set given back from the shrink mark" : "no memory pressure: the RAM rule",
         (unsigned long long)(g_img_made_n - last_n), (g_img_made_b - last_b) / 1048576.0, (unsigned long long)(g_img_evict_n - last_en), (g_img_evict_b - last_eb) / 1048576.0,
         (unsigned long long)g_gpu_ev_n, g_gpu_ev_b / 1048576.0, g_gpu_once_n, g_gpu_once_b / 1048576.0);
    last_n = g_img_made_n; last_b = g_img_made_b; last_en = g_img_evict_n; last_eb = g_img_evict_b;
}
void vka_tex_cache_stats(char *b, size_t n) {   // the `ctl stats` line's texture-cache state (vka_ctl.c): the same numbers as img_diag, plus the counters since start
    vktl_cfg c = img_cfg();
    pthread_mutex_lock(&g_tmu);
    vktl_in in = {.img_bytes = g_img_bytes + vka_imem_zbytes(), .ws_bytes = g_img_ws};
    int fd = open("/proc/meminfo", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) { char buf[2048]; ssize_t r = read(fd, buf, sizeof buf - 1); close(fd);
                   if (r > 0) { buf[r] = 0; in.mem_total = meminfo_kb(buf, "MemTotal:") << 10; in.mem_avail = meminfo_kb(buf, "MemAvailable:") << 10; } }
    double full = -1; if (c.psi) psi_read(&in.psi_some10, &full);
    int pressed = g_psi.pressed;
    snprintf(b, n, "texture cache: limit %.0f MiB, images %.0f MiB in %d (working set %.0f MiB), MemAvailable %.0f of %.0f MiB (reserve %.0f, %s), PSI some avg10 %.1f %% / full %.1f %% (%s); made %llu images (%.0f MiB), evicted %llu (%.0f MiB); GPU-written evicted %llu (%.0f MiB), drawn once kept %d (%.0f MiB)",
             g_img_lim / 1048576.0, in.img_bytes / 1048576.0, g_nlive, g_img_ws / 1048576.0, in.mem_avail / 1048576.0, in.mem_total / 1048576.0,
             vktl_reserve(in.mem_total, &c, pressed) / 1048576.0, c.mb > 0 ? "DM_VK_IMG_RESERVE_MB" : !c.psi ? "an eighth: no pressure term" : pressed ? "an eighth: under pressure" : "a 32nd: no pressure",
             in.psi_some10 < 0 ? 0 : in.psi_some10, full < 0 ? 0 : full, c.psi == 0 ? "pressure term off" : pressed ? "pressed" : "the RAM rule",
             (unsigned long long)g_img_made_n, g_img_made_b / 1048576.0, (unsigned long long)g_img_evict_n, g_img_evict_b / 1048576.0,
             (unsigned long long)g_gpu_ev_n, g_gpu_ev_b / 1048576.0, g_gpu_once_n, g_gpu_once_b / 1048576.0);
    pthread_mutex_unlock(&g_tmu);
}
// The memory a pool join may count on (vka_mem.c join_cap, vka_place.h vkp_join_cap_auto): MemAvailable (*avail), the RAM reserve the texture cache keeps out of it
// (*reserve: vktl_reserve under its switches and pressure state, so a join does not take what the cache leaves for the game and the system), and whether memory is under
// pressure as the cache reads it (*pressed: /proc/pressure/memory some avg10 at or past its hold mark now, or its policy pressed at the last limit update; DM_VK_IMG_PSI=0
// has no pressure term here either). Any thread, without g_tmu; reads /proc, so the caller keeps the answer a while (join_cap: 500 ms)
void vka_tex_join_mem(uint64_t *avail, uint64_t *reserve, int *pressed) {
    vktl_cfg c = img_cfg();
    uint64_t total = 0, av = 0;
    int fd = open("/proc/meminfo", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) { char buf[2048]; ssize_t n = read(fd, buf, sizeof buf - 1); close(fd);
                   if (n > 0) { buf[n] = 0; total = meminfo_kb(buf, "MemTotal:") << 10; av = meminfo_kb(buf, "MemAvailable:") << 10; } }
    double some = -1; if (c.psi) psi_read(&some, NULL);
    int p = c.psi && ((some >= 0 && some >= c.hold) || atomic_load_explicit(&g_psi_pub, memory_order_relaxed));
    *avail = av; *reserve = vktl_reserve(total, &c, p); *pressed = p;
}
static void img_limit_update(uint64_t cur_frame) {   // caller holds g_tmu
    vktl_cfg cfg = img_cfg();
    int env = VKA_ENV("DM_VK_IMG_LIMIT_MB", 0);
    g_img_pinned = env > 0;
    if (g_img_lim && cur_frame < g_lim_frame + (g_psi.pressed ? 15 : 60)) return;
    g_lim_frame = cur_frame;
    uint64_t imgs = g_img_bytes + vka_imem_zbytes();
    vktl_in in = {.img_bytes = imgs, .psi_some10 = -1};
    if (env <= 0) {
        int fd = open("/proc/meminfo", O_RDONLY | O_CLOEXEC);
        if (fd >= 0) { char buf[2048]; ssize_t n = read(fd, buf, sizeof buf - 1); close(fd);
                       if (n > 0) { buf[n] = 0; in.mem_total = meminfo_kb(buf, "MemTotal:") << 10; in.mem_avail = meminfo_kb(buf, "MemAvailable:") << 10; } }
        // Memory pressure (vktl_pressure_limit): /proc/pressure/memory, read before the limit so the reserve rule and the pressure term decide on the same state
        if (cfg.psi) psi_read(&in.psi_some10, NULL);
        uint32_t heap = V.local_type < V.memp.memoryTypeCount ? V.memp.memoryTypes[V.local_type].heapIndex : 0;
        if (heap < V.memp.memoryHeapCount) in.heap_size = V.memp.memoryHeaps[heap].size;
        static PFN_vkGetPhysicalDeviceMemoryProperties2 gmp2;
        if (V.mem_budget && !gmp2) gmp2 = (PFN_vkGetPhysicalDeviceMemoryProperties2)vk.vkGetInstanceProcAddr(V.inst, "vkGetPhysicalDeviceMemoryProperties2");
        if (V.mem_budget && gmp2 && heap < VK_MAX_MEMORY_HEAPS) {
            VkPhysicalDeviceMemoryBudgetPropertiesEXT bp = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
            VkPhysicalDeviceMemoryProperties2 mp = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &bp};
            gmp2(V.pd, &mp); in.heap_budget = bp.heapBudget[heap]; in.heap_usage = bp.heapUsage[heap];
        }
        in.ws_bytes = img_ws_bytes(cur_frame);
    }
    if (env > 0) g_psi.pressed = 0;   // (DM_VK_IMG_LIMIT_MB replaces the limit: pressure is not measured, so its state must not stay pressed: 15-frame updates, no margin)
    int was = g_psi.pressed, pressed = env <= 0 ? vktl_psi_update(&g_psi, &cfg, in.psi_some10, in.mem_total, in.mem_avail) : 0;
    uint64_t lim = env > 0 ? (uint64_t)env << 20 : vktl_limit(&in, &cfg, pressed), old = g_img_lim;
    // The state vktl_pressure_limit gives RAM back in, and so the one vktl_evictable may take a GPU-written image in: the policy's own shrink mark, not a literal. With the
    // pressure term off there is no such state, so the gate stays shut, as the build before this rule had it
    g_psi_shrink = env <= 0 && cfg.psi == 1 && pressed && in.psi_some10 >= cfg.shrink;
    atomic_store_explicit(&g_psi_pub, pressed, memory_order_relaxed);
    if (pressed != was) {
        static _Atomic int np;
        if (atomic_fetch_add(&np, 1) < 32) VLOG("image cache: memory pressure %.1f %% (some avg10): %s, limit %llu MiB, images %.0f MiB (working set %.0f MiB, MemAvailable %.0f MiB, reserve %.0f MiB)", in.psi_some10 < 0 ? 0 : in.psi_some10,
                                                 pressed ? (in.psi_some10 >= cfg.shrink ? "shrinking" : "holding") : "eased, the RAM rule again", (unsigned long long)(lim >> 20), imgs / 1048576.0,
                                                 in.ws_bytes / 1048576.0, in.mem_avail / 1048576.0, vktl_reserve(in.mem_total, &cfg, pressed) / 1048576.0);
    }
    g_img_lim = lim; g_img_ws = in.ws_bytes;
    uint64_t d = lim > old ? lim - old : old - lim;
    static _Atomic int nl;
    if ((!old || d >= 512 * VKTL_MIB) && atomic_fetch_add(&nl, 1) < 16) {
        if (env > 0) VLOG("image cache limit %llu MiB (DM_VK_IMG_LIMIT_MB; images %.0f MiB)", (unsigned long long)(lim >> 20), imgs / 1048576.0);
        else VLOG("image cache limit %llu MiB: images %.0f MiB, MemTotal %.0f MiB, MemAvailable %.0f MiB (reserve %.0f), image heap %.0f MiB, budget %.0f MiB, usage %.0f MiB%s",
                  (unsigned long long)(lim >> 20), imgs / 1048576.0, in.mem_total / 1048576.0, in.mem_avail / 1048576.0, vktl_reserve(in.mem_total, &cfg, pressed) / 1048576.0,
                  in.heap_size / 1048576.0, in.heap_budget / 1048576.0, in.heap_usage / 1048576.0, V.mem_budget ? "" : " (no VK_EXT_memory_budget)");
    }
    img_diag(&in, lim, imgs, &cfg, pressed);
}
typedef struct { vka_img *im; uint64_t last; int gpu; } prune_ent;
static int prune_cmp(const void *a, const void *b) { const prune_ent *x = a, *y = b; return vktl_order(x->gpu, x->last, y->gpu, y->last); }
static void img_dead_sweep_locked(uint64_t cur_frame);   // PEANUTS: dead GPU-written images (below mtl_tex_release)
static void vka_tex_prune_locked(void) {
    uint64_t cur_frame = vka_frame();
    if (!cur_frame) return;
    img_dead_sweep_locked(cur_frame);   // PEANUTS: before the limit: dead render targets go whatever the cache's size
    vktl_cfg cfg = img_cfg();
    img_limit_update(cur_frame);
    int pressed = g_psi.pressed;
    uint64_t limit_bytes = g_img_lim, total_bytes = g_img_bytes + vka_imem_zbytes();
    // DM_VK_PRUNE_MS=<ms> (0, the default: all at once): the most replay-thread time a frame gives to evictions. A prune takes the cache from its limit down a sixteenth,
    // about 900 images in Mario Kart World at a 2300 MiB limit, and that took 0.8-1.2 s in one frame on Turnip (Adreno 740; each race lap met one). With a budget the
    // evictions go on in the next frames (g_prune_more) until the target is reached; the cache is over its limit by what was made meanwhile
    static uint64_t prune_frame, prune_ns; static int g_prune_more;
    uint64_t budget_ns = (uint64_t)VKA_ENV("DM_VK_PRUNE_MS", 0) * 1000000ull, t_prune = 0;
    if (!budget_ns) g_prune_more = 0;
    if (!vktl_prune_due(total_bytes, limit_bytes, vktl_target(limit_bytes, g_img_ws, &cfg, pressed), g_prune_more)) { g_prune_more = 0; return; }
    if (g_prune_dry == cur_frame) return;   // (dry: this frame had nothing to evict; a miss after it finds nothing new)
    if (budget_ns) {
        if (prune_frame != cur_frame) { prune_frame = cur_frame; prune_ns = 0; }
        if (prune_ns >= budget_ns) return;
        t_prune = now_ns();
    }
    static prune_ent *c; static int ccap; int nc = 0;
    if (ccap < g_nlive) { ccap = g_nlive + 256; c = realloc(c, (size_t)ccap * sizeof *c); }
    uint64_t done_fence = vka_done(); int video = dm_movie_playing();
    // A texture a shader reads only through the pool (a bindless handle from a record in a storage buffer: Ocarina of Time's lightmaps) is never bound by a draw,
    // so its last_frame does not move: evicting it rewrote its slot (redirty_ids), write_tex made it again at the next submission, and the cache evicted and
    // remade thousands of images a second (Turnip under 1 fps, a crash in Qualcomm's driver). An image a live pool slot names is in use: it stays, and a working
    // set over the limit is kept (logged below). Only with DM_VK_EAGER_TEX=1 (default 0): without it no image is made for a slot alone, so nothing to keep
    int pool_keep = VKA_ENV("DM_VK_EAGER_TEX", 0), npool = 0;
    if (pool_keep)
        for (int id = 0; id < g_ntreg; id++) {   // PEANUTS(upstream-candidate)
            const treg_ent *te = treg_at(id);
            if (!te->t.serial || (te->t.pool && te->pgen && nvn_pool_live(te->t.pool, NULL, NULL) != te->pgen)) continue;   // (a finalized pool's slot has the null view: treg_dead)
            smap_ent *se = map_get(te->t.serial);
            if (se && se->im && se->im->pool_frame != cur_frame) { se->im->pool_frame = cur_frame; npool++; }
        }
    uint64_t gpu_kept = 0, once_b = 0; int ngpu_kept = 0, once_n = 0, guard = gpu_once_guard();
    // The shipped pressure policy (DM_VK_IMG_PSI=1) also keeps the working set out of the candidates: the target is never under it, but the array order is the LRU order and
    // a GPU-only image is protected for 120 frames, so the oldest candidate can be one the scene used 3 frames ago (and g_img_ws is up to 60 frames stale). With the pressure
    // term off (DM_VK_IMG_PSI=0) there is none of that: the cache is the build before this rule. A pinned limit replaces the rule, and this guard with it
    int pinned = g_img_pinned > 0;
    for (int i = 0; i < g_nlive; i++) {
        vka_img *im = g_live[i];
        if (pool_keep && im->pool_frame == cur_frame) continue;
        if (im->nkids) continue;   // (a level child's parent: its children see its image)
        if (vktl_skip_ws(&cfg, pinned, cur_frame, im->last_frame)) continue;
        // PEANUTS(upstream-candidate): + rw_pend + cpu_dirty: a texture the game only writes (WriteTexels, no draw for two frames) has region writes or a whole redo upload queued
        // that hold/need the image; evicted, it was freed at once and the next prepare copied into, and released, whatever had taken its memory since (vka.h rw_pend; found after DM_RES_SCALE's first device run)
        // PEANUTS: a GPU-written image goes through the pressure door only if the game redraws it (gpu_allow); one the door would take but drawn once is counted
        int hold = im->holds + (int)im->rw_pend + im->cpu_dirty, vid = im->is_video && video, fen = im->last_fence && done_fence < im->last_fence;
        if (vktl_evictable(cur_frame, im->last_frame, hold, im->gpu_owned, vid, fen, im->gpu_owned && gpu_allow(im, guard)))
            c[nc++] = (prune_ent){im, im->last_frame, im->gpu_owned != 0};
        else if (im->gpu_owned) {
            gpu_kept += im->bytes; ngpu_kept++;
            if (g_psi_shrink && vktl_evictable(cur_frame, im->last_frame, hold, 1, vid, fen, 1)) { once_b += im->bytes; once_n++; }
        }
    }
    if (g_psi_shrink) {   // PEANUTS: what the guard kept at this pressed prune (the ctl stats and DM_VK_MEMLOG img lines)
        g_gpu_once_n = once_n; g_gpu_once_b = once_b;
        static _Atomic int nk;
        if (once_n && atomic_fetch_add(&nk, 1) < 8) VLOG("image cache: under memory pressure, %d GPU-written images the game drew once (%.1f MiB) kept: made again they would come back empty (DM_VK_IMG_GPU_ONCE)", once_n, once_b / 1048576.0);
    }
    qsort(c, (size_t)nc, sizeof *c, prune_cmp);
    uint64_t target = vktl_target(limit_bytes, g_img_ws, &cfg, pressed), bytes_freed = 0; int pruned = 0;
    // An eviction is whole images, so one of them can cross what the target respects: refused when what would be left is under what the policy keeps. A zero-shared image
    // (im->bytes 0, its bytes the shared allocation's, counted once in total_bytes and released with the last image of its create info) is not predicted here: it is never
    // in the working set either (that exclusion ran above), and the working set is what this guard protects. The prerequisite is vktl_sub's: a lone image is the whole cache
    uint64_t last_age = 0;
    int cut = 0;
    for (int k = 0; k < nc && total_bytes > target; k++) {
        if (budget_ns && vktl_budget_spent(budget_ns, k, prune_ns + (now_ns() - t_prune))) { cut = 1; break; }
        if (vktl_guard_ws(&cfg, pinned, total_bytes, (uint64_t)c[k].im->bytes, g_img_ws)) continue;
        uint64_t before = g_img_bytes + vka_imem_zbytes();
        if (c[k].gpu) {   // (only under hard memory pressure: the image comes back empty, so say so)
            static _Atomic int ng;
            if (atomic_fetch_add(&ng, 1) < 8) VRED("image cache: GPU-written image serial %llu %ux%u format %#x evicted under memory pressure: it is made again empty when the game uses it",
                                                   (unsigned long long)c[k].im->serial, c[k].im->w, c[k].im->h, c[k].im->d.format);
        }
        img_evict_locked(c[k].im);
        uint64_t after = g_img_bytes + vka_imem_zbytes(), b = before > after ? before - after : 0;
        if (c[k].gpu) { g_gpu_ev_n++; g_gpu_ev_b += b; }   // PEANUTS
        pruned++; bytes_freed += b; total_bytes = after; last_age = cur_frame - c[k].last;   // (skipped candidates break the array's order: not c[pruned - 1])
    }
    if (budget_ns) { prune_ns += now_ns() - t_prune; g_prune_more = cut; }
    g_img_evict_n += (uint64_t)pruned; g_img_evict_b += bytes_freed;
    if (pruned) {
        static _Atomic int n; static int was_cut;   // (a prune spread over frames is one line, its first)
        int quiet = was_cut; was_cut = cut;
        if (!quiet && atomic_fetch_add(&n, 1) < 128)
            VLOG("image cache pruned: evicted %d images unused for %llu+ frames (%.1f MiB freed, %d live remaining, %.1f MiB, limit %.0f MiB)%s",
                 pruned, (unsigned long long)last_age, bytes_freed / 1048576.0, g_nlive, total_bytes / 1048576.0, limit_bytes / 1048576.0,
                 cut ? "; the frame's budget is spent, the rest in the next frames (DM_VK_PRUNE_MS)" : "");
    }
    if (total_bytes > limit_bytes && !cut) {   // what is left is in use: kept over the limit (logged when the excess first appears and each time it grows by 256 MiB)
        g_prune_dry = cur_frame;
        static uint64_t logged; static _Atomic int n;
        if (total_bytes >= logged + 256 * VKTL_MIB && atomic_fetch_add(&n, 1) < 8) {
            logged = total_bytes;
            VLOG("image cache over its limit: %.0f MiB of images, limit %.0f MiB; the rest was used in the last %d frames, is held, is named by a texture pool slot (%d images) or is GPU-written (%d images, %.0f MiB: its content cannot be uploaded again), so it stays",
                 total_bytes / 1048576.0, limit_bytes / 1048576.0, VKTL_KEEP_FRAMES, npool, ngpu_kept, gpu_kept / 1048576.0);
        }
    }
}

#include "vka_resscale.inc"   // PEANUTS: resolution scale (DM_RES_SCALE)

// ---------- Level children ----------
// On the Switch textures over the same pool memory are one storage. A texture whose storage is levels k.. of a live image's (nvn_tex_level_of: the same format and the same
// layout level by level) is a child of that image: par's VkImage seen from level k, not an image of its own. Mario Tennis Fever draws its far shadows through a 3584x3584 depth
// texture over level 1 of its 7168x7168 shadow map and samples the map: made an image of its own, the far shadows never reached the map (a tree's shadow half drawn).
// The parent is looked for where its level k would put it (nvn_tex_parent_off, k 1-4), among the live images of that storage address. Only a parent made first, of one layer and
// one sample, not sparse, soft, zero-shared, video or a child itself; it is not evicted while it has children and neither is remade (img_storage_upgrade). Caller holds g_tmu
static vka_img *level_child(const tex_t *t, const vka_fmt *f) {
    if (!t->mem || t->d.target != NVN_TEXTURE_TARGET_2D) return NULL;
    uint32_t cn = t->d.levels ? t->d.levels : 1;
    for (unsigned k = 1; k <= 4; k++) {
        uint64_t off = nvn_tex_parent_off(&t->d, k);
        if (!off || off > (uintptr_t)t->mem) continue;
        const uint8_t *pm = t->mem - off; int lk; unsigned kk = 0;
        for (vka_img *p = live_first(pm, &lk); p; p = live_next(p, pm, &lk)) {
            if (p->par || p->base || p->rs || p->soft || p->m.z || p->is_video || p->pdead || img_pool_dead(p) || p->f.vk != f->vk || p->layers != 1 || p->samples != 1 ||
                k + cn > p->levels || !nvn_tex_level_of(&p->d, &t->d, off, &kk) || kk != k) continue;
            vka_img *c = calloc(1, sizeof *c);
            if (!c) return NULL;
            c->serial = t->serial; c->mem = t->mem; c->d = t->d; c->L = t->L;
            c->img = p->img; c->f = p->f; c->usage = p->usage; c->aspect = p->aspect; c->cflags = p->cflags; c->nvf = p->nvf; memcpy(c->vf, p->vf, sizeof c->vf); c->fl = p->fl;
            c->w = p->w; c->h = p->h; c->depth = p->depth; c->layers = p->layers; c->levels = p->levels; c->samples = p->samples;
            c->refs = 1; c->inited = 1; c->gpu_owned = p->gpu_owned; c->mode = p->mode; c->pool = p->pool; c->pgen = p->pgen; c->pfin = p->pfin;
            c->par = p; c->lvk = k; p->refs++; p->nkids++;
            static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16)
                VLOG("texture serial %llu %ux%u format %#x (%u levels) over level %u of serial %llu's storage (%ux%u, %u levels): that level of its image, not an image of its own",
                     (unsigned long long)t->serial, t->d.width, t->d.height, t->d.format, cn, k, (unsigned long long)p->serial, p->w, p->h, p->levels);
            return c;
        }
    }
    return NULL;
}

vka_img *vka_tex_get_src(const tex_t *t, VkCommandBuffer cb) {   // PEANUTS: vka_tex_get for a copy source (g_first_copy_src: storage_mode's tex_dirty_upload tracking)
    int prev = g_first_copy_src; g_first_copy_src = 1;
    vka_img *im = vka_tex_get(t, cb);
    g_first_copy_src = prev;
    return im;
}
// PEANUTS begin: GL interop (hle_nvn.c, vka_gl.c). An NVN texture made from a GL texture has no storage: its image is the GL texture's AHardwareBuffer, imported (dedicated memory),
// which GL draws into and the replay samples. Its content is GL's: img_first_use neither clears nor uploads it, and it is the GPU's (gpu_owned). NULL for any other texture
// Known gap: VK_EXT_queue_family_foreign is enabled with the import, but no queue family ownership transfer is recorded: no acquire from VK_QUEUE_FAMILY_FOREIGN_EXT before the
// replay samples what GL drew, and no release back before GL draws again. Ordering comes from the CPU waits on the fences (nvnQueueWaitSync, glWaitSync); the buffer is linear
// (CPU_READ_RARELY), which Adreno's GL and Vulkan drivers (Turnip, Qualcomm's) read alike without one. A driver that keeps metadata or caches per queue family would need the barriers
#include <android/hardware_buffer.h>
static vka_img *img_create_gl(const tex_t *t, const vka_fmt *f) {
    if (t->mem || !V.gl_ahb) return NULL;
    AHardwareBuffer *ahb = vka_gl_ahb(t->serial);
    if (!ahb) return NULL;
    static PFN_vkGetAndroidHardwareBufferPropertiesANDROID gp;
    if (!gp) gp = (PFN_vkGetAndroidHardwareBufferPropertiesANDROID)vk.vkGetDeviceProcAddr(V.dev, "vkGetAndroidHardwareBufferPropertiesANDROID");
    vka_img *im = calloc(1, sizeof *im);
    im->serial = t->serial; im->d = t->d; im->L = t->L; im->f = *f; im->refs = 1; im->last_frame = vka_frame(); im->last_fence = vka_fence_last();
    im->w = t->d.width ? t->d.width : 1; im->h = t->d.height ? t->d.height : 1; im->depth = im->layers = im->levels = im->samples = 1; im->aspect = aspect_of(f->kind);
    im->usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkExternalMemoryImageCreateInfo ei = {VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, NULL, VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID};
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = &ei, .imageType = VK_IMAGE_TYPE_2D, .format = f->vk, .extent = {im->w, im->h, 1}, .mipLevels = 1, .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = im->usage, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    VkAndroidHardwareBufferPropertiesANDROID hp = {VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID};
    VkResult r = gp ? gp(V.dev, ahb, &hp) : VK_ERROR_EXTENSION_NOT_PRESENT;
    uint32_t mt = UINT32_MAX;
    if (!r) { mt = vka_mem_type(hp.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0); if (mt == UINT32_MAX) mt = vka_mem_type(hp.memoryTypeBits, 0, 0); if (mt == UINT32_MAX) r = VK_ERROR_FORMAT_NOT_SUPPORTED; }
    if (!r) r = vk.vkCreateImage(V.dev, &ci, NULL, &im->img);
    VkImportAndroidHardwareBufferInfoANDROID ii = {VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID, NULL, ahb};
    VkMemoryDedicatedAllocateInfo di = {VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, &ii, im->img, VK_NULL_HANDLE};
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &di, hp.allocationSize, mt};
    if (!r) r = vk.vkAllocateMemory(V.dev, &ai, NULL, &im->m.dm);   // (m.size 0, no block: vka_imem_free frees it uncounted; the import holds its own reference to the buffer)
    if (!r) r = vk.vkBindImageMemory(V.dev, im->img, im->m.dm, 0);
    AHardwareBuffer_release(ahb);
    if (r) {
        VRED("GL texture's image, serial %llu %ux%u VkFormat %d: AHardwareBuffer import %d: NVN shows nothing of it", (unsigned long long)t->serial, im->w, im->h, f->vk, r);
        if (im->img) vk.vkDestroyImage(V.dev, im->img, NULL);
        if (im->m.dm) vk.vkFreeMemory(V.dev, im->m.dm, NULL);
        free(im); return NULL;
    }
    im->gl_ahb = 1; im->gpu_owned = 1;
    VLOG("GL texture's image: serial %llu %ux%u VkFormat %d imported from its AHardwareBuffer (%llu bytes, memory type %u)", (unsigned long long)t->serial, im->w, im->h, f->vk, (unsigned long long)hp.allocationSize, mt);
    return im;
}
// PEANUTS end
vka_img *vka_tex_get(const tex_t *t, VkCommandBuffer cb) {
    if (!t || !t->serial || !vka_ok()) return NULL;
    pthread_mutex_lock(&g_tmu);
    smap_ent *e = map_get(t->serial);
    if (e) {
        vka_img *im = e->im;
        if (im) { im->last_frame = vka_frame(); im->last_fence = vka_fence_last(); }
        uint64_t vep = im && !im->is_video && im->mem ? dm_codec_video_epoch() : 0;
        if (vep && im->vep != vep) {   // (checked again only after a video pool came or went: "Live images" above)
            uint32_t vs = 0; im->vep = vep;
            if (dm_codec_is_video_mem(im->mem, im->L.size, &vs)) {
                im->is_video = 1;
                im->d.flags |= NVN_TEXTURE_FLAGS_LINEAR;
                if (!im->d.stride) im->d.stride = vs ? vs : 7680;
                im->track = 1;
                im->gpu_owned = 0;
                for (int id = 0; id < g_ntreg; id++) {   // PEANUTS(upstream-candidate)
                    treg_ent *te = treg_at(id);
                    if (te->t.serial == t->serial) {
                        te->t.d.flags |= NVN_TEXTURE_FLAGS_LINEAR;
                        if (!te->t.d.stride) te->t.d.stride = im->d.stride;
                    }
                }
                VLOG("texture serial %llu: late video pool detection, marked linear (stride %u)", (unsigned long long)im->serial, im->d.stride);
            }
        }
        pthread_mutex_unlock(&g_tmu);
        return im;
    }
    tex_t t_mod = *t;
    uint32_t vs = 0;
    if (dm_codec_is_video_mem(t->mem, t->L.size, &vs)) {
        t_mod.d.flags |= NVN_TEXTURE_FLAGS_LINEAR;
        if (!t_mod.d.stride) t_mod.d.stride = vs ? vs : 7680;
        t = &t_mod;
    }
    vka_fmt f; vka_img *im = NULL; int throttle = 0;
    if (vka_fmt_of(t->d.format, &f)) {
        // An image whose pool was finalized (img_pool_dead) holds that pool's content. One the GPU drew is taken over by a new texture of the same storage and shape (the GPU
        // draws it again, and a large depth buffer is not made twice), but not one whose content came from the storage: the new pool's storage is the new texture's content,
        // and its pages were never protected for that image, so its tracking would not see the CPU's writes there and it kept the old pool's texels (tiles of the scene
        // before; peanuts-docs/reference/nvn-objects.md "An image of a finalized pool taken over with its old content")
        int lk; for (vka_img *o = t->mem ? live_first(t->mem, &lk) : NULL; o && !im; o = live_next(o, t->mem, &lk)) if (same_shape(o, t, &f, 1) && !(o->base && sparse_gpu(t, &f)) && (!img_pool_dead(o) || o->gpu_owned)) {
            im = o; if (im->linger) linger_take(im); else im->refs++;   // PEANUTS: a lingering image's reference becomes this texture's (linger_keep)
            int revived = im->pdead;
            if (revived) {
                im->pdead = 0; im->track = (im->mode == ST_TRACK);
                im->serial = t->serial;
            }
            if (t->pool && (im->pool != t->pool || revived)) { uint64_t fin = nvn_pool_fin(), g = nvn_pool_live(t->pool, NULL, NULL); if (g) { im->pool = t->pool; im->pfin = fin; im->pgen = g; } } }
        if (!im) im = level_child(t, &f);   // (a texture over mip levels of a live image: that image)
        if (im && !im->par) big_share(im, t);   // (another texture object of the same storage and shape: DM_VK_BIGIMG_MB diagnostic)
        uint32_t vmin = 0, base = sparse_sampled(t, &f) ? sparse_base(t->pool, t->mem, &t->d, &t->L, &vmin) : 0;
        int mode = 0, tf_new = 0;
        int soft = 0;
        uint64_t t_new = 0;
        if (!im && t->mem && VKA_ENV("DM_VK_SHARE_MISS", 0)) {   // PEANUTS: DM_VK_SHARE_MISS=1 (diagnostic): a new image although a live one is at the same storage, and why
            static struct { VkFormat a, b; uint32_t aw, bw; } seen[64]; static int ns;   // (under g_tmu)
            int lk2; for (vka_img *o = live_first(t->mem, &lk2); o; o = live_next(o, t->mem, &lk2)) {
                int k = 0; while (k < ns && !(seen[k].a == o->f.vk && seen[k].b == f.vk && seen[k].aw == o->d.width && seen[k].bw == t->d.width)) k++;
                if (k < ns) continue;
                if (ns < 64) { seen[ns].a = o->f.vk; seen[ns].b = f.vk; seen[ns].aw = o->d.width; seen[ns++].bw = t->d.width; }
                uint64_t vka_frame(void);
                VLOG("share miss: frame %llu mem %#llx: live image serial %llu VkFormat %d (bpb %u kind %d) target %d %ux%ux%u levels %u samples %u%s%s; new texture serial %llu VkFormat %d (bpb %u kind %d) target %d %ux%ux%u levels %u samples %u",
                     (unsigned long long)vka_frame(), (unsigned long long)t->mem, (unsigned long long)o->serial, o->f.vk, o->f.bpb, o->f.kind, o->d.target, o->d.width, o->d.height, o->d.depth, o->d.levels, o->d.samples,
                     o->gpu_owned ? " gpu-drawn" : "", img_pool_dead(o) ? " pool-dead" : "",
                     (unsigned long long)t->serial, f.vk, f.bpb, f.kind, t->d.target, t->d.width, t->d.height, t->d.depth, t->d.levels, t->d.samples);
            }
        }
        if (!im) {
            t_new = now_ns();
            linger_prune_locked();   // PEANUTS: lingering images past their frames go (linger_keep)
            vka_tex_prune_locked();
            int cw = cpuw_take(t->serial, 0), tfcw = vksm_del(&g_tfcpuw, t->serial);   // (tfcw: the follow rule's flush mark put it in g_cpuw)
            mode = first_mode(t, &f, cw, tfcw);
            tf_new = mode == ST_TRACK && g_tf_rule;   // (the rule alone tracks it: vka_tf_takes)
            soft = !base && soft_want(t, &f, mode);
            g_zwant = mode == ST_ZERO && !(t->d.flags & NVN_TEXTURE_FLAGS_IMAGE);   // (size: vkz_candidate)
            im = img_create_gl(t, &f);   // PEANUTS: GL interop
            if (!im) im = img_create(t, &f, soft ? soft_levels(d_levels_of(t)) : base);
            g_zwant = 0;
            if (im && soft) soft_note(im, t);   // (a soft texture: from level 1, "Soft textures" above)
        }
        if (im && !im->inited) {
            im->vmin = vmin;
            // PEANUTS begin: when a new CPU-filled compressed texture is created over guest pool memory whose storage overlaps an older
            // CPU-filled compressed image not used this frame (e.g. a streaming texture pool reusing memory without nvnTextureFinalize, which is
            // a no-op on Switch NVN), evict the overwritten zombie image now so it neither leaks VRAM until LMK nor keeps mprotect/re-upload
            // tracking alive over the new texture's pages. redirty_ids() ensures any future use recreates it transparently.
            if (compressed(&im->f) && (mode == ST_TRACK || mode == ST_FILL) && im->mem && !im->vpool && im->layers == 1) {
                uintptr_t a = (uintptr_t)im->mem, e = a + im->L.size;
                uint64_t cf = vka_frame();
                static uint64_t g_over_evict;
                for (int i = g_nlive - 1; i >= 0; i--) {
                    vka_img *o = g_live[i];
                    if (o->gpu_owned || !o->from_mem || !compressed(&o->f) || o->vpool || o->layers != 1 || o->is_video) continue;
                    if (o->nkids || o->par || o->holds || o->rw_pend || o->cpu_dirty || !o->mem) continue;
                    if (cf && o->last_frame >= cf) continue;
                    uintptr_t oa = (uintptr_t)o->mem, oe = oa + o->L.size;
                    if (oe <= a || oa >= e) continue;
                    img_evict_locked(o);
                    g_over_evict++;
                    if (g_over_evict <= 4 || !(g_over_evict & (g_over_evict - 1)))
                        VLOG("image cache: evicted %llu overwritten CPU-filled compressed texture(s) on storage reuse", (unsigned long long)g_over_evict);
                }
            }
            // PEANUTS end
            live_add(im);
            if (atomic_load_explicit(&vka_rb_track, memory_order_relaxed)) rb_created_locked(im);   // PEANUTS: texture readback: nothing of it is copied out before this batch is on the queue (vka_readback.inc)
            if (compressed(&im->f) && im->mem) { // PEANUTS (PR #167)
                int lk_bc; for (vka_img *o = live_first(im->mem, &lk_bc); o; o = live_next(o, im->mem, &lk_bc))
                    if (o->gpu_owned && bc_alias_match(o, im)) bc_sync_queue_locked(o);
            }
            big_note(im, t);
            if (tf_new) {   // texture follow: it follows its storage through the rule (the checks of the prepare's scan, vka_tf_reupload_ok)
                im->tf = 1; im->tf_key = (uint8_t)g_tf_rkey;
                if (g_tf_first) {
                    uint64_t k = g_tf_n[VKA_TF_FIRST]++; g_tf_n[VKA_TF_FIRST_EMPTY] += (uint64_t)g_tf_empty;
                    if (k < 8) VLOG("texture follow: serial %llu %ux%ux%u format %#x flags %#x: first use a %s, storage %s: tracked from its storage (%llu so far)", (unsigned long long)t->serial,
                                    t->d.width, t->d.height, t->d.depth, t->d.format, t->d.flags, g_first_copy_src ? "copy source" : "sample", g_tf_empty ? "all zero" : "with data", (unsigned long long)k + 1);
                }
            }
            // Its first content through the upload batch when cb is the replay's (vka_dev.c "Upload batches"): staging that retires on the batch's own completion
            VkCommandBuffer ucb = !ds_here(im, cb) && cb && cb == vka_rp_cb() ? vka_up_begin() : VK_NULL_HANDLE;
            img_first_use(im, t, ucb ? ucb : cb, mode);
            if (ucb) { vka_up_point(vka_up_cur(ucb)); vka_up_end(); }   // (an upload of many pieces, upload_mt, checks the batch budget only here)
            throttle = ucb != VK_NULL_HANDLE;
        }
        if (t_new) { atomic_fetch_add_explicit(&g_new_ns, now_ns() - t_new, memory_order_relaxed); atomic_fetch_add_explicit(&g_new_n, 1, memory_order_relaxed); }
    }
    if (im) { im->last_frame = vka_frame(); im->last_fence = vka_fence_last(); }
    map_put(t->serial, im);
    pthread_mutex_unlock(&g_tmu);
    if (throttle) vka_up_throttle();
    return im;
}
vka_img *vka_tex_acquire(uint64_t serial) {
    pthread_mutex_lock(&g_tmu); smap_ent *e = map_get(serial); vka_img *im = e ? e->im : NULL; if (im) { im->refs++; im->holds++; im->last_frame = vka_frame(); im->last_fence = vka_fence_last(); } pthread_mutex_unlock(&g_tmu); return im;
}
// PEANUTS(upstream-candidate) begin: the present's window texture: no pin when its serial has an image (the present thread takes it by serial, as before), else the live image
// over the same storage and shape that vka_tex_get would share (vka_presentpin.h). AO Tennis 2 draws each frame through a new texture object over the window texture's
// storage, so the window textures themselves never get an image of their own (the picture was black)
typedef struct { const tex_t *t; } pin_ctx;
static void *pin_search(void *c) {   // g_tmu held
    const tex_t *t = ((pin_ctx *)c)->t; vka_fmt f;
    if (!t->mem || !vka_fmt_of(t->d.format, &f)) return NULL;
    int lk; for (vka_img *o = live_first(t->mem, &lk); o; o = live_next(o, t->mem, &lk)) if (same_shape(o, t, &f, 0)) { o->refs++; o->holds++; o->last_frame = vka_frame(); o->last_fence = vka_fence_last(); return o; }
    return NULL;
}
vka_img *vka_tex_acquire_tex(const tex_t *t) {
    pin_ctx c = {t};
    pthread_mutex_lock(&g_tmu); smap_ent *e = map_get(t->serial); vka_img *im = vka_present_pin(e ? e->im : NULL, pin_search, &c); pthread_mutex_unlock(&g_tmu);
    return im;
}
// PEANUTS(upstream-candidate) end
// References to the live images (at most max), for the replayer's dumps; each dropped with vka_tex_drop. Returns how many were taken
int vka_tex_live_refs(vka_img **out, int max) {
    pthread_mutex_lock(&g_tmu); int n = 0;
    for (int i = 0; i < g_nlive && n < max; i++) { vka_img *im = g_live[i]; im->refs++; im->holds++; out[n++] = im; }
    pthread_mutex_unlock(&g_tmu); return n;
}
// (an image made by its holder, frame generation's outputs, starts with a reference and no hold: its last drop finds holds at 0)
void vka_tex_drop(vka_img *im) {
    if (!im) return;
    pthread_mutex_lock(&g_tmu);
    im_unhold_locked(im);
    unref_locked(im);
    pthread_mutex_unlock(&g_tmu);
}
vka_img *vka_tex_ref(vka_img *im) { if (im) { pthread_mutex_lock(&g_tmu); im->refs++; im->holds++; im->last_fence = vka_fence_last(); pthread_mutex_unlock(&g_tmu); } return im; }
static void wb_cancel_locked(vka_img *im);
static void rw_cancel_locked(vka_img *im, int drop_refs);   // PEANUTS(upstream-candidate): (below, with the region writes' queue)
void vka_tex_drop_pool(const void *pool) {
    if (!pool) return;
    pthread_mutex_lock(&g_tmu);
    int ndrop = 0;
    uint64_t bytes_dropped = 0;
    for (int i = 0; i < g_nlive; ) {
        vka_img *im = g_live[i];
        // PEANUTS: + !im->holds: an image a holder has (the present's and frame generation's rings keep the last window textures for three presents; a texel read, a
        // capture) is not given up here. The count forced below freed it at its fence while the holder still had the pointer, and the holder's vka_tex_drop then
        // ran on freed memory (or on the image that had taken it: one reference too few there, a second img_destroy later): a game that makes its window textures
        // and their pool again, as some do at a change of console mode, finalizes the pool with those holds standing. Skipped, it is an image of a finalized pool
        // like any other (img_pool_dead): it goes with its last reference, or is evicted once nothing holds it
        if (im->pool == pool && !im->holds) {
            bytes_dropped += im->m.size;
            ndrop++;
            wb_cancel_locked(im);
            rw_cancel_locked(im, 0);   // PEANUTS(upstream-candidate): its queued region writes go with it: the count forced below would leave them holding a freed image
            bc_cancel_locked(im);   // PEANUTS: and its bc alias sync entry (the forced count below consumes the queue's reference)
            map_del_im(im);
            im->refs = 1;
            unref_locked(im);
        } else {
            i++;
        }
    }
    if (g_ifam.n) vkif_drop_pool(&g_ifam, (uint64_t)(uintptr_t)pool);   // image families: the pool's descriptions
    // PEANUTS: once per finalized pool, also when every image in it is held and nothing was evicted: a memo hit skips treg_dead, so a registration in the dead pool
    // would keep its cached view instead of the null view
    atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release);
    pthread_mutex_unlock(&g_tmu);
    if (ndrop) {
        VLOG("finalized pool %p: evicted %d images (%.1f MiB freed)", pool, ndrop, bytes_dropped / 1048576.0);
    }
}

// PEANUTS: report the format actually bound after format-list fallback; neither the registration nor the shader's requested class is sufficient to choose a sampler.
static VkImageView image_view(vka_img *im, VkFormat fmt, VkImageViewType type, VkImageAspectFlags asp, uint32_t level, uint32_t nlevels, uint32_t layer, uint32_t nlayers, const VkComponentMapping *swz, int strict, VkFormat *actual) {
    VkComponentMapping id = {0}; if (!swz) swz = &id;
    pthread_mutex_lock(&g_tmu);
    int listed = img_lists(im, fmt) || fmt == raw_unorm_twin(im->f.vk);
    if (!listed) {   // a format outside the image's format list (img_create): its own format instead; the pair is learned for the images made from now on (Learned view formats)
        int learned = 0;   // (only uncompressed colour formats of one texel size: vl_learn checks the pair)
        if (im->f.kind <= 2 && !compressed(&im->f)) { pthread_mutex_lock(&g_vlmu); learned = vl_learn(im->f.vk, fmt, im->rsc ? (uint32_t)im->d.width : im->w, im->rsc ? (uint32_t)im->d.height : im->h); /* PEANUTS: by the texture's size for a scaled image (DM_RES_SCALE) */ pthread_mutex_unlock(&g_vlmu); }
        if (learned)
            VLOG("image VkFormat %d (NVN %#x, %ux%u) asked for a view as VkFormat %d, which its format list does not have: viewed in its own format; learned (images of this format and size made from now on, and in the next runs, take it)", im->f.vk, im->d.format, im->w, im->h, fmt);
        else { static struct { VkFormat a, b; } seen[32]; static int ns; int k = 0;
            while (k < ns && !(seen[k].a == im->f.vk && seen[k].b == fmt)) k++;
            if (k == ns && ns < 32 && !relist_waits(im, fmt)) { seen[ns].a = im->f.vk; seen[ns++].b = fmt;   // (not while the image waits to be remade with it: img_relist)
                VRED("image VkFormat %d (NVN %#x, %ux%u) asked for a view as VkFormat %d, which its format list does not have: viewed in its own format%s", im->f.vk, im->d.format, im->w, im->h, fmt,
                     VKA_ENV("DM_VK_VIEW_LEARN", 1) ? " (an image made before the pair was learned, or the table is full)" : " (DM_VK_VIEW_LEARN=0)"); } }
        if (strict) { pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }   // PEANUTS
        fmt = im->f.vk;
    }
    if (actual) *actual = fmt;   // PEANUTS: also on a view cache hit
    // Moved to the front when found: an image shared by many textures (one storage, many views) has a long list, and the draws ask for the same few views again and again
    for (view_ent **pv = &VIEWS(im), *v; (v = *pv); pv = &v->next)
        if (v->f == fmt && v->t == type && v->asp == asp && v->l0 == level && v->nl == nlevels && v->a0 == layer && v->na == nlayers && !memcmp(&v->swz, swz, sizeof *swz)) {
            if (pv != &VIEWS(im)) { *pv = v->next; v->next = VIEWS(im); VIEWS(im) = v; }
            pthread_mutex_unlock(&g_tmu); return v->v; }
    // A view in a format without storage use (an sRGB twin, or the image's own format when its storage use comes through a listed format: EXTENDED_USAGE, img_create)
    // leaves storage out; a view in another format that has it (R32_UINT over RGB9E5, R11G11B10 or RGBA8, bound as a shader image) keeps it (vka_fmtlist.h vkfl_view_usage)
    _Static_assert(VKFL_USAGE_STORAGE == VK_IMAGE_USAGE_STORAGE_BIT && VKFL_FEAT_STORAGE_IMAGE == VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT, "vka_fmtlist.h usage bits");
    VkImageViewUsageCreateInfo vu = {VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO, .usage = vkfl_view_usage(im->usage, feats(fmt))};
    VkImageViewCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .pNext = vu.usage != im->usage ? &vu : NULL, .image = im->img, .viewType = type, .format = fmt, .components = *swz, .subresourceRange = {asp, level, nlevels, layer, nlayers}};
    VkImageView view = VK_NULL_HANDLE; VkResult r = vk.vkCreateImageView(V.dev, &ci, NULL, &view);
    if (r) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("image view of serial %llu format %d type %d levels %u+%u layers %u+%u: %d", (unsigned long long)im->serial, fmt, type, level, nlevels, layer, nlayers, r); }
    else { view_ent *v = malloc(sizeof *v); *v = (view_ent){VIEWS(im), view, fmt, type, asp, level, nlevels, layer, nlayers, *swz}; VIEWS(im) = v; }
    pthread_mutex_unlock(&g_tmu);
    return view;
}
VkImageView vka_view(vka_img *im, VkFormat fmt, VkImageViewType type, VkImageAspectFlags asp, uint32_t level, uint32_t nlevels, uint32_t layer, uint32_t nlayers, const VkComponentMapping *swz) {
    return image_view(im, fmt, type, asp, level, nlevels, layer, nlayers, swz, 0, NULL);   // PEANUTS
}

// Guest storage → image: every level and layer deswizzled (block-linear) or copied by rows (LINEAR, pitch d.stride) into scratch memory, then one copy per piece
static void upload_(vka_img *im, const tex_t *t, VkCommandBuffer cb, uint64_t *nbytes);
// Large block-linear uploads deswizzled on several threads (DM_VK_UPLOAD_MT, live: helper threads, default 3, 0 = on the calling thread only): a texture's pieces (each level
// and layer) are cut into runs of block rows (nvn_deswizzle_rows, at least ~64 KB each) that the helpers and the calling thread take in turn; the copies are recorded after
// all of them, in the same order as before. Only uploads of at least DM_VK_UPLOAD_MT_MIN bytes (default 256 KB): the first uploads of a level's textures came in loading
// frames, 1-93 textures a frame, all deswizzled on the replay thread one after another
typedef struct { const nvn_texdesc *d; const uint8_t *src; uint8_t *dst; size_t pitch; uint32_t lv, ly, y0, y1; _Atomic int *bad; } up_part;   // bad: its piece's flag
// The cursor holds the batch size in its high word and the next index in its low word.
// Claim both together: a delayed worker can see the same index in a smaller batch where that index is out of bounds.
// Publishing the cursor makes the parts visible to a successful claim. If the same cursor recurs in a later batch,
// the claim acquires that batch's parts. The owner can replace them only after the worker publishes its completion.
static struct {
    pthread_mutex_t mu;
    pthread_cond_t cv, done_cv;
    up_part *parts;
    _Atomic uint64_t cursor;
    _Atomic uint32_t done;
    _Atomic int fail;
    uint64_t gen;
    int nth;
} UP = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER};
static pthread_mutex_t g_up_one = PTHREAD_MUTEX_INITIALIZER;   // one parallel upload at a time (another thread's upload runs on its own thread)
static void up_run(void) {   // take parts until none is left
    for (;;) {
        uint64_t cursor = atomic_load(&UP.cursor);
        uint32_t part_index = (uint32_t)cursor;
        uint32_t part_count = (uint32_t)(cursor >> 32);
        if (part_index >= part_count) return;
        if (!atomic_compare_exchange_weak(&UP.cursor, &cursor, cursor + 1)) continue;
        up_part *q = &UP.parts[part_index];
        if (nvn_deswizzle_rows(q->d, q->lv, q->ly, q->src, q->dst, q->pitch, q->y0, q->y1)) { atomic_store(&UP.fail, 1); atomic_store(q->bad, 1); }
        if (atomic_fetch_add(&UP.done, 1) + 1 == part_count) {
            pthread_mutex_lock(&UP.mu);
            pthread_cond_broadcast(&UP.done_cv);
            pthread_mutex_unlock(&UP.mu);
        }
    }
}
static void *up_main(void *a) {
    (void)a; pthread_setname_np(pthread_self(), "vk-upload"); vka_fp_host("vk-upload");
    uint64_t seen = 0;
    for (;;) {
        pthread_mutex_lock(&UP.mu); while (UP.gen == seen) pthread_cond_wait(&UP.cv, &UP.mu); seen = UP.gen; pthread_mutex_unlock(&UP.mu);
        up_run();
    }
    return NULL;
}
// 1 = done in parallel (fail: a piece could not be deswizzled); 0 = not here (the caller does it piece by piece)
static int up_parallel(up_part *p, uint32_t n, int *fail) {
    int want = VKA_ENV("DM_VK_UPLOAD_MT", 3); if (want <= 0 || n < 2) return 0;
    if (want > 6) want = 6;
    if (pthread_mutex_trylock(&g_up_one)) return 0;
    while (UP.nth < want) { pthread_t th; if (pthread_create(&th, NULL, up_main, NULL)) break; pthread_detach(th); UP.nth++; }
    if (!UP.nth) { pthread_mutex_unlock(&g_up_one); return 0; }
    pthread_mutex_lock(&UP.mu);
    atomic_store(&UP.fail, 0);
    atomic_store(&UP.done, 0);
    UP.parts = p;
    atomic_store(&UP.cursor, (uint64_t)n << 32);
    UP.gen++;
    pthread_cond_broadcast(&UP.cv);
    pthread_mutex_unlock(&UP.mu);
    up_run();   // this thread takes parts too
    pthread_mutex_lock(&UP.mu);
    while (atomic_load(&UP.done) < n) pthread_cond_wait(&UP.done_cv, &UP.mu);
    atomic_store(&UP.cursor, 0);
    pthread_mutex_unlock(&UP.mu);
    *fail = atomic_load(&UP.fail);
    pthread_mutex_unlock(&g_up_one);
    return 1;
}
// The block-linear pieces of a texture of at least DM_VK_UPLOAD_MT_MIN bytes, deswizzled in parallel into their scratch spans and copied; 0 = not taken (the serial path does it)
static int upload_mt(vka_img *im, const tex_t *t, VkCommandBuffer cb, uint64_t *nbytes) {
    const nvn_texdesc *d = &t->d; const vka_fmt *f = &im->f;
    int is3d = d->target == NVN_TEXTURE_TARGET_3D;
    if (vka_nan_on() || im->is_video || (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) || f->kind >= 3) return 0;
    uint64_t total = 0; uint32_t npieces = im->levels * im->layers;
    for (uint32_t lv = 0; lv < im->levels; lv++) {
        uint32_t w = im->w >> lv ? im->w >> lv : 1, h = im->h >> lv ? im->h >> lv : 1, z = is3d ? (im->depth >> lv ? im->depth >> lv : 1) : 1;
        total += (uint64_t)((w + f->bw - 1) / f->bw) * f->bpb * ((h + f->bh - 1) / f->bh) * z * im->layers;
    }
    int minb = VKA_ENV("DM_VK_UPLOAD_MT_MIN", 256 << 10);
    if (total < (uint64_t)(minb > 0 ? minb : 1) || npieces > 4096 || VKA_ENV("DM_VK_UPLOAD_MT", 3) <= 0) return 0;
    typedef struct { vka_span s; uint32_t lv, ly, w, h, z, bx, by; size_t pitch; _Atomic int bad; } piece_t;
    piece_t *pc = malloc(npieces * sizeof *pc); up_part *parts = NULL; uint32_t np = 0, cap = 0;
    if (!pc) return 0;
    uint32_t k = 0;
    for (uint32_t lv = 0; lv < im->levels; lv++) {
        uint32_t w = im->w >> lv ? im->w >> lv : 1, h = im->h >> lv ? im->h >> lv : 1, z = is3d ? (im->depth >> lv ? im->depth >> lv : 1) : 1;
        uint32_t bx = (w + f->bw - 1) / f->bw, by = (h + f->bh - 1) / f->bh; size_t pitch = (size_t)bx * f->bpb, piece = pitch * by * z;
        int rows = nvn_deswizzle_block_rows(d, lv + im->base);   // (the texture's level: image level lv is texture level lv + base, a soft texture's)
        if (rows < 0 || (uint32_t)rows != by) { free(pc); free(parts); return 0; }   // (a shape the serial path reports)
        for (uint32_t ly = 0; ly < im->layers; ly++, k++) {
            piece_t *q = &pc[k]; *q = (piece_t){{0}, lv, ly, w, h, z, bx, by, pitch, 0};
            if (!vka_scratch(piece, 16, &q->s)) goto cut;   // (no scratch: as the serial path, the pieces before it are uploaded)
            // Runs of block rows of at least ~64 KB (all slices of a 3D level in each)
            uint32_t per = (uint32_t)((65536 + pitch * z - 1) / (pitch * z)); if (!per) per = 1;
            for (uint32_t y = 0; y < by; y += per) {
                if (np == cap) { cap = cap ? cap * 2 : 64; up_part *n2 = realloc(parts, cap * sizeof *parts); if (!n2) { free(pc); free(parts); return 0; } parts = n2; }
                parts[np++] = (up_part){d, t->mem, q->s.ptr, pitch, lv + im->base, ly, y, y + per < by ? y + per : by, &q->bad};
            }
        }
    }
cut:;
    int fail = 0;
    if (!up_parallel(parts, np, &fail)) { for (uint32_t i = 0; i < np; i++) if (nvn_deswizzle_rows(parts[i].d, parts[i].lv, parts[i].ly, parts[i].src, parts[i].dst, parts[i].pitch, parts[i].y0, parts[i].y1)) { fail = 1; *parts[i].bad = 1; } }
    free(parts);
    // A piece that could not be deswizzled ends the upload there, as on the serial path: the pieces before it are copied, it and those after it are not
    if (fail) VRED_ONCE("texture serial %llu format %#x target %d: no CPU deswizzle", (unsigned long long)t->serial, d->format, d->target);
    uint64_t bytes = 0;
    for (uint32_t i = 0; i < k; i++) {
        piece_t *q = &pc[i];
        if (atomic_load(&q->bad)) break;
        VkBufferImageCopy c = {q->s.off, q->bx * f->bw, q->by * f->bh, {im->aspect, q->lv, q->ly, 1}, {0, 0, 0}, {q->w, q->h, q->z}};
        vk.vkCmdCopyBufferToImage(cb, q->s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
        bytes += q->pitch * q->by * q->z;
    }
    free(pc);
    *nbytes = bytes;
    return 1;
}
static int img_own(vka_img *im, VkCommandBuffer cb);
static void upload(vka_img *im, const tex_t *t, VkCommandBuffer cb) {   // (callers hold g_tmu)
    im->sb_ok = 0;   // PEANUTS: DM_VK_REUP_SAME: the image's content is this upload's now (same_note sets the hashes again after a tracked one)
    // PEANUTS: the storage's texels are the texture's size: a scaled image is made 1x first (vka_resscale.inc); when that cannot be done now, the upload is left out
    if (im->rsc && rs_set_locked(im, cb, 0, RS_WHY_UPLOAD, 0) <= 0) { vka_rs_st.skip++; VRED_ONCE("res scale: an upload into scaled texture serial %llu was left out (it could not be made 1x then)", (unsigned long long)im->serial); return; }
    if (im->m.z) img_own(im, cb);   // a CPU write into a zero-shared image's storage (vka_tex_prepare): memory of its own before the upload
    uint64_t t0 = now_ns(), nb = 0; upload_(im, t, cb, &nb);
    atomic_fetch_add_explicit(&g_up_ns, now_ns() - t0, memory_order_relaxed); atomic_fetch_add_explicit(&g_up_bytes, nb, memory_order_relaxed);
}
static void upload_(vka_img *im, const tex_t *t, VkCommandBuffer cb, uint64_t *nbytes) {
    if (t->d.target == NVN_TEXTURE_TARGET_BUFFER) { uint64_t nb = 0; tbuf_rows_copy(im, t, cb, 0, im->h, &nb); *nbytes = nb; return; }   // PEANUTS: a buffer texture: its rows (img_create_)
    if (!im->vpool && upload_mt(im, t, cb, nbytes)) return;   // (a sparse pool's storage is read through its page table below, never at its address)
    const nvn_texdesc *d = &t->d; const vka_fmt *f = &im->f;
    int linear = im->is_video || (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)), is3d = d->target == NVN_TEXTURE_TARGET_3D;
    if (f->kind >= 3) { VRED_ONCE("depth / stencil textures are not uploaded from guest memory yet (format %#x)", d->format); return; }
    if (linear && (im->levels > 1 || im->layers > 1 || is3d)) { VRED_ONCE("linear texture with levels or layers (format %#x %ux%u): only level 0 uploaded", d->format, d->width, d->height); }
    uint64_t bytes = 0;
    // A sparse pool's texture: gathered from its page table by bands, unmapped ones as zero texels (until 2026-11-03 a copy of its whole range was made first)
    if (im->vpool) { if (!im->vbind) upload_sparse_parts(im, cb, 0, 0, 1, 0); return; }   // (a GPU-written one's content is the GPU's: sparse_bind)
    uint8_t *part = NULL; const uint8_t *src = t->mem;
    for (uint32_t lv = 0; lv < (linear ? 1 : im->levels); lv++) {
        uint32_t w = im->w >> lv ? im->w >> lv : 1, h = im->h >> lv ? im->h >> lv : 1, z = is3d ? (im->depth >> lv ? im->depth >> lv : 1) : 1;
        uint32_t bx = (w + f->bw - 1) / f->bw, by = (h + f->bh - 1) / f->bh;
        size_t pitch = (size_t)bx * f->bpb, piece = pitch * by * z;
        size_t stride = !linear ? pitch : im->d.stride ? im->d.stride : nvn_tex_linear_stride(d, &t->L, pitch);
        if (stride < pitch) {
            VRED_ONCE("texture serial %llu: linear upload stride %zu is smaller than row size %zu", (unsigned long long)t->serial, stride, pitch);
            free(part);
            return;
        }
        for (uint32_t ly = 0; ly < (linear ? 1 : im->layers); ly++) {
            vka_span s; if (!vka_scratch(piece, 16, &s)) { free(part); return; }
            if (linear) { for (uint32_t y = 0; y < by; y++) memcpy(s.ptr + y * pitch, src + y * stride, pitch); }
            else if (nvn_deswizzle(d, lv + im->base, ly, src, s.ptr, pitch)) { VRED_ONCE("texture serial %llu format %#x target %d: no CPU deswizzle", (unsigned long long)t->serial, d->format, d->target); free(part); return; }   // (image level lv is texture level lv + base: a soft texture's; a sparse pool's go above)
            if (d->format >= 0x79 && d->format <= 0x94 && vka_nan_on()) {   // DM_VK_NANSCAN: all-zero blocks of ASTC textures (an all-zero ASTC block is an error block)
                uint64_t zb = 0, nb = piece / 16; for (uint64_t k = 0; k < nb; k++) if (!mem_any(s.ptr + 16 * k, 16)) zb++;
                const char *dm = getenv("DM_VK_NANSCAN_DUMP"); static _Atomic int nd;   // <format>x<w>: level 0 of such textures written to DM_TEMP (diagnostic, at most 64)
                if (dm && lv == 0 && ly == 0 && (int)strtol(dm, NULL, 16) == d->format && (uint32_t)atoi(strchr(dm, 'x') ? strchr(dm, 'x') + 1 : "0") == im->w && atomic_fetch_add(&nd, 1) < 64) {
                    char fn[512]; snprintf(fn, sizeof fn, "%s/nan-%llu-%#x-%ux%u.blk", getenv("DM_TEMP") ? getenv("DM_TEMP") : "/data/local/tmp", (unsigned long long)t->serial, d->format, w, h);
                    FILE *fo = fopen(fn, "wb"); if (fo) { fwrite(s.ptr, 1, piece, fo); fclose(fo); VLOG("NaN scan: level 0 of serial %llu written to %s", (unsigned long long)t->serial, fn); }
                }
                static _Atomic int nz; if (zb && atomic_fetch_add(&nz, 1) < 64) VLOG("NaN scan: upload of serial %llu format %#x level %u layer %u: %llu of %llu blocks all zero (storage %p)", (unsigned long long)t->serial, d->format, lv, ly, (unsigned long long)zb, (unsigned long long)nb, (const void *)t->mem);
            }
            VkBufferImageCopy c = {s.off, bx * f->bw, by * f->bh, {im->aspect, lv, ly, 1}, {0, 0, 0}, {w, h, z}};
            vk.vkCmdCopyBufferToImage(cb, s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
            bytes += piece;
            if (!(cb = vka_up_point(cb))) { free(part); *nbytes = bytes; return; }
        }
    }
    free(part);
    *nbytes = bytes;
    static _Atomic int n; if (atomic_fetch_add(&n, 1) < 4) VLOG("texture serial %llu %ux%u format %#x: %llu bytes uploaded from guest memory", (unsigned long long)t->serial, im->w, im->h, d->format, (unsigned long long)bytes);
}

// The object each serial was initialized in (vka_texown.h): a Finalize of a copy of a texture object whose original lives on ends nothing
static nvn_hmap g_tex_own;   // serial -> the texture object nvnTextureInitialize ran on (g_tmu)
static int tex_obj_holds(uintptr_t obj, uint64_t serial) {   // read through the guest's mappings: the game may have freed and unmapped the object
    tex_t seen; dm_guest_read_mapped(&seen, obj, sizeof seen);
    return seen.magic == MAGIC('T', 'E', 'X', 0) && seen.serial == serial;
}
// PEANUTS begin: a GPU-drawn image outlives its texture object for two frames. Mario Kart 8 Deluxe finalizes and initializes again the texture objects of its frame's
// render targets (its HDR scene, B10G11R11 1920x1080, shares storage with an R8 target of the same size), and the HDR scene's image went with its object: the next
// object over that storage got a new, empty image, and when that came between the scene's draws and the tone map's read the whole lit scene came out black (the attract
// races of issue #6, with water and particles, drawn later, still there). On the Switch the storage keeps its bytes. A lingering image stays in the live list, so a texture
// of the same storage and shape takes it over (vka_tex_get's same_shape scan), with the lingering reference; one not taken over within two frames, or past 32 lingering,
// goes. DM_VK_TEX_LINGER=0 (restart): an image goes with its last texture object, as before
enum { LINGER_MAX = 32, LINGER_FRAMES = 2 };   // (g_linger: above unref_locked)
static void linger_drop_at(int i) { vka_img *im = g_linger[i]; g_linger[i] = g_linger[--g_nlinger]; im->linger = 0; unref_locked(im); }
static void linger_prune_locked(void) {
    uint64_t vka_frame(void); uint64_t f = vka_frame();
    for (int i = 0; i < g_nlinger; ) if (f > g_linger[i]->linger + LINGER_FRAMES) linger_drop_at(i); else i++;
}
static int linger_keep(vka_img *im, const tex_t *t) {   // the texture object's reference, kept: 1
    static int on = -1; if (on < 0) on = VKA_ENV("DM_VK_TEX_LINGER", 1);
    static int fresh = -1; if (fresh < 0) fresh = VKA_ENV("DM_VK_TEX_LINGER_FRESH", 1);   // PEANUTS: an image the replay has not drawn yet, used this frame (vka_linger.h, issue #1499)
    uint64_t vka_frame(void);
    if (!im || !vkln_keep(on, t->mem != NULL, im->gpu_owned, im->refs, im->linger != 0, fresh, im->mode == ST_ZERO, vka_frame(), im->last_frame)) return 0;
    linger_prune_locked();
    if (g_nlinger == LINGER_MAX) { int o = 0; for (int i = 1; i < g_nlinger; i++) if (g_linger[i]->linger < g_linger[o]->linger) o = i; linger_drop_at(o); }
    im->linger = vka_frame() + 1;   // (+1: never 0)
    g_linger[g_nlinger++] = im;
    return 1;
}
static void linger_take(vka_img *im) {   // im taken over by a texture: the lingering reference becomes that texture's
    for (int i = 0; i < g_nlinger; i++) if (g_linger[i] == im) { g_linger[i] = g_linger[--g_nlinger]; break; }
    im->linger = 0;
}
// PEANUTS end
void mtl_tex_init(const tex_t *t) {
    if (!t || !t->serial) return;
    int fam = ifam_on() && ifam_shape(t);   // (the pool looked up before the table lock)
    pthread_mutex_lock(&g_tmu); vto_own(&g_tex_own, t->serial, t);
    if (ifam_on()) {   // image families: the description recorded, or a texture initialized again out of the shape forgotten
        if (fam) { vkif_desc dd = {t->serial, (uint64_t)(uintptr_t)t->pool, t->off, t->d.format, t->d.width ? t->d.width : 1, t->d.height ? t->d.height : 1}; vkif_add(&g_ifam, &dd); }
        else vkif_del(&g_ifam, t->serial);
    }
    pthread_mutex_unlock(&g_tmu);
}
void mtl_tex_release(tex_t *t) {
    pthread_mutex_lock(&g_tmu);
    if (!vto_release(&g_tex_own, t->serial, t, tex_obj_holds)) {
        static _Atomic uint64_t n; uint64_t k = atomic_fetch_add(&n, 1) + 1;
        if (k <= 4 || !(k & (k - 1))) VLOG("texture serial %llu: Finalize of a copy of its texture object, the original still holds it: its image stays (%llu so far)", (unsigned long long)t->serial, (unsigned long long)k);
        pthread_mutex_unlock(&g_tmu); return;
    }
    if (g_ifam.n) vkif_del(&g_ifam, t->serial);   // image families: its description goes (its image keeps the allocation until it goes)
    smap_ent *e = map_get(t->serial); vka_img *im = e ? e->im : NULL;
    if (e) map_del(t->serial);
    cpuw_take(t->serial, 0); vksm_del(&g_tfcpuw, t->serial);
    if (im && !linger_keep(im, t)) unref_locked(im);   // PEANUTS: a GPU-drawn image lingers (linger_keep)
    pthread_mutex_unlock(&g_tmu);
}
// PEANUTS begin: dead GPU-written images (issue #1499, Cult of the Lamb; peanuts-docs/reference/rendering.md "Superseded render targets kept until memory runs out"). A GPU-written
// image is never a prune candidate, and a texture finds an image again only by storage and shape (vka_tex_get's same_shape scan). Unity's dynamic resolution draws its
// targets at a new size over the same memory (1530x861, 1361x766, 1516x853, ...), so every size made an image and the old ones stayed until the GPU ran out of memory.
// Every 60 frames, whatever the cache's limit, the dead ones (vktl_dead_kind) are evicted. DM_VK_IMG_DEAD=0 (live): counted and logged only
static void img_dead_sweep_locked(uint64_t cur_frame) {
    static uint64_t next;
    if (cur_frame < next) return;
    next = cur_frame + 60;
    int on = VKA_ENV("DM_VK_IMG_DEAD", 1);   // (live: VKA_ENV caches it per call site)
    static vka_img **dead; static int cap; int nd = 0, n1 = 0, n2 = 0; uint64_t b1 = 0, b2 = 0;
    if (cap < g_nlive) { vka_img **d = realloc(dead, (size_t)(g_nlive + 256) * sizeof *d); if (!d) return; dead = d; cap = g_nlive + 256; }
    uint64_t done_fence = vka_done();
    for (int i = 0; i < g_nlive; i++) {
        vka_img *im = g_live[i];
        if (!im->gpu_owned) continue;
        int busy = im->holds || im->nkids || im->linger || im->is_video || im->rw_pend || im->cpu_dirty || im->par;
        int fence_pending = im->last_fence && done_fence < im->last_fence, newer = 0, gone = 0;
        if (busy || fence_pending || !im->last_frame || cur_frame <= im->last_frame || cur_frame - im->last_frame < (uint64_t)VKTL_GPU_FRAMES) continue;   // (the rule's cheap part first: no walk for an image in use)
        if (im->mem) { int k; for (vka_img *o = live_first(im->mem, &k); o && !newer; o = live_next(o, im->mem, &k)) newer = o != im && o->last_frame > im->last_frame; }
        if (!newer) { const void *own = g_tex_own.klen ? nvn_hm_get(&g_tex_own, &im->serial) : NULL; gone = own && !tex_obj_holds((uintptr_t)own, im->serial); }
        int kind = vktl_dead_kind(cur_frame, im->last_frame, 1, busy, fence_pending, newer, gone);
        if (!kind) continue;
        if (kind == 1) { n1++; b1 += im->bytes; } else { n2++; b2 += im->bytes; }
        dead[nd++] = im;
    }
    if (!nd) return;
    uint64_t before = g_img_bytes + vka_imem_zbytes();
    if (on) for (int i = 0; i < nd; i++) img_evict_locked(dead[i]);   // (collected first: an eviction changes g_live)
    uint64_t after = g_img_bytes + vka_imem_zbytes();
    if (on) { g_img_evict_n += (uint64_t)nd; g_img_evict_b += before > after ? before - after : 0; }
    static _Atomic int nlog;   // (a line per sweep that found any, the first 64)
    if (atomic_fetch_add(&nlog, 1) < 64)
        VLOG("dead GPU-written images: %d superseded (%.1f MiB), %d orphaned (%.1f MiB)%s; %d live, %.0f MiB of images (DM_VK_IMG_DEAD=%d)",
             n2, b2 / 1048576.0, n1, b1 / 1048576.0, on ? ", evicted" : ", kept", g_nlive, after / 1048576.0, on);
}
// PEANUTS end
// Linear textures the GPU wrote in this submission. Metal makes a linear texture on the pool buffer, so what the GPU renders there is in guest memory for the CPU to read
// (agl reads small linear render targets back on the CPU, such as a 1x1 R16F one in Donkey Kong Bananza's level); here the image is copied back into the storage
static vka_img **g_wb; static int g_nwb, g_wbcap;
static void rb_written_locked(vka_img *im);   // PEANUTS: texture readback (vka_readback.inc, included below)
// A linear texture whose GPU writes are copied back into its storage (vka_tex_writeback): one level-free, single-sample colour texture of plain texels
static int img_wb_kind(const vka_img *im) { return (im->d.flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) && im->mem && im->samples == 1 && im->f.kind < 3 && im->f.bw == 1; }
// PEANUTS: render-written mips of storage-backed 2D textures. Packing on the GPU keeps
// the pool bytes in queue order and makes them visible to guest CPU fence waiters.
static void wb_queue_locked(vka_img *im) {
    if (im->wb_pending) return;
    if (g_nwb == g_wbcap) {
        int cap = g_wbcap ? 2 * g_wbcap : 32;
        vka_img **queue = realloc(g_wb, (size_t)cap * sizeof *queue);
        if (!queue) return;
        g_wb = queue;
        g_wbcap = cap;
    }
    im->wb_pending = 1;
    im->refs++;
    g_wb[g_nwb++] = im;
}

static void wb_cancel_locked(vka_img *im) {
    if (!im->wb_pending) return;
    for (int i = 0; i < g_nwb; i++) {
        if (g_wb[i] != im) continue;
        // Leave the other writes in recording order. Forced eviction drops this reference.
        g_wb[i] = NULL;
        break;
    }
    im->wb_pending = 0;
    im->tiled_wb_levels = 0;
}

static int tiled_wb_kind(const vka_img *im) {
    unsigned pf;
    int sparse;
    unsigned flags = im->d.flags;
    // (tracked as mode 0 tracks it: texture follow never adds or takes away a write-back, vka_tf_wb_tracked)
    return vka_tf_wb_tracked(im->track, im->tf, im->tf_key) && im->mem && im->samples == 1 && im->layers == 1
        && im->d.target == NVN_TEXTURE_TARGET_2D && im->w == im->d.width && im->h == im->d.height
        && im->f.kind < 3 && im->f.bw == 1 && im->f.bh == 1
        && im->f.bpb && !(im->f.bpb & (im->f.bpb - 1))
        && !(flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET
                      | NVN_TEXTURE_FLAGS_SPARSE | NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_IMAGE))
        && im->pgen && nvn_pool_live(im->pool, &pf, &sparse) == im->pgen
        && !sparse && !(pf & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_VIRTUAL));
}

static VkPipeline g_tiled_wb_pipe;
static VkPipelineLayout g_tiled_wb_layout;
static int tiled_wb_pipeline(void) {
    static int attempted;
    if (attempted) return g_tiled_wb_pipe != VK_NULL_HANDLE;
    attempted = 1;
    VkDescriptorSetLayoutBinding bindings[2] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
    };
    VkDescriptorSetLayoutCreateInfo di = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
        .bindingCount = 2, .pBindings = bindings};
    VkDescriptorSetLayout set;
    if (vk.vkCreateDescriptorSetLayout(V.dev, &di, NULL, &set)) return 0;
    VkPushConstantRange push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 9 * sizeof(uint32_t)};
    VkPipelineLayoutCreateInfo li = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &set, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
    VkResult rc = vk.vkCreatePipelineLayout(V.dev, &li, NULL, &g_tiled_wb_layout);
    vk.vkDestroyDescriptorSetLayout(V.dev, set, NULL);
    if (rc) return 0;
    VkShaderModuleCreateInfo si = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = sizeof SPV_BLOCK_LINEAR, .pCode = SPV_BLOCK_LINEAR};
    VkShaderModule module;
    rc = vk.vkCreateShaderModule(V.dev, &si, NULL, &module);
    if (rc) {
        vk.vkDestroyPipelineLayout(V.dev, g_tiled_wb_layout, NULL);
        g_tiled_wb_layout = VK_NULL_HANDLE;
        return 0;
    }
    VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"},
        .layout = g_tiled_wb_layout};
    rc = vk.vkCreateComputePipelines(V.dev, VK_NULL_HANDLE, 1, &ci, NULL, &g_tiled_wb_pipe);
    vk.vkDestroyShaderModule(V.dev, module, NULL);
    if (rc) {
        g_tiled_wb_pipe = VK_NULL_HANDLE;
        vk.vkDestroyPipelineLayout(V.dev, g_tiled_wb_layout, NULL);
        g_tiled_wb_layout = VK_NULL_HANDLE;
    }
    return rc == VK_SUCCESS;
}

static int tiled_wb_record(VkCommandBuffer cb, vka_img *im, uint32_t levels) {
    if (!tiled_wb_kind(im) || !tiled_wb_pipeline()) return 0;
    VkDeviceSize align = V.props.limits.minStorageBufferOffsetAlignment;
    VkDeviceSize dst_off;
    VkBuffer dst;
    if (!vka_addr((uintptr_t)im->mem, im->L.size, &dst, &dst_off, NULL) || dst_off % 4) {
        static _Atomic unsigned misses;
        if (atomic_fetch_add(&misses, 1) < 8)
            VLOG("block-linear texture %ux%u format %#x: no placed storage at %p", im->w, im->h, im->d.format, im->mem);
        return 0;
    }
    VkDeviceSize dst_base = dst_off / align * align;
    VkDeviceSize dst_bytes = dst_off - dst_base + im->L.size;
    if (dst_bytes > V.props.limits.maxStorageBufferRange) return 0;

    VkBufferImageCopy copies[32];
    uint32_t geometry[32][9], count = 0;
    VkDeviceSize size = 0;
    for (uint32_t lv = 0; lv < im->levels && lv < 32; lv++) {
        if (!(levels & (UINT32_C(1) << lv))) continue;
        uint32_t row, rows, slices, bpb;
        uint64_t base;
        unsigned th, td;
        if (nvn_deswizzle_geom(&im->d, lv, 0, &row, &rows, &slices, &base, &th, &td, &bpb)
            || td || slices != 1 || bpb != im->f.bpb || base % 4) return 0;
        uint32_t gobs = nvn_tex_level_gobs(&im->d, lv);
        uint64_t bytes = (uint64_t)gobs * ((rows + (8u << th) - 1) >> (3 + th)) * (512u << th);
        if (!gobs || base + bytes > im->L.size
            || (bytes / 4 + 63) / 64 > V.props.limits.maxComputeWorkGroupCount[0]) return 0;
        uint32_t pitch = (row + 3) & ~3u;
        size = (size + 15) & ~(VkDeviceSize)15;
        copies[count] = (VkBufferImageCopy){size, pitch / bpb, 0,
            {VK_IMAGE_ASPECT_COLOR_BIT, lv, 0, 1}, {0, 0, 0}, {row / bpb, rows, 1}};
        uint32_t g[] = {size / 4, (dst_off - dst_base + base) / 4, row, pitch / 4, rows,
                        gobs, th, bytes / 4, nvn_gob_switch2};
        memcpy(geometry[count++], g, sizeof g);
        size += (VkDeviceSize)pitch * rows;
    }
    vka_span staging;
    if (!count || size > V.props.limits.maxStorageBufferRange
        || !vka_scratch(size, align > 16 ? align : 16, &staging)) return 0;
    for (uint32_t i = 0; i < count; i++) copies[i].bufferOffset += staging.off;

    vka_barrier(cb);
    vk.vkCmdCopyImageToBuffer(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, staging.buf, count, copies);
    VkMemoryBarrier barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                            0, 1, &barrier, 0, NULL, 0, NULL);
    VkDescriptorBufferInfo buffers[2] = {{staging.buf, staging.off, size}, {dst, dst_base, dst_bytes}};
    VkWriteDescriptorSet writes[2];
    for (uint32_t i = 0; i < 2; i++)
        writes[i] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = i,
            .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &buffers[i]};
    vk.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_tiled_wb_pipe);
    vk.vkCmdPushDescriptorSetKHR(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_tiled_wb_layout, 0, 2, writes);
    for (uint32_t i = 0; i < count; i++) {
        vk.vkCmdPushConstants(cb, g_tiled_wb_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof geometry[i], geometry[i]);
        vk.vkCmdDispatch(cb, (geometry[i][7] + 63) / 64, 1, 1);
    }
    static _Atomic unsigned logs;
    unsigned n = atomic_fetch_add(&logs, 1);
    if (n < 16 || !(n & 255))
        VLOG("block-linear write-back #%u serial %llu %ux%u format %#x mips %#x at %p",
             n + 1, (unsigned long long)im->serial, im->w, im->h, im->d.format, levels, im->mem);
    return 1;
}

// PEANUTS(upstream-candidate): LEGO CITY UNDERCOVER moves texture storage with GPU buffer copies (its heap defragmenter); a buffer -> texture copy's result was only in the VkImage, so the moved
// bytes were stale and the texture made at the new address was uploaded from them (half noise, half black). On the Switch a copy into a texture writes its storage: here the copy's source
// is packed into the level's block-linear storage by the compute shader of tiled_wb_record, recorded at the copy's place in the queue (a later copy out of the storage reads it right).
// Whole levels of a 2D texture (any layer, block-compressed or not) in a CPU-accessible, placed, non-sparse pool; returns 1 when the storage was written, 0 when it was left (the copy stands
// alone, as before). sbuf / soff: the copy's source in the placed memory, row: its row stride in bytes, span: the bytes it reads
int vka_tex_b2t_mirror(VkCommandBuffer cb, const vka_img *im, const tex_t *t, unsigned level, unsigned layer, const NVNcopyRegion *r, VkBuffer sbuf, VkDeviceSize soff, size_t row, size_t span) {
    static _Atomic int partial_log, skip_log;
    if (!VKA_ENV("DM_VK_B2T_MIRROR", 1)) return 0;
    // PEANUTS(upstream-candidate): why a copy was not mirrored: the first 16 skips, each with its reason and the values it was decided on (LEGO CITY UNDERCOVER: textures still black after the mirror)
    #define B2T_SKIP(why, ...) do { if (atomic_fetch_add(&skip_log, 1) < 16) VLOG("buffer -> texture copy into serial %llu %ux%u format %#x level %u layer %u: not mirrored into its storage: " why, \
        (unsigned long long)(im ? im->serial : 0), im ? im->w : 0, im ? im->h : 0, t ? t->d.format : 0, level, layer, ##__VA_ARGS__); return 0; } while (0)
    if (!V.push_desc) B2T_SKIP("no push descriptors");
    if (!im || !t) B2T_SKIP("no image or texture");
    if (im->par) B2T_SKIP("a level child image");
    if (!t->mem || !t->pool) B2T_SKIP("no storage (mem %p pool %p)", (void *)t->mem, (const void *)t->pool);
    if (im->samples > 1 || im->f.kind >= 3) B2T_SKIP("samples %u, format kind %d", (unsigned)im->samples, (int)im->f.kind);
    unsigned flags = t->d.flags, pf = 0; int sparse = 0;
    if (flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET | NVN_TEXTURE_FLAGS_SPARSE | NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_IMAGE)) B2T_SKIP("texture flags %#x", flags);
    if (t->d.target != NVN_TEXTURE_TARGET_2D && t->d.target != NVN_TEXTURE_TARGET_2D_ARRAY && t->d.target != NVN_TEXTURE_TARGET_CUBEMAP && t->d.target != NVN_TEXTURE_TARGET_CUBEMAP_ARRAY) B2T_SKIP("target %d", (int)t->d.target);   // PEANUTS(upstream-candidate): a cube map is layered 2D (nvn_deswizzle_geom gives each face its base)
    if (level >= t->d.levels) B2T_SKIP("level %u of %u", level, (unsigned)t->d.levels);
    { uint64_t live = im->pgen ? nvn_pool_live(im->pool, &pf, &sparse) : 0;
      if (!im->pgen || live != im->pgen || sparse || (pf & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_VIRTUAL))) B2T_SKIP("pool: image pgen %llu live %llu sparse %d pool flags %#x", (unsigned long long)im->pgen, (unsigned long long)live, sparse, pf); }
    uint32_t row_bytes, rows, slices, bpb; uint64_t base; unsigned th, td;
    int grc = nvn_deswizzle_geom(&t->d, level, layer, &row_bytes, &rows, &slices, &base, &th, &td, &bpb);
    if (grc || td || slices != 1 || bpb != im->f.bpb || base % 4 || !bpb) B2T_SKIP("geometry: rc %d td %u slices %u bpb %u (image %u) base %#llx", grc, td, slices, bpb, (unsigned)im->f.bpb, (unsigned long long)base);
    int bw = im->f.bw ? im->f.bw : 1, bh = im->f.bh ? im->f.bh : 1;
    uint32_t wb = (uint32_t)((r->width + bw - 1) / bw) * bpb, hb = (uint32_t)((r->height + bh - 1) / bh);
    if (r->xoffset || r->yoffset || wb != row_bytes || hb != rows) {   // a part of the level: the shader packs whole levels only
        if (atomic_fetch_add(&partial_log, 1) < 16) VLOG("buffer -> texture copy into serial %llu %ux%u format %#x level %u layer %u: a part of the level, not mirrored: region %d,%d %dx%d (%u x %u blocks bytes/rows), the level %u bytes x %u rows, block %dx%d",
                                                           (unsigned long long)im->serial, im->w, im->h, t->d.format, level, layer, r->xoffset, r->yoffset, r->width, r->height, wb, hb, row_bytes, rows, bw, bh);
        return 0;
    }
    uint32_t gobs = nvn_tex_level_gobs(&t->d, level);
    uint64_t bytes = (uint64_t)gobs * ((rows + (8u << th) - 1) >> (3 + th)) * (512u << th), groups = (bytes / 4 + 63) / 64;
    if (!gobs) B2T_SKIP("no GOBs");
    if (row % 4 || row < row_bytes || row_bytes % 4 || soff % 4) B2T_SKIP("source: row %zu (level row %u), source offset %#llx", row, row_bytes, (unsigned long long)soff);
    if (base + bytes > t->L.size) B2T_SKIP("level storage %#llx + %#llx beyond the texture's %#llx", (unsigned long long)base, (unsigned long long)bytes, (unsigned long long)t->L.size);
    if (groups > V.props.limits.maxComputeWorkGroupCount[0]) B2T_SKIP("%llu workgroups, limit %u", (unsigned long long)groups, V.props.limits.maxComputeWorkGroupCount[0]);
    if (!tiled_wb_pipeline()) B2T_SKIP("the block-linear pipeline was not made");
    VkDeviceSize align = V.props.limits.minStorageBufferOffsetAlignment, dst_off = 0, so = soff; VkBuffer dst;
    if (!vka_addr((uintptr_t)t->mem + base, bytes, &dst, &dst_off, NULL)) B2T_SKIP("the level storage %p + %#llx (%#llx bytes) is not in placed guest RAM", (void *)t->mem, (unsigned long long)base, (unsigned long long)bytes);   // PEANUTS(upstream-candidate): the level alone, not all of the texture: what a lazily placed pool has placed in one piece
    if (dst_off % 4) B2T_SKIP("storage offset %#llx not 4-byte aligned", (unsigned long long)dst_off);
    VkDeviceSize dst_base = dst_off / align * align, dst_bytes = dst_off - dst_base + bytes, src_base = so / align * align, src_bytes = so - src_base + span;
    if (dst_bytes > V.props.limits.maxStorageBufferRange || src_bytes > V.props.limits.maxStorageBufferRange) B2T_SKIP("storage range %#llx / source range %#llx over the limit %#x", (unsigned long long)dst_bytes, (unsigned long long)src_bytes, V.props.limits.maxStorageBufferRange);
    #undef B2T_SKIP
    vka_barrier(cb);   // the source: written by the transfers before it; the storage: read by the copies before it
    VkDescriptorBufferInfo buffers[2] = {{sbuf, src_base, src_bytes}, {dst, dst_base, dst_bytes}};
    VkWriteDescriptorSet writes[2];
    for (uint32_t i = 0; i < 2; i++)
        writes[i] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = i, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &buffers[i]};
    uint32_t g[] = {(uint32_t)((so - src_base) / 4), (uint32_t)((dst_off - dst_base) / 4), row_bytes, (uint32_t)(row / 4), rows, gobs, th, (uint32_t)(bytes / 4), (uint32_t)nvn_gob_switch2};
    vk.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_tiled_wb_pipe);
    vk.vkCmdPushDescriptorSetKHR(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_tiled_wb_layout, 0, 2, writes);
    vk.vkCmdPushConstants(cb, g_tiled_wb_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof g, g);
    vk.vkCmdDispatch(cb, (uint32_t)groups, 1, 1);
    // PEANUTS(upstream-candidate): recorded between the game's dispatches (copy_bt), so their last compute push is no longer what is bound (another layout disturbs set 0): the next
    // dispatch pushes again (vka_draw.c push_same), as after nf_pass and the NaN scan. Without it a dispatch with the same descriptors as the one before the copy
    // ran with this pass's two storage buffers bound
    vka_dyn_invalidate();
    vka_barrier(cb);   // later copies and reads of the storage see it
    vka_tex_gw_opaque((uint64_t)(uintptr_t)t->mem + base, bytes);   // other images over the range are uploaded again once the write is done (the copy's own image is gpu_owned: it keeps its content)
    static _Atomic unsigned logs; unsigned n = atomic_fetch_add(&logs, 1);
    if (n < 8 || !(n & 1023)) VLOG("buffer -> texture copy #%u into serial %llu %ux%u format %#x level %u layer %u: mirrored into its block-linear storage %p+%#llx (%#llx bytes)", n + 1, (unsigned long long)im->serial, im->w, im->h,
                                   im->d.format, level, layer, (void *)t->mem, (unsigned long long)base, (unsigned long long)bytes);
    return 1;
}

static void img_written_core(vka_img *im, int color_level, int bc_mode, const bc_rect *rc, const char *file, int line) {   // PEANUTS: bc_mode 0=full, 1=rect, 2=deferred
    if (!im) return;
    if (im->par) {
        img_written_core(im->par, color_level >= 0 ? color_level + (int)im->lvk : -1, rc ? 0 : bc_mode, NULL, file, line);   // PEANUTS: a level child's write syncs the parent whole (its rect's level is the parent's already)
        color_level = -1;   // the Vulkan subresource belongs to the parent
    }
    if (im->is_video) return;
    pthread_mutex_lock(&g_tmu);
    // A zero-shared image must have memory of its own before any write (vka_tex_own at the write's site): this one did not, so every image sharing its memory sees the write
    if (im->m.z) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("zero-shared image serial %llu %ux%u format %#x written at %s:%d without memory of its own (a write path without vka_tex_own): the images that share its memory see the write",
                                                                            (unsigned long long)im->serial, im->w, im->h, im->d.format, file, line); }
    if (!im->gpu_owned && im->m.size >= big_min()) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 64)   // large images: the first GPU write (DM_VK_BIGIMG_MB)
        VLOG("large image serial %llu %ux%u layers %u format %#x (%.1f MiB): first GPU write at frame %llu (%s:%d), sampled by %u draws before, %u other textures over its storage", (unsigned long long)im->serial,
             im->w, im->h, im->layers, im->d.format, im->m.size / 1048576.0, (unsigned long long)vka_frame(), file, line, im->nsamp, im->novl); }
    im->gpu_owned = 1;
    if (!t_no_wr_stamp) vktl_gpu_wrote(&im->wr_last, &im->wr_run, vka_frame());   // PEANUTS: drawn once or redrawn (vktl_gpu_redrawn, the pressure prune)
    tf_gpu_wrote_locked(im);   // (texture follow: the GPU-written ranges)
    im->last_fence = vka_fence_last();
    if (bc_mode == 0) bc_sync_queue_locked(im); // PEANUTS (PR #167)
    else if (bc_mode == 1) bc_sync_queue_rect_locked(im, rc);   // PEANUTS: subregion BC alias sync
    if (atomic_load_explicit(&vka_rb_track, memory_order_relaxed)) rb_written_locked(im);   // PEANUTS: texture readback: the write, its batch and (from the site's vka_rb_color) a colour target's use are noted, once a companion has asked for a texture
    if (img_wb_kind(im)) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 32)   // which GPU writes a copied-back linear texture takes (the copy-back covers the whole image)
        VLOG("linear texture serial %llu %ux%u format %#x: GPU write at frame %llu (%s:%d)%s", (unsigned long long)im->serial, im->w, im->h, im->d.format,
             (unsigned long long)vka_frame(), file, line, im->wb_pending ? ", a copy-back already queued" : ""); }
    if (img_wb_kind(im)) wb_queue_locked(im);   // PEANUTS: a linear copy-back, or below the render-written mips of a block-linear texture
    else if (color_level >= 0 && color_level < 32 && V.push_desc
             && VKA_ENV("DM_VK_TILED_WB", 1) && tiled_wb_kind(im)) {
        wb_queue_locked(im);
        if (im->wb_pending) im->tiled_wb_levels |= UINT32_C(1) << color_level;
    }
    pthread_mutex_unlock(&g_tmu);
}
void vka_img_written_at(vka_img *im, int color_level, const char *file, int line) { img_written_core(im, color_level, 0, NULL, file, line); }   // PEANUTS
void vka_img_written_rect_at(vka_img *im, int color_level, uint32_t lv, uint32_t l0, uint32_t nl, uint32_t x, uint32_t y, uint32_t w, uint32_t h, const char *file, int line) {   // PEANUTS
    bc_rect rc = {lv, l0, nl, x, y, w, h};
    img_written_core(im, color_level, 1, &rc, file, line);
}
void vka_img_color_written_nobc_at(vka_img *im, int color_level, const char *file, int line) { img_written_core(im, color_level, 2, NULL, file, line); }   // PEANUTS
void vka_tex_writeback(VkCommandBuffer cb) {
    pthread_mutex_lock(&g_tmu);
    int any = 0;
    for (int i = 0; i < g_nwb; i++) {
        vka_img *im = g_wb[i];
        if (!im) continue;   // PEANUTS: cancelled (wb_cancel_locked); block-linear mips are packed by tiled_wb_record
        im->wb_pending = 0;
        if (im->tiled_wb_levels) {
            if (tiled_wb_record(cb, im, im->tiled_wb_levels)) any = 0;   // its compute pass wrote guest storage: a later linear copy-back takes its own barrier
            else VRED_ONCE("block-linear texture serial %llu %ux%u format %#x: rendered mips %#x not written back into its storage: the CPU reads what it held",
                           (unsigned long long)im->serial, im->w, im->h, im->d.format, im->tiled_wb_levels);
            im->tiled_wb_levels = 0;
            unref_locked(im);
            continue;
        }
        uint32_t bpb = im->f.bpb, h = im->h; size_t row = im->d.stride ? im->d.stride : (size_t)im->w * bpb;
        // The copy needs the storage in one buffer per region, and a row must not be split: a pool placed by parts, a part joined or given back, or any other split of the run leaves the
        // storage in several segments. Ask per contiguous run of rows (vka_addr_run answers for the segment that holds the address) and copy each run into its own buffer: a run that
        // ends inside a row, or a row not in placed memory at all, is the only case left to refuse.
        size_t align = bpb % 4 ? 4 * (size_t)bpb : bpb;
        VkBufferImageCopy cs[8]; VkBuffer cbuf[8]; int nrun = 0, bad = (im->pgen && nvn_pool_live(im->pool, NULL, NULL) != im->pgen) || row % bpb;
        for (int r = 0; r < (int)h && !bad; ) {
            VkBuffer b = VK_NULL_HANDLE; VkDeviceSize o = 0;
            uint64_t got = vka_addr_run((uint64_t)(uintptr_t)im->mem + (uint64_t)r * row, (uint64_t)row * (h - (uint32_t)r), &b, &o);
            uint64_t rows = got / row;
            if (!got || !rows || !b || o % align) { bad = 1; break; }
            if (rows > h - (uint32_t)r) rows = h - (uint32_t)r;
            if (nrun == (int)(sizeof cs / sizeof *cs)) { bad = 1; break; }
            cs[nrun] = (VkBufferImageCopy){o, (uint32_t)(row / bpb), (uint32_t)rows, {im->aspect, 0, 0, 1}, {0, (int32_t)r, 0}, {im->w, (uint32_t)rows, 1}};
            cbuf[nrun++] = b; r += (int)rows;
        }
        if (bad) { char segs[160]; vka_mem_describe((uint64_t)(uintptr_t)im->mem, segs, sizeof segs);
            VRED_ONCE("linear texture serial %llu (format %#x, row %zu): cannot be copied back into its storage (%s): the CPU reads what it held", (unsigned long long)im->serial, im->d.format, row, segs);
            unref_locked(im); continue; }
        if (!any) { vka_barrier(cb); any = 1; }
        for (int k = 0; k < nrun; k++) vk.vkCmdCopyImageToBuffer(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, cbuf[k], 1, &cs[k]);
        im->wb_fence = vka_fence_last();   // (the submission this copy is recorded in, as vka_img_written's last_fence: vka_wbfollow.h)
        static _Atomic int n; if (atomic_fetch_add(&n, 1) < 4) VLOG("linear texture serial %llu %ux%u format %#x: the GPU's content copied back into its storage", (unsigned long long)im->serial, im->w, h, im->d.format);
        unref_locked(im);
    }
    g_nwb = 0;
    pthread_mutex_unlock(&g_tmu);
}
int mtl_tex_gpu_owned(uint64_t serial) {   // hle_nvn.c nvn_ft_poll: the GPU has written the image (render target, copy or clear destination)
    pthread_mutex_lock(&g_tmu); smap_ent *e = map_get(serial); int r = e && e->im && (e->im->gpu_owned || (e->im->par && e->im->par->gpu_owned)); pthread_mutex_unlock(&g_tmu); return r;
}
// Texture follow's counters (vka_texfollow.h VKA_TF_*), cumulative: the frame table's @tf_* columns (hle_nvn.c) and the line below
_Static_assert(VKA_TF_N == NVN_TF_N, "nvn_obj.h NVN_TF_N counts the VKA_TF_* decisions");
void nvn_tex_follow_counts(uint64_t *c) { pthread_mutex_lock(&g_tmu); memcpy(c, g_tf_n, sizeof g_tf_n); pthread_mutex_unlock(&g_tmu); }
// One line per summary window (hle_nvn.c tsummary) while the rule is on or a profile key is: the decisions per frame, with the costs they bring (the dirty tracker's write
// faults and mprotect work, upload bytes), so the A/B arms (a key in force, DM_VK_TEX_FOLLOW=2 with the key ignored) compare line by line
void vka_tex_follow_line(unsigned long long frame) {
    int m = nvn_tex_follow(), kf = DM_GAME_TEX_FLUSH_UPLOAD != 0, kd = DM_GAME_TEX_DIRTY_UPLOAD != 0;
    if (!m && !kf && !kd) return;
    static uint64_t pc[VKA_TF_N], pfa, pmc, pmp, pmn, pub, pfm; static unsigned long long pf;
    uint64_t c[VKA_TF_N], fa, pr, mc, mp, mn, ub = mtl_upload_bytes(), fl = 0, fm = 0; int ngw, ntrk = 0, ntf = 0;
    nvn_dirty_stats(&fa, &pr); nvn_dirty_mp_stats(&mc, &mp, &mn); nvn_ft_stats(&fl, &fm);
    pthread_mutex_lock(&g_tmu);
    memcpy(c, g_tf_n, sizeof c); ngw = g_tfgw.n;
    for (int i = 0; i < g_nlive; i++) if (g_live[i]->track && !g_live[i]->gpu_owned) { ntrk++; ntf += g_live[i]->tf; }
    pthread_mutex_unlock(&g_tmu);
    if (pf && frame > pf) {
        double nf = (double)(frame - pf);
        #define D(i) ((c[i] - pc[i]) / nf)
        VLOG("texture follow up to frame %llu: mode %d (profile keys flush %d dirty %d, in force %d / %d); per frame: first uses tracked %.2f by a key, %.2f by the rule (%.2f empty), declined over GPU content %.2f; "
            "flushes marked %.2f (registered %llu; rule: before first use %.2f, after %.2f, declined %.2f); rule re-uploads %.2f, declined after a GPU write %.2f; write faults %.1f, mprotect calls %.1f pages %.1f ms %.3f; uploads %.2f MB; "
            "tracked images %d (%d by the rule), GPU-written ranges %d",
            frame, m, kf, kd, vka_tf_key(m, kf), vka_tf_key(m, kd), D(VKA_TF_FIRST_KEY), D(VKA_TF_FIRST), D(VKA_TF_FIRST_EMPTY), D(VKA_TF_FIRST_GPU),
            (fm - pfm) / nf, (unsigned long long)fl, D(VKA_TF_FLUSH_NEW), D(VKA_TF_FLUSH_REDO), D(VKA_TF_FLUSH_GPU), D(VKA_TF_REUP), D(VKA_TF_SKIP_GPU),
            (fa - pfa) / nf, (mc - pmc) / nf, (mp - pmp) / nf, (mn - pmn) / 1e6 / nf, (ub - pub) / 1048576.0 / nf, ntrk, ntf, ngw);
        #undef D
    }
    memcpy(pc, c, sizeof pc); pfa = fa; pmc = mc; pmp = mp; pmn = mn; pub = ub; pfm = fm; pf = frame;
}
unsigned mtl_cpu_tex_count(void) {   // live images whose content follows their storage
    pthread_mutex_lock(&g_tmu); unsigned n = 0; for (int i = 0; i < g_nlive; i++) n += g_live[i]->track && !g_live[i]->gpu_owned; pthread_mutex_unlock(&g_tmu); return n;
}
void mtl_pkg_stats(uint64_t *uploads, uint64_t *reuploads) { if (uploads) *uploads = g_st_up[ST_TRACK] + g_st_up[ST_FILL] + g_st_up[ST_SPARSE]; if (reuploads) *reuploads = g_reup; }
// The CPU wrote the texture's storage: uploaded at its first use, or again at the next submission unless the GPU has written it since (then the GPU's content wins)
// PEANUTS(upstream-candidate): the queue holds the images, not their serials. im->serial is the serial of the texture an image was made for; once the game finalized that
// texture (mtl_tex_release: map_del) an image taken over by a newer texture of the same storage was not found by it, its entry was skipped with cpu_dirty left set, and
// redo_add_locked refused it from then on: no CPU write reached it again. An entry is no reference: unref_locked takes an image out (redo_forget_locked) before it is freed,
// on every path (release, eviction, a finalized pool), and cpu_dirty says whether an image is in the queue at all
static vka_img **g_redo; static int g_nredo, g_redocap;
static void redo_add_locked(vka_img *im) {   // (g_tmu held) its guest storage holds a write the next prepare must read again
    if (im && im->par) im = im->par;   // (a level child's storage is its parent's: the parent is uploaded)
    if (!im || im->gpu_owned || im->cpu_dirty) return;
    if (g_nredo == g_redocap) { int ncap = g_redocap ? g_redocap * 2 : 64; vka_img **nq = realloc(g_redo, (size_t)ncap * sizeof *nq); if (!nq) return; g_redo = nq; g_redocap = ncap; }   // PEANUTS(upstream-candidate)
    im->cpu_dirty = 1;
    g_redo[g_nredo++] = im;   // PEANUTS(upstream-candidate)
}
static void redo_forget_locked(vka_img *im) {   // PEANUTS(upstream-candidate): (g_tmu held) im is about to be freed: its entry is emptied (the prepare skips it)
    for (int i = 0; i < g_nredo; i++) if (g_redo[i] == im) g_redo[i] = NULL;
    im->cpu_dirty = 0;
}
static void rw_fallback_whole_locked(vka_img *im);   // PEANUTS(upstream-candidate)
void mtl_tex_cpu_written(const tex_t *t) {
    pthread_mutex_lock(&g_tmu);
    smap_ent *e = map_get(t->serial);
    if (!e) { cpuw_take(t->serial, 1); tf_mark_mode0(t->serial); }
    else if (e->im) { tf_img_mode0(e->im); rw_fallback_whole_locked(e->im); }   // PEANUTS(upstream-candidate)
    pthread_mutex_unlock(&g_tmu);
}

typedef struct {
    vka_img *im;
    uint32_t level, layer;
    int32_t x, y, z;
    uint32_t w, h;
    uint8_t *data;
    size_t size;
    int copied;   // the drain recorded its copy (two copies over the same texels need a barrier between them)
} tex_region_write_t;
static tex_region_write_t *g_reg_writes;
static int g_nreg_writes, g_reg_writes_cap;
// Unreal grows a texture by copying the old mip chain into the new one, then writing the finer levels from the CPU. Giving the GPU ownership of the entire destination
// on that first copy drops those CPU writes. Frame 492 of Yoshi 1.0.1: 53 BC images with mip 0 all zero on the GPU and texels in the pool (including the 4096-wide lightmaps).
// PEANUTS(upstream-candidate): mirror the level in guest layout like Metal. NVN's SPARSE texture layout in a CPU-accessible physical pool is fine; a virtual pool is not.
// PEANUTS(upstream-candidate) begin: also mirror NVN_TEXTURE_TARGET_2D_ARRAY layers and SPARSE plain-pool destinations (UE4 RHIAsyncReallocateTexture2D landscape heightmaps/materials),
// for every game since 0.1.11; the profile key sparse_plain_all off or DM_VK_SPARSE_PLAIN_ALL=0 keeps 2D-only and registered-destination mirroring, as before.
static int mirror_mip_storage(const tex_t *t, vka_img *im, unsigned lv, unsigned layer0, const NVNcopyRegion *r, int dst, int sp_all) {
    unsigned pf = 0;
    if (!t->mem || t->mem != im->mem || !t->pool || t->pool != im->pool || !im->pgen || im->pgen != nvn_pool_live(t->pool, &pf, NULL) ||
        (pf & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_VIRTUAL)) || im->gpu_owned || im->vpool || im->par || im->rsc ||
        memcmp(&t->d, &im->d, sizeof t->d) || im->samples != 1 || (!sp_all && im->layers != 1) || im->f.kind >= 3 ||
        !sparse_plain_mirror_target(t->d.target == NVN_TEXTURE_TARGET_2D, t->d.target == NVN_TEXTURE_TARGET_2D_ARRAY, sp_all) || lv >= t->d.levels || lv >= 32 ||
        (t->d.flags & (NVN_TEXTURE_FLAGS_IMAGE | NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET))) return 0;
    uint32_t w = t->d.width >> lv, h = t->d.height >> lv;
    if (!sp_all && (r->zoffset || (r->depth != 1 && r->depth != 0))) return 0;
    int nz = r->depth > 0 ? r->depth : 1;
    if (r->xoffset || r->yoffset || r->zoffset < 0 ||
        r->width != (int)(w ? w : 1) || r->height != (int)(h ? h : 1)) return 0;
    unsigned la0 = layer0 + (unsigned)r->zoffset;
    if (la0 + (unsigned)nz > im->layers) return 0;
    for (int z = 0; z < nz; z++) {
        unsigned la = la0 + (unsigned)z;
        uint64_t off, len; sub_range(&t->d, &t->L, lv, la, &off, &len);
        if (!len || off > t->L.size || len > t->L.size - off) return 0;
        uintptr_t lo = (uintptr_t)t->mem + off;
        if (dm_guest_unmapped(lo, len)) return 0;
        // WriteTexels of a different mip/layer (often the fine one that just streamed in) need not land before this copy. A write into this level+layer makes the CPU mirror ambiguous.
        if (im->rw_pend) for (int i = 0; i < g_nreg_writes; i++) if (g_reg_writes[i].im == im && g_reg_writes[i].level == lv && (!sp_all || g_reg_writes[i].layer == la)) return 0;   // PEANUTS: with sparse_plain_all off any pending write on the level blocks, as before
        // A buffer write that prepare has not consumed can leave the image and storage with different bytes. An earlier buffer copy must not read our destination early.
        for (int i = 0; i < g_ngw; i++) {
            const gw_t *w_ = &g_gw[i];
            if ((w_->lo < lo + len && lo < w_->hi) || (dst && w_->kind == GW_COPY && w_->src < lo + len && lo < w_->src + (w_->hi - w_->lo))) return 0;
        }
    }
    return 1;
}
int vka_tex_mirror_mip(const p_copy_t2t *c, vka_img *s, vka_img *d) {   // called only after recording a plain image copy
    unsigned sl = c->has_sv && c->sv.set_levels ? c->sv.base_level : 0, dl = c->has_dv && c->dv.set_levels ? c->dv.base_level : 0;
    int sp_all = VKA_ENV("DM_VK_SPARSE_PLAIN_ALL", sparse_plain_all_default(DM_GAME_SPARSE_PLAIN_ALL)) != 0;
    unsigned sz0 = sp_all && c->has_sv && c->sv.set_layers ? c->sv.min_layer : 0, dz0 = sp_all && c->has_dv && c->dv.set_layers ? c->dv.min_layer : 0;
    if ((c->src->d.levels <= 1 && c->dst->d.levels <= 1) || s == d || c->src->d.format != c->dst->d.format || (c->flags & DM_COPY_RESOLVE)) return 0;
    // A new destination can still be entirely empty (ST_ZERO): its registration (or SPARSE in a plain CPU-accessible pool, unless sparse_plain_all is off) says to follow its first
    // CPU write. Take the flush registry lock before, not under, the image table lock (hle_nvn.c ft_flush calls mtl_tex_cpu_written under the registry lock).
    int registered = nvn_ft_tracked(c->dst->serial), sparse_plain = sparse_plain_mirror_dst((c->dst->d.flags & NVN_TEXTURE_FLAGS_SPARSE) != 0, VKA_ENV("DM_VK_SPARSE_PLAIN_TRACK", 1) != 0, sp_all), ok = 0;
    nvn_pool_use(1); pthread_mutex_lock(&g_tmu);
    // A raw global store names its pages only after completion; until the log is consumed, no guest level is known not to overlap it.
    if (g_gml_init) for (int i = 0; i < GML_N; i++) if (g_gml[i].used) goto out;
    if ((s->from_mem || s->track || s->wt) && (registered || sparse_plain || d->from_mem || d->track || d->wt) &&
        mirror_mip_storage(c->src, s, sl, sz0, &c->sr, 0, sp_all) && mirror_mip_storage(c->dst, d, dl, dz0, &c->dr, 1, sp_all) &&
        !nvn_tex_mirror_t2t(c->src, sl, sz0, &c->sr, c->dst, dl, dz0, &c->dr)) {
// PEANUTS(upstream-candidate) end
        d->from_mem = 1;
        // Tracked images see the mirror's dirty pages; WriteTexels images already have the VkImage copy. A previously empty / fill-once image starts following storage.
        if (!d->track && !d->wt) redo_add_locked(d);
        if (atomic_load_explicit(&vka_rb_track, memory_order_relaxed)) rb_written_locked(d);
        static unsigned n; if (n++ < 8) VLOG("streamed mip: serial %llu level %u -> serial %llu level %u (%dx%d): copied into guest storage too; destination keeps following CPU writes",
                                            (unsigned long long)c->src->serial, sl, (unsigned long long)c->dst->serial, dl, c->dr.width, c->dr.height);
        ok = 1;
    }
out:
    pthread_mutex_unlock(&g_tmu); nvn_pool_use(0);
    return ok;
}

// Texture follow (vka_texfollow.h): a flush over a registered texture (hle_nvn.c ft_flush, with no tex_flush_upload in force). As mtl_tex_cpu_written, except that a texture
// whose image is GPU content, or over whose storage a GPU-written image lies, is left as it is: the flush published CPU bytes beside it, not its content
void mtl_tex_flushed(const tex_t *t) {
    pthread_mutex_lock(&g_tmu);
    smap_ent *e = map_get(t->serial); vka_img *im = e ? e->im : NULL, *top = im && im->par ? im->par : im;
    const char *why = NULL;
    if (top && top->gpu_owned) why = "its image is GPU content";
    else if (gpu_image_over(t->mem)) why = "a GPU-written image starts at its storage";   // (another image: its own is not GPU content here)
    else if (tf_gpu_over(t->mem, t->L.size, top)) why = "a GPU-written image lies over its storage";
    if (why) {
        uint64_t k = g_tf_n[VKA_TF_FLUSH_GPU]++;
        if (k < 8) VLOG("texture follow: serial %llu %ux%u format %#x flushed by the CPU, not uploaded: %s (%llu so far)", (unsigned long long)t->serial, t->d.width, t->d.height, t->d.format, why, (unsigned long long)k + 1);
    } else if (!e) { cpuw_take(t->serial, 1); vksm_put(&g_tfcpuw, t->serial, NULL); g_tf_n[VKA_TF_FLUSH_NEW]++; }
    else if (im) {
        if (vka_tf_flush_takes(top->track)) top->tf = 1;   // (an image mode 0 tracks already stays mode 0's: vka_tf_flush_takes)
        if (top->tf && DM_GAME_TEX_FLUSH_UPLOAD) top->tf_key = 1;   // (mode 2: in place of tex_flush_upload's mark, which mode 0 tracks it with)
        rw_fallback_whole_locked(im); uint64_t k = g_tf_n[VKA_TF_FLUSH_REDO]++;
        if (k < 8) VLOG("texture follow: serial %llu %ux%u format %#x flushed by the CPU after its first use: uploaded again, then follows its storage (%llu so far)", (unsigned long long)t->serial, t->d.width, t->d.height, t->d.format, (unsigned long long)k + 1);
    }
    pthread_mutex_unlock(&g_tmu);
}
// Whether a region copy already recorded in this prepare writes texels this one also writes: the copies must then be separated by a barrier, since a write-after-write hazard
// between two transfer commands has no order of its own (a tile baked twice in one frame must keep the game's order)
static int reg_write_overlap(const tex_region_write_t *a, const tex_region_write_t *b) {
    if (!a->copied || a->im != b->im || a->level != b->level || a->layer != b->layer) return 0;
    return a->x < b->x + (int32_t)b->w && b->x < a->x + (int32_t)a->w && a->y < b->y + (int32_t)b->h && b->y < a->y + (int32_t)a->h;
}
// PEANUTS(upstream-candidate): drop queued region writes for im (caller holds g_tmu).
// drop_refs=0 is for vka_tex_drop_pool (which forces im->refs = 1 and destroys it);
// drop_refs=1 is for coalescing/fallback while im remains live, releasing each entry's reference.
static void rw_cancel_locked(vka_img *im, int drop_refs) {
    if (!im->rw_pend) return;
    int dropped = 0;
    for (int i = 0; i < g_nreg_writes; i++) {
        if (g_reg_writes[i].im == im) {
            free(g_reg_writes[i].data);
            g_reg_writes[i].data = NULL;
            g_reg_writes[i].im = NULL;
            g_reg_writes[i].copied = 0;
            dropped++;
        }
    }
    im->rw_pend = 0;
    while (g_nreg_writes > 0 && !g_reg_writes[g_nreg_writes - 1].im) g_nreg_writes--;
    if (drop_refs) {
        for (int i = 0; i < dropped; i++) unref_locked(im);
    }
}
// PEANUTS(upstream-candidate): above this many pending region writes for one image in a single submission, a single whole-image re-upload from guest storage
// is cheaper than recording hundreds/thousands of vkCmdCopyBufferToImage commands; scaled by storage size so large tile atlases (e.g. 85 MiB) keep region copies.
static uint32_t rw_coalesce_limit(const vka_img *im) {
    uint64_t lim = im->L.size >> 14;   // ~1 region copy per 16 KiB (64 for <=1 MiB, 128 for 2 MiB, capped at 2048)
    if (lim < 64) lim = 64;
    if (lim > 2048) lim = 2048;
    return (uint32_t)lim;
}
static void rw_fallback_whole_locked(vka_img *im) {
    // Schedule whole-image upload from guest storage and drop any queued region writes for dst/im so vka_tex_prepare's drain (after g_redo) cannot overwrite it with older bytes.
    vka_img *dst = im->par ? im->par : im;
    redo_add_locked(dst);
    rw_cancel_locked(dst, 1);
    if (im != dst) rw_cancel_locked(im, 1);
}
// PEANUTS begin: the overlap check of a prepare's region copies without the scan of every earlier copy. Metroid Dread redraws its map after Game Over → Continue with one
// WriteTexels per texel (main+0x160e80), tens of thousands of disjoint 1×1 copies in one prepare; checking each against all before it (O(n²), never an early exit, g_tmu
// held) kept the replay thread there for minutes while the game thread waited for g_tmu: no frames, the music on (issue #8). Only copies since the last barrier can
// overlap a new one; small copies (RW_SMALL texels or fewer) are kept as texels in a hash set, larger ones in a list scanned exactly, and a barrier empties both
enum { RW_SMALL = 16 };
static uint64_t *g_rw_set; static uint32_t g_rw_cap, g_rw_n;   // texel keys of the small copies since the last barrier (open addressing, 0 = empty)
static int *g_rw_large, g_rw_nlarge, g_rw_large_cap;            // indices of the larger copies since the last barrier
static uint64_t rw_key(const vka_img *im, uint32_t level, uint32_t layer, int32_t x, int32_t y) {
    uint64_t k = (uint64_t)(uintptr_t)im * 0x9E3779B97F4A7C15ull ^ ((uint64_t)level << 56) ^ ((uint64_t)layer << 44) ^ ((uint64_t)(uint32_t)y << 22) ^ (uint64_t)(uint32_t)x;
    return k ? k : 1;
}
static int rw_set_has(uint64_t k) {
    if (!g_rw_cap) return 0;
    for (uint32_t i = (uint32_t)(k >> 7) & (g_rw_cap - 1);; i = (i + 1) & (g_rw_cap - 1)) { if (g_rw_set[i] == k) return 1; if (!g_rw_set[i]) return 0; }
}
static void rw_set_add(uint64_t k) {
    if ((g_rw_n + 1) * 2 > g_rw_cap) {   // grow at half full
        uint32_t nc = g_rw_cap ? g_rw_cap * 2 : 4096; uint64_t *ns = calloc(nc, sizeof *ns); if (!ns) return;
        for (uint32_t i = 0; i < g_rw_cap; i++) if (g_rw_set[i]) { uint32_t j = (uint32_t)(g_rw_set[i] >> 7) & (nc - 1); while (ns[j]) j = (j + 1) & (nc - 1); ns[j] = g_rw_set[i]; }
        free(g_rw_set); g_rw_set = ns; g_rw_cap = nc;
    }
    uint32_t i = (uint32_t)(k >> 7) & (g_rw_cap - 1);
    while (g_rw_set[i]) { if (g_rw_set[i] == k) return; i = (i + 1) & (g_rw_cap - 1); }
    g_rw_set[i] = k; g_rw_n++;
}
static void rw_reset(void) { if (g_rw_n) memset(g_rw_set, 0, (size_t)g_rw_cap * sizeof *g_rw_set); g_rw_n = 0; g_rw_nlarge = 0; }
static int rw_small(const tex_region_write_t *w) { return (uint64_t)w->w * w->h <= RW_SMALL; }
// whether w writes texels a copy since the last barrier wrote (same answer as reg_write_overlap over those copies)
static int rw_overlaps(const tex_region_write_t *w, int since) {
    if (rw_small(w)) {
        for (uint32_t y = 0; y < w->h; y++) for (uint32_t x = 0; x < w->w; x++) if (rw_set_has(rw_key(w->im, w->level, w->layer, w->x + (int32_t)x, w->y + (int32_t)y))) return 1;
        for (int k = 0; k < g_rw_nlarge; k++) if (reg_write_overlap(&g_reg_writes[g_rw_large[k]], w)) return 1;
        return 0;
    }
    for (int j = since; j < (int)(w - g_reg_writes); j++) if (reg_write_overlap(&g_reg_writes[j], w)) return 1;   // a large copy: every copy since the barrier
    return 0;
}
static void rw_note(int i) {   // copy i recorded
    const tex_region_write_t *w = &g_reg_writes[i];
    if (rw_small(w)) { for (uint32_t y = 0; y < w->h; y++) for (uint32_t x = 0; x < w->w; x++) rw_set_add(rw_key(w->im, w->level, w->layer, w->x + (int32_t)x, w->y + (int32_t)y)); return; }
    if (g_rw_nlarge == g_rw_large_cap) { int nc = g_rw_large_cap ? g_rw_large_cap * 2 : 64; int *nl = realloc(g_rw_large, (size_t)nc * sizeof *nl); if (!nl) return; g_rw_large = nl; g_rw_large_cap = nc; }
    g_rw_large[g_rw_nlarge++] = i;
}
// PEANUTS end

void mtl_tex_write_region(const tex_t *t, unsigned level, unsigned layer0, const NVNcopyRegion *r, const uint8_t *src, size_t row, size_t img) {
    if (!t || !r || !src) return;
    pthread_mutex_lock(&g_tmu);
    smap_ent *e = map_get(t->serial);
    vka_img *im = e ? e->im : NULL;
    if (!im) {
        cpuw_take(t->serial, 1); tf_mark_mode0(t->serial);
        pthread_mutex_unlock(&g_tmu);
        return;
    }
    vka_img *owner = im->par ? im->par : im;   // PEANUTS(upstream-candidate)
    if (im->gpu_owned || owner->gpu_owned || img_pool_dead(im)) {
        pthread_mutex_unlock(&g_tmu);
        return;
    }
    // A texture the game updates through WriteTexels gets its content from those writes (the region copies below, or a whole re-upload): it stops following its pages. Tracking
    // it write-protected the pool memory around it, which is shared with command memory, and a large atlas faulted tens of thousands of times (Splatoon Raiders: 57,000 faults,
    // texture prepare 65-79 ms; untracked 5,900 and 1 ms). Its protected pages fault once each and are not protected again. A game that also fills the texture with plain CPU
    // stores is not followed from here on: if one exists, this is where it shows (the texture stays as WriteTexels left it)
    if (im->track || im->mode == ST_TRACK) { im->track = 0; im->mode = ST_FILL; }
    tf_img_untracked(im);
    im->wt = 1;
    if (owner->cpu_dirty) {
        // PEANUTS(upstream-candidate): a whole-image re-upload from guest storage is already scheduled, and write_region_bl already wrote the pixels there
        if (owner->rw_pend) rw_cancel_locked(owner, 1);
        if (im != owner && im->rw_pend) rw_cancel_locked(im, 1);
        pthread_mutex_unlock(&g_tmu);
        return;
    }
    const vka_fmt *f = &im->f;
    int nz = r->depth ? r->depth : 1;
    // The raw guest bytes are only the image's texels when no conversion lies between them (depth/stencil, video, a mapped format: the whole-image upload handles those),
    // and only valid Vulkan usage inside the image: otherwise the storage holds the write and the next prepare reads all of it
    uint32_t lw = im->w >> level ? im->w >> level : 1, lh = im->h >> level ? im->h >> level : 1;
    // (an image from a finer texture level, a soft or sparse texture's: im->base, its levels are not the texture's; the whole re-upload maps them)
    if (f->kind >= 3 || im->m.z || im->is_video || im->par || im->base || im->rsc /* PEANUTS: a scaled image (DM_RES_SCALE): the region is the texture's pixels; the whole upload makes it 1x first */ || level >= im->levels || r->zoffset < 0 || nz < 0 || layer0 + (unsigned)r->zoffset + (unsigned)nz > im->layers ||
        r->xoffset < 0 || r->yoffset < 0 || r->width <= 0 || r->height <= 0 ||
        (uint64_t)r->xoffset + (uint64_t)r->width > lw || (uint64_t)r->yoffset + (uint64_t)r->height > lh) {
        rw_fallback_whole_locked(im);   // PEANUTS(upstream-candidate)
        pthread_mutex_unlock(&g_tmu);
        return;
    }
    uint32_t bx = (r->width + f->bw - 1) / f->bw;
    uint32_t by = (r->height + f->bh - 1) / f->bh;
    size_t row_bytes = (size_t)bx * f->bpb;
    size_t slice_bytes = row_bytes * by;
    size_t src_row = row ? row : row_bytes;
    size_t src_img = img ? img : src_row * by;
    if (!slice_bytes) {
        pthread_mutex_unlock(&g_tmu);
        return;
    }
    if ((uint64_t)im->rw_pend + (uint64_t)(unsigned)nz > rw_coalesce_limit(im)) {   // PEANUTS(upstream-candidate)
        static int n_rw_coal;
        if (n_rw_coal++ < 8)
            VLOG("region write serial %llu (%ux%u): %u pending writes coalesced into whole-image upload",
                 (unsigned long long)im->serial, im->w, im->h, im->rw_pend);
        rw_fallback_whole_locked(im);
        pthread_mutex_unlock(&g_tmu);
        return;
    }
    for (int z = 0; z < nz; z++) {
        uint8_t *data = malloc(slice_bytes);
        if (!data) {
            rw_fallback_whole_locked(im);   // PEANUTS(upstream-candidate)
            break;
        }
        for (uint32_t y = 0; y < by; y++) {
            memcpy(data + (size_t)y * row_bytes,
                   src + (size_t)z * src_img + (size_t)y * src_row,
                   row_bytes);
        }
        if (g_nreg_writes == g_reg_writes_cap) {
            int ncap = g_reg_writes_cap ? g_reg_writes_cap * 2 : 32;   // PEANUTS(upstream-candidate)
            tex_region_write_t *nw = realloc(g_reg_writes, (size_t)ncap * sizeof *g_reg_writes);
            if (!nw) {
                free(data);
                rw_fallback_whole_locked(im);
                break;
            }
            g_reg_writes = nw;
            g_reg_writes_cap = ncap;
        }
        g_reg_writes[g_nreg_writes++] = (tex_region_write_t){
            .im = im,
            .level = level,
            .layer = layer0 + (unsigned)(r->zoffset + z),
            .x = r->xoffset,
            .y = r->yoffset,
            .z = 0,
            .w = (uint32_t)r->width,
            .h = (uint32_t)r->height,
            .data = data,
            .size = slice_bytes,
        };
        im->refs++;
        im->rw_pend++;   // PEANUTS: (not evicted while it waits: vka_tex_prune_locked)
        im->sb_ok = 0;   // PEANUTS: DM_VK_REUP_SAME: a region write changes the image
    }
    pthread_mutex_unlock(&g_tmu);
}

// ---------- Descriptor tables ----------
// One update-after-bind set: binding 0 the texture pool (sampled images, up to 2^20), 1 the sampler pool (up to 4096), 2 images (storage). A registration writes its slot at the next
// submission. Nothing draws yet, so no command buffer holds the set while it is written
static samp_par *g_sreg; static int g_nsreg;
static int *g_sdirty; static int g_nsd, g_sdcap;
static uint8_t *g_sdflag;
static VkDescriptorSetLayout g_dsl; static VkDescriptorPool g_dpool; static VkDescriptorSet g_set;
static uint32_t g_ntex_slots, g_nsamp_slots, g_nimg_slots;
typedef struct { samp_par p; VkSampler s; } samp_ent; static samp_ent *g_samp; static int g_nsamp;
static VkSampler (*g_sres)[2]; static int g_nsres;   // PEANUTS: registered sampler and its nearest-only variant, found once per registration
static VkImageView g_null_view;

// ---------- Texture pool reads (DM_VK_POOL_FB) ----------
// A shader whose texture handle the translator could not trace to a slot reads the pool (set 1 binding 0) at an ID the host never sees: agl / gsys lit materials read their
// lightmaps from handles in material records in a storage buffer. A pool slot names only an image already made (write_tex), and no draw binds those textures, so they were
// never made (Ocarina of Time's black walls in Link's house); making an image for every registered texture instead (DM_VK_EAGER_TEX=1) made 6,000 images, 3-4.5 GiB, and
// Android's low-memory killer closed the game (issue #97). Here the GPU reports the IDs it reads: every module made carries vka_spv_pool_fb's code (vka_shader.c hook), which
// sets bit id of a 2^20-bit bitmap (set VKA_POOL_FB_SET binding VKA_POOL_FB_BINDING, a set of its own) before each pool read. Each submission with a draw or dispatch that reads the pool ends with the
// bitmap's first ceil(registered IDs / 8) bytes copied into a host-visible ring slot and then, behind a barrier, the bitmap cleared (vka_tex_pfb_commit); the next vka_tex_prepare after that
// submission's fence takes the slot (pfb_consume_locked). An ID read whose slot holds the null view is written again at this submission with its image made (PFB_WANT:
// write_tex makes it, as a draw's first use would); an ID read whose slot names its image stamps that image used (last_frame, last_fence), so the image cache's LRU prune
// treats pool reads as uses. An image no longer read goes as any other; its slot gets the null view, and a later read makes it again (one frame of the null view). A
// texture first read through the pool reads 0 for the frame that reports it. Memory: the bitmap 128 KiB and the ring 8 x 128 KiB of host-visible memory, a byte per ID.
// The bitmap has a set of its own, bound with the pool's set in one call: in the pool's set (as binding 3 after its 2^20 sampled images, 2^12 samplers and 2^16 storage
// images) Qualcomm's driver never wrote it (0x8034a02c: no bit in 3,602 readbacks; the probe pfbbisect: not written beside 2^20 sampled images, written beside 2^19 or
// fewer, and written in another set), while Turnip did.
// DM_VK_POOL_FB (restart): 1 (default) on, 0 off (the pool's reads name only images made otherwise, as 0.2.2-0.2.7). Pixel modules get early
// depth tests. Needs fragmentStoresAndAtomics and update-after-bind storage buffers beyond set 0's
// (a vertex-pipeline module also vertexPipelineStoresAndAtomics, else it reports nothing). Idea and bitmap layout after Anka Native's texture-use feedback (MIT, copyright 2026
// seedds and 2026 EddizEge), which needs a library built with it; here no library change
enum { PFB_BYTES = 1 << 17, PFB_RING = 8, PFB_WANT = 1, PFB_NULL = 2, PFB_MADE = 4 };
static _Atomic int g_pfb = -1;   // -1 not decided; 0 off; 1 on (the bitmap and the ring made)
static vka_span g_pfb_map, g_pfb_ring;
static VkDescriptorSetLayout g_pfb_dsl; static VkDescriptorPool g_pfb_dpool; static VkDescriptorSet g_pfb_set;   // the bitmap's set (made in bindless_init)
static struct { uint64_t fence; uint32_t n; int busy; } g_pfb_r[PFB_RING];   // (under g_tmu)
static _Atomic int g_pfb_any;   // the submission being recorded has a draw or dispatch that reads the pool
static uint8_t *g_pfb_st;   // (under g_tmu) per texture ID: PFB_WANT, PFB_NULL (its slot was last written with the null view)
static uint64_t g_pfb_nrb, g_pfb_skip, g_pfb_hits, g_pfb_wants, g_pfb_made, g_pfb_made_b, g_pfb_again, g_pfb_logged;   // (under g_tmu)
static int pfb_avail(void) {
    int v = atomic_load(&g_pfb);
    if (v >= 0) return v;
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&mu);
    if ((v = atomic_load(&g_pfb)) >= 0) { pthread_mutex_unlock(&mu); return v; }
    v = VKA_ENV("DM_VK_POOL_FB", 1) != 0 && V.dev && V.uab;
    if (v && !V.fstores) { VRED("texture pool reads: the device has no fragmentStoresAndAtomics: pool reads are not reported (a texture read only through the pool is not made)"); v = 0; }
    if (v) {
        VkPhysicalDeviceVulkan12Properties p12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES};
        VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p12}; vk.vkGetPhysicalDeviceProperties2(V.pd, &p2);
        if (p12.maxPerStageDescriptorUpdateAfterBindStorageBuffers <= DMSH_VK_STAGE_BINDINGS || p12.maxDescriptorSetUpdateAfterBindStorageBuffers <= DMSH_VK_STAGE_BINDINGS) {
            VRED("texture pool reads: %u / %u update-after-bind storage buffers a stage / a layout leave no room beside set 0's: pool reads are not reported",
                 p12.maxPerStageDescriptorUpdateAfterBindStorageBuffers, p12.maxDescriptorSetUpdateAfterBindStorageBuffers); v = 0; }
        else if (V.props.limits.maxBoundDescriptorSets <= VKA_POOL_FB_SET) { VRED("texture pool reads: %u descriptor sets a pipeline: no room for the bitmap's set; pool reads are not reported", V.props.limits.maxBoundDescriptorSets); v = 0; }
    }
    if (v) {
        VkDeviceSize al = V.sb_align > 256 ? V.sb_align : 256;
        uint8_t *st = calloc(1u << 20, 1);
        if (!st || !vka_static(PFB_BYTES, al, &g_pfb_map) || !vka_static((VkDeviceSize)PFB_BYTES * PFB_RING, al, &g_pfb_ring)) { free(st); VRED("texture pool reads: no memory for the bitmap: not reported"); v = 0; }
        else {
            memset(g_pfb_map.ptr, 0, PFB_BYTES); memset(g_pfb_ring.ptr, 0, (size_t)PFB_BYTES * PFB_RING); g_pfb_st = st;
            // The bitmap's set (set VKA_POOL_FB_SET of every pipeline layout), written once: made here, at device init, before any module or pipeline layout
            VkDescriptorSetLayoutBinding fb = {VKA_POOL_FB_BINDING, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL, NULL};
            VkDescriptorSetLayoutCreateInfo fli = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &fb};
            VkDescriptorPoolSize fps = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
            VkDescriptorPoolCreateInfo fpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &fps};
            VkDescriptorSetAllocateInfo fai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorSetCount = 1, .pSetLayouts = &g_pfb_dsl};
            VkResult r;
            if ((r = vk.vkCreateDescriptorSetLayout(V.dev, &fli, NULL, &g_pfb_dsl)) || (r = vk.vkCreateDescriptorPool(V.dev, &fpi, NULL, &g_pfb_dpool)) ||
                ((fai.descriptorPool = g_pfb_dpool), (r = vk.vkAllocateDescriptorSets(V.dev, &fai, &g_pfb_set)))) {
                VRED("texture pool reads: the bitmap's descriptor set: %d; pool reads are not reported", r); g_pfb_set = VK_NULL_HANDLE; v = 0;
            } else {
                VkDescriptorBufferInfo bi = {g_pfb_map.buf, g_pfb_map.off, PFB_BYTES};
                VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_pfb_set, .dstBinding = VKA_POOL_FB_BINDING, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi};
                vk.vkUpdateDescriptorSets(V.dev, 1, &w, 0, NULL);
            }
        }
        if (v) VLOG("texture pool reads: the GPU reports the texture IDs shaders read through the pool (a bitmap in descriptor set %d); their images are made when read and kept while read (DM_VK_POOL_FB=0 off)", VKA_POOL_FB_SET);
    }
    atomic_store(&g_pfb, v);
    pthread_mutex_unlock(&mu);
    return v;
}
unsigned vka_tex_pfb_flags(void) {
    if (!pfb_avail()) return 0;
    return (V.vstores ? VKA_PFB_VTX_STORES : 0u) | VKA_PFB_EARLY;
}
void vka_tex_pfb_draw(void) { if (atomic_load_explicit(&g_pfb, memory_order_relaxed) > 0) atomic_store_explicit(&g_pfb_any, 1, memory_order_relaxed); }
void vka_tex_pfb_commit(VkCommandBuffer cb, uint64_t fence) {
    if (!cb || atomic_load(&g_pfb) <= 0 || !atomic_exchange(&g_pfb_any, 0)) return;
    pthread_mutex_lock(&g_tmu);
    uint32_t n = (uint32_t)(((uint64_t)g_gpu_end + 31) / 32 * 4), k = PFB_RING; if (n > PFB_BYTES) n = PFB_BYTES;   // PEANUTS(upstream-candidate)
    for (uint32_t i = 0; i < PFB_RING && k == PFB_RING; i++) if (!g_pfb_r[i].busy) k = i;
    if (!n || k == PFB_RING) { g_pfb_skip++; atomic_store(&g_pfb_any, 1); pthread_mutex_unlock(&g_tmu); return; }   // (every slot waiting: the bits stay for the next submission's copy)
    g_pfb_r[k].fence = fence; g_pfb_r[k].n = n; g_pfb_r[k].busy = 1;
    pthread_mutex_unlock(&g_tmu);
    VkMemoryBarrier b0 = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &b0, 0, NULL, 0, NULL);
    VkBufferCopy c = {g_pfb_map.off, g_pfb_ring.off + (VkDeviceSize)k * PFB_BYTES, n}; vk.vkCmdCopyBuffer(cb, g_pfb_map.buf, g_pfb_ring.buf, 1, &c);
    // The fill writes what the copy reads (a write-after-read hazard): without this barrier Vulkan lets the two transfers run in any order (a spec fix; Qualcomm's driver
    // reading no IDs has another cause, peanuts-docs/reference/rendering.md "Texture pool reads report nothing on Qualcomm's driver")
    VkMemoryBarrier bm = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &bm, 0, NULL, 0, NULL);
    vk.vkCmdFillBuffer(cb, g_pfb_map.buf, g_pfb_map.off, PFB_BYTES, 0);
    VkMemoryBarrier b1 = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_HOST_READ_BIT};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &b1, 0, NULL, 0, NULL);
}
static void dirty(int **list, int *n, int *cap, uint8_t **flag, int nslots, int id);
// Texture ID id was read through the pool (caller holds g_tmu)
static void pfb_hit(int id, uint64_t frame, uint64_t fence) {
    if (id <= 0 || (uint32_t)id >= g_ntex_slots) return;   // PEANUTS(upstream-candidate)
    const treg_ent *e = treg_lookup(id);
    if (!e->t.serial || e->img || (e->t.pool && e->pgen && nvn_pool_live(e->t.pool, NULL, NULL) != e->pgen)) return;   // (a storage image's ID is another table; a finalized pool's: null)
    g_pfb_hits++;
    smap_ent *se = map_get(e->t.serial); vka_img *im = se ? se->im : NULL;
    if (im) { if (im->last_frame < frame) im->last_frame = frame; if (im->last_fence < fence) im->last_fence = fence; }
    if (im && !(g_pfb_st[id] & PFB_NULL)) return;   // (its slot names its image)
    if (!(g_pfb_st[id] & PFB_WANT)) { g_pfb_st[id] |= PFB_WANT; g_pfb_wants++; }
    dirty(&g_tdirty, &g_ntd, &g_tdcap, &g_tdflag, 1 << 20, id);
}
static void pfb_consume_locked(void) {
    if (atomic_load(&g_pfb) <= 0) return;
    uint64_t done = vka_done(), frame = vka_frame(), fence = vka_fence_last();
    for (int k = 0; k < PFB_RING; k++) {
        if (!g_pfb_r[k].busy || g_pfb_r[k].fence > done) continue;
        const uint32_t *wd = (const uint32_t *)(g_pfb_ring.ptr + (size_t)k * PFB_BYTES);
        for (uint32_t i = 0, nw = g_pfb_r[k].n / 4; i < nw; i++)
            for (uint32_t x = wd[i]; x; x &= x - 1) pfb_hit((int)(i * 32 + (uint32_t)__builtin_ctz(x)), frame, fence);
        g_pfb_r[k].busy = 0; g_pfb_nrb++;
    }
    if (g_pfb_nrb >= g_pfb_logged + 1800 || (g_pfb_nrb && !g_pfb_logged)) {
        g_pfb_logged = g_pfb_nrb;
        VLOG("texture pool reads: %llu readbacks (%llu put off, every slot waiting), %llu IDs read in them, %llu slots made for a read (%llu images made, %.1f MiB, %llu of them for an ID made before: evicted and read again)",
             (unsigned long long)g_pfb_nrb, (unsigned long long)g_pfb_skip, (unsigned long long)g_pfb_hits, (unsigned long long)g_pfb_wants, (unsigned long long)g_pfb_made, g_pfb_made_b / 1048576.0, (unsigned long long)g_pfb_again);
    }
}

static void bindless_init_once(void);
// PEANUTS: once, from any thread (was a flag read on the replay thread alone): vka_tex_bindless_ready below
static void bindless_init(void) { static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, bindless_init_once); }
static void bindless_init_once(void) {
    if (!V.uab) { VRED("no update-after-bind descriptor indexing: the texture and sampler pools have no tables"); return; }
    VkPhysicalDeviceVulkan12Properties p12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES};
    VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p12}; vk.vkGetPhysicalDeviceProperties2(V.pd, &p2);
#define MIN(a, b) ((a) < (b) ? (a) : (b))
    // Every pipeline layout holds this set beside set 0, whose combined image samplers and storage images count against the same limits: RESERVE of each is left to set 0
    // (a stage's set-0 range is DMSH_VK_STAGE_BINDINGS bindings; 5 graphics stages)
    enum { RESERVE = 5 * DMSH_VK_STAGE_BINDINGS };
#define HEAD(lim) ((lim) > 2 * RESERVE ? (lim) - RESERVE : (lim) / 2)
    g_ntex_slots = MIN(1u << 20, HEAD(MIN(p12.maxDescriptorSetUpdateAfterBindSampledImages, p12.maxPerStageDescriptorUpdateAfterBindSampledImages)));
    // PEANUTS(upstream-candidate): sampler descriptor table sized for every pool's span, not just one; general fix (Three Houses), not Peanuts-specific. DM_VK_SAMP_SLOTS is a comparison switch.
    // 4096 was one pool's worth; a game whose command buffers bind more than one sampler pool gets each later pool its own base above the first (hle_nvn.c dpool_add), so the
    // table has to hold every pool's span, not just one. 32768 covers the sampler registration arrays' own size (mtl_reg_samp, vka_tex.c: "id >= 4096 * 8"), still capped by
    // the device's own reported limit through HEAD(MIN(...)) below (Fire Emblem: Three Houses: a 3,856-entry scene pool plus a 4,096-entry UI pool overflowed the old 4096 cap at ID 4352;
    // Dark Souls Remastered: 12 sampler pools of 2,304 entries, IDs to 27,647, overflowed the 16,384 cap at pool 8, and every sampler above it sampled through the default clamp sampler)
    g_nsamp_slots = MIN((uint32_t)VKA_ENV("DM_VK_SAMP_SLOTS", 4096 * 8), HEAD(MIN(p12.maxDescriptorSetUpdateAfterBindSamplers, p12.maxPerStageDescriptorUpdateAfterBindSamplers)));   // PEANUTS(upstream-candidate) (DM_VK_SAMP_SLOTS=4096: the one-pool table, 16384: the table before Dark Souls Remastered, for comparison)
    g_nimg_slots = MIN(1u << 16, HEAD(MIN(p12.maxDescriptorSetUpdateAfterBindStorageImages, p12.maxPerStageDescriptorUpdateAfterBindStorageImages)));
#undef HEAD
#undef MIN
    VkDescriptorSetLayoutBinding b[4] = {{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, g_ntex_slots, VK_SHADER_STAGE_ALL, NULL}, {1, VK_DESCRIPTOR_TYPE_SAMPLER, g_nsamp_slots, VK_SHADER_STAGE_ALL, NULL},
                                         {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, g_nimg_slots, VK_SHADER_STAGE_ALL, NULL}};
    VkDescriptorBindingFlags bf = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT, bfs[4] = {bf, bf, bf, 0};
    VkDescriptorPoolSize ps[4] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, g_ntex_slots}, {VK_DESCRIPTOR_TYPE_SAMPLER, g_nsamp_slots}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, g_nimg_slots}};
    uint32_t nb = g_nimg_slots ? 3 : 2;
    int pfb = pfb_avail();   // (the pool reads' bitmap has a set of its own, made with it: "Texture pool reads")
    VkDescriptorSetLayoutBindingFlagsCreateInfo bfi = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, .bindingCount = nb, .pBindingFlags = bfs};
    VkDescriptorSetLayoutCreateInfo li = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .pNext = &bfi, .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, .bindingCount = nb, .pBindings = b};
    VkDescriptorPoolCreateInfo pi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT, .maxSets = 1, .poolSizeCount = nb, .pPoolSizes = ps};
    VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorSetCount = 1, .pSetLayouts = &g_dsl};
    VkResult r;
    if ((r = vk.vkCreateDescriptorSetLayout(V.dev, &li, NULL, &g_dsl)) || (r = vk.vkCreateDescriptorPool(V.dev, &pi, NULL, &g_dpool)) || ((ai.descriptorPool = g_dpool), (r = vk.vkAllocateDescriptorSets(V.dev, &ai, &g_set)))) {
        VRED("bindless set (%u textures, %u samplers, %u images): %d", g_ntex_slots, g_nsamp_slots, g_nimg_slots, r); g_set = VK_NULL_HANDLE; return; }
    VLOG("bindless tables: %u textures, %u samplers, %u images (update after bind)%s", g_ntex_slots, g_nsamp_slots, g_nimg_slots, pfb ? "; the pool reads' bitmap in a set of its own" : "");
}
VkDescriptorSet vka_bindless_set(void) { return g_set; }
uint32_t vka_bindless_tex_slots(void) { return g_set ? g_ntex_slots : 0; }   // PEANUTS: the sampled table's length (vka_shader.c tabpool clamps the IDs a module loads to it)
VkDescriptorSetLayout vka_bindless_layout(void) { return g_dsl; }
// PEANUTS: the tables made before the first pipeline layout (vka_pso.c layout_slow). They were made at the first frame's textures (vka_tex_prepare), so a layout made
// before the game's first frame (the startup prewarm, the preparing step) had set 0 alone: another layout than the same shaders' at a draw of a later run, and the
// pipelines and shader parts compiled with it were never found in the driver's cache again (Super Mario Odyssey, 2026-11-20: 9 of 267 fetches in the run after the
// one that prepared them)
void vka_tex_bindless_ready(void) { if (V.dev) bindless_init(); }
VkDescriptorSetLayout vka_pfb_layout(void) { return atomic_load(&g_pfb) > 0 ? g_pfb_dsl : VK_NULL_HANDLE; }
VkDescriptorSet vka_pfb_set(void) { return atomic_load(&g_pfb) > 0 ? g_pfb_set : VK_NULL_HANDLE; }

static void dirty(int **list, int *n, int *cap, uint8_t **flag, int nslots, int id) {
    if (!*flag) *flag = calloc((size_t)nslots, 1);
    if ((*flag)[id]) return;
    (*flag)[id] = 1;
    if (*n == *cap) { *cap = *cap ? *cap * 2 : 256; *list = realloc(*list, (size_t)*cap * sizeof **list); }
    (*list)[(*n)++] = id;
}
static void treg(int id, const tex_t *t, const view_t *v, int img) {
    if (id <= 0) return;
    pthread_mutex_lock(&g_tmu);
    treg_ent *e = treg_add(id);
    if (!e) { pthread_mutex_unlock(&g_tmu); VRED_ONCE("cannot allocate texture registration %d", id); return; }
    // PEANUTS(upstream-candidate): NULL registration clears the ID; general fix (MK8D), not Peanuts-specific.
    // A NULL texture clears the ID (as nvn_mtl.m's mtl_reg_tex does): its slot reads the null view, every lookup sees it unregistered (serial 0). Mario Kart 8 Deluxe
    // PEANUTS(upstream-candidate): registers NULL into its texture pool at the title screen
    if (!t) {
        static _Atomic int n; if (!atomic_exchange(&n, 1)) VLOG("texture ID %d registered with no texture (a %s registration of NULL): the ID is cleared, its slot the null view", id, img ? "RegisterImage" : "RegisterTexture");
        memset(e, 0, sizeof *e);
    } else { e->t = *t; e->has_v = v != NULL; if (v) e->v = *v; e->img = (uint8_t)img; e->pgen = nvn_pool_live(t->pool, NULL, NULL); }
    if (id >= TREG_GPU) { pthread_mutex_unlock(&g_tmu); return; }   // PEANUTS(upstream-candidate): directly bound; not addressable in Vulkan set 1
    if (g_gpu_end <= id) g_gpu_end = id + 1;
    dirty(&g_tdirty, &g_ntd, &g_tdcap, &g_tdflag, 1 << 20, id);
    if (!g_tver) g_tver = calloc(1 << 20, sizeof *g_tver);
    if (g_tver) atomic_fetch_add_explicit(&g_tver[id], 1, memory_order_release);
    if (!g_tisbuf) g_tisbuf = calloc(1 << 20, 1);
    if (g_tisbuf) atomic_store_explicit(&g_tisbuf[id], t && (v && v->set_target ? v->target : t->d.target) == NVN_TEXTURE_TARGET_BUFFER, memory_order_release);
    pthread_mutex_unlock(&g_tmu);
}
int vka_tex_id_is_buffer(int id) {   // PEANUTS(upstream-candidate): The lock-free flag table covers the GPU-addressable range.
    if (id >= TREG_GPU) {
        pthread_mutex_lock(&g_tmu);
        const treg_ent *e = treg_lookup(id);
        int isbuf = e->t.serial && (e->has_v && e->v.set_target ? e->v.target : e->t.d.target) == NVN_TEXTURE_TARGET_BUFFER;
        pthread_mutex_unlock(&g_tmu); return isbuf;
    }
    return id > 0 && id < (1 << 20) && g_tisbuf && atomic_load_explicit(&g_tisbuf[id], memory_order_acquire);
}
void mtl_reg_tex(int id, const tex_t *t, const view_t *v) { treg(id, t, v, 0); }
void mtl_reg_image(int id, const tex_t *t, const view_t *v) { treg(id, t, v, 1); }
void mtl_reg_samp(int id, const samp_par *p) {
    if (id < 0 || id >= 4096 * 8) return;   // PEANUTS(upstream-candidate): 32,768 sampler IDs, every pool's span (bindless_init_once)
    pthread_mutex_lock(&g_tmu);
    if (id >= g_nsreg) { int n = g_nsreg ? g_nsreg : 256; while (n <= id) n *= 2; g_sreg = realloc(g_sreg, (size_t)n * sizeof *g_sreg); memset(g_sreg + g_nsreg, 0, (size_t)(n - g_nsreg) * sizeof *g_sreg); g_nsreg = n; }
    if (id < g_nsres) memset(g_sres[id], 0, sizeof g_sres[id]);   // PEANUTS: invalidate both variants
    g_sreg[id] = *p; dirty(&g_sdirty, &g_nsd, &g_sdcap, &g_sdflag, 4096 * 8, id);
    // PEANUTS: DM_VK_SAMP_LOG=1 (diagnostic, live): every sampler registration (ID with its pool's base, NVN wrap modes, filters, lod range), to tell a slot the game registers again from one it never changes
    if (VKA_ENV("DM_VK_SAMP_LOG", 0)) VLOG("sampler registered: ID %d wrap %d,%d,%d filter min %d mag %d lod %g..%g aniso %g compare %d", id, p->ws, p->wt, p->wr, p->minf, p->magf, p->lod_min, p->lod_max, p->aniso, p->cmp_mode);
    if (!g_sver) g_sver = calloc(4096 * 8, sizeof *g_sver);
    if (g_sver) atomic_fetch_add_explicit(&g_sver[id], 1, memory_order_release);
    pthread_mutex_unlock(&g_tmu);
}
void mtl_set_tex_pool_n(int n) { (void)n; }

static VkSamplerAddressMode wrap(int w) {
    switch (w) {
    case NVN_WRAP_MODE_REPEAT: return VK_SAMPLER_ADDRESS_MODE_REPEAT; case NVN_WRAP_MODE_MIRRORED_REPEAT: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case NVN_WRAP_MODE_CLAMP_TO_BORDER: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    case NVN_WRAP_MODE_MIRROR_CLAMP: case NVN_WRAP_MODE_MIRROR_CLAMP_TO_EDGE: case NVN_WRAP_MODE_MIRROR_CLAMP_TO_BORDER: return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
    default: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }
}
static VkSampler sampler_of(const samp_par *p) {
    for (int i = 0; i < g_nsamp; i++) if (!memcmp(&g_samp[i].p, p, sizeof *p)) return g_samp[i].s;
    // PEANUTS: direct descriptors use these sampler objects too, even when no bindless sampler table was allocated.
    if ((uint32_t)g_nsamp >= V.props.limits.maxSamplerAllocationCount) { VRED_ONCE("guest sampler cache reached the device sampler limit (%u)", V.props.limits.maxSamplerAllocationCount); return VK_NULL_HANDLE; }
    int mip = p->minf >= NVN_MIN_FILTER_NEAREST_MIPMAP_NEAREST;
    float aniso = p->aniso > 1 ? (p->aniso < V.props.limits.maxSamplerAnisotropy ? p->aniso : V.props.limits.maxSamplerAnisotropy) : 1;
    float bias = p->lod_bias, bl = V.props.limits.maxSamplerLodBias; if (bias > bl) bias = bl; if (bias < -bl) bias = -bl;
    int white = p->border[0] > 0.5f && p->border[3] > 0.5f, opaque = p->border[3] > 0.5f;
    VkSamplerCreateInfo ci = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = p->magf == NVN_MAG_FILTER_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
        .minFilter = p->minf == NVN_MIN_FILTER_LINEAR || p->minf == NVN_MIN_FILTER_LINEAR_MIPMAP_NEAREST || p->minf == NVN_MIN_FILTER_LINEAR_MIPMAP_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
        .mipmapMode = p->minf == NVN_MIN_FILTER_NEAREST_MIPMAP_LINEAR || p->minf == NVN_MIN_FILTER_LINEAR_MIPMAP_LINEAR ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = wrap(p->ws), .addressModeV = wrap(p->wt), .addressModeW = wrap(p->wr), .mipLodBias = bias,
        .anisotropyEnable = aniso > 1, .maxAnisotropy = aniso, .compareEnable = p->cmp_mode == NVN_COMPARE_MODE_COMPARE_R_TO_TEXTURE,
        .compareOp = p->cmp_func >= 1 && p->cmp_func <= 8 ? (VkCompareOp)(p->cmp_func - 1) : VK_COMPARE_OP_NEVER,
        .minLod = p->lod_min, .maxLod = mip ? p->lod_max : (p->lod_min < 0.25f ? 0.25f : p->lod_min),
        .borderColor = white ? VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE : opaque ? VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK : VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK};
    // Reduction: a filtered sample takes the min or max of the texels it covers instead of their weighted average (NVN 1 min, 2 max: Vulkan's own numbers).
    // samplerFilterMinmax guarantees it for the depth formats and R32_SFLOAT among others (Vulkan 1.2, "Required Format Support"), the formats depth pyramids use
    VkSamplerReductionModeCreateInfo red = {VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO, .reductionMode = (VkSamplerReductionMode)p->reduction};
    if (p->reduction == 1 || p->reduction == 2) {
        if (V.minmax) ci.pNext = &red;
        else VRED_ONCE("sampler reduction mode %d not applied: the device has no samplerFilterMinmax", p->reduction);
    } else if (p->reduction) VRED_ONCE("sampler reduction mode %d not applied: not an NVN reduction mode", p->reduction);
    VkSampler s = VK_NULL_HANDLE;
    if (vk.vkCreateSampler(V.dev, &ci, NULL, &s)) return VK_NULL_HANDLE;
    g_samp = realloc(g_samp, (size_t)(g_nsamp + 1) * sizeof *g_samp); g_samp[g_nsamp++] = (samp_ent){*p, s};
    return s;
}
static VkComponentSwizzle swz1(int n) { return n >= 0 && n <= 5 ? (VkComponentSwizzle)(n + 1) : VK_COMPONENT_SWIZZLE_IDENTITY; }   // NVN ZERO ONE R G B A = Vulkan's minus 1

// The view a registered texture ID stands for: its view_t (levels, layers, format, target, swizzle, depth-stencil mode) over the texture's image. vt: the view type, or -1 for
// the registration's own target; storage: a storage image view (no sRGB decode, no swizzle)
// The attachments of the open render pass (vka_draw.c rp_begin): a sampled view of the same image whose levels start below an attached level and include it is cut to the
// levels below (nvn_mtl.m fb_prepare, "Mip-chain pass sampling the level it renders" in peanuts-docs/reference/rendering.md). DKB fills its environment cube's mip chain level by level,
// each drawn from the one above through a view of the whole chain; sampling the attached level is a feedback loop Vulkan leaves undefined (on Adreno: NaN texels, which bloom
// spread into white blotches and black speckles over the whole level)
static vka_img *g_fb_im[9]; static uint32_t g_fb_lv[9]; static int g_nfb;
void vka_tex_feedback(vka_img *const *ims, const uint32_t *levels, int n) { g_nfb = n > 9 ? 9 : n; for (int i = 0; i < g_nfb; i++) { g_fb_im[i] = ims[i]; g_fb_lv[i] = levels[i]; } }
// PEANUTS(upstream-candidate) begin: a mip-chain pass whose sampler pins one level samples that level alone (nxnative's fb_pinned_level, nvn_mtl.m; "Upsample pass reading
// the level above the one it renders" in peanuts-docs/reference/rendering.md). The cut above assumes the pass downsamples. An upsample pass renders level n and reads level n + 1,
// chosen by its sampler's LOD clamp (n + 1..n + 1); in the view of the levels below n Vulkan clamps that read to level n - 1, a sharper level, and the chain adds it back up:
// Breath of the Wild's Sheikah glow came out blocky. GitHub issue #170
// The level a sampler lets a draw read, counted from the view's base, or -1: with a mip filter, a minimum and maximum LOD that are the same whole number pin every fetch to
// that level, whatever LOD the shader asks for (bias and anisotropy too: Vulkan clamps after them)
static int fb_samp_pin(const samp_par *p) {
    if (p->minf < NVN_MIN_FILTER_NEAREST_MIPMAP_NEAREST || p->lod_min != p->lod_max || !(p->lod_min >= 0.0f && p->lod_min <= 15.0f) || p->lod_min != (float)(int)p->lod_min) return -1;
    return (int)p->lod_min;
}
// The levels *l0, *nl (image levels) of a sampled view of a pass's own target, against its attached level att. pin: fb_samp_pin of the draw's sampler, or -1.
// A pinned level other than att (a view's last one when pin is past it, where the sampler's clamp ends): that level alone, on either side of att. Otherwise, a view
// starting below att: the levels below it. A view leaving att out, a single-level view and a view starting at att itself are left as they are (0); 1 = pinned, 2 = cut below
static int fb_view_levels(uint32_t *l0, uint32_t *nl, uint32_t att, int pin) {
    if (att < *l0 || att - *l0 >= *nl || *nl < 2) return 0;
    if (pin >= 0) { uint32_t lv = *l0 + ((uint32_t)pin < *nl ? (uint32_t)pin : *nl - 1); if (lv != att) { *l0 = lv; *nl = 1; return 1; } }
    if (att > *l0) { *nl = att - *l0; return 2; }
    return 0;
}
// The sampler a sampled view is read through (vka_tex_id_view_samp_rec; 0 = not known), on the recording thread
static _Thread_local int t_view_sid;
static int fb_pin_of(int sid) {
    if (sid <= 0) return -1;
    pthread_mutex_lock(&g_tmu); int pin = sid < g_nsreg ? fb_samp_pin(&g_sreg[sid]) : -1; pthread_mutex_unlock(&g_tmu);
    return pin;
}
// PEANUTS(upstream-candidate) end
// PEANUTS: a sampled view that still holds an attached level of the open pass after the cuts below (a single-level view of that level, a view starting at it) is a real
// feedback loop, which the draw announces (vka_draw.c, VK_EXT_attachment_feedback_loop_dynamic_state) so that a tiling driver renders the pass in system memory.
// The aspects of such views since the last vka_tex_fb_loop_take, on the recording thread (views of a pass's own target are never memoized: view_of runs at each draw)
static _Thread_local uint32_t t_fb_loop;
uint32_t vka_tex_fb_loop_take(void) { uint32_t m = t_fb_loop; t_fb_loop = 0; return m; }
// PEANUTS(upstream-candidate) begin: a cube view's layer range as Vulkan counts it, faces (vka_cubeview.h cube_view_range: NVN counts a cube view's layers in cubes).
// v: the registration's view; tgt: its NVN target; shader_cube: the shader declares a cube or cube array. Returns 0 (unchanged), 1 (counted in cubes) or 2 (sampled as a cube)
// DM_VK_CUBE_VIEW_FIX=0 (diagnostic): the counts are taken as faces, as before (a cube view of one layer then has no cube view: it reads as unbound)
static int cube_view_layers(const view_t *v, const vka_img *im, int tgt, int shader_cube, uint32_t *a0, uint32_t *na) {
    if (!v) return 0;
    uint32_t b0 = *a0, bn = *na;
    int how = cube_view_range(v->set_layers, v->min_layer, v->nlayers, tgt == NVN_TEXTURE_TARGET_CUBEMAP || tgt == NVN_TEXTURE_TARGET_CUBEMAP_ARRAY, shader_cube,
                              (im->cflags & VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT) != 0, im->layers, &b0, &bn);
    if (!how || !VKA_ENV("DM_VK_CUBE_VIEW_FIX", 1)) return 0;
    *a0 = b0; *na = bn;
    static _Atomic int k; int c = atomic_fetch_add_explicit(&k, 1, memory_order_relaxed) + 1;
    if (c <= 4) VLOG("cube view fix: texture serial %llu (%ux%u, %u faces), NVN target %d, layers %u + %u%s: widened to its six faces (layers %u + %u)", (unsigned long long)im->serial, im->w, im->h,
                     im->layers, tgt, (unsigned)v->min_layer, (unsigned)v->nlayers, how == 1 ? " counted in cubes" : " sampled as a cube", b0, bn);
    else if (!(c & (c - 1))) VLOG("cube view fix: %d cube view requests widened to their faces so far", c);
    return how;
}
// PEANUTS(upstream-candidate) end
static VkImageView view_of(const treg_ent *e, vka_img *im, int vt_want, int storage, VkFormat ovr, int strict, VkFormat *actual) {   // PEANUTS
    vka_fmt f; const view_t *v = e->has_v ? &e->v : NULL;
    if (!vka_fmt_of(v && v->set_format ? v->format : e->t.d.format, &f)) f = im->f;
    uint32_t tl = im->base + im->levels - im->lvk, l0 = v && v->set_levels ? v->base_level : 0, nl = v && v->set_levels && v->nlevels ? v->nlevels : tl > l0 ? tl - l0 : 1;
    if (im->vtrack && !storage && l0 < im->vmin) { uint32_t cut = im->vmin - l0; nl = nl > cut ? nl - cut : 1; l0 = im->vmin; }   // a sparse texture: from its wholly mapped levels
    vksoft_view(im->base, &l0, &nl);   // texture levels → the image's (a sparse texture's left-out levels, a soft texture's level 0)
    l0 += im->lvk;   // (a level child: from its parent's level lvk)
    // PEANUTS: a 3D image has no array layers of its own (im->layers is always 1, img_create): its registered view's layer range names a depth-slice range instead (NVN's
    // own 3D texture views, as a render target view's did already), bounded by its depth. Not forced to {0,1} here any more: a view whose target was overridden to 2D or
    // 2D_ARRAY (one or more slices, below) needs the real range; a true 3D (whole-volume) view still gets {0,1} once its type is known, where Vulkan requires it
    int img3d = im->d.target == NVN_TEXTURE_TARGET_3D;
    uint32_t dmax = img3d ? (im->depth ? im->depth : 1) : im->layers;
    uint32_t a0 = v && v->set_layers ? v->min_layer : 0, na = v && v->set_layers && v->nlayers ? v->nlayers : (a0 < dmax ? dmax - a0 : 1);
    cube_view_layers(v, im, v && v->set_target ? v->target : e->t.d.target, vt_want == VK_IMAGE_VIEW_TYPE_CUBE || vt_want == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY, &a0, &na);   // PEANUTS(upstream-candidate): cubes → faces
    if (l0 >= im->levels || a0 >= dmax) return VK_NULL_HANDLE;
    if (l0 + nl > im->levels) nl = im->levels - l0;
    if (a0 + na > dmax) na = dmax - a0;
    // PEANUTS(upstream-candidate) begin: the pinned level alone, else the levels below (fb_view_levels; upstream cut to the levels below only)
    if (vt_want >= 0 && !storage) for (int i = 0, pin = -2; i < g_nfb; i++) if (g_fb_im[i] == im) {
        uint32_t ol0 = l0, onl = nl;
        if (pin == -2) pin = fb_pin_of(t_view_sid);   // (once a view, and only for a pass's own target)
        int how = fb_view_levels(&l0, &nl, g_fb_lv[i], pin);
        if (how == 1) { static _Atomic int n; if (!atomic_exchange(&n, 1)) VLOG("a pass samples the texture it renders (serial %llu level %u) through levels %u+%u, its sampler pinned to level %u: sampled through that level alone", (unsigned long long)im->serial, g_fb_lv[i], ol0, onl, l0); }
        if (how == 2) { static _Atomic int n; if (!atomic_exchange(&n, 1)) VLOG("a pass samples the texture it renders (serial %llu level %u) through levels %u+%u: sampled through the levels below it", (unsigned long long)im->serial, g_fb_lv[i], ol0, onl); }
        if (g_fb_lv[i] >= l0 && g_fb_lv[i] - l0 < nl) t_fb_loop |= im->f.kind >= 3 ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;   // PEANUTS: a feedback loop (above)
    }
    // PEANUTS(upstream-candidate) end
    int tgt = v && v->set_target ? v->target : e->t.d.target;
    VkComponentMapping m = {0};
    if (storage) nl = 1;
    else if (v && v->set_swizzle) m = (VkComponentMapping){swz1(v->swz[0]), swz1(v->swz[1]), swz1(v->swz[2]), swz1(v->swz[3])};
    else if (e->t.set_swz) m = (VkComponentMapping){swz1(e->t.swz & 7), swz1(e->t.swz >> 3 & 7), swz1(e->t.swz >> 6 & 7), swz1(e->t.swz >> 9 & 7)};
    else { int fmt = v && v->set_format ? v->format : e->t.d.format; if (fmt == 0x37 || fmt == 0x6D || fmt == 0x6E || fmt == 0x6F || fmt == 0x70 || (fmt >= 0x71 && fmt <= 0x78) || fmt == 0x99 || fmt == 0x9B) m.a = VK_COMPONENT_SWIZZLE_ONE; }
    VkImageViewType vt = vt_want >= 0 ? (VkImageViewType)vt_want : view_type(tgt, na);
    // What the image's type lets the view be (img_create: 3D for a 3D target, 1D for the 1D targets, cube-compatible for square 2D images of whole cubes).
    // PEANUTS: a 3D image also takes a 2D or 2D-array view of one or more of its depth slices (img_create's VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT, Vulkan 1.1
    // maintenance1), which the mismatch below used to reject outright for every non-3D view of a 3D image ("texture ID N has no view of shape 0x1" for an 8x8x8 3D
    // texture viewed through a registration whose target was overridden to 2D for one Z slice: it read as unbound instead of that slice)
    if (vt == VK_IMAGE_VIEW_TYPE_1D || vt == VK_IMAGE_VIEW_TYPE_1D_ARRAY) return VK_NULL_HANDLE;   // no 1D images (img_create)
    if (img3d ? (vt != VK_IMAGE_VIEW_TYPE_3D && vt != VK_IMAGE_VIEW_TYPE_2D && vt != VK_IMAGE_VIEW_TYPE_2D_ARRAY) : vt == VK_IMAGE_VIEW_TYPE_3D) return VK_NULL_HANDLE;
    if (img3d && vt != VK_IMAGE_VIEW_TYPE_3D) nl = 1;   // PEANUTS: a slice view of a 3D image is one level (Vulkan: levelCount 1 for a 2D/2D-array view of a 3D image)
    if (vt == VK_IMAGE_VIEW_TYPE_CUBE || vt == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY) {
        // (a cube view needs a cube-compatible image, img_create: not a sparse one, nor a 3D or 1D one)
        if (!(im->cflags & VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT) || im->w != im->h || im->layers < 6 || im->layers % 6 || im->samples > 1 || na < 6) return VK_NULL_HANDLE;
        if (vt == VK_IMAGE_VIEW_TYPE_CUBE) na = 6; else na -= na % 6;
    } else if (vt == VK_IMAGE_VIEW_TYPE_1D || vt == VK_IMAGE_VIEW_TYPE_2D) na = 1;
    else if (vt == VK_IMAGE_VIEW_TYPE_3D) { a0 = 0; na = 1; }
    VkImageAspectFlags asp = im->aspect == VK_IMAGE_ASPECT_COLOR_BIT ? VK_IMAGE_ASPECT_COLOR_BIT : e->t.stencil || (v && v->set_dsmode && v->dsmode) ? VK_IMAGE_ASPECT_STENCIL_BIT : im->aspect & VK_IMAGE_ASPECT_DEPTH_BIT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_STENCIL_BIT;
    return image_view(im, ovr ? ovr : e->img || storage ? f.vk : f.view, vt, asp, l0, nl, a0, na, storage ? NULL : &m, strict, actual);   // PEANUTS
}

// n (a new image of im's texture) takes im's place: im's content copied into it, its VkImage, memory, usage and format list swapped into im, so every serial and view
// that shares im follows; the old VkImage goes once the submissions that may use it complete (or with the last hold). Caller holds g_tmu; no render pass open in cb.
// Returns how many texture IDs were rewritten (img_storage_upgrade, img_relist)
static int img_swap_in(vka_img *im, vka_img *n, VkCommandBuffer cb) {
    vka_img_barrier(cb, n->img, im->aspect, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    VkImageCopy c[16]; uint32_t nc = 0;
    for (uint32_t lv = 0; lv < im->levels && nc < 16; lv++) {
        VkImageSubresourceLayers sr = {im->aspect, lv, 0, im->layers};
        c[nc++] = (VkImageCopy){sr, {0, 0, 0}, sr, {0, 0, 0}, {im->w >> lv ? im->w >> lv : 1, im->h >> lv ? im->h >> lv : 1, im->depth >> lv ? im->depth >> lv : 1}};
    }
    vk.vkCmdCopyImage(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, n->img, VK_IMAGE_LAYOUT_GENERAL, nc, c);
    vka_barrier(cb);
    VkImage oi = im->img; vka_imem od = im->m; void *ov = im->views; uint64_t ob = im->bytes;
    im->img = n->img; im->m = n->m; im->views = NULL; im->usage = n->usage; im->cflags = n->cflags; im->nvf = n->nvf; memcpy(im->vf, n->vf, sizeof im->vf); im->bytes = n->bytes; im->fl = n->fl;   // (the new image's list whole: its learned formats too, need among them)
    n->img = oi; n->m = od; n->views = ov; n->bytes = ob; g_img_bytes -= ob;
    if (im->holds) { n->zold = im->zold; im->zold = n; }
    else vka_after(vka_fence_last() + 1, img_destroy, n);
    // Views made of the old image are gone with it: the recording memo (g_tgen) and the registered pool slots that name the image are made again
    atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release);
    int named = (int)redirty_ids(im);   // PEANUTS(upstream-candidate)
    return named;
}
// DM_VK_IMG_UPGRADE=0: no image intent from a binding: made and kept without storage use, the binding reads as unbound (as before); live
// need: the view format the binding asks for (UNDEFINED: the image's own); storage use through it counts (img_create: EXTENDED_USAGE)
static int storage_able(const vka_img *im, VkFormat need) {
    return !im->no_storage && !im->rs && VKA_ENV("DM_VK_IMG_UPGRADE", 1) && im->aspect == VK_IMAGE_ASPECT_COLOR_BIT &&
           ((feats(im->f.vk) & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) || (need && (feats(need) & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)));
}
// A texture made without NVN's IMAGE flag and then bound to a shader image slot (nvn_mtl.m image_prepare: the binding is the image intent; some engines register a texture with
// RegisterTexture and use its handle in an image slot). Its image was made without storage use (img_create), so the shader's writes went nowhere and what read the texture
// afterwards saw what was there before: DKB's opening area drew purple (a compute pass writing a 1536x864 R11G11B10 target). The image is remade with storage use, its content
// copied, and swapped in place, so every serial and view that shares it follows; the old image goes once the submissions that may use it complete. Not while a thread outside
// recording holds it (the present reads img unlocked): that binding stays unbound and the next one tries again. Caller holds g_tmu; no render pass open in cb
// need: a view format the binding asks for (a texture view in another format of the same texel size, bound as a shader image): an image whose format list lacks it is remade
// the same way, once the pair is learned (img_view_learn), so the view sees the image's bits in that format instead of reading as unbound
static _Thread_local int t_decl_remake;   // PEANUTS: set by vka_tex_id_view_decl_remake (img_storage_upgrade)
static int img_storage_upgrade(vka_img *im, VkCommandBuffer cb, VkFormat need) {
    int listed = !need || img_lists(im, need);
    if ((im->usage & VK_IMAGE_USAGE_STORAGE_BIT) && listed) return 1;
    if (im->par || im->nkids) { VRED_ONCE("texture serial %llu: a level child or its parent bound as a shader image needs remaking with storage use, which they do not take (vka_tex.c level_child): the binding reads as unbound", (unsigned long long)im->serial); return 0; }
    // PEANUTS: a scaled render target bound as a shader image: the shader writes it in the texture's pixels, so it is made 1x first (vka_resscale.inc; its caller, id_view, holds
    // it once). Not inside an open pass (vka_tex_id_storage_pending ends it for a scaled image), and when it cannot be done now the binding reads as unbound this once
    if (im->rsc && (!cb || (cb == vka_rp_cb() && vka_rp_is_open()) || rs_set_locked(im, cb, 0, RS_WHY_STORAGE, 1) <= 0)) { vka_rs_st.skip++; return 0; }
    // PEANUTS: - im->rb_holds: a texture readback's hold (vka_readback.inc) took the VkImage handle under the table lock and reads nothing of im unlocked, so it does
    // not stand in the way: the swap below keeps the old VkImage alive while any hold stands (zold), which is all the readback's recorded copy needs. Before, a
    // compute pass's first storage binding of an image a companion was reading was dropped for that pass
    // PEANUTS: t_decl_remake: the declared-format remake (vka_tex_id_view_decl_remake) also takes an image the present holds (the window targets, held by their frame slot
    // until it is reused): the swap keeps the old VkImage and its views while any hold stands (zold), which is what the present's recorded blit needs
    if (!cb || !storage_able(im, need) || im->holds - (int)im->rb_holds > 1 + t_decl_remake) return 0;
    tex_t t = {0}; t.serial = im->serial; t.mem = im->mem; t.d = im->d; t.d.flags |= NVN_TEXTURE_FLAGS_IMAGE; t.L = im->L;
    vka_img *n = img_create(&t, &im->f, im->base);
    if (!n) return 0;
    if (need && !img_lists(n, need)) {   // the pair is not in the table (full, or DM_VK_VIEW_LEARN=0): the image stays as it is
        g_img_bytes -= n->bytes; img_destroy(n); return 0; }
    if (!(n->usage & VK_IMAGE_USAGE_STORAGE_BIT)) {   // the format's image limits refuse storage at this shape
        VRED("texture serial %llu %ux%u VkFormat %d: bound as a shader image, but the driver has no storage use for it at this shape: its writes go nowhere", (unsigned long long)im->serial, im->w, im->h, im->f.vk);
        g_img_bytes -= n->bytes; img_destroy(n); im->no_storage = 1; return 0; }
    int named = img_swap_in(im, n, cb);
    static _Atomic int k; if (atomic_fetch_add(&k, 1) < 16)
        VLOG("texture serial %llu %ux%u format %#x (VkFormat %d) flags %#x: bound as a shader image %s, remade with storage use%s (content copied, %d texture IDs rewritten)",
             (unsigned long long)im->serial, im->w, im->h, im->d.format, im->f.vk, im->d.flags, listed ? "without the image flag" : "through a view in another format", listed ? "" : " and that format in its list", named);
    return 2;
}

// A shader-image binding's view format need, when it is another uncompressed format of im's texel size that im's format list lacks: the pair is learned for every size of
// image-intent textures (vl_formats), and need is returned for the caller to remake im with it (img_storage_upgrade). UNDEFINED: none needed, or the pair cannot be listed
static VkFormat img_view_learn_fmt(VkFormat need, vka_img *im) {
    if (!need || need == im->f.vk || im->f.kind > 2 || compressed(&im->f)) return VK_FORMAT_UNDEFINED;
    pthread_mutex_lock(&g_tmu); int listed = img_lists(im, need); pthread_mutex_unlock(&g_tmu);
    if (listed) return VK_FORMAT_UNDEFINED;
    pthread_mutex_lock(&g_vlmu);
    int ok = vl_pair_ok(im->f.vk, need);
    if (ok && vl_learn(im->f.vk, need, 0, 0))
        VLOG("image VkFormat %d (NVN %#x, %ux%u) bound as a shader image through a view as VkFormat %d: learned for image-intent textures of that format at every size", im->f.vk, im->d.format, im->w, im->h, need);
    pthread_mutex_unlock(&g_vlmu);
    return ok ? need : VK_FORMAT_UNDEFINED;
}
static vka_fmt view_fmt(const treg_ent *e, const vka_img *im) {   // the format texture e is viewed in: its texture view's, else its own
    vka_fmt f; const view_t *v = e->has_v ? &e->v : NULL;
    if (!vka_fmt_of(v && v->set_format ? v->format : e->t.d.format, &f)) f = im->f;
    return f;
}
static VkFormat img_view_learn(const treg_ent *e, vka_img *im) { return img_view_learn_fmt(view_fmt(e, im).vk, im); }
// A sampled view in another format of im's texel size that im's list lacks (the class twin a shader's sampled type asks for: Luigi's Mansion 3 samples a 28x33x14
// R32G32_UINT 3D texture as float, R32G32_SFLOAT). The pair was learned at the first such view (image_view) for the images made from then on, but an image made before it
// kept its list, and the strict view read as unbound for the life of that image ("has no view of shape ..."): with dynamic resolution, images of a new size are made
// before their pair is learned at every change. The image is now remade with the format in its list, its content copied (img_swap_in, as img_storage_upgrade does for a
// shader image), outside a pass: one asked inside a pass is pending (vka_relist.h) and the next draw's preparation ends the pass for it (vka_tex_id_pending).
// DM_VK_VIEW_RELIST=0: unbound as before. Live. Under g_tmu
static int relist_on(void) { return VKA_ENV("DM_VK_VIEW_RELIST", 1) && VKA_ENV("DM_VK_VIEW_LEARN", 1) && VKA_ENV("DM_VK_UBWC", 1); }
static int in_fb(const vka_img *im);
// The image can be remade in place: not a level child or parent, not scaled, sparse, zero-shared, video or a GL texture's; not bound to an image family's allocation (the
// remade image would get memory of its own and leave the family, whose other sizes keep aliasing the allocation: vka_imgfam.h); not a target of the open pass (in_fb)
static int relist_able(const vka_img *im) {
    return im->img && !im->m.fam && !in_fb(im) && !im->par && !im->nkids && !im->rsc && !im->rs && !im->vpool && !im->vbind && !im->m.z && !im->is_video && !im->gl_ahb && im->f.kind <= 2 && !compressed(&im->f);
}
// The pair (im's format, v) learned for im's size, and an image remade now takes v in its list (img_create's vl_formats). Caller holds g_tmu
static int relist_takes(const vka_img *im, VkFormat v) {
    pthread_mutex_lock(&g_vlmu);
    int ok = vl_pair_ok(im->f.vk, v);
    if (ok) {
        if (vl_learn(im->f.vk, v, im->w, im->h))
            VLOG("image VkFormat %d (NVN %#x, %ux%u) asked for a sampled view as VkFormat %d, which its format list does not have: learned (images of this format and size made from now on, and in the next runs, take it); this image is remade with it", im->f.vk, im->d.format, im->w, im->h, v);
        VkFormat x[VKFL_MAX]; int n = vl_formats(im->f.vk, im->w, im->h, (im->d.flags & NVN_TEXTURE_FLAGS_IMAGE) || (im->usage & VK_IMAGE_USAGE_STORAGE_BIT), x, VL_PER_IMAGE); ok = 0;
        for (int k = 0; k < n; k++) ok |= x[k] == v;
    }
    pthread_mutex_unlock(&g_vlmu);
    return ok;
}
static int relist_cb_ok(VkCommandBuffer cb) { return cb && !(cb == vka_rp_cb() && vka_rp_is_open()); }
// Remakes im with v in its list (content copied). 1 = remade; 0 = not (put_off: possible later, the image held or a pass open). Caller holds g_tmu; im held once by the caller
static int img_relist(vka_img *im, VkCommandBuffer cb, VkFormat v, int *put_off) {
    *put_off = 0;
    if (img_lists(im, v)) return 1;
    if (im->img && in_fb(im)) { *put_off = 1; return 0; }   // (a target of the open pass: after it)
    if (!relist_able(im)) return 0;
    if (!relist_cb_ok(cb) || im->holds - (int)im->rb_holds > 1) { *put_off = 1; return 0; }
    tex_t t = {0}; t.serial = im->serial; t.mem = im->mem; t.d = im->d; t.L = im->L;
    if (im->usage & VK_IMAGE_USAGE_STORAGE_BIT) t.d.flags |= NVN_TEXTURE_FLAGS_IMAGE;   // (storage use it was given, img_storage_upgrade, stays)
    vka_img *n = img_create(&t, &im->f, im->base);
    if (!n) { *put_off = 1; return 0; }
    if (!img_lists(n, v) || n->samples != im->samples || n->levels != im->levels || n->layers != im->layers || n->depth != im->depth || n->w != im->w || n->h != im->h ||
        ((im->usage & ~n->usage) & (VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))) {
        g_img_bytes -= n->bytes; img_destroy(n); return 0; }
    vka_barrier(cb);   // (what drew or wrote im before is done before the copy reads it)
    int named = img_swap_in(im, n, cb);
    static _Atomic int k; if (atomic_fetch_add(&k, 1) < 16)
        VLOG("texture serial %llu %ux%ux%u format %#x (VkFormat %d): sampled through a view as VkFormat %d, remade with that format in its list (content copied, %d texture IDs rewritten)",
             (unsigned long long)im->serial, im->w, im->h, im->depth, im->d.format, im->f.vk, v, named);
    return 1;
}
// id_view's step for a sampled view in format v (UNDEFINED: none asked) of im: a remake pending for im made now when cb is outside a pass, whichever binding of im brought
// it here; then v: remade now when possible, else noted pending. One try per image and format. Caller holds g_tmu
static void relist_step(vka_img *im, VkCommandBuffer cb, VkFormat v) {
    if (!relist_on()) return;
    uint64_t now = vka_frame(); int changed = 0;
    if (g_rl.npend) { vkrl_age(&g_rl, now); changed = 1; }
    uint32_t pend = g_rl.npend ? vkrl_pending(&g_rl, im, im->serial) : 0;
    if (pend && relist_cb_ok(cb)) {
        int off = 0, ok = img_relist(im, cb, (VkFormat)pend, &off);
        vkrl_tried(&g_rl, im, im->serial, pend, !ok && off, now);
    }
    if (v && !img_lists(im, v) && !vkrl_find(&g_rl, im, im->serial, (uint32_t)v) &&   // (tried for this image and format already: not again)
        vkrl_view_plan(&im->fl, im->f.vk, v, vl_pair_ok(im->f.vk, v), relist_able(im), relist_takes(im, v)) == VKRL_RELIST) {
        int off = 1;
        if (!(relist_cb_ok(cb) && img_relist(im, cb, v, &off)) && vkrl_note(&g_rl, im, im->serial, (uint32_t)v, now)) {
            changed = 1;
            if (off) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VLOG("texture serial %llu: a sampled view as VkFormat %d asked inside a pass: the image is remade with it before the next draw that binds it", (unsigned long long)im->serial, v); }
            else vkrl_tried(&g_rl, im, im->serial, (uint32_t)v, 0, now);   // (refused for good: the binding reads as before, and the image is not tried again with v)
        }
    }
    if (changed) atomic_store_explicit(&g_rl_npend, g_rl.npend, memory_order_relaxed);
}
// The image of a view the recording memo would keep waits to be remade (vka_tex_id_view_rec: not memoized then, so vka_tex_id_pending_rec still sees the remake)
static int relist_im_pending(const vka_img *im) {
    if (!im || !atomic_load_explicit(&g_rl_npend, memory_order_relaxed)) return 0;
    pthread_mutex_lock(&g_tmu); int r = vkrl_pending(&g_rl, im, im->serial) != 0; pthread_mutex_unlock(&g_tmu);
    return r;
}
// A remake pending for the image of texture ID id (vka_tex_id_pending: the draw ends its pass first). Caller holds g_tmu
static int relist_pending_locked(int id) {
    if (!atomic_load_explicit(&g_rl_npend, memory_order_relaxed) || !relist_on()) return 0;
    const treg_ent *te = treg_lookup(id);
    smap_ent *e = id > 0 && te->t.serial ? map_get(te->t.serial) : NULL;
    return e && e->im && vkrl_pending(&g_rl, e->im, e->im->serial) != 0;
}

// A texture whose pool was finalized since it was registered (or is another pool now, initialized at the same address) is not made or read: the game may have unmapped its
// storage and the pool object (Mario Kart World on the phone, m22 / m23). Its ID gets the null view: sampling a texture of a finalized pool is undefined in NVN, and an ID
// registered again is dirty again. pgen 0: its pool was not live at the registration (registered before the pool's Initialize, or after its Finalize): not dead by this
// test, but storage_mode makes it zero texels while the pool is not live. The caller holds nvn_pool_use from this check until the image is made and uploaded
static int treg_dead(int id, const treg_ent *e) {
    int dead = e->t.pool && e->pgen && nvn_pool_live(e->t.pool, NULL, NULL) != e->pgen;
    if (dead) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VLOG("texture ID %d (serial %llu, storage %p): its pool %p was finalized after the registration: null view", id, (unsigned long long)e->t.serial, (void *)e->t.mem, (const void *)e->t.pool); }
    return dead;
}
static void write_tex(int id, VkCommandBuffer cb, VkWriteDescriptorSet *w, VkDescriptorImageInfo *ii, uint64_t *serial) {   // caller holds g_tmu; it is let go while the image is made. serial: the image's (0: the null view)
    treg_ent ent = *treg_lookup(id), *e = &ent;   // PEANUTS(upstream-candidate)
    if (e->img && VKA_ENV("DM_VK_IMG_UPGRADE", 1)) e->t.d.flags |= NVN_TEXTURE_FLAGS_IMAGE;   // an image registration is image intent (nvn_mtl.m image_prepare), with or without the texture's IMAGE flag
    // DM_VK_EAGER_TEX=1: the slot's image is made here (and uploaded) when it is not made yet. A texture a shader reads only through the pool (a bindless handle from a
    // record in a storage buffer, as agl / gsys lit materials read their lightmaps) has no other first use, and a slot written while its image is not made stays the null
    // view (reads 0) until something rewrites it (Ocarina of Time's lightmaps: black walls in Link's house). Default 0, only an image already made is named: making one for
    // every registered texture made an image of every texture the game holds in its pools, kept while the pool lives (vka_tex_prune_locked), on top of the pools themselves:
    // Ocarina of Time 6,000 images and 3.1-3.6 GiB of them in Link's house instead of 1,400 and 1.6 GiB, up to 4.5 GiB on a roam, and Android's low-memory killer closed it
    // (peanuts-docs/reference/rendering.md "Textures read only through the pool were never made", issue #97). Open: make such a texture at its first read through the pool
    // A slot the GPU read through the pool while it held the null view (PFB_WANT, "Texture pool reads") is made here as a first use: the image the read asked for
    int want = g_pfb_st && (g_pfb_st[id] & PFB_WANT), eager = want || VKA_ENV("DM_VK_EAGER_TEX", 0);
    if (want) g_pfb_st[id] &= (uint8_t)~PFB_WANT;
    vka_img *im = NULL;
    if (eager) {
        pthread_mutex_unlock(&g_tmu);
        nvn_pool_use(1);
        g_first_sampled = !e->img;   // (a texture ID in the sampled table: a first use here is a sample, storage_sampled_content)   // PEANUTS(upstream-candidate)
        im = treg_dead(id, e) ? NULL : vka_tex_get(&e->t, cb);
        g_first_sampled = 0;
        nvn_pool_use(0);
        if (im) { pthread_mutex_lock(&g_tmu); im->holds++; pthread_mutex_unlock(&g_tmu); }
    } else {
        smap_ent *se = e->t.serial ? map_get(e->t.serial) : NULL;
        im = se ? se->im : NULL;
        if (im) im->holds++;
        pthread_mutex_unlock(&g_tmu);
    }
    // (img_storage_upgrade runs without nvn_pool_use: it copies image to image and never reads the storage)
    if (im && e->img && im->m.z) { pthread_mutex_lock(&g_tmu); img_own(im, cb); pthread_mutex_unlock(&g_tmu); }   // (shaders write it: memory of its own first)
    if (im && e->img && !(im->usage & VK_IMAGE_USAGE_STORAGE_BIT)) { pthread_mutex_lock(&g_tmu); img_storage_upgrade(im, cb, VK_FORMAT_UNDEFINED); pthread_mutex_unlock(&g_tmu); }
    if (im && e->img) { VkFormat need = img_view_learn(e, im); if (need) { pthread_mutex_lock(&g_tmu); img_storage_upgrade(im, cb, need); pthread_mutex_unlock(&g_tmu); } }
    VkImageView view = (im && !treg_dead(id, e)) ? view_of(e, im, -1, 0, VK_FORMAT_UNDEFINED, 0, NULL) : VK_NULL_HANDLE;   // PEANUTS
    if (!view) view = g_null_view;
    *serial = view != g_null_view && im ? im->serial : 0;
    pthread_mutex_lock(&g_tmu);
    if (g_pfb_st && !e->img) {   // (whether the slot holds the null view: a pool read of it asks for its image, pfb_hit)
        if (view == g_null_view) g_pfb_st[id] |= PFB_NULL; else g_pfb_st[id] &= (uint8_t)~PFB_NULL;
        if (want && im) { g_pfb_made++; g_pfb_made_b += im->bytes; if (g_pfb_st[id] & PFB_MADE) g_pfb_again++; g_pfb_st[id] |= PFB_MADE; }   // (again: an ID whose image a read made before, evicted since)
    }
    im_unhold_locked(im);
    // PEANUTS: t_no_wr_stamp: the slot is written whenever it is made or dirtied again (redirty_ids after an eviction), not when a shader writes the image, so it counts no redraw
    if (im && e->img) { pthread_mutex_unlock(&g_tmu); t_no_wr_stamp = 1; vka_img_written(im); t_no_wr_stamp = 0; pthread_mutex_lock(&g_tmu); }   // an image registration: shaders write it (vka_tex_id_view)
    *ii = (VkDescriptorImageInfo){VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
    *w = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_set, .dstBinding = e->img ? 2 : 0, .dstArrayElement = (uint32_t)id, .descriptorCount = 1,
                                .descriptorType = e->img ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = ii};
}

// ---------- What each slot of the pool tables holds ----------
// The pool tables (set 1: the sampled table, binding 0, and the image table, binding 2) are one update-after-bind set that every command buffer in flight reads.
// UPDATE_UNUSED_WHILE_PENDING lets a slot be written while command buffers are pending only when none of them uses it; a shader that reads texture ID i through the pool
// (a bindless handle from memory: GPU-driven materials) uses slot i, and the host cannot know which IDs a pending part reads. Until 2026-11-10 every direct binding of a
// texture (id_view, at each draw or dispatch that named it) wrote its slot with the view in that binding's shape and class: a compute pass that binds a texture as a
// storage image in another format, or a shader that samples it as another type, wrote another view into the slot than a draw before it, and back again at the next
// binding of the first kind, while the parts recorded before were already on the GPU reading that slot. With GPU waits on, Mario Kart World 1.8.0's frames alternate
// between queue 1's render parts and queue 6's compute parts up to six times, each handed to the queue as soon as it is recorded (the GPU idles, so it runs each part
// while the next one, of the other queue, is recorded and rewrites the slots the running one reads). Now a slot holds one view: the texture's own (its registration's
// type, format and range: what write_tex writes at a submission's start), written only when it changes (a first image, an image made again); a binding's own view goes
// only into that draw's descriptors. g_sv: the view each slot was last written with and its image's serial (under g_tmu; a view handle may be reused once its image is
// gone, a serial never is). DM_VK_POOL_SLOT_BIND=1 (live) writes the binding's view as before
static vkps g_sv[3];   // bindings 0 (sampled) and 2 (images) (vka_poolslot.h)
static uint64_t g_slot_bindw;   // slots written with a binding's own view (DM_VK_POOL_SLOT_BIND=1)
void vka_tex_slot_counts(uint64_t *writes, uint64_t *changes) { pthread_mutex_lock(&g_tmu); *writes = g_sv[0].writes + g_sv[2].writes; *changes = g_sv[0].changes + g_sv[2].changes; pthread_mutex_unlock(&g_tmu); }
// Slot id of binding b will hold v: 1 = write it (another view than it holds, or not known yet), 0 = it holds v already. why: 1 a binding, 2 a submission's start
static int slot_put_locked(int b, int id, VkImageView v, uint64_t serial, int why) {
    if (b < 0 || b > 2 || id <= 0 || !v) return v != VK_NULL_HANDLE;
    const void *old = NULL;
    if (!vkps_put(&g_sv[b], (uint32_t)id, (const void *)v, serial, &old)) return 0;
    if (old) vka_qtrace(QT_SLOT, (uint64_t)why, 0, (uint64_t)(uintptr_t)old, (uint32_t)b, (uint32_t)id, 0, 0, (const volatile void *)v);
    return 1;
}
// ---------- Per-draw lookups (vka_draw.c) ----------
// A shader's binding names the shape it samples (dim: SPIR-V Dim, array, multisample, sampled type): the view is made in that shape when the image allows it, else none
static int dim_view_type(uint8_t dim) {
    int a = (dim & DMSH_VK_DIM_ARRAY) != 0;
    switch (dim & DMSH_VK_DIM_MASK) {
    case 0: return a ? VK_IMAGE_VIEW_TYPE_1D_ARRAY : VK_IMAGE_VIEW_TYPE_1D;
    case 1: return a ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    case 2: return VK_IMAGE_VIEW_TYPE_3D;
    case 3: return a ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY : VK_IMAGE_VIEW_TYPE_CUBE;
    default: return -1;
    }
}
static VkImageView id_view(int id, VkCommandBuffer cb, uint8_t dim, int storage, vka_img **imo, VkFormat force, VkFormat *actual, vksm_stamp *stamp);   // PEANUTS
VkImageView vka_tex_id_view(int id, VkCommandBuffer cb, uint8_t dim, int storage, VkImageLayout *layout) {
    if (layout) *layout = VK_IMAGE_LAYOUT_GENERAL;
    return id_view(id, cb, dim, storage, NULL, VK_FORMAT_UNDEFINED, NULL, NULL);   // PEANUTS
}
static int in_fb(const vka_img *im) { for (int i = 0; i < g_nfb; i++) if (g_fb_im[i] == im) return 1; return 0; }   // (a view of a pass's own target is cut to its other levels: view_of)
// Texture ID id stands for an image the open pass draws into (any level): 1 = colour attachment, 2 = depth / stencil attachment, 0 = neither. A draw sampling it after a
// game barrier inside the pass (or sampling depth after SetRenderTargets continued the pass) needs the pass ended first (vka_draw.c). An ID whose image is not made yet is
// not one (the pass's attachments were made when it opened; make_images ends the pass for a new one anyway)
int vka_tex_id_in_pass(int id) {
    if (!g_nfb || id <= 0) return 0;
    pthread_mutex_lock(&g_tmu);
    int r = 0;
    const treg_ent *te = treg_lookup(id);   // PEANUTS(upstream-candidate)
    if (te->t.serial) { smap_ent *e = map_get(te->t.serial); if (e && e->im && in_fb(e->im)) r = e->im->f.kind >= 3 ? 2 : 1; }
    pthread_mutex_unlock(&g_tmu);
    return r;
}
typedef struct { int id; uint8_t dim; uint32_t ver, gen; vka_img *im; VkImageView v; VkFormat fmt; vksm_stamp stamp; } vmemo;   // PEANUTS: keep the view's resolved format with its handle
static vmemo g_vm[8192];   // PEANUTS
static inline vmemo *vm_slot(int id, uint8_t dim) { return &g_vm[(((unsigned)id * 2654435761u) ^ ((unsigned)dim * 40503u)) & 8191]; }   // PEANUTS
static inline int vm_hit(const vmemo *m, int id, uint8_t dim) {
    return m->id == id && m->dim == dim && g_tver && m->ver == atomic_load_explicit(&g_tver[id], memory_order_acquire) && m->gen == atomic_load_explicit(&g_tgen, memory_order_acquire) && vksm_stamp_valid(g_tmap_gen, m->stamp) && !in_fb(m->im);   // PEANUTS(upstream-candidate)
}
int vka_tex_id_in_pass_rec(int id, uint8_t dim) {
    if (!g_nfb || id <= 0) return 0;
    if (id < (1 << 20) && VKA_ENV("DM_VK_TEX_MEMO", 1)) {
        const vmemo *m = vm_slot(id, dim);
        if (m->id == id && m->dim == dim && g_tver && m->ver == atomic_load_explicit(&g_tver[id], memory_order_acquire) && m->gen == atomic_load_explicit(&g_tgen, memory_order_acquire) && vksm_stamp_valid(g_tmap_gen, m->stamp) && m->im)   // PEANUTS(upstream-candidate)
            return in_fb(m->im) ? (m->im->f.kind >= 3 ? 2 : 1) : 0;
    }
    return vka_tex_id_in_pass(id);
}
// vka_tex_id_view for the recording thread (one thread at a time: the replay worker, or the submitting thread inline), with the memo; storage images take the full path
VkImageView vka_tex_id_view_rec(int id, VkCommandBuffer cb, uint8_t dim, int storage, VkFormat *actual) {   // PEANUTS: these views are always in GENERAL
    if (storage || id <= 0 || id >= (1 << 20) || !VKA_ENV("DM_VK_TEX_MEMO", 1)) return id_view(id, cb, dim, storage, NULL, VK_FORMAT_UNDEFINED, actual, NULL);   // PEANUTS(upstream-candidate)
    vmemo *m = vm_slot(id, dim);
    if (vm_hit(m, id, dim)) {
        if (m->im) { m->im->last_frame = vka_frame(); m->im->last_fence = vka_fence_last(); }
        if (actual) *actual = m->fmt;   // PEANUTS
        return m->v;
    }
    uint32_t gen = atomic_load_explicit(&g_tgen, memory_order_acquire), ver = g_tver ? atomic_load_explicit(&g_tver[id], memory_order_acquire) : 0;
    vksm_stamp stamp = {0}; VkFormat fmt = VK_FORMAT_UNDEFINED; vka_img *im = NULL; VkImageView v = id_view(id, cb, dim, 0, &im, VK_FORMAT_UNDEFINED, &fmt, &stamp);   // PEANUTS(upstream-candidate)
    if (im) { im->last_frame = vka_frame(); im->last_fence = vka_fence_last(); }
    if (v && im && g_tver && !in_fb(im) && !relist_im_pending(im)) *m = (vmemo){id, dim, ver, gen, im, v, fmt, stamp};   // PEANUTS (not while its image waits to be remade: relist_im_pending)
    if (actual) *actual = fmt;   // PEANUTS
    return v;
}
// PEANUTS(upstream-candidate): the same read through sampler ID sid (0: not known), whose pinned level a view of the open pass's own target follows (fb_view_levels).
// Such a view is never memoized (above), so the memo needs no sampler
VkImageView vka_tex_id_view_samp_rec(int id, int sid, VkCommandBuffer cb, uint8_t dim, int storage, VkFormat *actual) {   // PEANUTS: actual (vka_tex_id_view_rec)
    t_view_sid = sid; VkImageView v = vka_tex_id_view_rec(id, cb, dim, storage, actual); t_view_sid = 0;
    return v;
}
int vka_tex_id_pending_rec(int id, uint8_t dim) {   // 0 at once when the memo holds the ID (its image was made)
    if (id > 0 && id < (1 << 20) && VKA_ENV("DM_VK_TEX_MEMO", 1) && vm_hit(vm_slot(id, dim), id, dim)) return 0;
    return vka_tex_id_pending(id);
}
// PEANUTS begin: per-submission premake memo for DM_VK_TABLE_PREMAKE (vka_draw.c make_images). Once (id, dim) has been confirmed non-pending, slotted, and stamped
// last_frame/last_fence in submission sub, subsequent draws in the same submission skip vka_tex_id_pending_rec / vka_tex_id_view_rec while its registration and image epochs hold
typedef struct { uint64_t sub; int id; uint8_t dim; uint32_t ver, gen; vksm_stamp stamp; } pmemo;
static pmemo g_pm[4096];
int vka_tex_id_premake_rec(int id, VkCommandBuffer cb, uint8_t dim, int dry, uint64_t sub) {
    if (id <= 0 || id >= (1 << 20) || !g_tver || !VKA_ENV("DM_VK_TEX_MEMO", 1)) {
        if (vka_tex_id_pending_rec(id, dim)) { if (dry) return 1; vka_tex_id_view(id, cb, dim, 0, NULL); return 1; }
        if (dry) vka_tex_id_view_rec(id, cb, dim, 0, NULL);
        return 0;
    }
    uint32_t gen = atomic_load_explicit(&g_tgen, memory_order_acquire), ver = atomic_load_explicit(&g_tver[id], memory_order_acquire);
    pmemo *p = &g_pm[((unsigned)id * 7u + dim) & 4095];
    if (p->sub == sub && p->id == id && p->dim == dim && p->ver == ver && p->gen == gen && vksm_stamp_valid(g_tmap_gen, p->stamp)) return 0;
    vmemo *m = vm_slot(id, dim);
    if (vm_hit(m, id, dim)) {
        if (m->im) { m->im->last_frame = vka_frame(); m->im->last_fence = vka_fence_last(); }
        *p = (pmemo){sub, id, dim, ver, gen, m->stamp};
        return 0;
    }
    if (vka_tex_id_pending(id)) {
        if (dry) return 1;
        vka_tex_id_view_rec(id, cb, dim, 0, NULL);
        if (vm_hit(m, id, dim)) *p = (pmemo){sub, id, dim, ver, gen, m->stamp};
        return 1;
    }
    if (dry) {
        vka_tex_id_view_rec(id, cb, dim, 0, NULL);
        if (vm_hit(m, id, dim)) *p = (pmemo){sub, id, dim, ver, gen, m->stamp};
    }
    return 0;
}
// PEANUTS end
// The format of the same texel size and channel layout in numeric class cls (0 float / unorm, 1 uint, 2 sint) for a view that reads a texture as another class, else UNDEFINED   // PEANUTS: sampler chosen by the view format (vka_samp_id_rec is below, in place of vka_samp_id)
static VkFormat class_twin(VkFormat v, int cls) {
    static const struct { VkFormat f[3]; } t[] = {
        {{VK_FORMAT_R8_UNORM, VK_FORMAT_R8_UINT, VK_FORMAT_R8_SINT}}, {{VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8_UINT, VK_FORMAT_R8G8_SINT}},
        {{VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UINT, VK_FORMAT_R8G8B8A8_SINT}},
        {{VK_FORMAT_R16_SFLOAT, VK_FORMAT_R16_UINT, VK_FORMAT_R16_SINT}}, {{VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16_UINT, VK_FORMAT_R16G16_SINT}},
        {{VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16B16A16_UINT, VK_FORMAT_R16G16B16A16_SINT}},
        {{VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32_UINT, VK_FORMAT_R32_SINT}}, {{VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32_SINT}},
        {{VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R32G32B32A32_UINT, VK_FORMAT_R32G32B32A32_SINT}},
    };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) for (int c = 0; c < 3; c++) if (t[i].f[c] == v) return t[i].f[cls];
    if (v == VK_FORMAT_R16_UNORM || v == VK_FORMAT_R16_SNORM) return cls == 1 ? VK_FORMAT_R16_UINT : cls == 2 ? VK_FORMAT_R16_SINT : VK_FORMAT_UNDEFINED;
    if (v == VK_FORMAT_R16G16_UNORM || v == VK_FORMAT_R16G16_SNORM) return cls == 1 ? VK_FORMAT_R16G16_UINT : cls == 2 ? VK_FORMAT_R16G16_SINT : VK_FORMAT_UNDEFINED;
    // PEANUTS: a packed 4-byte texel with no integer layout of its own, read through a uint / int shader image: the texel's 32-bit word, as Maxwell's raw image load gives it
    // (one compatibility class with R32_UINT). Xenoblade Chronicles: Definitive Edition reads its R11G11B10 1280x720 targets as uint images in four shaders; with no twin they read as unbound.
    // With DM_VK_UBWC_RAWVIEW, on for every game (the twin is in a texel buffer image's format list at creation, img_create_); 0: no twin, as before
    if (rawview_on() && (v == VK_FORMAT_B10G11R11_UFLOAT_PACK32 || v == VK_FORMAT_E5B9G9R9_UFLOAT_PACK32 || v == VK_FORMAT_A2B10G10R10_UNORM_PACK32 || v == VK_FORMAT_A2R10G10B10_UNORM_PACK32 ||
        v == VK_FORMAT_B8G8R8A8_UNORM || v == VK_FORMAT_B8G8R8A8_SRGB || v == VK_FORMAT_R8G8B8A8_SRGB))
        return cls == 1 ? VK_FORMAT_R32_UINT : cls == 2 ? VK_FORMAT_R32_SINT : VK_FORMAT_UNDEFINED;
    return VK_FORMAT_UNDEFINED;
}
// The Vulkan format texture ID id is viewed in (its texture view's, else its own), UNDEFINED for none. Not its image's: textures of one memory and shape share an image made in
// the first one's format, so an image's own format can be another texture's (Ocarina of Time's RGB9E5 upscaler input lives in a B10G11R11 image; vka_draw.c NDSR)
VkFormat vka_tex_id_vkfmt(int id) {
    pthread_mutex_lock(&g_tmu);
    VkFormat r = VK_FORMAT_UNDEFINED;
    const treg_ent *e = treg_lookup(id);   // PEANUTS(upstream-candidate)
    if (id > 0 && e->t.serial) {
        vka_fmt f;
        if (vka_fmt_of(e->has_v && e->v.set_format ? e->v.format : e->t.d.format, &f)) r = f.vk;
    }
    pthread_mutex_unlock(&g_tmu);
    return r;
}
// The bytes of texture ID id's texel in the format it is viewed in (vka_tex_id_vkfmt, into *vk), 0 for a block-compressed format or none: img_retype (vka_draw.c) takes them to
// tell a raw access the size of the texel from another (vka_imgdecl.h vkid_float_rule)
int vka_tex_id_texel(int id, VkFormat *vk) {
    pthread_mutex_lock(&g_tmu);
    int n = 0; *vk = VK_FORMAT_UNDEFINED;
    const treg_ent *e = treg_lookup(id);
    if (id > 0 && e->t.serial) {
        vka_fmt f;
        if (vka_fmt_of(e->has_v && e->v.set_format ? e->v.format : e->t.d.format, &f)) { *vk = f.vk; n = f.bw == 1 && f.bh == 1 ? f.bpb : 0; }
    }
    pthread_mutex_unlock(&g_tmu);
    return n;
}
// PEANUTS: a buffer texture as a texel buffer (a shader's UNIFORM_TEXEL_BUFFER or STORAGE_TEXEL_BUFFER binding, vka_draw.c tbuf_view): where its elements are in guest memory, the
// bytes they take and the format they are read in. want: the numeric class the shader declares (0 float, 1 uint, 2 sint; a texture of another class of the same texel size is read
// through its class twin, as a texture's view is). 0 when the ID is no buffer texture (a 1D or 2D texture there reads as unbound), the format has no texel buffer use, or it is not
// whole texels of guest memory
static VkFormatFeatureFlags buf_feats(VkFormat f) {   // PEANUTS: texel buffer use of a format (cached)
    static struct { VkFormat f; VkFormatFeatureFlags ff; } cache[64]; static int n; static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < n; i++) if (cache[i].f == f) { VkFormatFeatureFlags ff = cache[i].ff; pthread_mutex_unlock(&mu); return ff; }
    VkFormatProperties p; vk.vkGetPhysicalDeviceFormatProperties(V.pd, f, &p);
    if (n < 64) cache[n++].f = f, cache[n - 1].ff = p.bufferFeatures;
    pthread_mutex_unlock(&mu);
    return p.bufferFeatures;
}
int vka_tex_id_tbuf(int id, int want, int storage, uint64_t *addr, uint64_t *bytes, VkFormat *fmt, uint32_t *texel) {
    int ok = 0;
    pthread_mutex_lock(&g_tmu);
    const treg_ent *e = treg_lookup(id);   // PEANUTS(upstream-candidate)
    if (id > 0 && e->t.serial && e->t.d.target == NVN_TEXTURE_TARGET_BUFFER && e->t.mem) {
        vka_fmt f;
        if (vka_fmt_of(e->has_v && e->v.set_format ? e->v.format : e->t.d.format, &f) && f.bw == 1 && f.bh == 1 && f.kind < 3 && f.bpb) {
            int have = f.kind == 1 ? 1 : f.kind == 2 ? 2 : 0; VkFormat vf = f.vk;
            if (want != have) vf = class_twin(f.vk, want);
            uint64_t n = (uint64_t)e->t.d.width * f.bpb; if (e->t.L.size && n > e->t.L.size) n = e->t.L.size / f.bpb * f.bpb;
            if (vf != VK_FORMAT_UNDEFINED && n && (buf_feats(vf) & (storage ? VK_FORMAT_FEATURE_STORAGE_TEXEL_BUFFER_BIT : VK_FORMAT_FEATURE_UNIFORM_TEXEL_BUFFER_BIT))) {
                *addr = (uint64_t)(uintptr_t)e->t.mem; *bytes = n; *fmt = vf; *texel = f.bpb; ok = 1; }
        }
    }
    pthread_mutex_unlock(&g_tmu);
    return ok;
}
// PEANUTS begin: recording-thread memo for vka_tex_id_tbuf, keyed by registration version (g_tver[id]) so hot texel-buffer bindings skip g_tmu and buf_feats()
int vka_tex_id_tbuf_rec(int id, int want, int storage, uint64_t *addr, uint64_t *bytes, VkFormat *fmt, uint32_t *texel) {
    static struct { int id; uint8_t want, storage, ok; uint32_t ver; uint64_t addr, bytes; VkFormat fmt; uint32_t texel; } m[2048];
    if (id <= 0 || id >= (1 << 20) || !g_tver || !VKA_ENV("DM_VK_TEX_MEMO", 1)) return vka_tex_id_tbuf(id, want, storage, addr, bytes, fmt, texel);
    uint32_t ver = atomic_load_explicit(&g_tver[id], memory_order_acquire);
    typeof(m[0]) *e = &m[(((unsigned)id * 13u) ^ ((unsigned)want * 5u) ^ (unsigned)(storage != 0)) & 2047];
    if (e->id == id && e->want == (uint8_t)want && e->storage == (uint8_t)(storage != 0) && e->ver == ver) {
        if (!e->ok) return 0;
        *addr = e->addr; *bytes = e->bytes; *fmt = e->fmt; *texel = e->texel;
        return 1;
    }
    uint64_t a = 0, n = 0; VkFormat f = VK_FORMAT_UNDEFINED; uint32_t tx = 0;
    int ok = vka_tex_id_tbuf(id, want, storage, &a, &n, &f, &tx);
    *e = (typeof(*e)){id, (uint8_t)want, (uint8_t)(storage != 0), (uint8_t)ok, ver, a, n, f, tx};
    if (ok) { *addr = a; *bytes = n; *fmt = f; *texel = tx; }
    return ok;
}
// PEANUTS end
// The numeric class of the format texture ID id is viewed in (its texture view's, else its own): 1 uint, 2 sint, 0 float / normalized / depth / none. A compute shader's float
// storage image bound to an integer one is retyped (vka_draw.c img_masks, vka_shader_img_module) instead of reading it through a float view of the same size (class_twin)
int vka_tex_id_class(int id) {
    pthread_mutex_lock(&g_tmu);
    int r = 0;
    const treg_ent *e = treg_lookup(id);   // PEANUTS(upstream-candidate)
    if (id > 0 && e->t.serial) {
        vka_fmt f;
        if (vka_fmt_of(e->has_v && e->v.set_format ? e->v.format : e->t.d.format, &f)) r = f.kind == 1 ? 1 : f.kind == 2 ? 2 : 0;
    }
    pthread_mutex_unlock(&g_tmu);
    return r;
}
// vka_tex_id_class for the recording thread: a memo by ID, valid while the ID was not registered again (its version: the class is its registration's format); the draws ask it for each texture they bind (vka_draw.c tex_masks, img_retype)
int vka_tex_id_class_rec(int id) {
    static struct { int id; uint32_t ver; int cls; } m[8192];   // PEANUTS(upstream-candidate)
    if (id <= 0 || id >= (1 << 20) || !g_tver) return vka_tex_id_class(id);
    uint32_t ver = atomic_load_explicit(&g_tver[id], memory_order_acquire);
    typeof(m[0]) *e = &m[(unsigned)id & 8191];   // PEANUTS(upstream-candidate)
    if (e->id == id && e->ver == ver) return e->cls;
    int c = vka_tex_id_class(id);
    e->id = id; e->ver = ver; e->cls = c;
    return c;
}
// The replay's own storage view of texture ID id's image as R32_UINT, its texels' 32-bit words (a 4-byte colour format without storage use of its own: B10G11R11 on
// Qualcomm's driver), for a host pass that packs the texels itself (vka_draw.c ndsr_fsr). The image's format list learns R32_UINT (remade once, as for a game's own R32_UINT
// view); the bindless table is not written. VK_NULL_HANDLE when the format is not of 4-byte texels or the view cannot be made
VkImageView vka_tex_id_view_bits(int id, VkCommandBuffer cb, VkImageLayout *layout) {
    if (layout) *layout = VK_IMAGE_LAYOUT_GENERAL;
    return id_view(id, cb, 1, 1, NULL, VK_FORMAT_R32_UINT, NULL, NULL);   // (dim 1: 2D)   // PEANUTS
}
// PEANUTS: a shader image declared in format decl (vka_imgdecl.h), viewed in decl when it has the texel size of the format the texture is viewed in (the shader reads the
// texel's bits as decl, as the console's raw loads do); unbound otherwise, as Vulkan leaves a view in another format undefined there
VkImageView vka_tex_id_view_decl(int id, VkCommandBuffer cb, uint8_t dim, int storage, VkFormat decl, VkFormat *actual) { t_vl_run = 1; VkImageView v = id_view(id, cb, dim, storage, NULL, decl, actual, NULL); t_vl_run = 0; return v; }
VkImageView vka_tex_id_view_decl_remake(int id, VkCommandBuffer cb, uint8_t dim, int storage, VkFormat decl, VkFormat *actual) { t_decl_remake = 1; VkImageView v = vka_tex_id_view_decl(id, cb, dim, storage, decl, actual); t_decl_remake = 0; return v; }   // PEANUTS: make_images' remake for a declared format (vka_tex_id_decl_pending), outside the pass
// PEANUTS begin: cross-format compute storage image alias copy
// Resolves the view format override (class_twin) when a shader binding's numeric class differs from vf.
// Returns 1 on success (*ovr = override format, or VK_FORMAT_UNDEFINED to use vf->vk directly), 0 if incompatible.
static int dim_view_fmt_ovr(const vka_fmt *vf, uint8_t dim, int storage, VkImageAspectFlags aspect, VkFormat *ovr) {
    int want = (dim & DMSH_VK_DIM_SINT) ? 2 : (dim & DMSH_VK_DIM_UINT) ? 1 : 0;
    int have = vf->kind == 1 ? 1 : vf->kind == 2 ? 2 : 0;
    *ovr = VK_FORMAT_UNDEFINED;
    if (want != have && !(vf->kind >= 3 && want == 0)) {
        VkFormat tw = class_twin(vf->vk, want);
        int r32 = raw32_class(VKA_ENV("DM_VK_RAW32", DM_GAME_IMAGE_RAW32) != 0, storage != 0, want, vf->bpb, vf->bw, vf->bh, aspect == VK_IMAGE_ASPECT_COLOR_BIT);
        if (r32) tw = r32 == 1 ? VK_FORMAT_R32_UINT : VK_FORMAT_R32_SINT;
        if (!tw || vf->kind > 2) return 0;
        *ovr = tw;
    }
    return 1;
}
// Computes the storage subresource (level, layer range) and view type for a registered texture ID on an image.
static int storage_subres(const treg_ent *e, const vka_img *im, uint8_t dim, uint32_t *lv, uint32_t *ly0, uint32_t *nly, int *vt_out) {
    if (!im || im->samples > 1 || im->aspect != VK_IMAGE_ASPECT_COLOR_BIT || im->is_video ||
        im->d.target == NVN_TEXTURE_TARGET_3D || im->d.target == NVN_TEXTURE_TARGET_BUFFER ||
        !(im->usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT))
        return 0;
    const view_t *v = e->has_v ? &e->v : NULL;
    uint32_t l0 = v && v->set_levels ? v->base_level : 0, nl = 1;
    vksoft_view(im->base, &l0, &nl);
    l0 += im->lvk;
    uint32_t dmax = im->layers;
    uint32_t a0 = v && v->set_layers ? v->min_layer : 0;
    uint32_t na = v && v->set_layers && v->nlayers ? v->nlayers : (a0 < dmax ? dmax - a0 : 1);
    int vt = dim_view_type(dim);
    cube_view_layers(v, im, v && v->set_target ? v->target : e->t.d.target, vt == VK_IMAGE_VIEW_TYPE_CUBE || vt == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY, &a0, &na);   // PEANUTS(upstream-candidate): as view_of
    if (l0 >= im->levels || a0 >= dmax) return 0;
    if (a0 + na > dmax) na = dmax - a0;
    if (vt < 0 || vt == VK_IMAGE_VIEW_TYPE_1D || vt == VK_IMAGE_VIEW_TYPE_1D_ARRAY || vt == VK_IMAGE_VIEW_TYPE_3D) return 0;
    if (vt == VK_IMAGE_VIEW_TYPE_CUBE || vt == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY) {
        if (im->w != im->h || im->layers < 6 || im->layers % 6 || na < 6) return 0;
        if (vt == VK_IMAGE_VIEW_TYPE_CUBE) na = 6; else na -= na % 6;
    } else if (vt == VK_IMAGE_VIEW_TYPE_2D) na = 1;
    *lv = l0; *ly0 = a0; *nly = na; if (vt_out) *vt_out = vt;
    return 1;
}
// Probes a dispatch's storage image bindings under one lock; returns 0 immediately when no read-only and written binding can alias.
int vka_tex_csa_probe(const int *tids, const uint8_t *dims, const uint8_t *rws, int nb, VkCommandBuffer cb, vka_csa_bind *out) {
    if (nb <= 0) return 0;
    if (nb > 32) nb = 32;
    uint8_t live[32] = {0}, has_map[32] = {0};
    const vka_img *owner[32] = {0};
    uint64_t ser[32] = {0};
    uintptr_t mlo[32] = {0}, mhi[32] = {0};
    treg_ent to_get[32];
    uint32_t cand = 0, get_mask = 0;

    pthread_mutex_lock(&g_tmu);
    for (int k = 0; k < nb; k++) {
        if (tids[k] <= 0) continue;
        const treg_ent *te = treg_lookup(tids[k]);
        if (!te->t.serial || treg_dead(tids[k], te)) continue;
        live[k] = 1;
        ser[k] = te->t.serial;
        mlo[k] = (uintptr_t)te->t.mem;
        mhi[k] = mlo[k] ? mlo[k] + (te->t.L.size ? (uintptr_t)te->t.L.size : 1u) : 0;
        smap_ent *se = map_get(te->t.serial);
        if (se) {
            has_map[k] = 1;
            owner[k] = se->im ? (se->im->par ? se->im->par : se->im) : NULL;
        }
    }
    for (int i = 0; i < nb; i++) {
        if (rws[i] || !live[i]) continue;
        for (int j = 0; j < nb; j++) {
            if (j == i || !rws[j] || !live[j]) continue;
            int may;
            if (has_map[i] && has_map[j]) may = owner[i] && owner[i] == owner[j];
            else if ((has_map[i] && !owner[i]) || (has_map[j] && !owner[j])) may = 0;
            else may = (ser[i] == ser[j]) || (mlo[i] && mlo[j] && mlo[i] < mhi[j] && mlo[j] < mhi[i]);
            if (may) cand |= (1u << i) | (1u << j);
        }
    }
    if (!cand) { pthread_mutex_unlock(&g_tmu); return 0; }
    for (int k = 0; k < nb; k++) {
        if (!(cand & (1u << k)) || has_map[k]) continue;
        to_get[k] = *treg_lookup(tids[k]);
        if (VKA_ENV("DM_VK_IMG_UPGRADE", 1)) to_get[k].t.d.flags |= NVN_TEXTURE_FLAGS_IMAGE;
        get_mask |= (1u << k);
    }
    if (get_mask) {
        pthread_mutex_unlock(&g_tmu);
        nvn_pool_use(1);
        for (int k = 0; k < nb; k++)
            if ((get_mask & (1u << k)) && !treg_dead(tids[k], &to_get[k])) vka_tex_get(&to_get[k].t, cb);
        nvn_pool_use(0);
        pthread_mutex_lock(&g_tmu);
    }
    memset(out, 0, (size_t)nb * sizeof *out);
    for (int k = 0; k < nb; k++) {
        if (!(cand & (1u << k))) continue;
        const treg_ent *te = treg_lookup(tids[k]);
        if (tids[k] <= 0 || !te->t.serial || treg_dead(tids[k], te)) continue;
        smap_ent *se = map_get(te->t.serial);
        vka_img *im = se ? se->im : NULL;
        if (!im) continue;
        uint32_t lv = 0, ly0 = 0, nly = 0;
        if (!storage_subres(te, im, dims[k], &lv, &ly0, &nly, NULL)) continue;
        vka_fmt vf = view_fmt(te, im);
        VkFormat ovr = VK_FORMAT_UNDEFINED;
        if (!dim_view_fmt_ovr(&vf, dims[k], 1, im->aspect, &ovr)) continue;
        VkFormat view_f = ovr ? ovr : vf.vk;
        const vka_img *ow = im->par ? im->par : im;
        uint8_t cls = (dims[k] & DMSH_VK_DIM_SINT) ? 2 : (dims[k] & DMSH_VK_DIM_UINT) ? 1 : 0;
        out[k] = (vka_csa_bind){ow->serial, (uint32_t)view_f, cls, rws[k], lv, ly0, nly};
    }
    pthread_mutex_unlock(&g_tmu);
    return 1;
}
typedef struct { VkImage img; VkImageView view; vka_imem m; } csa_res;
static vka_csa_key g_csa_k[VKA_CSA_CACHE];
static csa_res g_csa_r[VKA_CSA_CACHE];
static uint64_t g_csa_seq;
static void csa_free(void *arg) {
    csa_res *e = arg;
    if (e->view) vk.vkDestroyImageView(V.dev, e->view, NULL);
    if (e->img) vk.vkDestroyImage(V.dev, e->img, NULL);
    if (e->m.dm) vka_imem_free(&e->m);
    free(e);
}
// Copies a read-only compute storage subresource into a cached scratch image when it aliases a written storage binding.
VkImageView vka_tex_alias_copy(int id, VkCommandBuffer cb, uint8_t dim, uint32_t *used_slots, VkFormat *actual) {
    pthread_mutex_lock(&g_tmu);
    const treg_ent *te = treg_lookup(id);
    if (id <= 0 || !te->t.serial) { pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
    treg_ent e = *te;
    if (VKA_ENV("DM_VK_IMG_UPGRADE", 1)) e.t.d.flags |= NVN_TEXTURE_FLAGS_IMAGE;
    pthread_mutex_unlock(&g_tmu);
    nvn_pool_use(1); vka_img *im = treg_dead(id, &e) ? NULL : vka_tex_get(&e.t, cb); nvn_pool_use(0);
    if (!im) return VK_NULL_HANDLE;
    pthread_mutex_lock(&g_tmu);
    uint32_t l0 = 0, a0 = 0, na = 0; int vt = -1;
    if (!storage_subres(&e, im, dim, &l0, &a0, &na, &vt)) { pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
    vka_fmt vf = view_fmt(&e, im);
    VkFormat ovr = VK_FORMAT_UNDEFINED;
    if (!dim_view_fmt_ovr(&vf, dim, 1, im->aspect, &ovr)) { pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
    VkFormat view_f = ovr ? ovr : vf.vk;
    VkFormat img_f = im->f.vk;
    VkImage src_img = im->img;
    uint32_t w = (im->w >> l0) ? (im->w >> l0) : 1u, h = (im->h >> l0) ? (im->h >> l0) : 1u;
    pthread_mutex_unlock(&g_tmu);
    if (view_f == VK_FORMAT_UNDEFINED || !(feats(view_f) & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) || !src_img) return VK_NULL_HANDLE;
    vka_csa_key want = {(uint32_t)img_f, (uint32_t)view_f, (uint32_t)vt, w, h, na, 0, 1};
    uint32_t used = used_slots ? *used_slots : 0;
    int slot = vka_csa_slot_find(g_csa_k, VKA_CSA_CACHE, &want, used);
    if (slot < 0) {
        slot = vka_csa_slot_pick(g_csa_k, VKA_CSA_CACHE, used);
        if (slot < 0) return VK_NULL_HANDLE;
        csa_res old = g_csa_r[slot], nw = {0};
        VkFormat fls[2] = {img_f, view_f};
        VkImageFormatListCreateInfo fli = {VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, .viewFormatCount = 2, .pViewFormats = fls};
        VkImageCreateFlags cflags = view_f != img_f ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0;
        if (!(feats(img_f) & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)) cflags |= VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
        if (vt == VK_IMAGE_VIEW_TYPE_CUBE || vt == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY) cflags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = view_f != img_f ? &fli : NULL, .flags = cflags,
            .imageType = VK_IMAGE_TYPE_2D, .format = img_f, .extent = {w, h, 1}, .mipLevels = 1, .arrayLayers = na,
            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_STORAGE_BIT};
        VkResult r = vk.vkCreateImage(V.dev, &ci, NULL, &nw.img);
        VkMemoryRequirements mr = {0};
        if (!r) vk.vkGetImageMemoryRequirements(V.dev, nw.img, &mr);
        uint32_t mt = !r ? vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0) : UINT32_MAX;
        if (!r && mt == UINT32_MAX) r = VK_ERROR_OUT_OF_DEVICE_MEMORY;
        if (!r) r = vka_imem_bind(nw.img, mt, &mr, &nw.m);
        VkImageViewUsageCreateInfo vu = {VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO, .usage = VK_IMAGE_USAGE_STORAGE_BIT};
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .pNext = (cflags & VK_IMAGE_CREATE_EXTENDED_USAGE_BIT) ? &vu : NULL,
            .image = nw.img, .viewType = (VkImageViewType)vt, .format = view_f,
            .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, na}};
        if (!r) r = vk.vkCreateImageView(V.dev, &vi, NULL, &nw.view);
        if (r) {
            VRED_ONCE("compute storage alias: scratch image %ux%ux%u fmt %d->%d: %d", w, h, na, img_f, view_f, r);
            if (nw.view) vk.vkDestroyImageView(V.dev, nw.view, NULL);
            if (nw.img) vk.vkDestroyImage(V.dev, nw.img, NULL);
            if (nw.m.dm) vka_imem_free(&nw.m);
            return VK_NULL_HANDLE;
        }
        if (old.view || old.img) {
            csa_res *ev = malloc(sizeof *ev);
            if (ev) { *ev = old; vka_after(vka_fence_last() + 1, csa_free, ev); }
        }
        vka_img_barrier(cb, nw.img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        g_csa_k[slot] = want;
        g_csa_r[slot] = nw;
    }
    g_csa_k[slot].use = ++g_csa_seq;
    if (used_slots) *used_slots |= (1u << slot);
    vka_barrier_stages(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    VkImageCopy cp = {{VK_IMAGE_ASPECT_COLOR_BIT, l0, a0, na}, {0, 0, 0},
                      {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, na}, {0, 0, 0}, {w, h, 1}};
    vk.vkCmdCopyImage(cb, src_img, VK_IMAGE_LAYOUT_GENERAL, g_csa_r[slot].img, VK_IMAGE_LAYOUT_GENERAL, 1, &cp);
    vka_barrier_stages(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    if (actual) *actual = view_f;
    return g_csa_r[slot].view;
}
// PEANUTS end
// PEANUTS(upstream-candidate): when img_storage_upgrade or img_own swaps im->img mid-submission (id_view / vka_tex_own), redirty_ids only queues the pool slots for the next
// submission's vka_tex_prepare. Any subsequent draw or dispatch in the current submission that reads im through the bindless pool (set 1) would still see the old VkImage and
// miss the writes just recorded to the new one (NBA 2K26's static arena cubemap bake writes its working 128x128x12 cubemap as a storage image and immediately reads it through
// set 1 in the same submission to populate the crowd probe cubemap). Update every registered pool slot of im in set 1 right away (caller holds an im->holds ref, not g_tmu).
static void rewrite_pool_slots_now(vka_img *im) {
    if (!g_set || !im) return;
    struct { int id; treg_ent e; } st[64], *list = st; int n = 0, cap = 64;
    pthread_mutex_lock(&g_tmu);
    for (int i = 0; i < g_ntreg; i++) {
        const treg_ent *t = treg_at(i); int id = treg_id(i);
        if (id <= 0 || id >= TREG_GPU || !t->t.serial) continue;
        smap_ent *se = map_get(t->t.serial);
        if (!se || se->im != im) continue;
        if (n == cap) {
            int nc = cap * 2;
            void *p = list == st ? malloc((size_t)nc * sizeof *list) : realloc(list, (size_t)nc * sizeof *list);
            if (!p) break;
            if (list == st) memcpy(p, st, (size_t)n * sizeof *list);
            list = p; cap = nc;
        }
        list[n].id = id; list[n].e = *t; n++;
    }
    pthread_mutex_unlock(&g_tmu);
    if (!n) return;
    enum { BATCH = 64 }; VkWriteDescriptorSet w[BATCH]; VkDescriptorImageInfo ii[BATCH]; int nw = 0;
    for (int k = 0; k < n; k++) {
        int id = list[k].id; const treg_ent *e = &list[k].e;
        if (id >= (int)(e->img ? g_nimg_slots : g_ntex_slots)) continue;
        VkImageView sv = treg_dead(id, e) ? VK_NULL_HANDLE : view_of(e, im, -1, 0, VK_FORMAT_UNDEFINED, 0, NULL);
        if (!sv) continue;
        pthread_mutex_lock(&g_tmu);
        const treg_ent *cur = treg_lookup(id);
        int same = cur && cur->t.serial == e->t.serial && cur->img == e->img;
        int put = same && slot_put_locked(e->img ? 2 : 0, id, sv, im->serial, 1);
        if (put && !e->img && g_pfb_st && sv != g_null_view) g_pfb_st[id] &= (uint8_t)~PFB_NULL;
        pthread_mutex_unlock(&g_tmu);
        if (!put) continue;
        ii[nw] = (VkDescriptorImageInfo){VK_NULL_HANDLE, sv, VK_IMAGE_LAYOUT_GENERAL};
        w[nw] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_set, .dstBinding = e->img ? 2 : 0, .dstArrayElement = (uint32_t)id, .descriptorCount = 1,
                                       .descriptorType = e->img ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &ii[nw]};
        if (++nw == BATCH) { vk.vkUpdateDescriptorSets(V.dev, (uint32_t)nw, w, 0, NULL); nw = 0; }
    }
    if (nw) vk.vkUpdateDescriptorSets(V.dev, (uint32_t)nw, w, 0, NULL);
    if (list != st) free(list);
}
static VkImageView id_view(int id, VkCommandBuffer cb, uint8_t dim, int storage, vka_img **imo, VkFormat force, VkFormat *actual, vksm_stamp *stamp) {   // PEANUTS
    int writes = wbf_view_writes(storage); storage &= VKA_VIEW_STORAGE;   // (VKA_VIEW_RO: a shader image the shader only reads)
    pthread_mutex_lock(&g_tmu);
    const treg_ent *te = treg_lookup(id);   // PEANUTS(upstream-candidate)
    if (id <= 0 || !te->t.serial) { pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
    treg_ent e = *te, e0 = e;
    if (stamp) *stamp = vksm_stamp_of(g_tmap_gen, e.t.serial);   // PEANUTS(upstream-candidate): snapshot under the registry lock
    if (storage && VKA_ENV("DM_VK_IMG_UPGRADE", 1)) e.t.d.flags |= NVN_TEXTURE_FLAGS_IMAGE;   // bound to an image slot: image intent (img_storage_upgrade)
    pthread_mutex_unlock(&g_tmu);
    nvn_pool_use(1); g_first_sampled = !storage; vka_img *im = treg_dead(id, &e) ? NULL : vka_tex_get(&e.t, cb); g_first_sampled = 0; nvn_pool_use(0);
    if (!im) return VK_NULL_HANDLE;
    pthread_mutex_lock(&g_tmu); im->holds++; pthread_mutex_unlock(&g_tmu);
    int vt = dim_view_type(dim);
    if (vt < 0) { pthread_mutex_lock(&g_tmu); im_unhold_locked(im); pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
    if (((dim & DMSH_VK_DIM_MS) != 0) != (im->samples > 1)) { pthread_mutex_lock(&g_tmu); im_unhold_locked(im); pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
    // The sampled type must be the view format's class (float / sint / uint): another class is undefined in Vulkan. The view's, not the image's: a texture view may name
    // another format of the same texel size (Ocarina of Time binds RGBA8, R11G11B10 and RGB9E5 targets as r32ui shader images). Judged by the image's format, an RGBA8
    // target's r32ui binding was given an RGBA8_UINT view (no atomics, not the shader's declared format) and an RGB9E5 one nothing
    // PEANUTS begin: shared view-format helper with vka_tex_alias_copy
    vka_fmt vf = view_fmt(&e, im);
    VkFormat ovr = VK_FORMAT_UNDEFINED;
    if (force) {   // (vka_tex_id_view_bits, vka_tex_id_view_decl: a colour format of force's texel size)   // PEANUTS: of force's size, not 4 bytes only
        if (vf.bw != 1 || vf.bh != 1 || (int)vf.bpb != vl_bytes(force) || im->aspect != VK_IMAGE_ASPECT_COLOR_BIT) { pthread_mutex_lock(&g_tmu); im_unhold_locked(im); pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
        ovr = force == vf.vk ? VK_FORMAT_UNDEFINED : force;   // PEANUTS: the view's own format is no reinterpretation
    } else if (!dim_view_fmt_ovr(&vf, dim, storage != 0, im->aspect, &ovr)) {   // PEANUTS: the class twin / image_raw32 override (dim_view_fmt_ovr, shared with vka_tex_alias_copy)
        pthread_mutex_lock(&g_tmu); im_unhold_locked(im); pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE;
    }
    // PEANUTS end
    VkFormat need = storage ? img_view_learn_fmt(ovr ? ovr : vf.vk, im) : VK_FORMAT_UNDEFINED;   // (a storage view in a format the image's list lacks: learned, the image remade below)
    if (storage && im->m.z) { pthread_mutex_lock(&g_tmu); int owned = img_own(im, cb); pthread_mutex_unlock(&g_tmu); if (owned == 2) rewrite_pool_slots_now(im); }   // (a shader image: memory of its own before the draw writes it; vka_tex_id_storage_pending ended the pass)
    if (!storage && im->m.size >= big_min()) { pthread_mutex_lock(&g_tmu); im->nsamp++; pthread_mutex_unlock(&g_tmu); }   // (DM_VK_BIGIMG_MB: bound for sampling)
    if (storage && (!(im->usage & VK_IMAGE_USAGE_STORAGE_BIT) || need)) { pthread_mutex_lock(&g_tmu); int ok = img_storage_upgrade(im, cb, need); pthread_mutex_unlock(&g_tmu); if (!ok && !(im->usage & VK_IMAGE_USAGE_STORAGE_BIT)) { pthread_mutex_lock(&g_tmu); im_unhold_locked(im); pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; } if (ok == 2) rewrite_pool_slots_now(im); }
    // Bound as a shader image the shader writes (the binding's DMSH_VK_BF_RW, or a host pass's output): the GPU writes it (nvn_mtl.m mtl_tex_gpu_owned: ShaderWrite usage), so
    // its storage is no longer its content. Without this a CPU write near a tracked image's pages re-uploaded stale storage over what a compute pass wrote (DKB's 1x1 R16F
    // texture, re-uploaded in the level). A shader image only read is not a write (vka_wbfollow.h wbf_view_writes: Mario Tennis Fever's glyph cache)
    if (writes && !im->is_video) vka_img_written(im);
    if (!storage && !(im->usage & VK_IMAGE_USAGE_SAMPLED_BIT)) { pthread_mutex_lock(&g_tmu); im_unhold_locked(im); pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
    if (imo) *imo = im;
    // Strict (unbound rather than the image's own format) for a class reinterpretation, and for a shader image in another format than the image's: the shader declares
    // its image format, and the image's own bits in another one are not what it reads or writes
    int strict = ovr != VK_FORMAT_UNDEFINED || (storage && vf.vk != im->f.vk);
    {   // a sampled view in a format the image's list lacks: the image remade with it first (img_relist); the lock only when such a view is asked or a remake waits
        VkFormat rv = storage ? VK_FORMAT_UNDEFINED : ovr ? ovr : e.img ? vf.vk : vf.view;
        if (rv == im->f.vk || rv == raw_unorm_twin(im->f.vk)) rv = VK_FORMAT_UNDEFINED;
        if ((rv != VK_FORMAT_UNDEFINED || atomic_load_explicit(&g_rl_npend, memory_order_relaxed)) && relist_on()) { pthread_mutex_lock(&g_tmu); relist_step(im, cb, rv); pthread_mutex_unlock(&g_tmu); }
    }
    VkImageView vw = view_of(&e, im, vt, storage, ovr, strict, actual);   // PEANUTS
    // The pool table's slot: the texture's own view ("What each slot of the pool tables holds"), written only when it changes
    VkImageView sv = VK_NULL_HANDLE; int bind_view = VKA_ENV("DM_VK_POOL_SLOT_BIND", 0) != 0;
    if (g_set && vw && !force && id > 0 && id < (int)(e0.img ? g_nimg_slots : g_ntex_slots)) sv = bind_view ? vw : treg_dead(id, &e0) ? VK_NULL_HANDLE : view_of(&e0, im, -1, 0, VK_FORMAT_UNDEFINED, 0, NULL);   // PEANUTS
    pthread_mutex_lock(&g_tmu);
    int put = sv && slot_put_locked(e0.img ? 2 : 0, id, sv, im->serial, 1);
    if (put && !e0.img && g_pfb_st && sv != g_null_view) g_pfb_st[id] &= (uint8_t)~PFB_NULL;
    if (bind_view && sv) g_slot_bindw++;
    im_unhold_locked(im);
    pthread_mutex_unlock(&g_tmu);
    if (put) {
        VkDescriptorImageInfo di = {VK_NULL_HANDLE, sv, VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet wr = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_set, .dstBinding = e0.img ? 2 : 0, .dstArrayElement = (uint32_t)id, .descriptorCount = 1,
                                   .descriptorType = e0.img ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &di};
        vk.vkUpdateDescriptorSets(V.dev, 1, &wr, 0, NULL);
    }
    return vw;
}
vka_img *vka_tex_id_img(int id, VkCommandBuffer cb) {   // the image of texture ID id (DM_VK_NANSCAN), NULL = none
    pthread_mutex_lock(&g_tmu);
    const treg_ent *te = treg_lookup(id);   // PEANUTS(upstream-candidate)
    if (id <= 0 || !te->t.serial) { pthread_mutex_unlock(&g_tmu); return NULL; }
    treg_ent e = *te;
    pthread_mutex_unlock(&g_tmu);
    nvn_pool_use(1); vka_img *im = treg_dead(id, &e) ? NULL : vka_tex_get(&e.t, cb); nvn_pool_use(0);
    return im;
}
// DM_VK_NANSCAN_DUMP: level 0 of texture ID id as its storage holds it now (deswizzled), written to DM_TEMP as nan-now-<serial>.blk
void vka_tex_id_dump(int id) {
    pthread_mutex_lock(&g_tmu);
    const treg_ent *te = treg_lookup(id);   // PEANUTS(upstream-candidate)
    if (id <= 0 || !te->t.serial) { pthread_mutex_unlock(&g_tmu); return; }
    treg_ent e = *te;
    pthread_mutex_unlock(&g_tmu);
    vka_fmt f; if (!e.t.mem || !vka_fmt_of(e.t.d.format, &f)) return;
    uint32_t bx = (e.t.d.width + f.bw - 1) / f.bw, by = (e.t.d.height + f.bh - 1) / f.bh; size_t pitch = (size_t)bx * f.bpb, n = pitch * by;
    uint8_t *buf = malloc(n); if (!buf) return;
    nvn_pool_use(1); int bad = treg_dead(id, &e) || (e.t.pool && !nvn_pool_live(e.t.pool, NULL, NULL)) || nvn_deswizzle(&e.t.d, 0, 0, e.t.mem, buf, pitch); nvn_pool_use(0);   // (a finalized pool's storage is not read)
    if (!bad) {
        char fn[512]; snprintf(fn, sizeof fn, "%s/nan-now-%llu.blk", getenv("DM_TEMP") ? getenv("DM_TEMP") : "/data/local/tmp", (unsigned long long)e.t.serial);
        FILE *fo = fopen(fn, "wb"); if (fo) { fwrite(buf, 1, n, fo); fclose(fo); VLOG("NaN scan: texture ID %d serial %llu storage %p (pool flags %#x, layout %d): level 0 as it is now written to %s", id, (unsigned long long)e.t.serial, (void *)e.t.mem, pool_flags(e.t.pool), e.t.has_layout, fn); }
    }
    free(buf);
}
// DM_VK_NANSCAN: texture ID id's storage now against its last upload: changed with the tracker's knowledge (re-uploaded at the next submission) or without it (a missed write)
void vka_tex_id_check(int id) {
    nvn_pool_use(1); pthread_mutex_lock(&g_tmu);
    const treg_ent *te = treg_lookup(id);   // PEANUTS(upstream-candidate)
    if (id <= 0 || !te->t.serial) { pthread_mutex_unlock(&g_tmu); nvn_pool_use(0); return; }
    smap_ent *e = map_get(te->t.serial); vka_img *im = e ? e->im : NULL;
    if (im && im->track && !im->gpu_owned && im->mem && im->hash && !img_pool_dead(im)) {
        uint64_t h = mem_hash(im->mem, im->L.size); int dirty = nvn_dirty_since_span(im->span, im->mem, im->L.size, im->stamp);
        static _Atomic int n; if (h != im->hash && atomic_fetch_add(&n, 1) < 32) { char why[600]; nvn_dirty_debug(im->span, im->mem, im->L.size, im->stamp, why, sizeof why);
            {   // the mapping's protection as the kernel has it (diagnostic)
                FILE *f = fopen("/proc/self/maps", "re"); char ln[512]; uintptr_t a = (uintptr_t)im->mem;
                while (f && fgets(ln, sizeof ln, f)) { unsigned long lo, hi; if (sscanf(ln, "%lx-%lx", &lo, &hi) == 2 && a >= lo && a < hi) { size_t k = strlen(why); ln[strcspn(ln, "\n")] = 0; snprintf(why + k, sizeof why - k, "; maps: %s", ln); break; } }
                if (f) fclose(f);
            }
            VLOG("NaN scan: texture ID %d serial %llu storage %p+%#llx changed since its upload; the dirty tracker %s: %s", id, (unsigned long long)im->serial, (const void *)im->mem, (unsigned long long)im->L.size, dirty ? "knows (re-upload pending)" : "MISSED it", why); }
    }
    pthread_mutex_unlock(&g_tmu); nvn_pool_use(0);
}
// What texture ID id is, for a report: its texture, the registration's view and the image (or why there is none)
void vka_tex_id_desc(int id, char *b, size_t n) {
    pthread_mutex_lock(&g_tmu);
    const treg_ent *te = treg_lookup(id);   // PEANUTS(upstream-candidate)
    if (id <= 0 || !te->t.serial) { snprintf(b, n, "not registered"); pthread_mutex_unlock(&g_tmu); return; }
    treg_ent e = *te; smap_ent *m = map_get(e.t.serial); vka_img *im = m ? m->im : NULL;
    pthread_mutex_unlock(&g_tmu);
    const view_t *v = e.has_v ? &e.v : NULL;
    snprintf(b, n, "serial %llu target %d format %#x %ux%ux%u levels %u flags %#x%s; view target %d layers %u+%u format %#x; image %s %ux%ux%u layers %u usage %#x",
             (unsigned long long)e.t.serial, e.t.d.target, e.t.d.format, e.t.d.width, e.t.d.height, e.t.d.depth, e.t.d.levels, e.t.d.flags, e.img ? " (image slot)" : "",
             v && v->set_target ? v->target : -1, v && v->set_layers ? v->min_layer : 0, v && v->set_layers ? v->nlayers : 0, v && v->set_format ? v->format : 0,
             im ? "made" : m ? "refused" : "not made", im ? im->w : 0, im ? im->h : 0, im ? im->depth : 0, im ? im->layers : 0, im ? im->usage : 0);
}
// DM_VK_TEX_PEEK (vka_draw.c): a texture ID and what it stands for, with the guest storage and the image, to tell which textures share an image
void vka_tex_id_peek(int id, char *b, size_t n) {
    pthread_mutex_lock(&g_tmu);
    const treg_ent *te = treg_lookup(id);   // PEANUTS(upstream-candidate)
    if (id <= 0 || !te->t.serial) { snprintf(b, n, "not registered"); pthread_mutex_unlock(&g_tmu); return; }
    treg_ent e = *te; smap_ent *m = map_get(e.t.serial); vka_img *im = m ? m->im : NULL;
    uint64_t ims = im ? im->serial : 0; const void *imm = im ? im->mem : NULL; uint32_t iw = im ? im->w : 0, ih = im ? im->h : 0, il = im ? im->layers : 0, iv = im ? im->levels : 0; int fv = im ? (int)im->f.vk : 0;
    pthread_mutex_unlock(&g_tmu);
    const view_t *v = e.has_v ? &e.v : NULL;
    snprintf(b, n, "serial %llu target %d format %#x %ux%ux%u levels %u mem %p flags %#x stride %u packaged block height %d (0 = automatic); view target %d levels %u+%u layers %u+%u; image %s serial %llu mem %p %ux%u layers %u levels %u vk %d",
             (unsigned long long)e.t.serial, e.t.d.target, e.t.d.format, e.t.d.width, e.t.d.height, e.t.d.depth, e.t.d.levels, (void *)e.t.mem, e.t.d.flags, e.t.d.stride, e.t.d.pkg_block_h,   // PEANUTS: the layout inputs
             v && v->set_target ? v->target : -1, v && v->set_levels ? v->base_level : 0, v && v->set_levels ? v->nlevels : 0, v && v->set_layers ? v->min_layer : 0, v && v->set_layers ? v->nlayers : 0,
             im ? "made" : m ? "refused" : "not made", (unsigned long long)ims, imm, iw, ih, il, iv, fv);
}
int vka_tex_id_target(int id) {
    pthread_mutex_lock(&g_tmu);
    const treg_ent *te = treg_lookup(id);   // PEANUTS(upstream-candidate)
    int t = id > 0 && te->t.serial ? (te->has_v && te->v.set_target ? te->v.target : te->t.d.target) : -1;
    pthread_mutex_unlock(&g_tmu);
    return t;
}
// A buffer texture (NVN_TEXTURE_TARGET_BUFFER, as the texture or its view names it) of texture ID id: its storage's guest address, its element count and its NVN format (the
// view's when it sets one). 0 = not a live buffer texture (vka_tbuf.c, which binds them: images are not made of them, img_create_)
int vka_tex_id_buffer(int id, uint64_t *addr, uint32_t *elems, int *format) {
    pthread_mutex_lock(&g_tmu);
    int r = 0;
    const treg_ent *e = treg_lookup(id);   // PEANUTS(upstream-candidate)
    if (id > 0 && e->t.serial) {
        int target = e->has_v && e->v.set_target ? e->v.target : e->t.d.target;
        if (target == NVN_TEXTURE_TARGET_BUFFER && e->t.mem && !treg_dead(id, e)) {
            *addr = (uint64_t)(uintptr_t)e->t.mem; *elems = e->t.d.width; *format = e->has_v && e->v.set_format ? e->v.format : e->t.d.format; r = 1;
        }
    }
    pthread_mutex_unlock(&g_tmu);
    return r;
}
int vka_tex_id_storage_pending(int id) {
    pthread_mutex_lock(&g_tmu);
    const treg_ent *te = treg_lookup(id);
    smap_ent *e = id > 0 && te->t.serial ? map_get(te->t.serial) : NULL;
    int r = e && e->im && ((!(e->im->usage & VK_IMAGE_USAGE_STORAGE_BIT) && storage_able(e->im, VK_FORMAT_UNDEFINED) && !(e->im->holds - (int)e->im->rb_holds)) || e->im->m.z || e->im->rsc);   // (a zero-shared image gets memory of its own: outside the pass too)   // PEANUTS: rsc (a scaled image is made 1x for the binding: outside the pass too); - rb_holds: a texture readback's hold does not put the upgrade off (img_storage_upgrade), so the pass is ended for it as for an image nobody holds
    pthread_mutex_unlock(&g_tmu);
    return r;
}
// A storage image already made with storage use whose format list lacks the format the shader declares (DM_VK_IMG_DECL): img_storage_upgrade remakes it with that format,
// but only outside a pass, and storage_pending above ends the pass only for an image without storage use. FINAL FANTASY TACTICS - The Ivalice Chronicles composites its UI into the
// two 1280x720 RGBA8 window targets (made at boot, storage use from their IMAGE flag) through r32ui image loads inside an attachment-less pass, so the remake never ran and every
// composite bound a view in another format (unbound on a first run; RGBA8_UINT once that pair was learned: the selection bands drew black, then red). Tried once per image and
// format (mark: the real pass, not make_images' dry one), so an image the remake refuses (held, a level child, the table full) does not end a pass at every draw. DM_VK_IMG_DECL_REMAKE=0: as before
int vka_tex_id_decl_pending(int id, VkFormat decl, int mark) {
    if (!decl || !VKA_ENV("DM_VK_IMG_DECL_REMAKE", 1)) return 0;
    static struct { uint64_t serial; VkFormat f; } tried[64]; static int ntried;
    pthread_mutex_lock(&g_tmu);
    const treg_ent *te = treg_lookup(id);
    smap_ent *e = id > 0 && te->t.serial ? map_get(te->t.serial) : NULL;
    vka_img *im = e ? e->im : NULL;
    int r = im && (im->usage & VK_IMAGE_USAGE_STORAGE_BIT) && !img_lists(im, decl) && !im->par && !im->nkids && !im->rsc && !im->m.z && im->f.kind <= 2 && !compressed(&im->f) &&
            im->holds - (int)im->rb_holds <= 1 && storage_able(im, decl);   // (one hold: the present's frame slot, which the remake takes: img_storage_upgrade t_decl_remake)
    if (!r && im && !img_lists(im, decl)) { static _Atomic int said; if (atomic_fetch_add(&said, 1) < 6)
        VLOG("texture serial %llu VkFormat %d: its list lacks the declared VkFormat %d, not remade now (storage use %d, level child %d, scaled %d, zero-shared %d, holds %d of them readbacks %d, storage able %d)",
             (unsigned long long)im->serial, im->f.vk, decl, !!(im->usage & VK_IMAGE_USAGE_STORAGE_BIT), im->par || im->nkids, !!im->rsc, !!im->m.z, im->holds, (int)im->rb_holds, storage_able(im, decl)); }
    for (int k = 0; r && k < ntried; k++) if (tried[k].serial == im->serial && tried[k].f == decl) r = 0;
    if (r && mark) { tried[ntried % 64].serial = im->serial; tried[ntried % 64].f = decl; ntried++; }   // (the dry pass only asks: marked when the remake is tried)
    pthread_mutex_unlock(&g_tmu);
    return r;
}
int vka_tex_id_pending(int id) {
    pthread_mutex_lock(&g_tmu);
    const treg_ent *te = treg_lookup(id);   // PEANUTS(upstream-candidate)
    int r = id > 0 && te->t.serial && (te->t.d.target != NVN_TEXTURE_TARGET_BUFFER || VKA_ENV("DM_VK_TBUF", 1)) && !map_get(te->t.serial);
    if (!r) r = relist_pending_locked(id);   // (or its image waits to be remade with a view format in its list, outside the pass: img_relist)
    pthread_mutex_unlock(&g_tmu);
    return r;
}
// PEANUTS begin: a direct combined descriptor pairs a guest sampler with a particular image view. Linear magnification, minification AND mip interpolation require
// FILTER_LINEAR for ordinary non-comparison sampling (04553/04770), or FILTER_MINMAX for min/max reduction (09598/09599). Comparison filtering is independent.
// Unpaired samplers, including the separate bindless pool, retain their guest state. One sampler ID can still filter other views in the very same draw.
_Static_assert(VKSF_LINEAR == VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT && VKSF_MINMAX == VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_MINMAX_BIT, "vka_sampfilter.h feature bits");
VkSampler vka_samp_id_rec(int id, VkFormat fmt) {
    if (id <= 0 || id >= 4096 * 8) return VK_NULL_HANDLE;   // PEANUTS(upstream-candidate): 32,768 sampler IDs, every pool's span (bindless_init_once)
    static struct { int id; uint32_t ver; VkFormat fmt; VkSampler s; } memo[2048];   // PEANUTS(upstream-candidate)
    typeof(memo[0]) *m = &memo[((unsigned)id + 31u * (unsigned)fmt) & 2047];   // PEANUTS(upstream-candidate)
    int use_memo = g_sver && VKA_ENV("DM_VK_TEX_MEMO", 1);
    uint32_t ver = use_memo ? atomic_load_explicit(&g_sver[id], memory_order_acquire) : 0;
    if (use_memo && m->id == id && m->ver == ver && m->fmt == fmt && m->s) return m->s;
    pthread_mutex_lock(&g_tmu);
    VkSampler s = VK_NULL_HANDLE;
    if (id < g_nsreg) {   // PEANUTS: sampler chosen by the view format
        if (id >= g_nsres) { int n = g_nsreg; g_sres = realloc(g_sres, (size_t)n * sizeof *g_sres); memset(g_sres + g_nsres, 0, (size_t)(n - g_nsres) * sizeof *g_sres); g_nsres = n; }
        const samp_par *p = &g_sreg[id];   // PEANUTS: sampler chosen by the view format
        unsigned required = fmt == VK_FORMAT_UNDEFINED ? 0 : vksf_required(p, V.minmax);
        int nearest = required && !(feats(fmt) & required);
        if (!(s = g_sres[id][nearest])) {
            if (nearest) {
                samp_par n = *p;
                vksf_nearest(&n);
                s = sampler_of(&n);
                static unsigned notes; if (s && notes < 8) { notes++; VLOG("sampler ID %d: VkFormat %d does not support its filter (min %u, mag %u); nearest sampling for this view", id, fmt, p->minf, p->magf); }
            } else s = sampler_of(p);
            g_sres[id][nearest] = s;
        }
    }
    pthread_mutex_unlock(&g_tmu);
    if (use_memo) *m = (typeof(*m)){id, ver, fmt, s};   // PEANUTS: sampler chosen by the view format
    return s;
}
// PEANUTS: combined image+sampler descriptor memo for the recording thread (avoids separate buffer check, view lookup, frame/fence queries, and sampler lookup on cache hit)
typedef struct { int tid, sid; uint8_t dim; uint32_t tver, sver, gen; vka_img *im; VkImageView v; VkSampler s; vksm_stamp stamp; } ismemo;
static ismemo g_ism[4096];
int vka_tex_img_samp_rec(int tid, int sid, VkCommandBuffer cb, uint8_t dim, uint64_t frame, uint64_t fence, VkImageView *out_v, VkSampler *out_s) {
    if (tid <= 0 || tid >= (1 << 20) || sid < 0 || sid >= 4096 * 8) return 0;   // PEANUTS(upstream-candidate): 32,768 sampler IDs, every pool's span (bindless_init_once)
    if (g_tisbuf && atomic_load_explicit(&g_tisbuf[tid], memory_order_acquire)) return 0;
    int use_memo = g_tver && g_sver && VKA_ENV("DM_VK_TEX_MEMO", 1);
    ismemo *m = &g_ism[(((unsigned)tid * 131u) ^ ((unsigned)sid * 17u) ^ (unsigned)dim) & 4095];
    uint32_t gen = use_memo ? atomic_load_explicit(&g_tgen, memory_order_acquire) : 0;
    uint32_t tver = use_memo ? atomic_load_explicit(&g_tver[tid], memory_order_acquire) : 0;
    uint32_t sver = (use_memo && sid) ? atomic_load_explicit(&g_sver[sid], memory_order_acquire) : 0;
    if (use_memo && m->tid == tid && m->sid == sid && m->dim == dim && m->tver == tver && m->sver == sver && m->gen == gen &&
        vksm_stamp_valid(g_tmap_gen, m->stamp) && !in_fb(m->im)) {   // PEANUTS(upstream-candidate)
        if (m->im->last_frame != frame) m->im->last_frame = frame;
        if (m->im->last_fence != fence) m->im->last_fence = fence;
        *out_v = m->v; *out_s = m->s;
        return 1;
    }
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    VkImageView v = vka_tex_id_view_samp_rec(tid, sid, cb, dim, 0, &fmt);
    if (!v) return 0;
    VkSampler s = sid ? vka_samp_id_rec(sid, fmt) : VK_NULL_HANDLE;
    if (!s) s = vka_samp_default();
    if (use_memo) {
        const vmemo *vm = vm_slot(tid, dim);
        if (vm->id == tid && vm->dim == dim && vm->ver == tver && vm->gen == gen && vm->im && !in_fb(vm->im))
            *m = (ismemo){tid, sid, dim, tver, sver, gen, vm->im, v, s, vm->stamp};   // PEANUTS(upstream-candidate)
    }
    *out_v = v; *out_s = s;
    return 1;
}
// PEANUTS end
// PEANUTS: DM_VK_TEX_PEEK: the registered sampler's wrap modes (NVN enums: 0 clamp 1 repeat 2 mirror clamp 3 mirror clamp to edge 4 mirror clamp to border 5 clamp to border 6 mirrored repeat
// 7 clamp to edge), filters, lod range and border as the replay resolves the ID now, with the registration's version
void vka_samp_peek(int id, char *out, size_t n) {
    pthread_mutex_lock(&g_tmu);
    if (id > 0 && id < g_nsreg) { const samp_par *p = &g_sreg[id];
        snprintf(out, n, "wrap %d,%d,%d filter min %d mag %d lod %g..%g bias %g aniso %g border %g,%g,%g,%g version %u cached %s", p->ws, p->wt, p->wr, p->minf, p->magf, p->lod_min, p->lod_max, p->lod_bias, p->aniso,
                 p->border[0], p->border[1], p->border[2], p->border[3], g_sver ? (unsigned)g_sver[id] : 0u, id < g_nsres && (g_sres[id][0] || g_sres[id][1]) ? "yes" : "no"); }   // PEANUTS
    else snprintf(out, n, "sampler ID %d not registered (default clamp sampler)", id);
    pthread_mutex_unlock(&g_tmu);
}
// PEANUTS: DM_VK_IMG_DUMP=<w>x<h>[,<VkFormat number>] (live, with a ctl `screenshot`): level 0 of every live image of that size (and format) is copied to a host buffer outside a render pass
// (vka_tex_dump_record, on the present's command buffer, as the screenshot's copy) and written by vka_tex_dump_done as imgdump-<serial>-<w>x<h>-vk<format>.bin beside the screenshot: the raw
// blocks (compressed formats) or texels, rows top to bottom, no padding. At most 24 images and 64 MiB
static struct { int n; struct { uint64_t serial; uint32_t w, h; int vkf; VkDeviceSize off, len; } e[24]; VkBuffer buf; VkDeviceMemory mem; uint8_t *map; } g_idump;
void vka_tex_dump_record(VkCommandBuffer cb, const char *spec) {
    unsigned W = 0, H = 0; int F = 0;
    if (g_idump.n || !spec || sscanf(spec, "%ux%u,%d", &W, &H, &F) < 2) return;
    vka_img *ims[24]; int n = 0; VkDeviceSize tot = 0;
    pthread_mutex_lock(&g_tmu);
    for (int id = 0; id < g_ntreg && n < 24; id++) {   // PEANUTS(upstream-candidate)
        const treg_ent *te = treg_at(id); if (!te->t.serial) continue;
        smap_ent *m = map_get(te->t.serial); vka_img *im = m ? m->im : NULL;
        if (!im || !im->img || !im->inited || im->w != W || im->h != H || im->samples != 1 || im->aspect != VK_IMAGE_ASPECT_COLOR_BIT || !im->f.bpb || (F && (int)im->f.vk != F)) continue;
        int dup = 0; for (int i = 0; i < n; i++) dup |= ims[i] == im;
        if (dup) continue;
        VkDeviceSize len = (VkDeviceSize)((im->w + im->f.bw - 1) / im->f.bw) * ((im->h + im->f.bh - 1) / im->f.bh) * im->f.bpb;
        if (tot + len > (64u << 20)) break;
        ims[n] = im; g_idump.e[n].serial = im->serial; g_idump.e[n].w = im->w; g_idump.e[n].h = im->h; g_idump.e[n].vkf = (int)im->f.vk; g_idump.e[n].off = tot; g_idump.e[n].len = len; tot += len; n++;
    }
    pthread_mutex_unlock(&g_tmu);
    if (!n) { VLOG("ctl: img dump: no live image %ux%u%s", W, H, F ? " of that format" : ""); return; }
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = tot, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VkMemoryRequirements mr; void *map = NULL;
    if (vk.vkCreateBuffer(V.dev, &bi, NULL, &g_idump.buf)) { VLOG("ctl: img dump: no buffer of %llu bytes", (unsigned long long)tot); return; }
    vk.vkGetBufferMemoryRequirements(V.dev, g_idump.buf, &mr);
    uint32_t mt = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = mt};
    if (mt == UINT32_MAX || vk.vkAllocateMemory(V.dev, &ai, NULL, &g_idump.mem) || vk.vkBindBufferMemory(V.dev, g_idump.buf, g_idump.mem, 0) || vk.vkMapMemory(V.dev, g_idump.mem, 0, VK_WHOLE_SIZE, 0, &map)) {
        if (g_idump.mem) vk.vkFreeMemory(V.dev, g_idump.mem, NULL);
        vk.vkDestroyBuffer(V.dev, g_idump.buf, NULL); g_idump.buf = VK_NULL_HANDLE; g_idump.mem = VK_NULL_HANDLE; VLOG("ctl: img dump: no host-visible memory"); return; }
    g_idump.map = map;
    vka_barrier(cb);
    for (int i = 0; i < n; i++) {
        VkBufferImageCopy r = {g_idump.e[i].off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {ims[i]->w, ims[i]->h, 1}};   // tightly packed rows
        vk.vkCmdCopyImageToBuffer(cb, ims[i]->img, VK_IMAGE_LAYOUT_GENERAL, g_idump.buf, 1, &r);
    }
    VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    g_idump.n = n;
}
void vka_tex_dump_done(VkFence fence, const char *dir) {   // after the present's submission
    if (!g_idump.n) return;
    int n = g_idump.n; g_idump.n = 0;
    if (vk.vkWaitForFences(V.dev, 1, &fence, VK_TRUE, 2000000000ull)) VLOG("ctl: img dump: the copy did not finish in 2 s");
    else for (int i = 0; i < n; i++) {
        char p[1200]; snprintf(p, sizeof p, "%s/imgdump-%llu-%ux%u-vk%d.bin", dir, (unsigned long long)g_idump.e[i].serial, g_idump.e[i].w, g_idump.e[i].h, g_idump.e[i].vkf);
        FILE *f = fopen(p, "wb");
        if (f && fwrite(g_idump.map + g_idump.e[i].off, 1, g_idump.e[i].len, f) == g_idump.e[i].len) VLOG("ctl: img dump: image serial %llu %ux%u VkFormat %d, %llu bytes → %s", (unsigned long long)g_idump.e[i].serial, g_idump.e[i].w, g_idump.e[i].h, g_idump.e[i].vkf, (unsigned long long)g_idump.e[i].len, p);
        else VLOG("ctl: img dump: cannot write %s", p);
        if (f) fclose(f);
    }
    vk.vkUnmapMemory(V.dev, g_idump.mem); vk.vkFreeMemory(V.dev, g_idump.mem, NULL); vk.vkDestroyBuffer(V.dev, g_idump.buf, NULL);
    g_idump.buf = VK_NULL_HANDLE; g_idump.mem = VK_NULL_HANDLE; g_idump.map = NULL;
}
#include "vka_readback.inc"   // PEANUTS: texture readback for the companion runtime (it reads this file's table lock and live list)
VkSampler vka_samp_default(void) {
    static VkSampler s;
    if (!s) { VkSamplerCreateInfo ci = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                         .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = 0.25f};
              vk.vkCreateSampler(V.dev, &ci, NULL, &s); }
    return s;
}

// PEANUTS: DM_VK_REUP_SAME (live, default 1; 0 = off): the written pages of a tracked texture that hold the same bytes as the image are not uploaded again. A game
// can rewrite unchanged data into a texture's pages every frame: Batman: Arkham Asylum stores the same bytes into about 1 MB of two 2048x2048 BC textures' storage at
// every frame (serials 3753 and 3756, 2.7 MB each with their levels; DM_VK_REUP_LOG: 100 % the same bytes), and in Killer Croc's lair into 1024x1024 textures whose storage
// other texture objects of other formats overlap (the written range moves from frame to frame), so their bands were deswizzled and copied 40-50 times a second, 60-500 MB/s
// and 2-6 ms of the replay's frame on the Retroid (2026-12-03). The image keeps a hash per 4 KiB page of its storage (sb_ph, 0 = not known): same_note sets those of the
// pages a tracked re-upload read (the image then equals them), unless a write landed meanwhile. At the next re-upload the pages are protected again and the written ones
// hashed: none changed (and no write meanwhile) and the texture is only re-stamped; some changed and only the range from the first to the last changed page is uploaded,
// with the stamp taken before the hashes (a write to a page outside it after the check is seen at the next one). Any other upload of the image (upload, a region write)
// drops the hashes. Not for GPU-written, video, sparse or unmapped storage, nor with GPU writes pending over it (gw_content), nor under DM_VK_NANSCAN, nor past 64 MiB of
// storage. The hash is mem_hash (64-bit FNV-1a over 8-byte words); a changed page that hashes the same would keep the older content until its next write
enum { SB_PG = 4096, SB_MAXPG = 16384 };
static uint64_t g_same_skips, g_same_parts, g_same_bytes;
static int same_ok(vka_img *im) {
    if (!VKA_ENV("DM_VK_REUP_SAME", 1) || im->vpool || im->vbind || im->vtrack || im->is_video || im->gpu_owned || !im->mem || vka_nan_on()) return 0;
    if (dm_guest_unmapped((uintptr_t)im->mem, im->L.size)) return 0;
    uint64_t seen; uint8_t *gc = gw_content(im->mem, im->L.size, &seen); if (gc) { free(gc); return 0; }
    return 1;
}
static uint32_t sb_pages(const vka_img *im, uintptr_t *pa0) { uintptr_t a = (uintptr_t)im->mem, e = a + im->L.size; *pa0 = a & ~(uintptr_t)(SB_PG - 1); return (uint32_t)((e - *pa0 + SB_PG - 1) / SB_PG); }
// FNV-1a in four independent lanes of 8-byte words (a multiply chain each, so the core overlaps them: about four times mem_hash's speed), mixed at the end (murmur3's fmix64)
static uint64_t sb_hash(const uint8_t *p, size_t n) {
    const uint64_t P = 1099511628211ull; uint64_t h0 = 1469598103934665603ull, h1 = h0 ^ 0x9e3779b97f4a7c15ull, h2 = h0 ^ 0xc2b2ae3d27d4eb4full, h3 = h0 ^ 0x165667b19e3779f9ull, a, b, cc, d; size_t i = 0;
    for (; i + 32 <= n; i += 32) { memcpy(&a, p + i, 8); memcpy(&b, p + i + 8, 8); memcpy(&cc, p + i + 16, 8); memcpy(&d, p + i + 24, 8); h0 = (h0 ^ a) * P; h1 = (h1 ^ b) * P; h2 = (h2 ^ cc) * P; h3 = (h3 ^ d) * P; }
    for (; i + 8 <= n; i += 8) { memcpy(&a, p + i, 8); h0 = (h0 ^ a) * P; }
    for (; i < n; i++) h1 = (h1 ^ p[i]) * P;
    uint64_t h = h0 ^ (h1 << 17 | h1 >> 47) ^ (h2 << 31 | h2 >> 33) ^ (h3 << 47 | h3 >> 17) ^ n;
    h ^= h >> 33; h *= 0xff51afd7ed558ccdull; h ^= h >> 33; h *= 0xc4ceb9fe1a85ec53ull; h ^= h >> 33;
    return h;
}
static uint64_t sb_hash_page(const vka_img *im, uintptr_t pa0, uint32_t k) {   // the texture's bytes in page k (its first and last pages in part); never 0
    uintptr_t a = (uintptr_t)im->mem, e = a + im->L.size, p = pa0 + (uintptr_t)k * SB_PG, q = p + SB_PG; if (p < a) p = a; if (q > e) q = e;
    uint64_t hsh = sb_hash((const uint8_t *)p, q - p); return hsh ? hsh : 1;
}
static int sb_page_written(const vka_img *im, uintptr_t pa0, uint32_t k, uint64_t since) {   // a write to page k (its part in the texture) since the stamp
    uintptr_t a = (uintptr_t)im->mem, e = a + im->L.size, p = pa0 + (uintptr_t)k * SB_PG, q = p + SB_PG; if (p < a) p = a; if (q > e) q = e;
    return nvn_dirty_since_span(im->span, (const void *)p, q - p, since);
}
static void sb_span(const vka_img *im, uintptr_t pa0, size_t lo, size_t hi, uint32_t *k0, uint32_t *k1) {
    uintptr_t a = (uintptr_t)im->mem; *k0 = (uint32_t)((a + lo - pa0) / SB_PG); *k1 = (uint32_t)((a + hi - pa0 + SB_PG - 1) / SB_PG); if (*k1 > im->sb_np) *k1 = im->sb_np;
}
// 1 = every written page in [*lo, *hi) holds what the image holds: re-stamped, not uploaded. 0 = upload [*lo, *hi), narrowed to the changed pages when the hashes said
// which (*st: the stamp taken before them, for same_note; 0 = none taken)
static int same_skip(vka_img *im, size_t *lo, size_t *hi, uint64_t *st) {
    *st = 0;
    if (!im->sb_ok || !im->sb_ph) return 0;
    if (!same_ok(im)) { im->sb_ok = 0; return 0; }
    uintptr_t pa0; if (sb_pages(im, &pa0) != im->sb_np) { im->sb_ok = 0; return 0; }
    uint32_t k0, k1; sb_span(im, pa0, *lo, *hi, &k0, &k1);
    uint64_t t = nvn_dirty_now(); nvn_dirty_protect(im->mem, im->L.size);   // stamp, protect, then read (upload_tracked)
    int64_t c0 = -1, c1 = -1;
    for (uint32_t k = k0; k < k1; k++) if (sb_page_written(im, pa0, k, im->stamp) && sb_hash_page(im, pa0, k) != im->sb_ph[k]) { if (c0 < 0) c0 = k; c1 = k + 1; }   // (an unwritten page holds the image's bytes)
    if (nvn_dirty_since_span(im->span, im->mem, im->L.size, t)) return 0;   // written while hashed: all of it
    *st = t;
    size_t was = *hi - *lo;
    if (c0 < 0) {
        im->stamp = t; img_edges_take(im);
        uint64_t k = ++g_same_skips; g_same_bytes += was;
        if (k <= 4 || !(k & (k - 1))) VLOG("texture serial %llu %ux%u format %#x: its written pages (%#zx-%#zx) hold the same bytes as the image, not uploaded again (%llu so far, %.1f MB; DM_VK_REUP_SAME=0 turns this off)",
                                         (unsigned long long)im->serial, im->w, im->h, im->d.format, *lo, *hi, (unsigned long long)k, g_same_bytes / 1e6);
        return 1;
    }
    uintptr_t a = (uintptr_t)im->mem, p0 = pa0 + (uintptr_t)c0 * SB_PG, p1 = pa0 + (uintptr_t)c1 * SB_PG;
    size_t nlo = p0 > a ? p0 - a : 0, nhi = p1 - a; if (nhi > im->L.size) nhi = im->L.size;
    if (nlo > *lo) *lo = nlo;
    if (nhi < *hi) *hi = nhi;
    if (*hi - *lo < was) { g_same_parts++; g_same_bytes += was - (*hi - *lo); }
    return 0;
}
// After a tracked re-upload that read [lo, hi) (the written range, or the part of it same_skip found changed: the rest held the image's bytes, and its hashes stand): those pages' hashes
static void same_note(vka_img *im, size_t lo, size_t hi, uint64_t st) {
    if (!same_ok(im)) { im->sb_ok = 0; return; }
    if (st && st < im->stamp) im->stamp = st;   // (a write after same_skip's check to a page the narrowed upload did not read: seen at the next check)
    uintptr_t pa0; uint32_t np = sb_pages(im, &pa0);
    if (np > SB_MAXPG) { im->sb_ok = 0; return; }
    if (!im->sb_ph || im->sb_np != np) { free(im->sb_ph); im->sb_ph = calloc(np, sizeof *im->sb_ph); im->sb_np = im->sb_ph ? np : 0; im->sb_ok = 0; if (!im->sb_ph) return; }
    if (!im->sb_ok) memset(im->sb_ph, 0, (size_t)np * sizeof *im->sb_ph);
    im->sb_ok = 0;
    uint32_t k0, k1; sb_span(im, pa0, lo, hi, &k0, &k1);
    for (uint32_t k = k0; k < k1; k++) im->sb_ph[k] = sb_hash_page(im, pa0, k);
    if (nvn_dirty_since_span(im->span, im->mem, im->L.size, im->stamp)) return;   // written while it was read: the image may hold either
    im->sb_ok = 1;
}
// PEANUTS: DM_VK_REUP_LOG=<ms> (diagnostic, live; default 0 = off): which tracked textures vka_tex_prepare re-uploads because the CPU wrote their pages. Every that many ms one
// line with the totals and one per texture for the 16 with the most bytes: serial, size, format, flags, its storage (guest address, bytes), re-uploads a second, the written range's
// MB a second, and the share whose written range held the same bytes as at its previous re-upload (a game rewriting unchanged data, or a write beside the texture in a shared page).
// Under g_tmu, on the replay thread. The hash reads the written range of the storage once per re-upload (skipped where the guest unmapped a page)
static void reup_note(vka_img *im, size_t lo, size_t hi) {
    if (VKA_ENV("DM_VK_REUP_LOG", 0) <= 0 || hi <= lo) return;
    im->dg_n++; im->dg_bytes += hi - lo;
    if (dm_guest_unmapped((uintptr_t)im->mem + lo, hi - lo)) { im->dg_hash = 0; return; }
    uint64_t hsh = mem_hash(im->mem + lo, hi - lo) ^ ((uint64_t)lo << 20) ^ hi;
    if (hsh == im->dg_hash) im->dg_same++;
    im->dg_hash = hsh;
}
static int reup_cmp(const void *a, const void *b) { uint64_t x = (*(vka_img *const *)a)->dg_bytes, y = (*(vka_img *const *)b)->dg_bytes; return x < y ? 1 : x > y ? -1 : 0; }
static void reup_print(void) {
    int ms = VKA_ENV("DM_VK_REUP_LOG", 0); if (ms <= 0) return;
    static uint64_t t0; uint64_t now = now_ns(); if (!t0) { t0 = now; return; }
    if (now - t0 < (uint64_t)ms * 1000000ull) return;
    double s = (now - t0) / 1e9; t0 = now;
    enum { TOP = 16 }; vka_img *top[TOP]; int nt = 0, nimg = 0; uint64_t tn = 0, tb = 0, ts = 0;
    for (int i = 0; i < g_nlive; i++) {
        vka_img *im = g_live[i]; if (!im->dg_n) continue;
        nimg++; tn += im->dg_n; tb += im->dg_bytes; ts += im->dg_same;
        if (nt < TOP) { top[nt++] = im; continue; }
        int m = 0; for (int k = 1; k < TOP; k++) if (top[k]->dg_bytes < top[m]->dg_bytes) m = k;
        if (im->dg_bytes > top[m]->dg_bytes) top[m] = im;
    }
    qsort(top, (size_t)nt, sizeof *top, reup_cmp);
    static uint64_t sk0, sp0, sb0; uint64_t sk = g_same_skips - sk0, sp = g_same_parts - sp0, sbb = g_same_bytes - sb0; sk0 = g_same_skips; sp0 = g_same_parts; sb0 = g_same_bytes;
    VLOG("re-uploads (%.1f s, DM_VK_REUP_LOG): %d textures, %.0f a second, %.1f MB a second of written ranges, %.0f %% with the same bytes as the time before; DM_VK_REUP_SAME: %.0f a second skipped, %.0f narrowed, %.1f MB a second not uploaded",
         s, nimg, tn / s, tb / s / 1e6, tn ? 100.0 * ts / tn : 0.0, sk / s, sp / s, sbb / s / 1e6);
    for (int k = 0; k < nt; k++) {
        vka_img *im = top[k];
        VLOG("  re-upload serial %llu %ux%u x%u levels %u format %#x flags %#x target %d%s: storage %#llx+%#llx, %.1f a second, %.2f MB a second, same bytes %.0f %%",
             (unsigned long long)im->serial, im->w, im->h, im->layers, im->levels, im->d.format, im->d.flags, im->d.target, im->is_video ? " video" : "",
             (unsigned long long)(uintptr_t)im->mem, (unsigned long long)im->L.size, im->dg_n / s, im->dg_bytes / s / 1e6, 100.0 * im->dg_same / im->dg_n);
    }
    for (int i = 0; i < g_nlive; i++) { g_live[i]->dg_n = g_live[i]->dg_same = 0; g_live[i]->dg_bytes = 0; }
}
void vka_tex_prepare(VkCommandBuffer cb, uint64_t fence) {   // PEANUTS: image retirement covers the recording submission
    bindless_init();
    nvn_pool_use(1);   // the re-uploads below read guest storage: no pool is finalized (and unmapped) under them. Taken before g_tmu, as write_tex does
    pthread_mutex_lock(&g_tmu);
    g_recorded_fence = vto_retire_fence(g_recorded_fence, fence);   // PEANUTS: before draining writes or releasing the table lock; never move back on another queue
    pfb_consume_locked();   // the texture IDs read through the pool in submissions done: their images stamped used, null slots written again with their images ("Texture pool reads")
    vka_tex_prune_locked();   // (the limit measured again every 60 frames; nothing to do under it)
    // PEANUTS: fallback for reads the draw/dispatch hook cannot see: a bindless texture-pool handle is read with
    // r[i].tid == 0, so no sampled ID names its BC alias. Drain only what is still queued from earlier
    // submissions, before this submission's commands are recorded; intra-submission ordering is unchanged.
    bc_sync_flush_locked(cb, NULL, 0, NULL, 0, "submit (previous)");
    int n_up = 0;
    for (int i = 0; i < g_nredo; i++) {   // CPU writes to textures that already have an image (WriteTexels): from now on they follow their storage
        vka_img *im = g_redo[i];   // PEANUTS(upstream-candidate): (NULL: freed while queued, redo_forget_locked)
        if (!im || !im->cpu_dirty) continue;
        im->cpu_dirty = 0;
        if (im->gpu_owned || img_pool_dead(im)) continue;
        if (im->tf && tf_skip_locked(im)) continue;   // (texture follow)
        tex_t t = {0}; t.serial = im->serial; t.d = im->d; t.L = im->L; t.mem = (uint8_t *)im->mem;
        nvn_tex_layout(&t.d, &t.L);
        if (im->vtrack) { sparse_refresh(im, cb); g_reup++; n_up++; continue; }
        if (!im->wt && !im->track && (im->span = nvn_dirty_span(t.mem, t.L.size))) im->track = 1;
        if (im->track) upload_tracked(im, &t, cb); else upload_fill(im, &t, cb);
        g_reup++; n_up++;
    }
    g_nredo = 0;
    int any_rw = 0;
    if (n_up && g_nreg_writes) vka_barrier(cb);   // the whole-image uploads above before the region copies below, which may write the same texels
    rw_reset(); int rw_since = 0;   // PEANUTS: copies since the last barrier (rw_overlaps)
    for (int i = 0; i < g_nreg_writes; i++) {
        tex_region_write_t *w = &g_reg_writes[i];
        vka_img *im = w->im;
        if (!im) continue;                    // PEANUTS: its image went with its pool before the copy (rw_cancel_locked)
        if (im->rw_pend) im->rw_pend--;       // PEANUTS: (the entry's own reference is let go below)
        if (!im->gpu_owned && !img_pool_dead(im) && !im->rsc) {   // PEANUTS: rsc (a region in the texture's pixels: never into a scaled image, which the GPU owns anyway)
            vka_span s;
            if (vka_scratch(w->size, 16, &s)) {
                if (rw_overlaps(w, rw_since)) { vka_barrier(cb); rw_reset(); rw_since = i; }   // PEANUTS: only copies since the last barrier, small ones by texel (rw_overlaps)
                memcpy(s.ptr, w->data, w->size);
                VkBufferImageCopy c = {
                    .bufferOffset = s.off,
                    .bufferRowLength = 0,
                    .bufferImageHeight = 0,
                    .imageSubresource = {
                        .aspectMask = im->aspect,
                        .mipLevel = w->level,
                        .baseArrayLayer = w->layer,
                        .layerCount = 1,
                    },
                    .imageOffset = {w->x, w->y, w->z},
                    .imageExtent = {w->w, w->h, 1},
                };
                vk.vkCmdCopyBufferToImage(cb, s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
                w->copied = 1;
                rw_note(i);   // PEANUTS: (rw_overlaps)
                any_rw = 1;
                atomic_fetch_add_explicit(&g_up_bytes, w->size, memory_order_relaxed);
                g_reup++;
                static int n_rw_log;
                if (n_rw_log++ < 16) VLOG("region write serial %llu: %ux%u at [%d,%d] level %u layer %u (%zu bytes copied to image)",
                                         (unsigned long long)im->serial, w->w, w->h, w->x, w->y, w->level, w->layer, w->size);
            } else redo_add_locked(im);   // no staging: the storage holds the write, read it again at the next prepare
        }
        free(w->data);
        unref_locked(im);
    }
    g_nreg_writes = 0;
    if (any_rw) vka_barrier(cb);
    // GPU writes whose submission is done: the images over them that did not get their bytes are uploaded again (see gw_t above)
    gml_poll();
    if (vka_nan_on()) watch_scan(cb);
    static uint64_t nprep, kinds[4], ntake; nprep++;
    if (vka_nan_on()) { for (int i = 0; i < g_ngw; i++) if (g_gw[i].fence && g_gw[i].fence <= vka_done()) kinds[g_gw[i].kind]++;
        if (nprep % 600 == 0) VLOG("NaN scan: GPU writes into guest memory done so far: %llu copies, %llu fills, %llu inline updates, %llu stores / texture → buffer copies (%llu pages from raw global memory logs, %llu logs full, %llu without a log); textures re-uploaded after them %llu", (unsigned long long)kinds[0], (unsigned long long)kinds[1], (unsigned long long)kinds[2], (unsigned long long)kinds[3], (unsigned long long)g_gml_pages, (unsigned long long)g_gml_full, (unsigned long long)g_gml_none, (unsigned long long)g_gw_late); }
    (void)ntake;
    if (g_ngw) {
        // The images whose content comes from their storage, by start address, searched for each done write (hundreds a frame, thousands of images). The live images with
        // storage are kept sorted by address while none joins or leaves (g_live_gen; an image's storage address never changes): each submission with a done write sorted
        // all of them again (DM_VK_GW_SORT_KEEP, live, default 1; 0: filtered and sorted at each, as before). Which of them take part (from_mem, gpu_owned, vpool, a dead
        // pool can change) is checked at each use, and the scan's reach (maxsz) is the largest of those that take part, as before; images at one address keep an order qsort
        // does not promise either way
        static vka_img **by; static int bycap, nall; static uint64_t by_gen = ~0ull; int nby = 0; uint64_t maxsz = 0, done = vka_done(); int k = 0, any = 0;
        g_gw_done = done;   // PEANUTS: what counts as done until the next prepare (vka_tex_gw_tbuf_pending)
        int keep = VKA_ENV("DM_VK_GW_SORT_KEEP", 1) != 0;
        #define GW_TAKES(im) ((im)->from_mem && !(im)->gpu_owned && (im)->mem && !(im)->vpool && !img_pool_dead(im))
        for (int i = 0; i < g_ngw && !any; i++) any = g_gw[i].fence && g_gw[i].fence <= done;
        if (any) {
            if (bycap < g_nlive) { bycap = g_nlive + 256; by = realloc(by, (size_t)bycap * sizeof *by); by_gen = ~0ull; }
            if (keep) {
                if (by_gen != g_live_gen) { nall = 0; for (int j = 0; j < g_nlive; j++) if (g_live[j]->mem) by[nall++] = g_live[j]; qsort(by, (size_t)nall, sizeof *by, img_by_mem); by_gen = g_live_gen; }
                nby = nall; for (int j = 0; j < nby; j++) if (GW_TAKES(by[j]) && by[j]->L.size > maxsz) maxsz = by[j]->L.size;
            } else {
                by_gen = ~0ull;
                for (int j = 0; j < g_nlive; j++) { vka_img *im = g_live[j]; if (GW_TAKES(im)) { by[nby++] = im; if (im->L.size > maxsz) maxsz = im->L.size; } }
                qsort(by, (size_t)nby, sizeof *by, img_by_mem);
            }
        }
        for (int i = 0; i < g_ngw; i++) {
            gw_t *w = &g_gw[i];
            if (!w->fence || w->fence > done) { g_gw[k++] = *w; continue; }
            int lo = 0, hi = nby;   // the first image starting at or after the write's end
            while (lo < hi) { int m = (lo + hi) / 2; if ((uint64_t)(uintptr_t)by[m]->mem < w->hi) lo = m + 1; else hi = m; }
            for (int j = lo - 1; j >= 0 && (uint64_t)(uintptr_t)by[j]->mem + maxsz > w->lo; j--) {
                vka_img *im = by[j]; uint64_t a = (uint64_t)(uintptr_t)im->mem;
                if (w->lo >= a + im->L.size || im->gw_seen >= w->seq || im->gpu_owned) continue;
                if (keep && !GW_TAKES(im)) continue;
                tex_t t = {0}; t.serial = im->serial; t.d = im->d; t.L = im->L; t.mem = (uint8_t *)im->mem;
                if (im->track) upload_tracked(im, &t, cb); else upload_fill(im, &t, cb);
                g_gw_late++; if (g_gw_late <= 8 || !(g_gw_late & (g_gw_late - 1))) VLOG("textures re-uploaded after a GPU write into their storage: %llu (uploads that applied pending GPU writes: %llu; pages raw global memory stores wrote: %llu)", (unsigned long long)g_gw_late, (unsigned long long)g_gw_over, (unsigned long long)g_gml_pages);
                if (g_gw_late <= 8) VLOG("texture serial %llu %ux%u format %#x: a GPU write into its storage (%s %#llx+%#llx) is done, re-uploaded", (unsigned long long)im->serial, im->w, im->h, im->d.format,
                                          w->kind == GW_COPY ? "copy" : w->kind == GW_FILL ? "fill" : w->kind == GW_UPDATE ? "inline update" : "store", (unsigned long long)w->lo, (unsigned long long)(w->hi - w->lo));
            }
            if (w->kind == GW_OPAQUE && w->value) atomic_fetch_sub_explicit(&g_gw_tb, 1, memory_order_relaxed);   // PEANUTS: (g_gw_tb)
            free(w->data);
        }
        #undef GW_TAKES
        if (k != g_ngw) { g_ngw = k; for (int x = 0; x < GWIX_N; x++) vksx_clear(&g_gwix[x]); gwix_index_from(0); }   // PEANUTS: (gwix)
        // PEANUTS: rebuild chunk bloom filters from remaining pending writes
        gwf_clear(&g_gwf); gwf_clear(&g_gwtbf);
        for (int i = 0; i < g_ngw; i++) {
            gwf_add(&g_gwf, g_gw[i].lo, g_gw[i].hi);
            if (g_gw[i].kind == GW_OPAQUE && g_gw[i].value) gwf_add(&g_gwtbf, g_gw[i].lo, g_gw[i].hi);
        }
        atomic_store_explicit(&g_ngw_atom, g_ngw, memory_order_release);   // PEANUTS
    }
    // Tracked images whose pages the CPU wrote since their last upload (a write to a protected page moves the dirty clock, so nothing is scanned while it stands still)
    // Sparse pools' textures also when a mapping request came since (the page table's generation moved)
    // Video pictures: the scan below runs when a picture was written into a video pool or a pool came or went since the last one (before 2026-11-10 every live image
    // was asked dm_codec_is_video_mem, a lock and 64 slots, at every submission to find that out, and again in the scan: "Live images" above); an image is asked again
    // only after a pool came or went (vka_img.vep). The counts are read before the scan, so a picture written during it moves them for the next submission
    static uint64_t seen, vseen, vw_seen, ve_seen; uint64_t now = nvn_dirty_now(), vnow = nvn_sparse_gen(), vw = dm_codec_video_writes(), ve = dm_codec_video_epoch();
    int vid_new = vw != vw_seen || ve != ve_seen;
    static int g_wbf_wait; static uint64_t g_wbf_up, g_wbf_waits; uint64_t done = vka_done();   // g_wbf_wait: a GPU-written linear texture waited for its copy-back in the last scan
    int full_scan = now != seen || vnow != vseen || vid_new;   // (else the scan runs only for the images that waited for a copy-back: vka_wbfollow.h wbf_visit)
    if (full_scan || g_wbf_wait) {
        seen = now; vseen = vnow; vw_seen = vw; ve_seen = ve; g_wbf_wait = 0;
        for (int i = 0; i < g_nlive; i++) {
            vka_img *im = g_live[i];
            if (!wbf_visit(full_scan, im->wbf_waiting)) continue;
            im->wbf_waiting = 0;   // (set again below while it still waits)
            if (img_pool_dead(im)) continue;
            if (!im->is_video && im->mem && im->vep != ve) {
                uint32_t vs = 0; im->vep = ve;
                if (dm_codec_is_video_mem(im->mem, im->L.size, &vs)) {
                    im->is_video = 1;
                    im->d.flags |= NVN_TEXTURE_FLAGS_LINEAR;
                    if (!im->d.stride) im->d.stride = vs;
                    im->track = 1;
                    im->gpu_owned = 0;
                    for (int id = 0; id < g_ntreg; id++) {   // PEANUTS(upstream-candidate)
                        treg_ent *te = treg_at(id);
                        if (te->t.serial == im->serial) {
                            te->t.d.flags |= NVN_TEXTURE_FLAGS_LINEAR;
                            if (!te->t.d.stride) te->t.d.stride = vs;
                        }
                    }
                    VLOG("texture serial %llu: late video pool detection in prepare, marked linear (stride %u)", (unsigned long long)im->serial, vs);
                }
            }
            if (im->is_video && im->mem) {
                uint64_t vg = dm_codec_video_gen(im->mem);
                if (vg != im->vgen) {
                    im->vgen = vg;
                    tex_t t = {0}; t.serial = im->serial; t.d = im->d; t.L = im->L; t.mem = (uint8_t *)im->mem;
                    upload(im, &t, cb);
                    g_reup++;
                    continue;
                }
            }
            if (im->vbind && im->mem) { if (nvn_sparse_since(im->vpool, (uint64_t)(uintptr_t)im->mem, im->L.size, im->vgen, im->stamp)) sparse_bind(im, cb, 0); continue; }   // (GPU-written: binds only)
            if (im->vtrack && !im->gpu_owned && im->mem) {
                if (!nvn_sparse_since(im->vpool, (uint64_t)(uintptr_t)im->mem, im->L.size, im->vgen, im->stamp)) continue;
                sparse_refresh(im, cb);
                if (g_reup++ < 8) VLOG("sparse texture serial %llu %ux%u format %#x: its mappings or pages changed, re-uploaded", (unsigned long long)im->serial, im->w, im->h, im->d.format);
                continue;
            }
            if (!im->track || !im->mem) continue;
            // A GPU-written image's content is the GPU's, except a linear one's once its copy-back has run: then the CPU's later writes to the storage are uploaded (vka_wbfollow.h:
            // Mario Tennis Fever clears its 8192x2048 R8 glyph cache on the GPU and rasterizes glyphs into it on the CPU; skipped, every text box was blank). While the copy-back
            // is queued or on the GPU the image waits, and the scan runs again at the next prepare even if the CPU writes nothing more (g_wbf_wait)
            if (!wbf_follows(im->gpu_owned, img_wb_kind(im), im->wb_pending, im->wb_fence, done)) {
                if (im->gpu_owned && img_wb_kind(im) && (im->wb_pending || done < im->wb_fence)) { g_wbf_wait = 1; im->wbf_waiting = 1; g_wbf_waits++; }
                continue;
            }
            int wbf = im->gpu_owned;   // (counted below once its pages were found written)
            uint64_t size = im->L.size;
            if (!im->span) im->span = nvn_dirty_span(im->mem, size);
            if (!nvn_dirty_since_span(im->span, im->mem, size, im->stamp)) continue;
            if (img_edges_clean(im)) continue;
            if (im->tf && tf_skip_locked(im)) continue;   // (texture follow: a GPU write over the storage since its last upload wins)
            size_t lo, hi;
            if (!nvn_dirty_bounds_since(im->span, im->mem, size, im->stamp, &lo, &hi)) continue;
            reup_note(im, lo, hi);   // PEANUTS: DM_VK_REUP_LOG
            uint64_t sst; if (same_skip(im, &lo, &hi, &sst)) continue;   // PEANUTS: DM_VK_REUP_SAME (may narrow [lo, hi) to the changed pages)
            tex_t t = {0}; t.serial = im->serial; t.d = im->d; t.L = im->L; t.mem = (uint8_t *)im->mem;
            if (wbf) { uint64_t k = ++g_wbf_up; if (k <= 4 || !(k & (k - 1))) VLOG("texture serial %llu %ux%u format %#x: the CPU wrote it after its copy-back, its written part uploaded (%llu so far; %llu scans waited for a copy-back)",
                                                                         (unsigned long long)im->serial, im->w, im->h, im->d.format, (unsigned long long)k, (unsigned long long)g_wbf_waits); }
            int rows = VKA_ENV("DM_VK_ROWS", 1);
            if (rows && upload_rows_tracked(im, &t, cb, lo, hi)) { same_note(im, lo, hi, sst); continue; }   // PEANUTS: same_note (DM_VK_REUP_SAME)
            if (upload_bands_tracked(im, &t, cb, lo, hi, im->stamp)) { same_note(im, lo, hi, sst); if (g_reup++ < 8) VLOG("texture serial %llu %ux%u format %#x: the bands of its storage that changed re-uploaded", (unsigned long long)im->serial, im->w, im->h, im->d.format); continue; }
            upload_tracked(im, &t, cb); same_note(im, lo, hi, sst);
            if (g_reup++ < 8) VLOG("texture serial %llu %ux%u format %#x flags %#x target %d: its storage changed, re-uploaded", (unsigned long long)im->serial, im->w, im->h, im->d.format, im->d.flags, im->d.target);
        }
    }
    reup_print();   // PEANUTS: DM_VK_REUP_LOG
    { void nvn_dirty_fault_sites_tick(void); nvn_dirty_fault_sites_tick(); }   // PEANUTS: DM_DIRTY_FAULT_SITES (nvn_dirty.c)
    nvn_pool_use(0);   // (write_tex takes it again for each ID, after letting g_tmu go: never twice on one thread)
    if (!g_set) { g_ntd = g_nsd = 0; if (g_tdflag) memset(g_tdflag, 0, 1 << 20); if (g_sdflag) memset(g_sdflag, 0, 4096 * 8); pthread_mutex_unlock(&g_tmu); return; }   // PEANUTS(upstream-candidate): the 32,768 sampler dirty flags
    enum { BATCH = 64 }; VkWriteDescriptorSet w[BATCH]; VkDescriptorImageInfo ii[BATCH]; int nw = 0;
    for (int k = 0; k < g_ntd; k++) {
        int id = g_tdirty[k]; g_tdflag[id] = 0;
        if (id >= (int)(treg_lookup(id)->img ? g_nimg_slots : g_ntex_slots)) { VRED_ONCE("texture ID %d beyond the table", id); continue; }   // PEANUTS(upstream-candidate)
        uint64_t ser = 0; write_tex(id, cb, &w[nw], &ii[nw], &ser);
        if (w[nw].pImageInfo->imageView && slot_put_locked((int)w[nw].dstBinding, id, w[nw].pImageInfo->imageView, ser, 2)) nw++;   // (a slot that holds that view already: not written again)
        if (nw == BATCH) { vk.vkUpdateDescriptorSets(V.dev, (uint32_t)nw, w, 0, NULL); nw = 0; }
    }
    g_ntd = 0;
    for (int k = 0; k < g_nsd; k++) {
        int id = g_sdirty[k]; g_sdflag[id] = 0;
        if (id >= (int)g_nsamp_slots) { VRED_ONCE("sampler ID %d beyond the table (%u)", id, g_nsamp_slots); continue; }
        VkSampler s = sampler_of(&g_sreg[id]); if (!s) continue;
        ii[nw] = (VkDescriptorImageInfo){s, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        w[nw] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_set, .dstBinding = 1, .dstArrayElement = (uint32_t)id, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER, .pImageInfo = &ii[nw]};
        if (++nw == BATCH) { vk.vkUpdateDescriptorSets(V.dev, (uint32_t)nw, w, 0, NULL); nw = 0; }
    }
    g_nsd = 0;
    if (nw) vk.vkUpdateDescriptorSets(V.dev, (uint32_t)nw, w, 0, NULL);
    pthread_mutex_unlock(&g_tmu);
}

// ---------- The frame capture (vka_capture.c, DM_NVN_CAPTURE) and its replayer (vka_replay.c) ----------
// Read under the texture lock: a registry entry (0 = none registered at id; *n = the table's size), a sampler entry, whether the CPU wrote a serial before its image existed,
// and an image a texture would share at its first use (same storage and shape: vka_tex_get), with a reference the caller drops (vka_tex_drop)
int vka_cap_treg(int index, tex_t *t, view_t *v, uint8_t *has_v, uint8_t *img, int *n, int *host_id) {   // PEANUTS(upstream-candidate)
    pthread_mutex_lock(&g_tmu);
    if (n) *n = g_ntreg;
    if (host_id && index >= 0 && index < g_ntreg) *host_id = treg_id(index);
    const treg_ent *te = index >= 0 && index < g_ntreg ? treg_at(index) : NULL;
    int ok = te && te->t.serial;
    if (ok) { *t = te->t; *v = te->v; *has_v = te->has_v; *img = te->img; }
    pthread_mutex_unlock(&g_tmu);
    return ok;
}
int vka_cap_sreg(int id, samp_par *p, int *n) {
    static const samp_par zero;
    pthread_mutex_lock(&g_tmu);
    if (n) *n = g_nsreg;
    int ok = id >= 0 && id < g_nsreg && memcmp(&g_sreg[id], &zero, sizeof zero);
    if (ok) *p = g_sreg[id];
    pthread_mutex_unlock(&g_tmu);
    return ok;
}
int vka_cap_cpuw(uint64_t serial) {
    pthread_mutex_lock(&g_tmu);
    int r = vksm_get(&g_cpuw, serial) != NULL;
    pthread_mutex_unlock(&g_tmu);
    return r;
}
vka_img *vka_cap_shared(const tex_t *t) {
    vka_fmt f; vka_img *im = NULL;
    if (!t || !t->mem || !vka_fmt_of(t->d.format, &f)) return NULL;
    pthread_mutex_lock(&g_tmu);
    for (int i = 0; i < g_nlive && !im; i++) if (same_shape(g_live[i], t, &f, 0)) { im = g_live[i]; im->refs++; }
    pthread_mutex_unlock(&g_tmu);
    return im;
}
// ---------- CPU texel reads (nvnTextureReadTexels; the Mac's is mtl_read_texels in nvn_mtl.m) ----------
// The game reads a texture's texels into its own memory. Two sources:
// - the GPU never wrote it: its guest storage holds the content, read (and de-swizzled) there;
// - the GPU wrote it (render target, copy destination, shader image): copied back from its Vulkan image.
// Android used to leave the destination unwritten: Pokémon Pokopia's sky was black (it reads back a GPU-written 30x16 texture).
static pthread_mutex_t g_rtmu = PTHREAD_MUTEX_INITIALIZER;
static VkCommandPool g_rtpool; static VkCommandBuffer g_rtcb; static VkFence g_rtfe; static VkBuffer g_rtbuf; static VkDeviceMemory g_rtmem; static void *g_rtmap; static VkDeviceSize g_rtsize;
static int rt_buf(VkDeviceSize n) {   // the host-visible buffer the GPU copies into, grown to n bytes (under g_rtmu)
    if (g_rtsize >= n) return 1;
    if (g_rtbuf) { vk.vkDestroyBuffer(V.dev, g_rtbuf, NULL); vk.vkFreeMemory(V.dev, g_rtmem, NULL); g_rtbuf = VK_NULL_HANDLE; g_rtmem = VK_NULL_HANDLE; g_rtsize = 0; }
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = n, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    if (vk.vkCreateBuffer(V.dev, &bi, NULL, &g_rtbuf)) { g_rtbuf = VK_NULL_HANDLE; return 0; }
    VkMemoryRequirements mr; vk.vkGetBufferMemoryRequirements(V.dev, g_rtbuf, &mr);
    uint32_t t = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, 0);
    if (t == UINT32_MAX) t = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = t};
    if (t == UINT32_MAX || vk.vkAllocateMemory(V.dev, &ai, NULL, &g_rtmem) || vk.vkBindBufferMemory(V.dev, g_rtbuf, g_rtmem, 0) || vk.vkMapMemory(V.dev, g_rtmem, 0, VK_WHOLE_SIZE, 0, &g_rtmap)) {
        if (g_rtmem) vk.vkFreeMemory(V.dev, g_rtmem, NULL);
        vk.vkDestroyBuffer(V.dev, g_rtbuf, NULL); g_rtbuf = VK_NULL_HANDLE; g_rtmem = VK_NULL_HANDLE; return 0;
    }
    g_rtsize = n; return 1;
}
// Copies region r of the image's level / layers into dst: one copy submitted once the queue is idle (so the GPU's writes are done), then waited for. 0 = not done
static int rt_gpu(vka_img *im, unsigned level, unsigned layer0, const NVNcopyRegion *r, uint8_t *dst, size_t row, size_t img, size_t wb, size_t hb, int nz) {
    uint32_t lv = level;
    if (!vka_img_lv(im, &lv) || im->samples > 1 || (im->aspect & ~(VkImageAspectFlags)VK_IMAGE_ASPECT_COLOR_BIT)) return 0;
    int bw, bh, gbpb = nvn_fmt_bpb(im->d.format, &bw, &bh);
    if (gbpb != im->f.bpb || bw != im->f.bw || bh != im->f.bh) return 0;   // the image is not in the guest's bytes (a substituted format)
    int is3d = im->d.target == NVN_TEXTURE_TARGET_3D;
    VkDeviceSize n = (VkDeviceSize)wb * hb * nz;
    pthread_mutex_lock(&g_rtmu);
    int ok = 0;
    if (!g_rtpool) { VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = V.qf};
                     if (vk.vkCreateCommandPool(V.dev, &pi, NULL, &g_rtpool)) g_rtpool = VK_NULL_HANDLE; }
    if (g_rtpool && !g_rtcb) { VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g_rtpool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
                               if (vk.vkAllocateCommandBuffers(V.dev, &ai, &g_rtcb)) g_rtcb = VK_NULL_HANDLE; }
    if (!g_rtfe) { VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; if (vk.vkCreateFence(V.dev, &fi, NULL, &g_rtfe)) g_rtfe = VK_NULL_HANDLE; }
    VkCommandBuffer cb = g_rtcb; VkFence fe = g_rtfe;
    if (cb && fe && rt_buf(n) && vka_queue_idle()) {
        if (!vk.vkResetCommandBuffer(cb, 0) && !vk.vkResetFences(V.dev, 1, &fe)) {
            VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
            vk.vkBeginCommandBuffer(cb, &bi);
            VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT};
            vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
            VkBufferImageCopy c[64]; int nc = 0;
            for (int z = 0; z < nz && nc < 64; z++) {
                uint32_t sl = is3d ? 0 : layer0 + (uint32_t)r->zoffset + (uint32_t)z;
                if (!is3d && sl >= im->layers) break;
                c[nc++] = (VkBufferImageCopy){(VkDeviceSize)z * wb * hb, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, lv, sl, 1},
                                              {r->xoffset, r->yoffset, is3d ? r->zoffset + z : 0}, {(uint32_t)r->width, (uint32_t)(r->height > 0 ? r->height : 1), 1}};
            }
            // PEANUTS begin: a scaled image (vka_resscale.inc: one level, one layer) is read through a 1x scratch image: the region blitted to the texture's size, then
            // copied as before. Its size, scale and handle are read under vka_rs_mu, which a change of scale on the recording thread only tries to take
            int rs_lock = vka_rs_on(); VkImage rsrc = VK_NULL_HANDLE;
            if (rs_lock) pthread_mutex_lock(&vka_rs_mu);
            if (im->rsc) {
                int32_t sx = r->xoffset, sy = r->yoffset, sw = r->width, sh = r->height > 0 ? r->height : 1, rw = sw, rh = sh;
                VkImage si = nc == 1 && nz == 1 && vka_rs_rect(im, &sx, &sy, &sw, &sh) ? rs_rt_scratch(im->f.vk, (uint32_t)rw, (uint32_t)rh) : VK_NULL_HANDLE;
                if (si) {
                    VkImageSubresourceLayers l0 = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                    VkImageBlit bl = {l0, {{sx, sy, 0}, {sx + sw, sy + sh, 1}}, l0, {{0, 0, 0}, {rw, rh, 1}}};
                    vka_img_barrier(cb, si, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
                    vk.vkCmdBlitImage(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, si, VK_IMAGE_LAYOUT_GENERAL, 1, &bl, feats(im->f.vk) & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
                    VkMemoryBarrier sb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT};
                    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &sb, 0, NULL, 0, NULL);
                    c[0].imageSubresource = l0; c[0].imageOffset = (VkOffset3D){0, 0, 0};
                    rsrc = si;
                } else nc = 0;   // (no scratch image, or nothing of the region inside: the read falls back to the storage, as any GPU read that fails)
            }
            if (nc) vk.vkCmdCopyImageToBuffer(cb, rsrc ? rsrc : im->img, VK_IMAGE_LAYOUT_GENERAL, g_rtbuf, (uint32_t)nc, c);
            if (rs_lock) pthread_mutex_unlock(&vka_rs_mu);
            // PEANUTS end
            VkMemoryBarrier hb_ = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
            vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &hb_, 0, NULL, 0, NULL);
            vk.vkEndCommandBuffer(cb);
            VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
            pthread_mutex_lock(&V.qmu); VkResult sr = vk.vkQueueSubmit(V.q, 1, &si, fe); pthread_mutex_unlock(&V.qmu);
            if (nc == nz && !sr && !vk.vkWaitForFences(V.dev, 1, &fe, VK_TRUE, vka_hang_ns())) {
                for (int z = 0; z < nz; z++) for (size_t y = 0; y < hb; y++) memcpy(dst + z * img + y * row, (uint8_t *)g_rtmap + ((size_t)z * hb + y) * wb, wb);
                ok = 1;
            }
        }
    }
    pthread_mutex_unlock(&g_rtmu);
    return ok;
}
// (hle_nvn.c read_texels: the game has waited for the GPU, as NVN requires; row and img are dst's pitches)
void mtl_read_texels(const tex_t *t, unsigned level, unsigned layer0, const NVNcopyRegion *r, uint8_t *dst, size_t row, size_t img) {
    if (!t || !r || !dst) return;
    int bw, bh, bpb = nvn_fmt_bpb(t->d.format, &bw, &bh);
    int nz = r->depth > 0 ? r->depth : 1, is3d = t->d.target == NVN_TEXTURE_TARGET_3D;
    if (!bpb || r->width <= 0) return;
    size_t wb = (size_t)((r->width + bw - 1) / bw) * bpb, hb = (size_t)((r->height > 0 ? r->height : 1) + bh - 1) / bh, x0 = (size_t)(r->xoffset / bw) * bpb, y0 = (size_t)r->yoffset / bh;
    vka_img *im = vka_ok() ? vka_tex_acquire(t->serial) : NULL;
    int gpu = im && im->gpu_owned, done = 0; const char *how = "storage";
    if (gpu) { done = rt_gpu(im, level, layer0, r, dst, row, img, wb, hb, nz); how = done ? "image (GPU-written)" : "storage (the GPU-written image could not be copied back)"; }
    if (!done && t->mem) {   // from guest storage
        const uint8_t *mem = t->mem; uint8_t *part = NULL;
        if (t->pool && pool_sparse(t->pool)) {   // through the page table, unmapped pages as 0 (the range itself may be inaccessible)
            if ((part = malloc(t->L.size ? t->L.size : 1))) { nvn_sparse_copy(t->pool, part, (uint64_t)(uintptr_t)t->mem, t->L.size); mem = part; }
        }
        uint32_t lw = t->d.width >> level ? t->d.width >> level : 1, lh = t->d.height >> level ? t->d.height >> level : 1, lz = is3d ? (t->d.depth >> level ? t->d.depth >> level : 1) : 1;
        size_t lp = (size_t)((lw + bw - 1) / bw) * bpb, lr = (lh + bh - 1) / bh;
        if (t->d.flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) {   // rows at the texture's pitch (level 0, as the uploads take it)
            size_t pitch = nvn_tex_linear_stride(&t->d, &t->L, lp);
            if (level == 0 && !is3d && pitch >= lp) {
                for (int z = 0; z < nz; z++) { uint64_t lo = (uint64_t)(layer0 + r->zoffset + z) * t->L.layer_size;
                    for (size_t y = 0; y < hb; y++) { uint64_t so = lo + (y0 + y) * pitch + x0; if (so + wb <= t->L.size) memcpy(dst + z * img + y * row, mem + so, wb); else memset(dst + z * img + y * row, 0, wb); } }
                done = 1;
            }
        } else if (mem) {   // block-linear: the whole level de-swizzled, then the region's rows copied
            uint8_t *lin = malloc(lp * lr * lz); done = lin != NULL;
            for (int z = 0; z < nz && lin; z++) {
                unsigned layer = is3d ? 0 : layer0 + (unsigned)r->zoffset + (unsigned)z;
                if ((is3d && z == 0) || !is3d) if (nvn_deswizzle(&t->d, level, layer, mem, lin, lp)) { done = 0; break; }
                const uint8_t *src = lin + (is3d ? (size_t)(r->zoffset + z) * lp * lr : 0);
                for (size_t y = 0; y < hb && y0 + y < lr; y++) memcpy(dst + z * img + y * row, src + (y0 + y) * lp + x0, wb);
            }
            free(lin);
        }
        free(part);
    }
    if (!done) memset(dst, 0, img * (size_t)(nz - 1) + row * (hb - 1) + wb);   // zeros rather than whatever dst held
    static _Atomic int nl; if (atomic_fetch_add(&nl, 1) < 8)
        VLOG("%sReadTexels: texture serial %llu %ux%ux%u target %d format %#x flags %#x level %u layer %u, region %d,%d,%d %dx%dx%d: read from its %s%s", done ? "" : "[RED] ",
             (unsigned long long)t->serial, t->d.width, t->d.height, t->d.depth, t->d.target, t->d.format, t->d.flags, level, layer0, r->xoffset, r->yoffset, r->zoffset, r->width, r->height, r->depth,
             done ? how : "nothing readable", done ? "" : ": zeros");
    if (im) vka_tex_drop(im);
}
#endif
