// The binding walker (vka_bind.h): nvn_mtl.m encode_args' sources for each binding kind, written once for the Vulkan replay and its Mac test
#include "vka_bind.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

_Static_assert(DMSH_C2_TEX + DMSH_C2_ROW * DMSH_C2_TEX_SLOTS == DMSH_C2_SEPTEX && DMSH_C2_SEPTEX + DMSH_C2_ROW * DMSH_C2_SEP_SLOTS == DMSH_C2_SAMP
               && DMSH_C2_SAMP + DMSH_C2_ROW * DMSH_C2_SEP_SLOTS <= DMSH_DRV_SIZE, "NVN driver handle tables");

uint64_t vka_tex_slot(const vka_bstate *s, int st, unsigned reg) {
    return reg >= 32 && reg - 32 < DMSH_C2_IMG_SLOTS && s->img[st][reg - 32] ? s->img[st][reg - 32] : reg < VKA_NTEX ? s->tex[st][reg] : 0;
}
uint64_t vka_c2_handle(const vka_bstate *s, int st, unsigned b) {
    if (b >= DMSH_C2_TEX && b < DMSH_C2_SEPTEX && !((b - DMSH_C2_TEX) % DMSH_C2_ROW)) return vka_tex_slot(s, st, (b - DMSH_C2_TEX) / DMSH_C2_ROW);
    if (b >= DMSH_C2_SEPTEX && b < DMSH_C2_SAMP && !((b - DMSH_C2_SEPTEX) % DMSH_C2_ROW)) return s->tex[st][DMSH_SEPTEX_SLOT0 + (b - DMSH_C2_SEPTEX) / DMSH_C2_ROW];
    if (b >= DMSH_C2_SAMP && b < DMSH_C2_SAMP + DMSH_C2_ROW * DMSH_C2_SEP_SLOTS && !((b - DMSH_C2_SAMP) % DMSH_C2_ROW)) return s->samp[st][(b - DMSH_C2_SAMP) / DMSH_C2_ROW];
    return 0;
}
static uint64_t ubo_word(const vka_bstate *s, int st, int reg, unsigned off, unsigned n, vka_read_fn rd, void *ctx) {
    uint64_t v = 0;
    if (reg < 0 || reg >= 16 || !s->ubo[st][reg].addr || !rd) return 0;
    if (s->ubo[st][reg].size && off + n > s->ubo[st][reg].size) return 0;
    if (!rd(ctx, s->ubo[st][reg].addr + off, &v, n)) return 0;
    return v;
}
int vka_texu_elem = 1;
// Element k's byte offset past an array's base: a uniform buffer's array of 64-bit NVN handles that the shader indexes (BindlessToArray: the host fills element k from base + 8k)
static unsigned ubo_elem(const dmsh_vk_bind *b, unsigned k) { return b->count > 1 && vka_texu_elem ? (b->step ? b->step : 8u) * k : 0; }   // PEANUTS: step (an array read by record, dmsh_abi_vk.h)
// PEANUTS(upstream-candidate): a small pool's reserved IDs (below tex_first / samp_first) have no host entries: base + ID would land in the previous pool's range (nvn_dpool.h)
static int samp_host(const vka_bstate *s, int x) { return x && x >= s->samp_first ? x + s->samp_base : 0; }
static int ubo_tex_id(const vka_bstate *s, uint32_t h) { int t = (int)(h & 0xfffff); return t && t >= s->tex_first ? t + s->tex_base : 0; }
static int ubo_samp_id(const vka_bstate *s, uint32_t h) { return samp_host(s, (int)(h >> 20)); }

