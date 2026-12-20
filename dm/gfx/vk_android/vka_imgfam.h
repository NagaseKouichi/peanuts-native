// Image families: live resolution variants of one image share one allocation (DM_VK_IMG_FAMILY, default 1, 0 each image its own memory; vka_tex.c img_create_, vka_imgmem.c vka_imem_bind_fam),
// as the Metal host's image_texture does (nvn_mtl.m; peanuts-docs/reference/rendering.md "Live resolution variants share physical image storage"). Pure logic, free of Android
// and Vulkan, so a unit test on Linux can check it (dm/host/tests/t_android_imgfam.c).
// An NVN texture is a description of storage in a pool. A game with dynamic resolution (Luigi's Mansion 3) initializes one description per render size at the same
// pool offset and keeps all of them live; on the console they are the same bytes. The replay keyed images by description and gave each its own memory: 8,094 MiB of
// images at the opening bus cutscene on Turnip. Here a description of the family's shape is recorded when its texture object is initialized (vkif_census), so the first
// image made of a family can take an allocation as large as the family's largest declared description, and the family's later images are bound at offset 0 of it.
// Only GPU-only (CPU_NO_ACCESS), non-sparse storage; flags exactly COMPRESSIBLE | IMAGE; single-level, single-sample 2D images without a packaged layout or stride;
// sharing stays within one pool, offset and format. A single description at an address keeps its own memory. The replay further takes colour formats only, made
// uncompressed (VK_EXT_image_compression_control; vka_tex.c img_create_), so the sizes alias plain bytes, and zeroes an allocation whole at its first use (vkif_heap_use).
#ifndef VKA_IMGFAM_H
#define VKA_IMGFAM_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// NVN's values (dm/gfx/nvn/include/nvn.h; vka_tex.c checks them at compile time)
#define VKIF_NVN_TARGET_2D 0x1u
#define VKIF_NVN_FLAGS (0x4u | 0x8u)        // NVN_TEXTURE_FLAGS_IMAGE | NVN_TEXTURE_FLAGS_COMPRESSIBLE
#define VKIF_NVN_POOL_CPU_NO_ACCESS 0x1u

// The family's shape (nvn_mtl.m image_shape plus image_texture's pool checks): 1 = the texture may share an allocation with its resolution variants
static inline int vkif_shape(uint32_t target, uint32_t flags, uint32_t depth, uint32_t levels, uint32_t samples, uint32_t stride, int has_layout,
                             int has_pool, uint32_t pool_flags, int pool_sparse) {
    return has_pool && !has_layout && flags == VKIF_NVN_FLAGS && target == VKIF_NVN_TARGET_2D && depth <= 1 && levels <= 1 && samples <= 1 && !stride
        && (pool_flags & VKIF_NVN_POOL_CPU_NO_ACCESS) && !pool_sparse;
}

// ---- The live descriptions of the family's shape (texture objects initialized and not finalized), by serial
typedef struct { uint64_t serial, pool; int64_t off; uint32_t format, w, h; } vkif_desc;
typedef struct { vkif_desc *e; int n, cap; } vkif_census;
static inline void vkif_del(vkif_census *c, uint64_t serial) {
    for (int i = 0; i < c->n; i++) if (c->e[i].serial == serial) { c->e[i] = c->e[--c->n]; return; }
}
// nvnTextureInitialize of a texture of the shape (an initialize again of the same serial replaces it). 0 = not recorded (no memory)
static inline int vkif_add(vkif_census *c, const vkif_desc *d) {
    vkif_del(c, d->serial);
    if (c->n == c->cap) {
        int cap = c->cap ? 2 * c->cap : 256; vkif_desc *e = (vkif_desc *)realloc(c->e, (size_t)cap * sizeof *e);
        if (!e) return 0;
        c->e = e; c->cap = cap;
    }
    c->e[c->n++] = *d;
    return 1;
}
static inline void vkif_drop_pool(vkif_census *c, uint64_t pool) {   // the pool finalized: its descriptions go
    for (int i = 0; i < c->n; ) if (c->e[i].pool == pool) c->e[i] = c->e[--c->n]; else i++;
}
// The family of (pool, off, format) a w x h image belongs to: 1 when another live description there has another size; *lw x *lh the largest (by texels) of them,
// this one included. 0: a single size at that address (its own memory, as before)
static inline int vkif_family(const vkif_census *c, uint64_t pool, int64_t off, uint32_t format, uint32_t w, uint32_t h, uint32_t *lw, uint32_t *lh) {
    int fam = 0; *lw = w; *lh = h;
    for (int i = 0; i < c->n; i++) {
        const vkif_desc *d = &c->e[i];
        if (d->pool != pool || d->off != off || d->format != format) continue;
        if (d->w != w || d->h != h) fam = 1;
        if ((uint64_t)d->w * d->h > (uint64_t)*lw * *lh) { *lw = d->w; *lh = d->h; }
    }
    return fam;
}