// PEANUTS(upstream-candidate): Texture and sampler fields are pool-local. Add the queue's base only after extracting a field.
// The sampler half of a combined image sampler (skind, sreg, soff); element k of an array
static int samp_of(const vka_bstate *s, int st, const dmsh_vk_bind *b, unsigned k, vka_read_fn rd, void *ctx) {
    switch (b->skind) {
    case DMSH_VK_KIND_SAMP_TEX: return b->sreg >= 0 && b->sreg < VKA_NTEX ? ubo_samp_id(s, (uint32_t)s->tex[st][b->sreg]) : 0;   // PEANUTS(upstream-candidate)
    case DMSH_VK_KIND_SAMP: return b->sreg >= 0 && b->sreg < 128 ? ubo_samp_id(s, (uint32_t)s->samp[st][b->sreg]) : 0;
    case DMSH_VK_KIND_SAMP_ID: return b->sreg > 0 ? b->sreg : 0;   // a constant of the shader (nvn_mtl.m NVN_RB_SAMPI): taken as it is
    case DMSH_VK_KIND_SAMP_UBO: {
        uint32_t w = (uint32_t)ubo_word(s, st, b->sreg, b->soff + ubo_elem(b, k), 4, rd, ctx);
        if (b->flags & DMSH_VK_BF_SAMP_RAW) return samp_host(s, (int)(w & 0xfff));   // PEANUTS(upstream-candidate): handle type 2, the word is the sampler ID (nvn_mtl.m sampu_id)
        return ubo_samp_id(s, w); }
    case DMSH_VK_KIND_SAMP_C2A: {   // the handle at c2 byte off + 8 k, ORed with the separate sampler word at soff (nvn_mtl.m NVN_RB_SAMPA)
        uint64_t sw = b->soff != 0xFFFF ? vka_c2_handle(s, st, b->soff) : 0;
        return ubo_samp_id(s, (uint32_t)(vka_c2_handle(s, st, b->off + 8u * k) | sw)); }   // PEANUTS(upstream-candidate)
    default: return 0;
    }
}

static int refuse(char *why, size_t n, const char *fmt, ...) {
    if (why && n) { va_list ap; va_start(ap, fmt); vsnprintf(why, n, fmt, ap); va_end(ap); }
    return VKA_WALK_REFUSE;
}

int vka_walk(const vka_bstate *s, int st, const dmsh_vk_entry *e, const dmsh_vk_bind *bs, uint32_t ssbo_align, uint64_t dev_align, vka_read_fn rd, void *ctx,
             vka_res *out, int max, int *uses_pool, char *why, size_t whyn) {
    int n = 0;
    if (st < 0 || st >= VKA_NSTAGE) return refuse(why, whyn, "NVN stage %d", st);
    for (unsigned i = 0; i < e->bind_count; i++) {
        const dmsh_vk_bind *b = &bs[i];
        if (b->kind == DMSH_VK_KIND_UNKNOWN) return refuse(why, whyn, "binding %u has no placed kind", b->binding);
        if (b->set == DMSH_VK_SET_POOL || b->kind == DMSH_VK_KIND_TEX_POOL || b->kind == DMSH_VK_KIND_SAMP_POOL) { if (uses_pool) *uses_pool |= VKA_POOL_READS; continue; }   // PEANUTS: a bit (vka_bind.h)
        unsigned cnt = b->count ? b->count : 1;
        for (unsigned k = 0; k < cnt; k++) {
            if (n >= max) return refuse(why, whyn, "more than %d descriptors", max);
            vka_res r = {VKA_R_NULL, b->desc, b->flags, b->dim, b->binding, (uint16_t)k, 0, 0, 0, 0, 0};
            int reg = b->reg;
            int noslot = (b->flags & DMSH_VK_BF_NOSLOT) || reg < 0;
            switch (b->kind) {
            case DMSH_VK_KIND_CBUF:
                if (!noslot && reg < 16 && s->ubo[st][reg].addr) { r.what = VKA_R_BUF; r.addr = s->ubo[st][reg].addr; r.size = s->ubo[st][reg].size; }
                break;
            case DMSH_VK_KIND_C1: r.what = VKA_R_C1; break;
            case DMSH_VK_KIND_SUPPORT: r.what = VKA_R_SUPPORT; break;
            case DMSH_VK_KIND_DRVCB: r.what = VKA_R_DRV; r.bank = (int16_t)reg; break;
            case DMSH_VK_KIND_SBUF: case DMSH_VK_KIND_UBO_PTR: {
                const vka_range *u = noslot || reg >= 16 ? NULL : b->kind == DMSH_VK_KIND_SBUF ? &s->ssbo[st][reg] : &s->ubo[st][reg];
                if (u && u->addr) { r.what = VKA_R_BUF; r.addr = u->addr; r.size = u->size; }
                break; }
            case DMSH_VK_KIND_SBUF_UBO: {
                uint64_t a = noslot ? 0 : ubo_word(s, st, reg, b->off, 8, rd, ctx);
                if (a) { r.what = VKA_R_BUF; r.addr = a; r.size = 0; }   // the size is not known: to the end of the chunk
                break; }
            case DMSH_VK_KIND_TEX: case DMSH_VK_KIND_TEX_UBO: case DMSH_VK_KIND_TEX_C2A: {
                // PEANUTS(upstream-candidate): a texture word and a sampler word in two uniform buffers are ORed into one handle, as the GPU does (Ryujinx ReadPackedId).
                // The translator names which of the two words it calls the texture's from the order of the compiler's OR, so with the words the other way round the texture word
                // holds only the sampler bits (texture 0: the binding was dropped and read zeros) and the sampler word only the texture bits. Read both, OR them, split the result.
                // PEANUTS(upstream-candidate): Of Ryujinx's ReadPackedId (TextureHandle.cs) cases: SeparateSamplerHandle is this raw OR; SeparateSamplerId is DMSH_VK_BF_SAMP_RAW (its << 20 marks the sampler word in either order, BindlessElimination.cs), left to samp_of;
                // the constant sampler is DMSH_VK_KIND_SAMP_ID, which never reaches here.
                // PEANUTS(upstream-candidate): only where the texture word has no texture field (the reversed order, which read texture 0 and dropped the binding). Ryujinx gives the
                // same handle type to the masked form (tex & 0xFFFFF) | (samp & 0xFFF00000), where the GPU sees the texture word's field and the sampler word's: with two full
                // handles that form reads as before (texture from the texture word, sampler from the sampler word), not as the OR of both
                int orh = b->kind == DMSH_VK_KIND_TEX_UBO && b->skind == DMSH_VK_KIND_SAMP_UBO && !(b->flags & DMSH_VK_BF_SAMP_RAW) && !noslot;
                uint32_t tw = orh ? (uint32_t)ubo_word(s, st, reg, b->off + ubo_elem(b, k), 4, rd, ctx) : 0, oh = 0;
                if (orh && (tw & 0xfffff)) orh = 0;   // PEANUTS(upstream-candidate): a texture field: read as before
                if (orh) oh = tw | (uint32_t)ubo_word(s, st, b->sreg, b->soff + ubo_elem(b, k), 4, rd, ctx);
                int tid = orh ? ubo_tex_id(s, oh)
                        : b->kind == DMSH_VK_KIND_TEX_UBO ? (noslot ? 0 : ubo_tex_id(s, (uint32_t)ubo_word(s, st, reg, b->off + ubo_elem(b, k), 4, rd, ctx)))
                        : b->kind == DMSH_VK_KIND_TEX_C2A ? ubo_tex_id(s, (uint32_t)vka_c2_handle(s, st, b->off + 8u * k))   // PEANUTS(upstream-candidate)
                        : noslot ? 0 : ubo_tex_id(s, (uint32_t)vka_tex_slot(s, st, (unsigned)reg));
                int sid = orh ? ubo_samp_id(s, oh) : b->skind ? samp_of(s, st, b, k, rd, ctx) : 0;
                if (tid) { r.what = VKA_R_TEX; r.tid = tid; r.sid = sid; }
                break; }
            case DMSH_VK_KIND_TBUF: {
                int tid = noslot ? 0 : ubo_tex_id(s, (uint32_t)vka_tex_slot(s, st, (unsigned)reg));   // PEANUTS(upstream-candidate)
                if (tid) { r.what = VKA_R_TBUF; r.tid = tid; }
                break; }
            // PEANUTS: a fallback array of dynamic handles (nvn_mtl.m NVN_RB_TEXD / SAMPD): element k is slot k, since c2 holds slot indices for the shader (vka_drv_fill, VKA_POOL_DYN)
            case DMSH_VK_KIND_TEX_DYN: {
                if (uses_pool) *uses_pool |= VKA_POOL_DYN;
                uint64_t hk = k < 128 && k < VKA_NTEX ? (s->tex[st][k] ? s->tex[st][k] : s->tex[st][DMSH_SEPTEX_SLOT0 + k]) : 0; int tid = ubo_tex_id(s, (uint32_t)hk);   // PEANUTS(upstream-candidate)
                r.flags |= VKA_RF_DYN;
                if (tid) { r.what = r.desc == 4 /* VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER */ ? VKA_R_TBUF : VKA_R_TEX; r.tid = tid; }
                break; }
            case DMSH_VK_KIND_SAMP_DYN: {
                if (uses_pool) *uses_pool |= VKA_POOL_DYN;
                uint64_t hs = k < 128 ? s->samp[st][k] : 0, ht = k < 128 && k < VKA_NTEX ? s->tex[st][k] : 0; int sid = ubo_samp_id(s, (uint32_t)(hs ? hs : ht));   // PEANUTS(upstream-candidate)
                if (sid) { r.what = VKA_R_TEX; r.sid = sid; }
                break; }
            case DMSH_VK_KIND_IMG: {
                int tid = noslot || reg >= 32 ? 0 : ubo_tex_id(s, (uint32_t)s->img[st][reg]);   // PEANUTS(upstream-candidate)
                if (tid) { r.what = VKA_R_IMG; r.tid = tid; }
                break; }
            case DMSH_VK_KIND_IMG_UBO: {   // the image handle the game keeps in its uniform buffer (Unreal Engine 5 on the Switch 2: c[3]), read at bind time as tex_ubo's
                int tid = noslot ? 0 : ubo_tex_id(s, (uint32_t)ubo_word(s, st, reg, b->off + ubo_elem(b, k), 4, rd, ctx));
                if (tid) { r.what = VKA_R_IMG; r.tid = tid; }
                break; }
            case DMSH_VK_KIND_SAMP: case DMSH_VK_KIND_SAMP_TEX: case DMSH_VK_KIND_SAMP_ID: case DMSH_VK_KIND_SAMP_UBO: case DMSH_VK_KIND_SAMP_C2A: {
                dmsh_vk_bind sb = *b; sb.skind = b->kind; sb.sreg = b->reg; sb.soff = b->kind == DMSH_VK_KIND_SAMP_C2A ? b->soff : b->off;   // a sampler on its own: its own fields name it
                int sid = noslot && b->kind != DMSH_VK_KIND_SAMP_C2A ? 0 : samp_of(s, st, &sb, k, rd, ctx);
                if ((b->flags & VKA_BF_TABPOOL) && uses_pool) *uses_pool |= VKA_POOL_READS;   // PEANUTS: its textures come from the pool (vka_shader.c tabpool)
                if (sid) { r.what = VKA_R_TEX; r.sid = sid; }
                break; }
            case DMSH_VK_KIND_GMEM_MAP: r.what = VKA_R_GMEM_MAP; break;
            case DMSH_VK_KIND_GMEM_LOG: r.what = VKA_R_GMEM_LOG; break;
            case DMSH_VK_KIND_SHARED_SPILL:
                if (!b->bytes || b->bytes % 4) return refuse(why, whyn, "binding %u: shared memory spill of %u bytes a slice", b->binding, b->bytes);
                r.what = VKA_R_SHARED_SPILL; r.size = b->bytes; break;
            default: return refuse(why, whyn, "binding %u: kind %u", b->binding, b->kind);
            }
            if (r.what == VKA_R_BUF && r.desc == 7 /* VK_DESCRIPTOR_TYPE_STORAGE_BUFFER */) {
                if (ssbo_align) { uint64_t d = r.addr & (ssbo_align - 1); r.addr -= d; if (r.size) r.size += d; }   // the shader adds the difference back
                else if (dev_align && (r.addr & (dev_align - 1)))
                    return refuse(why, whyn, "storage buffer (binding %u, slot %d) at %#llx is not %llu-byte aligned (a library built before ssbo_align)", b->binding, reg, (unsigned long long)r.addr, (unsigned long long)dev_align);
            }
            out[n++] = r;
        }
    }
    return n;
}