// ---- The shared allocations: one per family key (pool and its generation, offset, format, and what makes images alias consistently: usage, create flags, view format
// list, compression, memory type), each with its size and the images bound to it. A larger image than any allocation of its key holds gets one of its own size (the old
// allocations go with their last image)
enum { VKIF_KEY = 96, VKIF_HEAPS = 256 };
// cleared: the bytes from offset 0 known zeroed or drawn by the family (vkif_heap_use); zb: a buffer over the whole allocation the caller zeroes it through (0: none)
typedef struct { uint8_t key[VKIF_KEY]; uint32_t klen; uint64_t h, size, cleared, zb; int refs; } vkif_heap;
typedef struct { vkif_heap e[VKIF_HEAPS]; int n; uint64_t bytes; } vkif_heaps;
// The smallest allocation of the key that holds need bytes: its index, -1 = none
static inline int vkif_heap_find(const vkif_heaps *t, const void *key, uint32_t klen, uint64_t need) {
    int best = -1;
    for (int i = 0; i < t->n; i++)
        if (t->e[i].klen == klen && !memcmp(t->e[i].key, key, klen) && t->e[i].size >= need && (best < 0 || t->e[i].size < t->e[best].size)) best = i;
    return best;
}
// A new allocation h of size bytes, with its first image: its index, -1 = the table is full (the image keeps the allocation as its own)
static inline int vkif_heap_add(vkif_heaps *t, const void *key, uint32_t klen, uint64_t h, uint64_t size) {
    if (klen > VKIF_KEY || t->n == VKIF_HEAPS) return -1;
    vkif_heap *e = &t->e[t->n]; memset(e, 0, sizeof *e);
    memcpy(e->key, key, klen); e->klen = klen; e->h = h; e->size = size; e->refs = 1; t->bytes += size;
    return t->n++;
}
static inline int vkif_heap_at(const vkif_heaps *t, uint64_t h) { for (int i = 0; i < t->n; i++) if (t->e[i].h == h) return i; return -1; }
// An image of allocation h given back: 1 = it was the last (the entry is gone, the caller frees h and, *zb not 0, its buffer first), 0 = others hold it, -1 = not in the table
static inline int vkif_heap_unref(vkif_heaps *t, uint64_t h, uint64_t *zb) {
    if (zb) *zb = 0;
    int i = vkif_heap_at(t, h);
    if (i < 0) return -1;
    if (--t->e[i].refs > 0) return 0;
    if (zb) *zb = t->e[i].zb;
    t->bytes -= t->e[i].size; t->e[i] = t->e[--t->n];
    return 1;
}
// The binding of an image of need bytes (vka_imgmem.c vka_imem_bind_fam), decided under the table's lock:
//   VKIF_JOIN: bound to the allocation *i holds (its reference is taken here; vkif_bind_fail gives it back if the bind fails)
//   VKIF_NEW: a new allocation of *size bytes (cap, at least need), vkif_heap_add once it is made (the table has room for it: decided here, as the caller's other
//             images wait for it under vka_tex.c's table lock)
//   VKIF_FULL: the key is too long or the table has no room: the image is bound as before, with memory of its own
enum { VKIF_JOIN, VKIF_NEW, VKIF_FULL };
static inline int vkif_bind_plan(vkif_heaps *t, const void *key, uint32_t klen, uint64_t need, uint64_t cap, int *i, uint64_t *size) {
    *i = -1; *size = 0;
    if (klen > VKIF_KEY) return VKIF_FULL;
    int k = vkif_heap_find(t, key, klen, need);
    if (k >= 0) { t->e[k].refs++; *i = k; return VKIF_JOIN; }
    if (t->n == VKIF_HEAPS) return VKIF_FULL;
    *size = cap > need ? cap : need;
    return VKIF_NEW;
}
// The bind after VKIF_JOIN failed: the reference given back (never the last: the allocation's other images hold it)
static inline void vkif_bind_fail(vkif_heaps *t, uint64_t h) { (void)vkif_heap_unref(t, h, NULL); }
// An image of allocation h, of size bytes, used for the first time (vka_tex.c img_first_use). On the console a new description over the storage clears nothing, and
// Metal's heap is zeroed as large as its largest description; here the allocation is zeroed once, whole, at the first use of any of its images, so neither a later image
// nor the image that made the allocation wipes what another image drew:
//   VKIF_USE_ALL: the first use: the caller zeroes the whole allocation (can_all: it has the buffer to), then the image's own content as before but no clear
//   VKIF_USE_OWN: the image is cleared or filled over its own extent as before (not in the table, or no whole clear possible and it reaches past the bytes cleared)
//   VKIF_USE_KEEP: nothing cleared: the bytes are what the family drew
enum { VKIF_USE_ALL, VKIF_USE_OWN, VKIF_USE_KEEP };
static inline int vkif_heap_use(vkif_heaps *t, uint64_t h, uint64_t size, int can_all) {
    int i = vkif_heap_at(t, h);
    if (i < 0) return VKIF_USE_OWN;
    vkif_heap *e = &t->e[i];
    if (!e->cleared && can_all) { e->cleared = e->size; return VKIF_USE_ALL; }
    if (size > e->cleared) { e->cleared = size; return VKIF_USE_OWN; }
    return VKIF_USE_KEEP;
}
#endif