// PEANUTS begin: a table of handles read through the pool keeps its place in its sampler's record (vka_bind.h)
void vka_tabpool_record(dmsh_vk_bind *x) {
    x->step = (uint16_t)(x->reg + 1); x->bytes = (uint32_t)x->off | (uint32_t)x->count << 16;
    // A combined handle supplies its sampler through the pool too. The old binding is unused: keep a harmless default sampler, not the table's first word.
    int combined = x->skind == DMSH_VK_KIND_SAMP_UBO;
    x->kind = combined ? DMSH_VK_KIND_SAMP_ID : x->skind; x->reg = combined ? 0 : x->sreg; x->off = combined || x->soff == 0xFFFF ? 0 : x->soff; x->skind = 0; x->count = 1;
    x->desc = 0 /* VK_DESCRIPTOR_TYPE_SAMPLER */; x->flags |= VKA_BF_TABPOOL;
}
int vka_tabpool_ids(const vka_bstate *s, int st, const dmsh_vk_entry *e, const dmsh_vk_bind *bs, vka_read_fn rd, void *ctx, int *ids, int max, uint8_t *dim) {
    int n = 0;
    if (st < 0 || st >= VKA_NSTAGE) return 0;
    for (unsigned i = 0; i < e->bind_count; i++) {
        const dmsh_vk_bind *b = &bs[i]; unsigned j = 0;
        if (!(b->flags & VKA_BF_TABPOOL) || !b->step) continue;
        while (j < i && !((bs[j].flags & VKA_BF_TABPOOL) && bs[j].step == b->step && (bs[j].bytes & 0xffff) == (b->bytes & 0xffff))) j++;
        if (j < i) continue;   // (its table was read for an earlier record)
        if (!n && dim) *dim = b->dim;
        // PEANUTS: read the handle table in chunks of up to 64 entries per rd() call instead of one rd() per handle
        int reg = b->step - 1;
        unsigned base = b->bytes & 0xffffu, cnt = b->bytes >> 16;
        if (reg < 0 || reg >= 16 || !s->ubo[st][reg].addr || !rd || !cnt) continue;
        uint64_t usz = s->ubo[st][reg].size;
        if (usz) {
            if (base + 4u > usz) continue;
            uint64_t mc = (usz - base - 4u) / 8u + 1u;
            if (cnt > mc) cnt = (unsigned)mc;
        }
        uint64_t uaddr = s->ubo[st][reg].addr;
        uint8_t buf[64 * 8];
        for (unsigned k0 = 0; k0 < cnt && n < max;) {
            unsigned chunk = cnt - k0; if (chunk > 64u) chunk = 64u;
            size_t span = (size_t)8u * (chunk - 1u) + 4u;
            if (rd(ctx, uaddr + base + 8u * k0, buf, span)) {
                for (unsigned m = 0; m < chunk && n < max; m++) {
                    uint32_t h = 0; memcpy(&h, buf + 8u * m, 4);
                    int tid = ubo_tex_id(s, h);
                    if (tid) ids[n++] = tid;
                }
            } else {
                for (unsigned m = 0; m < chunk && n < max; m++) {
                    int tid = ubo_tex_id(s, (uint32_t)ubo_word(s, st, reg, base + 8u * (k0 + m), 4, rd, ctx));
                    if (tid) ids[n++] = tid;
                }
            }
            k0 += chunk;
        }
    }
    return n;
}
// PEANUTS end

static int c0_ssbo_base(int st) { return st == 0 ? DMSH_C0_SSBO_VS : st == 1 ? DMSH_C0_SSBO_PS : st == 2 ? DMSH_C0_SSBO_GS : st == 5 ? DMSH_C0_SSBO_CS : st == 6 ? DMSH_C0_SSBO_TS : st == 7 ? DMSH_C0_SSBO_MS : -1; }

// The pixel stage's sample table (nvn_mtl.m c0_sample_rows): one byte per sample, x in the low nibble and y in the high one in 1/16 pixel, at Vulkan's standard sample locations
static void c0_sample_rows(uint8_t *d, uint32_t samples) {
    static const uint8_t pos[5][16] = {
        {0x88},
        {0xCC, 0x44},
        {0x26, 0x6E, 0xA2, 0xEA},
        {0x59, 0xB7, 0x9D, 0x35, 0xD3, 0x71, 0xFB, 0x1F},
        {0x99, 0x57, 0xA5, 0x7C, 0x63, 0xDA, 0xBD, 0x3B, 0xE6, 0x18, 0x24, 0xC2, 0x80, 0x4F, 0xFE, 0x01},
    };
    if (samples < 1 || samples > 16 || (samples & (samples - 1))) samples = 1;
    int l = __builtin_ctz(samples);
    uint32_t info[4] = {samples - 1, (uint32_t)l, 0, 0};
    memcpy(d + DMSH_C0_SAMPLE_TABLE, pos[l], DMSH_C0_SAMPLE_BYTES); memcpy(d + DMSH_C0_SAMPLE_INFO, info, sizeof info);
}

size_t vka_drv_size(int bank) { return bank == DMSH_PUSH_BANK ? DMSH_PUSH_SIZE : DMSH_DRV_SIZE; }
void vka_drv_fill(const vka_bstate *s, int st, int bank, int pool, uint8_t *d) {
    if (bank == DMSH_PUSH_BANK) { memcpy(d, s->push[st == 5], DMSH_PUSH_SIZE); return; }
    memset(d, 0, DMSH_DRV_SIZE);
    if (bank == 0) {
        int base = c0_ssbo_base(st);
        if (base >= 0) for (int r = 0; r < DMSH_C0_SSBO_SLOTS; r++) {
            uint64_t a = s->ssbo[st][r].addr; uint32_t n = (uint32_t)s->ssbo[st][r].size;
            memcpy(d + base + DMSH_C0_ROW * r, &a, 8); memcpy(d + base + DMSH_C0_ROW * r + 8, &n, 4);
        }
        if (st != 5) { const float max_point = 2047.0f; memcpy(d + DMSH_C0_POINT_SIZE, &max_point, 4); memcpy(d + DMSH_C0_BASE_INSTANCE, &s->base_instance, 4); }
        if (st == 1) c0_sample_rows(d, s->samples);
        if (st == 5) {
            memcpy(d + DMSH_C0_DISPATCH, s->dispatch, 12);
            // NVN2's compute driver segment keeps the counts at c0 + 4 too (x, y, z), below the per-shader layout the translator remaps from 0x10 (InstEmitAmpere.AMapC0):
            // a shader that indexes by them reads 0 otherwise and every workgroup of a column writes the same entry (upstream nxnative 0a759de7: nvn_mtl.m encode_args_; Fire Emblem Fortune's Weave's light culling)
            if (s->nvn2) memcpy(d + DMSH_C0_DISPATCH_NVN2, s->dispatch, 12);
            for (int r = 0; r < DMSH_C0_CS_UBO_SLOTS; r++) {
                uint64_t a = s->ubo[5][r].addr; uint32_t n = (uint32_t)s->ubo[5][r].size;
                memcpy(d + DMSH_C0_CS_UBO + DMSH_C0_ROW * r, &a, 8); memcpy(d + DMSH_C0_CS_UBO + DMSH_C0_ROW * r + 8, &n, 4);
            }
        }
    } else if (bank == 2) {
        // A shader that reads the pools indexes them with the IDs it reads, which are the bound pool's own: its c2 holds the handles as the game bound them, without the bases
        int dyn = (pool & VKA_POOL_DYN) != 0;   // PEANUTS(upstream-candidate)
        const uint64_t *tx = s->tex[st], *im = s->img[st];
        for (int r = 0; r < DMSH_C2_IMG_SLOTS; r++) { uint32_t ih = (uint32_t)im[r]; memcpy(d + DMSH_C2_IMG + DMSH_C2_ROW * r, &ih, 4); }
        for (int r = 0; r < DMSH_C2_TEX_SLOTS; r++) {   // a combined slot past 31 is written when it is bound and the image slot it shares is not
            if (r >= 32 && (!tx[r] || (r - 32 < DMSH_C2_IMG_SLOTS && im[r - 32]))) continue;
            uint32_t v = !dyn ? (uint32_t)tx[r] : !tx[r] ? 0 : (uint32_t)r | (tx[r] >> 20 ? (uint32_t)r << 20 : 0); memcpy(d + DMSH_C2_TEX + DMSH_C2_ROW * r, &v, 4);   // PEANUTS(upstream-candidate)
        }
        for (int r = 0; r < DMSH_C2_SEP_SLOTS; r++) { uint64_t h = tx[DMSH_SEPTEX_SLOT0 + r]; uint32_t v = !dyn ? (uint32_t)h : h ? (uint32_t)r : 0; memcpy(d + DMSH_C2_SEPTEX + DMSH_C2_ROW * r, &v, 4); }
        for (int r = 0; r < DMSH_C2_SEP_SLOTS; r++) { uint64_t h = s->samp[st][r]; uint32_t v = !dyn ? (uint32_t)h : h ? (uint32_t)r << 20 : 0; memcpy(d + DMSH_C2_SAMP + DMSH_C2_ROW * r, &v, 4); }
    }
}

void vka_support_fill(uint8_t *d, size_t n) {
    memset(d, 0, n);
    for (size_t o = 192; o + 4 <= n && o < 192 + 16 * 73; o += 16) { const float one = 1.0f; memcpy(d + o, &one, 4); }   // render_scale[73] (nvn_mtl.m support_buf)
}
