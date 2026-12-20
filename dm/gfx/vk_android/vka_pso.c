// Pipelines of the Vulkan replay. The device has no extended dynamic state 3 and no shader objects (android/spike results), so a graphics pipeline is keyed on the state those
// would have made dynamic: attachment formats and sample count, blending and write masks per attachment, logic operation, polygon mode, depth clamp, alpha to coverage, the
// topology class and the depth convention (SpecId 0 on the last pre-raster stage), with vertex input in the key only on a device without VK_EXT_vertex_input_dynamic_state.
// Everything else is dynamic (EDS1 / EDS2): viewport and scissor (one of each), cull mode, front face, topology, depth and stencil tests, depth bias, rasterizer discard,
// primitive restart, blend constants. Pipelines and set layouts live as long as the process; the VkPipelineCache goes to the app's files (DM_TEMP, the game's own temp folder)
// so the next start builds from it. Layouts follow dmsh_abi_vk.h: set 0 the per-draw records of every stage (push descriptors when they fit), set 1 the pools (vka_tex.c)
#if defined(__ANDROID__)
#include "vka.h"
#include "vk_android.h"   // PEANUTS: startup pipeline prewarm
#include "../../peanuts/peanuts_swhot.h"   // PEANUTS: Smoother next start (learning on): the pipelines a game's runs used (sw_*)
#include "../../peanuts/peanuts_swtf.h"   // PEANUTS: and the transform feedback capture pipelines they made (sw_tf_*)
#include "vka_memu_abi.h"
#include "vka_pwlist.h"
#include "vka_psogate.h"
#include "vka_zonly.h"   // PEANUTS: DM_VK_DEPTH_ONLY_BLEND
#include "vka_psoguard.h"   // PEANUTS: the preparing step leaves out a program a killed run ended in, and stops under a MemAvailable floor
#include "vka_pwquiesce.h"  // PEANUTS: pause detached vk-prewarm workers during pp_prepare so shader modules can be dropped safely
#include "vka_psosync.h"   // PEANUTS: the draws that are not skipped while their pipeline is made in the background (vka_gfx_pipeline_now, below)
#include "vka_ppcover.h"   // PEANUTS: the pixel-input cover pairs left out of the preparing step
#include "vk_prewarm_seed.h"   // the profile's seed list (dm/games/<id>/vk_prewarm.bin; dm/games/game.py seed): dm_vk_prewarm_seed, dm_vk_prewarm_seed_len (0: none)
#include "../nvn/nvn_mtl.h"
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/resource.h>
#include <errno.h>
#include <time.h>

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
// Suspend (mtl_drain, the app going to the background): the prewarm and optimizer threads stop between pipelines until the game submits again (vka_pso_pause(0) at the next
// submission), so a backgrounded app does not keep compiling on the CPU for minutes
static _Atomic int g_pso_paused;
void vka_pso_pause(int on) { atomic_store(&g_pso_paused, on != 0); }
static void pause_point(void) { while (atomic_load_explicit(&g_pso_paused, memory_order_relaxed)) usleep(100000); }
// The keys' hash, 8 bytes a step: the draw path hashes a pipeline key (about 1 KB) per draw, and FNV a byte at a time took 1 us of it on the Adreno 840 phone's cores
static inline uint64_t fnv(const void *p, size_t n, uint64_t h) { return vka_pw_fnv(p, n, h); }
_Static_assert(VKA_PW_TOPO_MAX == VK_PRIMITIVE_TOPOLOGY_PATCH_LIST && VKA_PW_POLY_MAX == VK_POLYGON_MODE_POINT && VKA_PW_LOGIC_MAX == VK_LOGIC_OP_SET
               && VKA_PW_BLENDF_MAX == VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA && VKA_PW_BLENDOP_MAX == VK_BLEND_OP_MAX && VKA_PW_FS_VARIANT_MAX == VKA_FS_RETYPE, "vka_pwlist.h bounds");

// A small map from a byte key to a value (layouts, pipelines): open addressing on the key's hash, keys copied
typedef struct { uint64_t h; void *key; void *val; } ment;
typedef struct { ment *e; size_t cap, n, klen; } kmap;
static void *km_get(kmap *m, const void *key, uint64_t h) {
    if (!m->cap) return NULL;
    for (size_t i = h & (m->cap - 1);; i = (i + 1) & (m->cap - 1)) { if (!m->e[i].key) return NULL; if (m->e[i].h == h && !memcmp(m->e[i].key, key, m->klen)) return m->e[i].val; }
}
static void km_put(kmap *m, const void *key, uint64_t h, void *val) {
    if (2 * (m->n + 1) > m->cap) {
        size_t nc = m->cap ? 2 * m->cap : 256; ment *n = calloc(nc, sizeof *n);
        for (size_t i = 0; i < m->cap; i++) if (m->e[i].key) { size_t j = m->e[i].h & (nc - 1); while (n[j].key) j = (j + 1) & (nc - 1); n[j] = m->e[i]; }
        free(m->e); m->e = n; m->cap = nc;
    }
    size_t j = h & (m->cap - 1); while (m->e[j].key) j = (j + 1) & (m->cap - 1);
    void *k = malloc(m->klen); memcpy(k, key, m->klen);
    m->e[j] = (ment){h, k, val}; m->n++;
}
// The value slot of key, to change an entry in place (NULL: not in the map)
static void **km_slot(kmap *m, const void *key, uint64_t h) {
    if (!m->cap) return NULL;
    for (size_t i = h & (m->cap - 1);; i = (i + 1) & (m->cap - 1)) { if (!m->e[i].key) return NULL; if (m->e[i].h == h && !memcmp(m->e[i].key, key, m->klen)) return &m->e[i].val; }
}

// ---------- Layouts ----------
static VkShaderStageFlags stage_bit(int vks) {
    static const VkShaderStageFlags b[8] = {VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
                                            VK_SHADER_STAGE_GEOMETRY_BIT, VK_SHADER_STAGE_FRAGMENT_BIT, VK_SHADER_STAGE_COMPUTE_BIT, VK_SHADER_STAGE_TASK_BIT_EXT, VK_SHADER_STAGE_MESH_BIT_EXT};
    return vks >= 0 && vks < 8 ? b[vks] : 0;
}
enum { MAXB = 6 * DMSH_VK_STAGE_BINDINGS };   // (task and mesh shaders take the tess control and vertex ranges: dmsh_abi_vk.h)
typedef struct { uint32_t n, pc; struct { uint16_t binding; uint8_t desc, pad; uint16_t count; uint16_t stages; } b[MAXB]; } lkey;   // pc: the push constant's stages (a task / mesh shader's compute form, vka_memu.c)
static kmap g_layouts = {.klen = sizeof(lkey)};
static uint64_t g_nlayouts;

// The layout of a set of shaders, remembered by the shaders themselves: building the bindings key (3 KB) and hashing it was a third of the replay's CPU time at 5,500 draws a frame
typedef struct { vka_shader *sh[VKA_NSTAGE]; uint64_t compute; } skey;
static kmap g_lshort = {.klen = sizeof(skey)};
static int layout_slow(vka_shader *const sh[VKA_NSTAGE], int compute, vka_layout *out);
int vka_layout_of(vka_shader *const sh[VKA_NSTAGE], int compute, vka_layout *out) {
    skey sk; memset(&sk, 0, sizeof sk);
    for (int st = 0; st < VKA_NSTAGE; st++) if ((st == 5) == (compute != 0)) sk.sh[st] = sh[st];
    sk.compute = compute != 0;
    uint64_t h = fnv(&sk, sizeof sk, 1469598103934665603ull);
    pthread_mutex_lock(&g_mu);
    vka_layout *L = km_get(&g_lshort, &sk, h);
    if (L) { *out = *L; pthread_mutex_unlock(&g_mu); return out->layout != VK_NULL_HANDLE; }
    pthread_mutex_unlock(&g_mu);
    memset(out, 0, sizeof *out);
    int ok = layout_slow(sh, compute, out);
    L = malloc(sizeof *L); *L = *out;
    pthread_mutex_lock(&g_mu);
    if (!km_get(&g_lshort, &sk, h)) km_put(&g_lshort, &sk, h, L); else free(L);
    pthread_mutex_unlock(&g_mu);
    return ok;
}
static int layout_slow(vka_shader *const sh[VKA_NSTAGE], int compute, vka_layout *out) {
    lkey k; memset(&k, 0, sizeof k);
    vka_tex_bindless_ready();   // PEANUTS: the layout holds the pool's sets: made first (vka_tex.c)
    uint32_t ndesc = 0;
    for (int st = 0; st < VKA_NSTAGE; st++) {
        const vka_shader *s = sh[st];
        if (!s || (st == 5) != (compute != 0)) continue;
        for (unsigned i = 0; i < s->e->bind_count; i++) {
            const dmsh_vk_bind *b = &s->b[i];
            if (b->set != DMSH_VK_SET_DRAW || b->kind == DMSH_VK_KIND_TEX_POOL || b->kind == DMSH_VK_KIND_SAMP_POOL) continue;
            if (k.n == MAXB) { VRED_ONCE("more than %d set-0 bindings in one pipeline", MAXB); return 0; }
            k.b[k.n].binding = b->binding; k.b[k.n].desc = b->desc; k.b[k.n].count = b->count ? b->count : 1; k.b[k.n].stages = (uint16_t)stage_bit(s->e->stage);
            ndesc += k.b[k.n].count; k.n++;
        }
        if (s->memu && k.n + 2 <= MAXB) {   // a task / mesh shader drawn through compute (vka_memu.c): the arena, and for its compute form the records and the push constant
            k.b[k.n].binding = VKA_MEMU_ARENA_BINDING; k.b[k.n].desc = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; k.b[k.n].count = 1; k.b[k.n].stages = (uint16_t)stage_bit(s->e->stage); ndesc++; k.n++;
            if (s->memu == 1) { k.b[k.n].binding = VKA_MEMU_REC_BINDING; k.b[k.n].desc = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; k.b[k.n].count = 1; k.b[k.n].stages = (uint16_t)stage_bit(s->e->stage); ndesc++; k.n++;
                                k.pc |= (uint32_t)stage_bit(s->e->stage); }
        }
        if (s->gs_fx > 0 && k.n < MAXB) {   // the claim words of a geometry shader that writes memory (vka_spv_gs_claim)
            k.b[k.n].binding = VKA_GS_CLAIM_BINDING; k.b[k.n].desc = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; k.b[k.n].count = 1; k.b[k.n].stages = (uint16_t)stage_bit(s->e->stage); ndesc++; k.n++;
        }
    }
    // Sorted by binding, so the same set of records gives the same key whatever the order of stages
    for (uint32_t i = 1; i < k.n; i++) for (uint32_t j = i; j > 0 && k.b[j - 1].binding > k.b[j].binding; j--) { typeof(k.b[0]) t = k.b[j]; k.b[j] = k.b[j - 1]; k.b[j - 1] = t; }
    uint64_t h = fnv(&k, sizeof k, 1469598103934665603ull);
    pthread_mutex_lock(&g_mu);
    vka_layout *L = km_get(&g_layouts, &k, h);
    if (L) { *out = *L; pthread_mutex_unlock(&g_mu); return out->layout != VK_NULL_HANDLE; }
    L = calloc(1, sizeof *L);
    // PEANUTS: DM_VK_PUSH_DESC=0 makes draw / compute layouts allocate and bind descriptor sets instead of pushing them. Unset: off only with the profile's
    // push_desc_qcom_old off on Qualcomm's driver before 512.800 (#888, the older fix; those drivers now write descriptors one thread at a time, DM_VK_DESC_LOCK in
    // vka_dev.c); on everywhere else, as before the switch: off cost Breath of the Wild about 45 % more replay CPU on 512.676 (peanuts-docs/reference/rendering.md)
    L->ndesc = ndesc; L->push = V.push_desc && VKA_ENV("DM_VK_PUSH_DESC", !(DM_GAME_PUSH_DESC_QCOM_OLD_OFF && V.qcom_old)) && ndesc <= V.max_push;   // PEANUTS
    VkDescriptorSetLayoutBinding *lb = calloc(k.n ? k.n : 1, sizeof *lb);
    for (uint32_t i = 0; i < k.n; i++) lb[i] = (VkDescriptorSetLayoutBinding){k.b[i].binding, (VkDescriptorType)k.b[i].desc, k.b[i].count, k.b[i].stages, NULL};
    VkDescriptorSetLayoutCreateInfo li = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .flags = L->push ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR : 0, .bindingCount = k.n, .pBindings = lb};
    VkResult r = vk.vkCreateDescriptorSetLayout(V.dev, &li, NULL, &L->set0);
    free(lb);
    if (!r) {
        // set 1 the pool (bindless tables), set 2 the pool reads' bitmap when they are reported (vka_tex.c "Texture pool reads")
        VkDescriptorSetLayout sets[3] = {L->set0, vka_bindless_layout(), vka_pfb_layout()};
        VkPushConstantRange pr = {(VkShaderStageFlags)k.pc, 0, VKA_MEMU_PUSH_BYTES};
        VkPipelineLayoutCreateInfo pi = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = !sets[1] ? 1 : sets[2] ? 3 : 2, .pSetLayouts = sets, .pushConstantRangeCount = k.pc ? 1 : 0, .pPushConstantRanges = &pr};
        r = vk.vkCreatePipelineLayout(V.dev, &pi, NULL, &L->layout);
    }
    if (r) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("pipeline layout of %u bindings (%u descriptors): %d", k.n, ndesc, r); L->layout = VK_NULL_HANDLE; }
    km_put(&g_layouts, &k, h, L); g_nlayouts++;
    *out = *L;
    pthread_mutex_unlock(&g_mu);
    return out->layout != VK_NULL_HANDLE;
}


// ---------- The pipeline cache ----------
// DM_VK_PCACHE (restart): unset = $DM_TEMP/vk_pipelines[-<driver>]-fp0.bin (-fp0: the cache's generation, vka_fpenv.h VKA_PCACHE_GEN); a path = that file, as named; 0 = no
// file (the run starts empty and keeps nothing: a cold run). DM_VK_GUEST_FPCR=1 keeps no file either: its pipelines are compiled with the game's FPCR, and no later run
// may read them (vka_fpenv.h). The files of the generation before (vk_pipelines[-<driver>].bin, pipelines compiled with the game's flush-to-zero FPCR before 2026-11-08)
// are removed when the default file is opened, with their stamps. Before 2026-11-03 "0"
// was taken as a file named 0 in the working folder, so a second "cold" run read the first one's pipelines back (stutter-agent cold2gpl: 10 MB read, warm)
// The file is kept for one shader library at a time: its stamp <file>.lib (vka_pckeep.h; written with each save) names the library it was saved with (vka_shader_lib_id) and
// lists the shaders whose pipelines it holds with their entry hashes. A file of another library is read when its shaders are mostly byte for byte the same in this one
// (a restamped library, a delta update): the stale shaders it holds (changed or dropped since) may be at most DM_VK_PCACHE_KEEP percent (restart; default 50; 0 = a file of
// another library is never read) of the live ones, counted over every update the file was carried across; otherwise, or with no stamp, the run starts empty and its first
// save replaces the file. Before 2026-11-08 the file kept the shaders of every library ever played, and a driver that deserializes and uploads every shader of a cache when
// it is opened (Mesa's vk_pipeline_cache_load; Turnip gives each its code and private memory) paid for all of them: Ocarina of Time's 72 MB Turnip cache held 1,791 shaders,
// two of them from libraries before the HMMA spill fix with 80 and 54 KB of private memory a fiber, and opening it committed 5.2 GB of GPU memory, after which the game
// was killed by lmkd at its first 3D frames (peanuts-docs/reference/memory.md "Pipeline cache of earlier shader libraries"). From then until the stamp listed its shaders, every
// library update started empty, and the first start after one waited minutes for its pipelines (peanuts-docs/reference/memory.md "A shader library update that threw the
// pipeline cache away")
static uint64_t g_pc_lib;   // the library this run's cache file is stamped with (0: none known; no stamp written)
static vka_pck_stamp g_pck;   // the shaders the file was read with that this library has the same, and the stale estimate (the stamp's; written again with this run's)
static uint64_t pck_hash_of(void *ctx, uint64_t key) { (void)ctx; return vka_shader_content(key); }
static VkPipelineCache g_pc; static char g_pc_path[1024], g_pw_path[1100]; static uint64_t g_made, g_saved_at, g_save_ns; static double g_create_ms;
static size_t g_pc_bytes;   // PEANUTS: the pipeline cache file's size at its last read or save (vka_pso_save)
static uint64_t g_ngfx, g_ncs, g_nfail, g_ncs_over, g_create_ns, g_frame_made;   // all pipelines made (frame path, background and prewarm); g_frame_made / g_create_ns: on the frame path only
static uint64_t g_probe_hit, g_probe_miss, g_probe_miss_ns;          // GPL: the cache-only try before a link (VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT)
static _Atomic uint64_t g_save_ns_total, g_hy_draws, g_pw_wait_ns;
// PEANUTS: startup pipeline prewarm and its progress counters.
static void pw_load(void); static void pw_start(int wait); static int pw_save(void);
static void cw_start(void);   // PEANUTS: the compute warm-up (cw_main)
static void pcl_open(void); static void pcl_save(int force); static void pcl_fold(void); static void pp_prepare(void); static _Atomic int g_pcl_due;   // PEANUTS: the shader parts' cache and the preparing step (below)
static int g_pw_startup;
static _Atomic int g_pw_start_total = -1;   // -1 before the startup phase is decided
static _Atomic uint32_t g_pw_processed;
static pthread_t g_pw_workers[4];
static int g_pw_threads;
static _Atomic int g_pp_skip;   // PEANUTS: Play anyway (nxhost_prewarm_skip): the startup prewarm and the preparing step stop where they are
static _Atomic int g_pw_running;   // PEANUTS: prewarm threads not yet returned (paused via g_pw_quiesce during pp_prepare so shader modules can be dropped)
static _Atomic int g_pp_busy;   // PEANUTS: vka_pso_prepare_launch is running pp_prepare (cw_main waits for it before using shader modules)
static vka_pwq g_pw_quiesce = VKA_PWQ_INIT;   // PEANUTS: pauses detached pw_main workers during pp_prepare
static _Atomic uint32_t g_sw_new; static _Atomic int g_sw_open;   // PEANUTS: the records new to the list this run, and whether pw_load has run (vka_pso_watch)
// PEANUTS: Smoother next start, learning on (sw_*, after pw_mark_bad): the switch (-1 not read yet), the file, the records the start makes first and waits for
static _Atomic int g_sw_on = -1, g_sw_dirty, g_sw_loaded, g_sw_wait; static char g_sw_path[1200]; static uint32_t g_sw_hot_n; static _Atomic uint32_t g_sw_hot_done; static int g_sw_only;   // PEANUTS
static _Atomic int g_pw_counting;   // PEANUTS: the prewarm threads count into g_pw_processed: only while the start waits for them (pp_prepare counts its own there after)
static __thread uint64_t t_sw_h;   // PEANUTS: the record a prewarm thread is making (gfx_obtain / cs_obtain keep it in the entry for sw_used)
struct gval; static int sw_on(void); static void sw_path(void); static void sw_load(void); static void sw_save(void); static void sw_wait_hot(void); static void sw_used(struct gval *g); static void sw_run_add(uint64_t h, int learned); static void *pl_slurp(const char *path, size_t *n);   // PEANUTS
static void sw_tf_note(vka_shader *const sh[5], const void *kb, uint32_t klen);   // PEANUTS: Smoother next start: a capture pipeline made while the game ran
static pthread_mutex_t g_pw_start_mu = PTHREAD_MUTEX_INITIALIZER;

static void pw_path(char *out, size_t n) {
    const char *pf = getenv("DM_VK_PREWARM_FILE"), *e = getenv("DM_VK_PCACHE");
    const char *t = getenv("DM_TEMP"), *home = getenv("HOME");
    if (pf && *pf) snprintf(out, n, "%s", pf);
    else if (e && *e && strcmp(e, "0")) snprintf(out, n, "%s.keys", e);
    else if ((t && *t) || (home && *home)) snprintf(out, n, "%s/vk_pipelines.keys", t && *t ? t : home);
}
static void *saver_main(void *a);
static pthread_mutex_t g_save_mu = PTHREAD_MUTEX_INITIALIZER;   // one save at a time (the saver thread, a forced save)
static pthread_mutex_t g_sv_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_sv_cv = PTHREAD_COND_INITIALIZER; static int g_sv_want, g_sv_up;
static void pc_open_once(void) {
    const char *e = getenv("DM_VK_PCACHE"), *t = getenv("DM_TEMP"), *home = getenv("HOME");
    if ((e && !strcmp(e, "0")) || vka_fp_guest()) g_pc_path[0] = 0;
    else if (e && *e) snprintf(g_pc_path, sizeof g_pc_path, "%s", e);
    else if ((t && *t) || (home && *home)) {   // a custom driver (DM_VK_DRIVER) keeps its own file, so switching drivers leaves the system driver's cache alone
        const char *dt = vka_driver_tag(), *dir = t && *t ? t : home;
        vka_pcache_name(g_pc_path, sizeof g_pc_path, dir, dt, VKA_PCACHE_GEN);
        char old[1024], olds[1100]; vka_pcache_name(old, sizeof old, dir, dt, "");   // the generation before: never read again
        snprintf(olds, sizeof olds, "%s.lib", old);
        if (!unlink(old)) VLOG("pipeline cache %s of the generation before " VKA_PCACHE_GEN " (compiled with the game's FPCR) removed", old);
        unlink(olds);
    }
    // The prewarm list (pw_*): the pipeline keys of earlier runs, whatever the driver (a key names shaders and state, not driver code). DM_VK_PREWARM_FILE overrides
    pw_path(g_pw_path, sizeof g_pw_path);   // PEANUTS: share cache key path selection
    sw_path();   // PEANUTS: Smoother next start's file beside the list
    void *data = NULL; size_t n = 0;
    FILE *f = g_pc_path[0] ? fopen(g_pc_path, "rb") : NULL;
    if (f) {
        fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
        if (sz > 32 && (data = malloc((size_t)sz)) && fread(data, 1, (size_t)sz, f) == (size_t)sz) n = (size_t)sz;
        fclose(f);
        // The header names the device: a cache of another driver is dropped here (the driver would ignore it too)
        uint32_t hl, ver, vendor, devid; uint8_t uuid[VK_UUID_SIZE];
        if (n) { memcpy(&hl, data, 4); memcpy(&ver, (uint8_t *)data + 4, 4); memcpy(&vendor, (uint8_t *)data + 8, 4); memcpy(&devid, (uint8_t *)data + 12, 4); memcpy(uuid, (uint8_t *)data + 16, VK_UUID_SIZE);
                 if (hl < 32 || ver != VK_PIPELINE_CACHE_HEADER_VERSION_ONE || vendor != V.props.vendorID || devid != V.props.deviceID || memcmp(uuid, V.props.pipelineCacheUUID, VK_UUID_SIZE)) { VLOG("pipeline cache %s is another driver's: started empty", g_pc_path); n = 0; } }
    }
    g_pc_lib = g_pc_path[0] ? vka_shader_lib_id() : 0;
    memset(&g_pck, 0, sizeof g_pck);
    if (n && g_pc_lib) {   // the stamp: the library the file was saved with and the shaders it holds
        char sp[1100]; snprintf(sp, sizeof sp, "%s.lib", g_pc_path);
        char *sb = NULL; long sl = 0; FILE *sf = fopen(sp, "rb");
        if (sf) { fseek(sf, 0, SEEK_END); sl = ftell(sf); fseek(sf, 0, SEEK_SET); if (sl > 0 && sl < (64l << 20) && (sb = malloc((size_t)sl)) && fread(sb, 1, (size_t)sl, sf) != (size_t)sl) sl = 0; fclose(sf); }
        vka_pck_stamp old; vka_pck_parse(sb ? sb : "", sb ? (size_t)sl : 0, &old); free(sb);
        int keep = VKA_ENV("DM_VK_PCACHE_KEEP", 50); size_t live, changed; uint64_t dead; uint64_t t0 = now_ns();
        int d = vka_pck_decide(&old, g_pc_lib, keep, pck_hash_of, NULL, &g_pck, &live, &changed, &dead);
        double ms = (now_ns() - t0) / 1e6;
        switch (d) {
        case VKA_PCK_CARRIED:
            VLOG("pipeline cache %s (%zu bytes) is of another shader library: kept, %zu of the %zu shaders it lists are byte for byte the same in this one (%zu changed or dropped: "
                 "their pipelines are made again), %llu stale shaders in the file in all, at most %d%% of the kept ones allowed (DM_VK_PCACHE_KEEP; %.0f ms)", g_pc_path, n, live, old.n, changed,
                 (unsigned long long)dead, keep, ms); break;
        case VKA_PCK_UNVERIFIED:
            VLOG("pipeline cache %s (%zu bytes) is of another shader library: kept, its stamp (an older host's) names one library but lists no shaders; they are counted from this "
                 "run on", g_pc_path, n); break;
        case VKA_PCK_STALE:
            VLOG("pipeline cache %s (%zu bytes) is of another shader library: started empty, %zu of the %zu shaders it lists are the same in this one, %llu stale (changed or "
                 "dropped by this and earlier updates), over DM_VK_PCACHE_KEEP=%d%% of them; the next save replaces it (%.0f ms)", g_pc_path, n, live, old.n,
                 (unsigned long long)(old.dead + changed), keep, ms); n = 0; break;
        case VKA_PCK_OFF:
            VLOG("pipeline cache %s (%zu bytes) is of another shader library: started empty (DM_VK_PCACHE_KEEP=0; the next save replaces it)", g_pc_path, n); n = 0; break;
        case VKA_PCK_NO_STAMP:
            VLOG("pipeline cache %s (%zu bytes) is not stamped with its shader library: started empty (it may hold every library's shaders, which would all be loaded; the next "
                 "save replaces it)", g_pc_path, n); n = 0; break;
        default: break;
        }
        if (!vka_pck_reads(d)) vka_pck_free(&g_pck);
        vka_pck_free(&old);
    }
    VkPipelineCacheCreateInfo ci = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO, .initialDataSize = n, .pInitialData = n ? data : NULL};
    VkResult r = vk.vkCreatePipelineCache(V.dev, &ci, NULL, &g_pc);
    if (r && n) { ci.initialDataSize = 0; ci.pInitialData = NULL; r = vk.vkCreatePipelineCache(V.dev, &ci, NULL, &g_pc); vka_pck_free(&g_pck); n = 0; }   // (started empty after all)
    if (!r) __atomic_store_n(&g_pc_bytes, n, __ATOMIC_RELAXED);   // PEANUTS: g_pc_bytes
    if (r) { g_pc = VK_NULL_HANDLE; VRED("vkCreatePipelineCache %d: pipelines are built without a cache", r); }
    else VLOG("pipeline cache %s: %zu bytes read (its stamp lists %zu shaders, %llu stale)", g_pc_path[0] ? g_pc_path : e && !strcmp(e, "0") ? "(none: DM_VK_PCACHE=0)" : vka_fp_guest() ? "(none: DM_VK_GUEST_FPCR=1)" : "(not kept: no DM_TEMP or HOME)", n,
              g_pck.n, (unsigned long long)g_pck.dead);
    free(data);
    pcl_open();   // PEANUTS
    pw_load();
    sw_load();   // PEANUTS: Smoother next start: the pipelines the runs before used (learning on)
    pthread_t th;
    if (!pthread_create(&th, NULL, saver_main, NULL)) { pthread_detach(th); g_sv_up = 1; }
    pw_start(g_pw_startup && !n && g_pc && g_pc_path[0]);   // PEANUTS: wait only for a cold cache that can be saved
    atomic_store_explicit(&g_sw_open, 1, memory_order_release);   // PEANUTS: the list is read and ordered (vka_pso_watch, vka_pso_watch_learn)
    cw_start();   // PEANUTS
}
static void pc_open(void) { static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, pc_open_once); }   // (the prewarm threads it starts call it too: they wait for it)
// PEANUTS(upstream-candidate): fclose consumes the stream even on failure; close once before renaming, and retain the old file on any failure.
static int pc_write_atomic(const char *path, const char *tmp, const void *data, size_t len) {
    FILE *f = data ? fopen(tmp, "wb") : NULL;
    if (f) {
        int ok = fwrite(data, 1, len, f) == len;
        if (fclose(f)) ok = 0;
        if (ok && !rename(tmp, path)) return 1;
    }
    unlink(tmp);
    return 0;
}
// The cache and the prewarm list to their files. vkGetPipelineCacheData runs without g_mu (the cache is internally synchronized): holding it there kept the replay thread's
// pipeline lookups waiting for a 17 MB copy once a minute
static void save_now(void) {
    uint64_t t = now_ns();
    uint64_t made = __atomic_load_n(&g_made, __ATOMIC_RELAXED);
    size_t n = 0; void *d = NULL;
    if (g_pc && g_pc_path[0] && made != g_saved_at) {
        // The cache grows between the size query and the copy while prewarm and optimizer threads add pipelines: the copy then answers VK_INCOMPLETE with a partial
        // blob. Tried up to 3 times with a quarter more room; only a complete copy (VK_SUCCESS) is written
        VkResult gr = VK_INCOMPLETE;
        for (int tr = 0; tr < 3 && gr == VK_INCOMPLETE; tr++) {
            size_t q = 0; if (vk.vkGetPipelineCacheData(V.dev, g_pc, &q, NULL) || !q) { gr = VK_ERROR_UNKNOWN; break; }
            n = q + q / 4; free(d); d = malloc(n); if (!d) { gr = VK_ERROR_OUT_OF_HOST_MEMORY; break; }
            gr = vk.vkGetPipelineCacheData(V.dev, g_pc, &n, d);
        }
        if (gr != VK_SUCCESS) { free(d); d = NULL; n = 0; static _Atomic int k; if (atomic_fetch_add(&k, 1) < 4) VRED("pipeline cache not saved: vkGetPipelineCacheData %d after 3 tries (pipelines being added meanwhile); the next save tries again", (int)gr); }
        if (d) {
            char tmp[1100]; snprintf(tmp, sizeof tmp, "%s.tmp", g_pc_path);
            if (pc_write_atomic(g_pc_path, tmp, d, n)) {   // PEANUTS(upstream-candidate): one close on every save path
                g_saved_at = made; __atomic_store_n(&g_pc_bytes, n, __ATOMIC_RELAXED);   // PEANUTS: g_pc_bytes
                // Its stamp after it: the shaders it was read with that this library keeps, and those this run made. Written whole or not at all (a stamp that
                // cannot be written is removed, and the next run starts empty)
                char sp[1100], st[1200]; snprintf(sp, sizeof sp, "%s.lib", g_pc_path); snprintf(st, sizeof st, "%s.lib.tmp", g_pc_path);
                size_t nr = 0, tl = 0; vka_pck_ent *run = g_pc_lib ? vka_shader_made(&nr) : NULL;
                char *txt = g_pc_lib ? vka_pck_format(g_pc_lib, g_pck.dead, g_pck.ent, g_pck.n, run, nr, &tl) : NULL; free(run);
                if (!pc_write_atomic(sp, st, txt, tl)) unlink(sp);   // PEANUTS(upstream-candidate): a failed stamp invalidates the newly replaced cache
                free(txt);
            }
            else { static _Atomic int k; if (atomic_fetch_add(&k, 1) < 2) VRED("pipeline cache not written to %s", g_pc_path); free(d); d = NULL; n = 0; }   // PEANUTS(upstream-candidate): retain neither the failed blob nor a closed stream
        }
    }
    int keys = pw_save();
    sw_save();   // PEANUTS: Smoother next start (learning on)
    pcl_save(atomic_exchange(&g_pcl_due, 0));   // PEANUTS: the learned programs; the shader parts' cache when due
    uint64_t dt = now_ns() - t; atomic_fetch_add(&g_save_ns_total, dt);
    if (d || keys > 0) VLOG("pipeline cache: %zu bytes written to %s (%llu pipelines made this run), prewarm list %d keys, %.0f ms (on the saver thread)", n, g_pc_path[0] ? g_pc_path : "(none)",
                            (unsigned long long)made, keys, dt / 1e6);
    free(d);
}
static void *saver_main(void *a) {
    (void)a; pthread_setname_np(pthread_self(), "vk-pcache"); vka_fp_host("vk-pcache");
    for (;;) {
        pthread_mutex_lock(&g_sv_mu); while (!g_sv_want) pthread_cond_wait(&g_sv_cv, &g_sv_mu); g_sv_want = 0; pthread_mutex_unlock(&g_sv_mu);
        pthread_mutex_lock(&g_save_mu); save_now(); pthread_mutex_unlock(&g_save_mu);
    }
    return NULL;
}
// From the replay thread at each submission, and after a pipeline that took over 1 s on the frame path (a cold first 3D frame is one submission of a minute or more of
// pipelines, and a run stopped in it saved none of them, so every run started cold again: Ocarina of Time, 2026-11-08): a save is due DM_VK_PCACHE_SAVE_S seconds (default
// 20) after the last one when pipelines were made since; it runs on the saver thread. force 1 (the end of the run, the shader library check): now, on the caller's thread.
// force 2 (a pipeline that took over 1 s): due 3 s after the last save, on the saver thread. With the 20 s rule a slow one made in the last
// 20 s of a run was lost when the process was stopped or killed, and the next run made it again on the frame path: Ocarina of Time's compute pipeline 3d0d6d61bb9076e7,
// 3.1 s in run p-sys1 five seconds after its last save, 2.3 s again in the warm run after it (2026-11-08)
void vka_pso_save(int force) {
    if (!g_pc) return;
    uint64_t t = now_ns();
    if (force != 1) {
        uint64_t made = __atomic_load_n(&g_made, __ATOMIC_RELAXED);   // PEANUTS: below
        if (made == g_saved_at && !atomic_load(&g_pcl_due) && !atomic_load(&g_sw_dirty)) return;   // PEANUTS: g_pcl_due (the shader parts' cache has something to save), g_sw_dirty (Smoother next start)
        // PEANUTS: a large cache (over PC_BIG_MB at its last read or save) with fewer than PC_FEW new pipelines since the last save waits DM_VK_PCACHE_SAVE_BIG_S (150 s; 0
        // = no longer wait), or DM_VK_PCACHE_SAVE_S if longer. A save copies and writes the whole cache: Hogwarts Legacy's is 72 MB, and on a Galaxy S24 Ultra short of memory
        // each save of 2 or 3 new pipelines took 4.5 s and stopped the game for 2.8 s while the player walked through Hogsmeade (2026-11-24). A save of the shader parts' cache
        // alone (no new pipeline) and a small cache keep DM_VK_PCACHE_SAVE_S; the save at suspend (Home, another app) and at the end of the run stay forced, and a slow
        // pipeline is saved within seconds (force 2)
        enum { PC_FEW = 32, PC_BIG_MB = 32 };
        int s = force == 2 ? 3 : VKA_ENV("DM_VK_PCACHE_SAVE_S", 20); if (s < 1) s = 1;
        if (force != 2 && made != g_saved_at && made - g_saved_at < PC_FEW && __atomic_load_n(&g_pc_bytes, __ATOMIC_RELAXED) > (size_t)PC_BIG_MB << 20) {   // PEANUTS: above
            int big = VKA_ENV("DM_VK_PCACHE_SAVE_BIG_S", 150); if (big > s) s = big;
        }
        if (t - g_save_ns < (uint64_t)s * 1000000000ull) return;
        g_save_ns = t;
        if (g_sv_up) { pthread_mutex_lock(&g_sv_mu); g_sv_want = 1; pthread_cond_signal(&g_sv_cv); pthread_mutex_unlock(&g_sv_mu); return; }
    }
    g_save_ns = t;
    if (force == 1) atomic_store(&g_pcl_due, 1);   // PEANUTS: the shader parts' cache too
    pthread_mutex_lock(&g_save_mu); save_now(); pthread_mutex_unlock(&g_save_mu);
}
// PEANUTS: the Android front end calls this after the profile and pack are loaded, before entering guest code.
void vka_pso_prepare_launch(void) {
    atomic_store(&g_pp_busy, 1);   // PEANUTS: keep cw_main idle until pp_prepare (and vka_shader_drop_modules) finishes
    const char *enabled = getenv("DM_VK_PREWARM");
    int seed = dm_vk_prewarm_seed_len && VKA_ENV("DM_VK_PREWARM_SEED", 1);
    int sw = sw_on();   // PEANUTS: Smoother next start (learning on): a start without the profile's seed, and one on a driver that does not prewarm, waits too
    if ((seed || sw) && (!enabled || atoi(enabled) > 0) && !getenv("DM_GLSLC_CAPTURE")   // PEANUTS: sw
        && vka_init() && (!V.qcom_old || enabled || sw)) {   // PEANUTS: sw
        g_pw_startup = 1;
        pc_open();    // the workers use the same once too, so join only after it returns
        if (atomic_load(&g_pw_start_total) > 0) {
            if (g_sw_wait) sw_wait_hot(); else   // PEANUTS: the pipelines the runs before used only; the rest of the list goes on in the background
            for (int i = 0; i < g_pw_threads; i++) pthread_join(g_pw_workers[i], NULL);
            atomic_store(&g_pw_counting, 0);   // PEANUTS: what goes on in the background counts no more (pp_prepare's progress below is its own)
            vka_pso_save(1);
            VLOG("startup prewarm complete: %u keys processed before guest entry", (unsigned)atomic_load(&g_pw_processed));
        }
    }
    pp_prepare();   // PEANUTS: the shader parts of the profile's programs, before the game starts (below)
    pcl_fold();   // PEANUTS: then the in-game parts cache (below)
    atomic_store(&g_pp_busy, 0);   // PEANUTS
    atomic_store(&g_pw_start_total, 0);
}

// PEANUTS: the launcher's Play anyway on the Preparing shaders screen: what is prepared so far is kept, the rest is prepared at the next start
void nxhost_prewarm_skip(void) { atomic_store(&g_pp_skip, 1); vka_pwq_wake(&g_pw_quiesce); }

int64_t nxhost_prewarm_progress(void) {
    int total = atomic_load(&g_pw_start_total);
    return total <= 0 ? total : ((int64_t)total << 32) | (atomic_load(&g_sw_wait) ? atomic_load(&g_sw_hot_done) : atomic_load(&g_pw_processed));   // PEANUTS: g_sw_wait (Smoother next start)
}

void vka_gpl_line(char *out, size_t n);
void vka_pso_async_line(char *out, size_t n);
void vka_pso_prefetch_line(char *out, size_t n);   // PEANUTS
void mtl_pso_line(char *out, size_t n) {
    if (!n) return;
    int k = snprintf(out, n, "%llu graphics + %llu compute pipelines (%llu failed, %llu compute (program, layout) pairs not made for shared memory, %llu on the frame path), %llu set layouts, %.0f ms creating", (unsigned long long)g_ngfx, (unsigned long long)g_ncs,
                     (unsigned long long)g_nfail, (unsigned long long)g_ncs_over, (unsigned long long)g_frame_made, (unsigned long long)g_nlayouts, g_create_ms);
    if (V.gpl && k > 0 && (size_t)k + 3 < n) { memcpy(out + k, "; ", 3); vka_gpl_line(out + k + 2, n - (size_t)k - 2); }
    size_t o = strlen(out); char a[960]; vka_pso_async_line(a, sizeof a);   // PEANUTS: 960, was 200: the line was cut before the counts of the draws not skipped (vka_gfx_pipeline_now)
    if (a[0] && o + 2 < n) snprintf(out + o, n - o, "; %s", a);
    // PEANUTS: the prefetch and the frame path's links on a line of their own, when they changed (the line above is already cut by some callers)
    // PEANUTS: 1024, was 520: the misses by part and by list, the state fills (2026-12-06)
    { static char last[1024]; char b[1024]; vka_pso_prefetch_line(b, sizeof b); if (b[0] && strcmp(b, last)) { memcpy(last, b, sizeof last); VLOG("%s", b); } }
}

// The long-frame log's counters (hle_nvn.c): pipelines made on the frame path and the time it took, cumulative (it takes each frame's difference). Background and prewarm
// pipelines are not the frame's. Shader modules are made with the shader (vka_shader_make), not counted here
void mtl_create_stats(uint64_t *lib, uint64_t *pso) { pthread_mutex_lock(&g_mu); if (lib) *lib = 0; if (pso) *pso = g_frame_made; pthread_mutex_unlock(&g_mu); }
void mtl_create_ns(uint64_t *lib_ns, uint64_t *pso_ns) { pthread_mutex_lock(&g_mu); if (lib_ns) *lib_ns = 0; if (pso_ns) *pso_ns = g_create_ns; pthread_mutex_unlock(&g_mu); }
// "draws with a hybrid pipeline" of the [longframe] line: on Android, draws recorded with a fast-linked GPL pipeline (before its optimized one took its place); made = pipelines
// linked. (The Mac's hybrid pipelines are its pulling stand-ins; this stub returned 0 on Android until 2026-11-03, whatever GPL did)
static uint64_t g_nlinked_pub;
void mtl_hybrid_stats(uint64_t *draws, uint64_t *made, uint64_t *none) { if (draws) *draws = atomic_load(&g_hy_draws); if (made) *made = __atomic_load_n(&g_nlinked_pub, __ATOMIC_RELAXED); if (none) *none = 0; }
// Pipeline-side attribution for the [longframe] line (vka_extra.c): the saver's time, the frame path's waits for a prewarm thread making the same pipeline
void vka_pso_waits(uint64_t *save_ns, uint64_t *pw_wait_ns) { if (save_ns) *save_ns = atomic_load(&g_save_ns_total); if (pw_wait_ns) *pw_wait_ns = atomic_load(&g_pw_wait_ns); }

// ---------- Graphics pipelines ----------
// The map's value: the pipeline (VK_NULL_HANDLE = failed, its draws skipped), whether it is a fast-linked one, and whether a thread is still making it (busy: the frame path
// waits for that thread instead of making it a second time). p and linked change in place when the optimized pipeline replaces the linked one
typedef struct gval { VkPipeline p; uint8_t linked, busy, pw; pid_t tid; uint64_t swh; } gval;   // pw, tid: a prewarm thread is making it (busy), that thread (busy_wait); PEANUTS: swh, the list record it was made from (sw_used)
typedef struct { vka_shader *sh[VKA_NSTAGE]; VkPipelineLayout layout; vka_gkey k; } gkey_full;   // (sh[5], compute, stays NULL)
static kmap g_gfx = {.klen = sizeof(gkey_full)};
static pthread_cond_t g_busy_cv = PTHREAD_COND_INITIALIZER;
// The create info of a graphics pipeline, built in place (its members point at one another): the whole pipeline and each stage library take their parts from it
typedef struct {
    VkPipelineShaderStageCreateInfo ss[5]; uint32_t ns; VkPipelineShaderStageRequiredSubgroupSizeCreateInfo rsg[5];
    VkBool32 gl_true; uint32_t afunc; VkSpecializationMapEntry me, ae; VkSpecializationInfo spec, aspec;
    VkVertexInputBindingDescription vb[33]; VkVertexInputAttributeDescription va[32]; VkVertexInputBindingDivisorDescription vd[33];
    VkPipelineVertexInputDivisorStateCreateInfo vds; VkPipelineVertexInputStateCreateInfo vi; VkPipelineInputAssemblyStateCreateInfo ia; VkPipelineTessellationStateCreateInfo ts; VkPipelineTessellationDomainOriginStateCreateInfo tdo;   /* PEANUTS(upstream-candidate): tdo */
    VkPipelineViewportStateCreateInfo vp; VkPipelineRasterizationStateCreateInfo rs; VkPipelineMultisampleStateCreateInfo ms; VkPipelineDepthStencilStateCreateInfo ds;
    VkPipelineColorBlendAttachmentState cb[8]; VkPipelineColorBlendStateCreateInfo bs; VkDynamicState dyn[24]; VkPipelineDynamicStateCreateInfo dy;
    VkFormat cf[8]; VkPipelineRenderingCreateInfo ri; VkGraphicsPipelineCreateInfo ci; int tess, mesh;   // mesh: a task / mesh pipeline (pstate_fill)
    VkDescriptorSetLayout set0;   // the layout's set 0 (the library probe's independent-sets layout)
    vka_shader *sh[VKA_NSTAGE];
} pstate;

// A VkFormat's class for colour outputs: 1 UINT, 2 SINT, 0 the rest (float, normalized, scaled)
static int vkf_int_class(uint32_t f) {
    static const uint16_t u[] = {13, 20, 27, 34, 41, 48, 55, 62, 68, 74, 81, 88, 95, 98, 101, 104, 107, 110, 113, 116, 119};
    for (size_t i = 0; i < sizeof u / sizeof *u; i++) { if (f == u[i]) return 1; if (f == u[i] + 1u) return 2; }
    return 0;
}
// VKA_FS_RETYPE: the pixel shader's float outputs (fout_types) that it writes (fout_mask) into UINT / SINT attachments of the key: retyped in its module (vka_shader_fout_module)
static void fout_masks(const vka_shader *fs, const vka_gkey *k, uint32_t *um, uint32_t *sm) {
    *um = *sm = 0;
    for (uint32_t i = 0; i < k->ncolor && i < 8; i++) {
        int c = vkf_int_class(k->cfmt[i]);
        if (c && (fs->e->fout_mask >> i & 1) && (fs->e->fout_types >> (2 * i) & 3) == DMSH_VK_TYPE_FLOAT) { if (c == 1) *um |= 1u << i; else *sm |= 1u << i; }
    }
}
// 0 = a stage's module is missing (logged by vka_shader_module)
static int pstate_fill(pstate *P, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k) {
    memset(P, 0, sizeof *P);
    memcpy(P->sh, sh, sizeof P->sh);
    // Stages: vertex, tess control, tess evaluation, geometry, fragment; the GL depth constant on the last of the first four. A mesh pipeline (NVN2 task and mesh programs,
    // nvnCommandBufferDrawMeshTasks): task (optional), mesh, fragment, the GL depth constant on the mesh stage; it has no vertex input or input assembly state
    static const int ovtx[5] = {0, 3, 4, 2, 1}, omesh[5] = {6, 7, 1, -1, -1};
    const int mesh = sh[7] != NULL, *order = mesh ? omesh : ovtx, nord = mesh ? 3 : 5;
    int last_pre = -1;
    for (int i = 0; i < nord - 1; i++) if (sh[order[i]]) last_pre = order[i];
    P->gl_true = VK_TRUE; P->me = (VkSpecializationMapEntry){DMSH_VK_SPEC_GL_DEPTH, 0, sizeof(VkBool32)}; P->spec = (VkSpecializationInfo){1, &P->me, sizeof P->gl_true, &P->gl_true};
    P->afunc = k->alpha_func; P->ae = (VkSpecializationMapEntry){DMSH_VK_SPEC_ALPHA_FUNC, 0, sizeof(uint32_t)};   // the alpha test's function on an F_ALPHA_TEST pixel shader
    P->aspec = (VkSpecializationInfo){1, &P->ae, sizeof P->afunc, &P->afunc};
    for (int i = 0; i < nord; i++) {
        vka_shader *s = sh[order[i]]; if (!s) continue;
        int fs = order[i] == 1, gl = k->gl_depth && order[i] == last_pre && (s->e->flags & DMSH_VK_F_GL_DEPTH);
        uint32_t fu = 0, fsm = 0; if (fs && k->fs_variant == VKA_FS_RETYPE) fout_masks(s, k, &fu, &fsm);
        int variant = fs ? k->fs_variant : DMSH_VK_MOD_BASE; // PEANUTS (PR #164)
        if (fs && variant == DMSH_VK_MOD_UINT_MIXED && k->samples <= 1 && s->key == UINT64_C(0x8094803e3085cb63) &&
            V.driver_id == VK_DRIVER_ID_MESA_TURNIP && strstr(V.props.deviceName, "Adreno (TM) 740"))
            variant = VKA_MOD_TERRAIN_NORMAL;
        VkShaderModule mod = order[i] == 0 && (k->vin_u | k->vin_s) ? vka_shader_vin_module(s, k->vin_u, k->vin_s) : order[i] == 2 && k->gs_fx ? vka_shader_gs_module(s)
                           : fs && k->fs_variant == VKA_FS_RETYPE ? (fu | fsm ? vka_shader_fout_module(s, fu, fsm) : vka_shader_module(s, DMSH_VK_MOD_BASE))
                           : vka_shader_module(s, variant); // PEANUTS (PR #164)
        if (!mod && order[i] == 2 && k->gs_fx) mod = vka_shader_module(s, DMSH_VK_MOD_BASE);   // no module with the claim (logged): the shader as it is
        if (mod && order[i] == 2 && sh[1]) {   // the pixel shader's inputs the geometry shader does not write, added (vka_shader_gs_link_module); none: the module above
            VkShaderModule lm = vka_shader_gs_link_module(s, sh[0], sh[1], k->gs_fx && mod == vka_shader_gs_module(s));
            if (lm) mod = lm;
        }
        if (!mod) return 0;
        // A task or mesh module that reads its subgroup lanes, with its specialization constants folded in instead of VkSpecializationInfo (vka_shader_spec_module)
        VkShaderModule frz = order[i] >= 6 ? vka_shader_spec_module(s, gl) : VK_NULL_HANDLE;
        if (frz) mod = frz;
        // Float textures and images bound to integer texture views (vka_draw.c tex_masks): the module above with them retyped (vka_shader_tex_module); not with the geometry claim
        int rg = vka_shader_tex_range(s);
        if (rg >= 0 && rg < 5 && (k->tex_u[rg] | k->tex_s[rg])) {
            vka_texmod_key tk = {fs ? (k->fs_variant == VKA_FS_RETYPE ? DMSH_VK_MOD_BASE : k->fs_variant) : DMSH_VK_MOD_BASE, order[i] == 0 ? k->vin_u : 0, order[i] == 0 ? k->vin_s : 0,
                                 fu, fsm, frz ? gl : -1, k->tex_u[rg], k->tex_s[rg]};
            VkShaderModule t = order[i] == 2 && k->gs_fx ? VK_NULL_HANDLE : vka_shader_tex_module(s, &tk);
            if (t) mod = t;
            else VRED_ONCE("%016llx: a stage module with its textures retyped was not made: its integer texture views are read as floats", (unsigned long long)s->key);
        }
        // A pixel module that reports its pool reads was given early depth tests where they give the late ones' result; alpha to coverage, or its alpha test on, takes the
        // twin without them (vka_shader.c "Texture pool reads")
        if (fs) mod = vka_shader_pfb_pick(mod, k->a2c, k->alpha_func);
        uint32_t n = P->ns++;
        P->ss[n] = (VkPipelineShaderStageCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = (VkShaderStageFlagBits)stage_bit(s->e->stage), .module = mod, .pName = "main",
                                                    .pSpecializationInfo = frz ? NULL : gl ? &P->spec : fs && P->afunc && (s->e->flags & DMSH_VK_F_ALPHA_TEST) ? &P->aspec : NULL};
        uint32_t pin = (s->e->flags & DMSH_VK_F_SUBGROUP) ? vka_shader_sg_pin(s->e->stage) : 0;   // subgroup shaders of a stage whose size the device varies: pinned to the library's (vka_shader_sg_pin)
        if (pin) { P->rsg[n] = (VkPipelineShaderStageRequiredSubgroupSizeCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO, .requiredSubgroupSize = pin};
                   P->ss[n].pNext = &P->rsg[n]; }
    }
    uint32_t nvb = 0, nva = 0, nvd = 0;
    if (k->vin_static) {
        for (uint32_t i = 0; i < 32; i++) if (k->va[i].used) P->va[nva++] = (VkVertexInputAttributeDescription){i, k->va[i].binding, (VkFormat)k->va[i].fmt, k->va[i].offset};
        for (uint32_t i = 0; i < 33; i++) if (k->vb[i].used) {
            P->vb[nvb++] = (VkVertexInputBindingDescription){i, k->vb[i].stride, k->vb[i].divisor ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX};
            if (k->vb[i].divisor > 1) P->vd[nvd++] = (VkVertexInputBindingDivisorDescription){i, k->vb[i].divisor};
        }
    }
    P->vds = (VkPipelineVertexInputDivisorStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO, .vertexBindingDivisorCount = nvd, .pVertexBindingDivisors = P->vd};
    P->vi = (VkPipelineVertexInputStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, .pNext = nvd ? &P->vds : NULL, .vertexBindingDescriptionCount = nvb, .pVertexBindingDescriptions = P->vb,
                                                   .vertexAttributeDescriptionCount = nva, .pVertexAttributeDescriptions = P->va};
    P->ia = (VkPipelineInputAssemblyStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = (VkPrimitiveTopology)k->topo};
    // PEANUTS(upstream-candidate): the translated domain shaders take OpenGL's tessellation coordinates (Ryujinx's Vulkan backend draws them with a lower-left domain
    // origin): with Vulkan's default, upper-left, the vertex order the module declares (the control section's, vk_android_build.py tess_modes_set) comes out reversed
    P->tdo = (VkPipelineTessellationDomainOriginStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_DOMAIN_ORIGIN_STATE_CREATE_INFO, .domainOrigin = VK_TESSELLATION_DOMAIN_ORIGIN_LOWER_LEFT};
    P->ts = (VkPipelineTessellationStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO, .pNext = &P->tdo, .patchControlPoints = k->patch_cp ? k->patch_cp : 3};   // PEANUTS(upstream-candidate): the game's patch size (OP_PATCH_SIZE, vka_gkey.patch_cp)
    P->vp = (VkPipelineViewportStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1};   // one viewport, as nvn_mtl.m draws
    P->rs = (VkPipelineRasterizationStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .depthClampEnable = k->depth_clamp && V.depth_clamp,
        .polygonMode = (VkPolygonMode)k->poly_mode, .lineWidth = 1.0f};
    P->ms = (VkPipelineMultisampleStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = (VkSampleCountFlagBits)(k->samples ? k->samples : 1), .alphaToCoverageEnable = k->a2c};
    P->ds = (VkPipelineDepthStencilStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, .maxDepthBounds = 1.0f};
    for (int i = 0; i < k->ncolor; i++)
        P->cb[i] = (VkPipelineColorBlendAttachmentState){k->att[i].en, (VkBlendFactor)k->att[i].src, (VkBlendFactor)k->att[i].dst, (VkBlendOp)k->att[i].op,
                                                          (VkBlendFactor)k->att[i].srca, (VkBlendFactor)k->att[i].dsta, (VkBlendOp)k->att[i].opa, k->att[i].mask};
    // PEANUTS: DM_VK_DEPTH_ONLY_BLEND (vka_zonly.h): on Qualcomm's own driver before 512.800 (V.qcom_old) a draw that writes no colour channel gets wrong pixel shader
    // inputs, so its fixed-point targets the pixel shader writes are written through blend ZERO, ONE (unchanged; not with a logic op, which would replace them). Read at
    // pipeline creation: restart. The edited P->cb is what gpl_link keys the fragment output library on (fokey), so pipelines that differ only in it do not share one
    if (sh[1] && k->ncolor && !k->logic_en && VKA_ENV("DM_VK_DEPTH_ONLY_BLEND", V.qcom_old)) {
        uint8_t m[8]; int written = 0;
        for (int i = 0; i < k->ncolor && i < 8; i++) { m[i] = k->att[i].mask; written |= m[i]; }
        if (!written) {   // (the format query only for a pipeline that writes no colour, and only for the targets the rule could take)
            const dmsh_vk_entry *fe = sh[1]->e;   // the outputs it writes, of the float class only (vka_zonly_float_outs: the draw masks the others to 0)
            uint32_t bl = 0, fo = fe->fout_mask & vka_zonly_float_outs(fe->fout_types, k->fs_variant == DMSH_VK_MOD_UINT_MIXED ? fe->uint_mask : 0, k->fs_variant == DMSH_VK_MOD_UINT);
            for (int i = 0; i < k->ncolor && i < 8; i++) {
                if (!k->cfmt[i] || !(fo >> i & 1) || !vka_zonly_fixed(k->cfmt[i])) continue;
                VkFormatProperties fp = {0}; vk.vkGetPhysicalDeviceFormatProperties(V.pd, (VkFormat)k->cfmt[i], &fp);
                if (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT) bl |= 1u << i;
            }
            uint32_t w = vka_zonly_targets(k->ncolor, k->cfmt, m, fo, bl);
            for (int i = 0; i < k->ncolor && i < 8; i++) if (w >> i & 1)
                P->cb[i] = (VkPipelineColorBlendAttachmentState){VK_TRUE, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, 0xf};
            static _Atomic int nw, nn;
            if (w && atomic_fetch_add(&nw, 1) < 4) VLOG("depth-only blend: pixel shader %016llx writes no colour: targets %#x written through blend ZERO, ONE (DM_VK_DEPTH_ONLY_BLEND)", (unsigned long long)sh[1]->key, w);
            else if (!w && atomic_fetch_add(&nn, 1) < 4) VLOG("depth-only blend: pixel shader %016llx writes no colour and has no fixed-point target it writes: drawn as asked", (unsigned long long)sh[1]->key);
        }
    }
    P->bs = (VkPipelineColorBlendStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .logicOpEnable = k->logic_en, .logicOp = (VkLogicOp)k->logic_op, .attachmentCount = k->ncolor, .pAttachments = P->cb};
    static const VkDynamicState base[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE,
        VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE,
        VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, VK_DYNAMIC_STATE_STENCIL_OP, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE,
        VK_DYNAMIC_STATE_DEPTH_BIAS, VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE, VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE, VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE, VK_DYNAMIC_STATE_BLEND_CONSTANTS,
        VK_DYNAMIC_STATE_LINE_WIDTH};
    uint32_t nd = 0;
    for (size_t i = 0; i < sizeof base / sizeof *base; i++)   // (a mesh pipeline may not name the primitive topology or restart: it has no input assembly)
        if (!mesh || (base[i] != VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY && base[i] != VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE)) P->dyn[nd++] = base[i];
    if (!k->vin_static && !mesh) P->dyn[nd++] = VK_DYNAMIC_STATE_VERTEX_INPUT_EXT;
    if (V.fb_loop) P->dyn[nd++] = VK_DYNAMIC_STATE_ATTACHMENT_FEEDBACK_LOOP_ENABLE_EXT;   // PEANUTS: set at each draw (vka_draw.c: a draw sampling its own attachment)
    P->dy = (VkPipelineDynamicStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = nd, .pDynamicStates = P->dyn};
    for (int i = 0; i < k->ncolor; i++) P->cf[i] = (VkFormat)k->cfmt[i];
    P->ri = (VkPipelineRenderingCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = k->ncolor, .pColorAttachmentFormats = P->cf,
                                            .depthAttachmentFormat = (VkFormat)k->dfmt, .stencilAttachmentFormat = (VkFormat)k->sfmt};
    P->tess = !mesh && (sh[3] || sh[4]); P->mesh = mesh;
    P->ci = (VkGraphicsPipelineCreateInfo){VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = vka_classic_rp() ? P->ri.pNext : &P->ri, .stageCount = P->ns, .pStages = P->ss, .pVertexInputState = mesh ? NULL : &P->vi,
        .pInputAssemblyState = mesh ? NULL : &P->ia,
        .pTessellationState = P->tess ? &P->ts : NULL, .pViewportState = &P->vp, .pRasterizationState = &P->rs, .pMultisampleState = &P->ms, .pDepthStencilState = &P->ds, .pColorBlendState = &P->bs,
        .pDynamicState = &P->dy, .layout = lay->layout};
    if (vka_classic_rp()) { P->ci.renderPass = vka_rp_compat(P->cf, k->ncolor, (VkFormat)k->dfmt, (VkFormat)k->sfmt, k->samples); P->ci.subpass = 0; }   // DM_VK_CLASSIC_RP
    P->set0 = lay->set0;
    return 1;
}
static const char *stage_name(VkShaderStageFlagBits b) { return b == VK_SHADER_STAGE_VERTEX_BIT ? "vertex" : b == VK_SHADER_STAGE_FRAGMENT_BIT ? "fragment" : b == VK_SHADER_STAGE_GEOMETRY_BIT ? "geometry"
                                                              : b == VK_SHADER_STAGE_TASK_BIT_EXT ? "task" : b == VK_SHADER_STAGE_MESH_BIT_EXT ? "mesh" : "tessellation"; }
// Pipelines being made now (whole pipelines, any thread): the watchdog's dump names them (vka_pso_wait_dump), so a stop inside the driver's compiler says which shaders
// (a frame-pointer backtrace ends in the stripped driver). Slots are claimed with a compare-and-swap; a build that finds none full is simply not listed
enum { NBUILD = 16 };
static struct { _Atomic pid_t tid; _Atomic uint64_t t0, vs, fs; const char *_Atomic what; } g_build[NBUILD];
static void vka_pso_wait_dump(void) {
    uint64_t t = now_ns(); int n = 0;
    for (int i = 0; i < NBUILD; i++) { pid_t id = atomic_load(&g_build[i].tid); if (!id) continue; n++;
        fprintf(stderr, "[dm] [vk] %s being made by thread %d for %.1f s: shaders %016llx %016llx\n", atomic_load(&g_build[i].what), (int)id, (t - atomic_load(&g_build[i].t0)) / 1e9,
                (unsigned long long)atomic_load(&g_build[i].vs), (unsigned long long)atomic_load(&g_build[i].fs)); }
    if (!n) fprintf(stderr, "[dm] [vk] no pipeline being made\n");
}
void crash_set_wait_dump(void (*fn)(void));
static void build_reg(void) { crash_set_wait_dump(vka_pso_wait_dump); }
static int build_begin(const char *what, uint64_t vs, uint64_t fs) {
    static pthread_once_t o = PTHREAD_ONCE_INIT; pthread_once(&o, build_reg);
    for (int i = 0; i < NBUILD; i++) { pid_t z = 0; if (atomic_compare_exchange_strong(&g_build[i].tid, &z, -1)) {
        atomic_store(&g_build[i].what, what); atomic_store(&g_build[i].vs, vs); atomic_store(&g_build[i].fs, fs); atomic_store(&g_build[i].t0, now_ns()); atomic_store(&g_build[i].tid, gettid()); return i; } }
    return -1;
}
// Shaders (pre-rasterization or compute keys) whose build took a second (VKPG_HEAVY_MS) or more on this driver, kept beside its pipeline cache (<cache file>.heavy, a hex key
// a line, appended as they are found). Turnip compiles some of them again every run, cache hit or not (Ocarina of Time: vertex b1f06157308e3b22 8.6-18 s in each of four
// runs), and prewarm threads that start them in the same second all pass the age check of pw_heavy_hold: three at once took 58,619 maps of 65,530. A known one is held
// from its start
enum { NHEAVY = 1024 };
static uint64_t g_heavy[NHEAVY]; static _Atomic int g_heavy_n; static char g_heavy_path[1100]; static pthread_mutex_t g_heavy_mu = PTHREAD_MUTEX_INITIALIZER;
static int heavy_has(uint64_t k) { int n = atomic_load(&g_heavy_n); for (int i = 0; i < n; i++) if (g_heavy[i] == k) return 1; return 0; }
static void heavy_add(uint64_t k, int save) {
    pthread_mutex_lock(&g_heavy_mu);
    int n = atomic_load(&g_heavy_n);
    if (k && n < NHEAVY && !heavy_has(k)) {
        g_heavy[n] = k; atomic_store(&g_heavy_n, n + 1);
        if (!g_heavy_path[0] && g_pc_path[0]) snprintf(g_heavy_path, sizeof g_heavy_path, "%s.heavy", g_pc_path);
        FILE *f = save && g_heavy_path[0] ? fopen(g_heavy_path, "a") : NULL;
        if (f) { fprintf(f, "%016llx\n", (unsigned long long)k); fclose(f); }
    }
    pthread_mutex_unlock(&g_heavy_mu);
}
static void heavy_load(void) {
    static _Atomic int once; if (!g_pc_path[0] || atomic_exchange(&once, 1)) return;   // PEANUTS: once (pw_start and cw_main)
    pthread_mutex_lock(&g_heavy_mu); snprintf(g_heavy_path, sizeof g_heavy_path, "%s.heavy", g_pc_path); pthread_mutex_unlock(&g_heavy_mu);
    FILE *f = fopen(g_heavy_path, "r"); if (!f) return;
    char ln[64]; while (fgets(ln, sizeof ln, f)) { uint64_t k = strtoull(ln, NULL, 16); if (k) heavy_add(k, 0); }
    fclose(f);
    VLOG("long compiles: %d shaders of earlier runs on this driver (%s): prewarm makes them one at a time (VKPG_HEAVY_MS)", atomic_load(&g_heavy_n), g_heavy_path);
}
static void build_end(int i) {
    if (i < 0) return;
    uint64_t vs = atomic_load(&g_build[i].vs), fs = atomic_load(&g_build[i].fs), age = now_ns() - atomic_load(&g_build[i].t0);
    const char *what = atomic_load(&g_build[i].what);
    atomic_store(&g_build[i].tid, 0);
    int ms = VKPG_HEAVY_MS;
    uint64_t k = vs ? vs : fs;
    if (k && ms > 0 && age >= (uint64_t)ms * 1000000ull && !heavy_has(k)) {
        heavy_add(k, 1);
        VLOG("long compile: %s of shader %016llx took %.1f s: remembered (%s), compiles hold for such shaders", what, (unsigned long long)k, age / 1e9, g_heavy_path[0] ? g_heavy_path : "this run only");
    }
}
// The same list in the log, with each thread's name (the memory maps thread's histogram, vka_mem.c maps_hist_log, DM_VK_MAPS_HIST): which compiles run while the maps
// outside the guest block climb
void vka_pso_builds_log(void) {
    uint64_t t = now_ns(); int n = 0;
    for (int i = 0; i < NBUILD; i++) {
        pid_t id = atomic_load(&g_build[i].tid); if (id <= 0) continue;
        char path[64], comm[32] = "?"; snprintf(path, sizeof path, "/proc/self/task/%d/comm", (int)id);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) { ssize_t k = read(fd, comm, sizeof comm - 1); close(fd); if (k > 0) { comm[k] = 0; if (comm[k - 1] == '\n') comm[k - 1] = 0; } }
        VLOG("  being made now: %s by thread %d '%s' for %.1f s (shaders %016llx %016llx)", atomic_load(&g_build[i].what), (int)id, comm,
             (t - atomic_load(&g_build[i].t0)) / 1e9, (unsigned long long)atomic_load(&g_build[i].vs), (unsigned long long)atomic_load(&g_build[i].fs));
        n++;
    }
    if (!n) VLOG("  being made now: no pipeline");
}
// The whole pipeline (optimized), with creation feedback (core in 1.3) for the line of a slow one: whether the pipeline cache had it and each stage's share. how: NULL = on the
// frame path (counted as the frame's), else where it was made (" in the background", " (prewarm)")
static VkPipeline full_pipeline(pstate *P, vka_shader *const sh[VKA_NSTAGE], const char *how) {
    VkPipelineCreationFeedback fb_all = {0}, fb_st[5]; memset(fb_st, 0, sizeof fb_st);
    VkPipelineCreationFeedbackCreateInfo fbi = {VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO, .pNext = P->ci.pNext, .pPipelineCreationFeedback = &fb_all,
                                                .pipelineStageCreationFeedbackCount = P->ns, .pPipelineStageCreationFeedbacks = fb_st};
    P->ci.pNext = &fbi;
    uint64_t t0 = now_ns();
    VkPipeline p = VK_NULL_HANDLE;
    const vka_shader *pre0 = P->mesh ? sh[7] : sh[0];
    int bslot = build_begin("whole graphics pipeline", pre0 ? pre0->key : 0, sh[1] ? sh[1]->key : 0);
    VkResult r = vk.vkCreateGraphicsPipelines(V.dev, g_pc, 1, &P->ci, NULL, &p);
    build_end(bslot);
    P->ci.pNext = fbi.pNext;
    uint64_t dns = now_ns() - t0; double ms_ = dns / 1e6;
    pthread_mutex_lock(&g_mu);
    if (r) { p = VK_NULL_HANDLE; g_nfail++; } else { g_ngfx++; g_made++; if (!how) g_frame_made++; }
    g_create_ms += ms_; if (!how) g_create_ns += dns;   // made in the background or by prewarm: not the frame's time
    pthread_mutex_unlock(&g_mu);
    if (!how && !r && ms_ > 1000) vka_pso_save(2);   // a slow one on the frame path: saved within seconds, not at the next submission (see vka_pso_save)
    const vka_shader *pre = P->mesh ? sh[7] : sh[0];   // the vertex shader, or a mesh pipeline's mesh shader
    if (r) {   // every stage named: a geometry or tessellation shader in the pipeline is as likely to be the one the driver's compiler refused (DKB's terrain pipeline, 2026-11-07)
        static _Atomic int n;
        if (atomic_fetch_add(&n, 1) < 16) {
            char mid[96]; size_t o = 0; mid[0] = 0;
            if (!P->mesh && sh[3]) o += (size_t)snprintf(mid + o, sizeof mid - o, " tess control %016llx", (unsigned long long)sh[3]->key);
            if (!P->mesh && sh[4] && o < sizeof mid) o += (size_t)snprintf(mid + o, sizeof mid - o, " tess evaluation %016llx", (unsigned long long)sh[4]->key);
            if (!P->mesh && sh[2] && o < sizeof mid) o += (size_t)snprintf(mid + o, sizeof mid - o, " geometry %016llx", (unsigned long long)sh[2]->key);
            VRED("graphics pipeline (%s %016llx%s fragment %016llx, %u colour targets, topology %u): %d; its draws are skipped", P->mesh ? "mesh" : "vertex",
                 pre ? (unsigned long long)pre->key : 0ull, mid, sh[1] ? (unsigned long long)sh[1]->key : 0ull, P->ri.colorAttachmentCount, P->mesh ? 0u : P->ia.topology, r);
        }
    }
    else if (P->mesh) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 32) VLOG("mesh pipeline: task %016llx mesh %016llx fragment %016llx, %.1f ms%s", sh[6] ? (unsigned long long)sh[6]->key : 0ull,
                                                                                      (unsigned long long)sh[7]->key, sh[1] ? (unsigned long long)sh[1]->key : 0ull, ms_, how ? how : ""); }
    else if (ms_ > 50) {
        static _Atomic int n;
        if (atomic_fetch_add(&n, 1) < 200) {
            char st[160]; size_t o = 0; st[0] = 0;
            for (uint32_t i = 0; i < P->ns && o < sizeof st; i++)
                o += (size_t)snprintf(st + o, sizeof st - o, "%s%s %.0f ms%s", i ? ", " : "", stage_name(P->ss[i].stage), (fb_st[i].flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT) ? fb_st[i].duration / 1e6 : -1.0,
                                      (fb_st[i].flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT) ? " (cached)" : "");
            VLOG("graphics pipeline (%s %016llx fragment %016llx) took %.0f ms%s (pipeline cache %s; %s)", P->mesh ? "mesh" : "vertex", pre ? (unsigned long long)pre->key : 0ull, sh[1] ? (unsigned long long)sh[1]->key : 0ull, ms_, how ? how : "",
                 !(fb_all.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT) ? "?" : (fb_all.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT) ? "hit" : "miss", st[0] ? st : "no stage times");
        }
    }
    return p;
}

// ---------- Graphics pipeline libraries (VK_EXT_graphics_pipeline_library, V.gpl) ----------
// Making a pipeline the cache lacks took 60-160 ms on the Adreno 840's own driver (500 ms at the phone's 1 GHz thermal cap), on the replay thread in the middle of a frame:
// the frame's GPU work waited for the rest of its recording, and the game's frame-rate controller, which times frame start to GPU end, dropped to 20 fps for a moment.
// With libraries the pipeline is linked without optimization from four parts, each kept by its own key: vertex input, the pre-rasterization shaders, the fragment shader
// and the fragment output. Parts recur far more than whole pipelines (a fragment shader with many vertex shaders, the same targets and blending), so a miss usually compiles
// one stage, or none. The optimized whole pipeline is then made on a background thread (into the pipeline cache) and takes the linked one's place in the map; draws recorded
// before that keep the linked one, which stays alive with the process like every pipeline here.
// Found 2026-11-03 (stutter-agent cold2gpl / cold3gpl / gpl-2335 logs): Qualcomm's Adreno 840 driver (build 718a07726a) refused EVERY pre-rasterization library with
// VK_ERROR_UNKNOWN (-13), 0 made in any run: no pipeline was ever linked, each miss paid a vertex-input library, a refused library and then the whole pipeline on the frame
// path (cold3gpl 70 ms a pipeline against 59 without GPL). The first refusal now runs a probe (pre_probe): the same library made with one thing changed at a time, each
// result logged; a change that makes it is adopted for the run (g_pre_adapt), and with none, GPL turns itself off after DM_VK_GPL_GIVEUP refusals (default 3) with no
// pre-rasterization library made, so a miss costs the whole pipeline only
enum { L_VI, L_PRE, L_FS, L_FO, L_PREFS, NLIB };
typedef struct { uint8_t topo; uint32_t vin_static; uint8_t va[sizeof(((vka_gkey *)0)->va)], vb[sizeof(((vka_gkey *)0)->vb)]; } vikey;
// rp: with classic render passes (DM_VK_CLASSIC_RP) the shader parts are made against the pipeline's render pass (vka_rp_compat), which must be the same for every part
// of one link; the fragment output's key holds the formats and samples that pick it
typedef struct { VkShaderModule mod[4]; VkShaderStageFlagBits stage[4]; uint32_t pin[4]; uint8_t gl[4]; VkPipelineLayout layout; VkRenderPass rp; uint8_t depth_clamp, poly_mode, tess, vin_static; } prekey;
typedef struct { VkShaderModule mod; uint32_t pin, afunc; VkPipelineLayout layout; VkRenderPass rp; uint8_t samples, a2c, vin_static; } fskey;
typedef struct { uint32_t cfmt[8], dfmt, sfmt; uint8_t ncolor, samples, a2c, logic_en, logic_op, vin_static, att[8][8]; } fokey;
typedef struct { prekey pre; fskey fs; } prefskey;
static kmap g_lib[NLIB] = {{.klen = sizeof(vikey)}, {.klen = sizeof(prekey)}, {.klen = sizeof(fskey)}, {.klen = sizeof(fokey)}, {.klen = sizeof(prefskey)}};
static uint64_t g_nlib[NLIB], g_nlinked, g_nopt; static double g_lib_ms, g_link_ms;
static const char *const g_lib_name[NLIB] = {"vertex input", "pre-rasterization", "fragment shader", "fragment output", "pre-rasterization + fragment shader"};
enum { A_NOCACHE = 1, A_RETAIN = 2, A_NORI = 4, A_COMBINED = 8 };
static unsigned g_pre_adapt; static int g_pre_probed, g_pre_refused; static _Atomic int g_gpl_off;
// With classic render passes (DM_VK_CLASSIC_RP) too: until 2026-11-11 they turned the libraries off, so every pipeline the cache lacked was made whole and optimized, and
// the asynchronous threads (DM_VK_PSO_ASYNC), meant to link, compiled whole pipelines instead (Turnip on the Adreno 840: 0.2-3.8 s each in Ocarina of Time's market,
// a backlog of 431 that drained for minutes). The libraries take the pipeline's render pass instead (gpl_link)
static int gpl_on(void) { return V.gpl && !atomic_load(&g_gpl_off); }
// A library's map value: the library, LIB_REFUSED (the driver refused it: the whole pipeline is made instead) or LIB_BUSY (a thread is making it). Several threads link
// (the replay thread, the DM_VK_PSO_ASYNC threads) and often miss the same part at once (one fragment shader under many vertex shaders): the first claims the key with
// LIB_BUSY and makes it, the others wait for it on g_lib_cv instead of compiling it again (each copy a slow compile, a second map entry and a leaked library). A thread
// holds at most one claim and gives it up before it asks for its next part, so the waits cannot form a cycle
#define LIB_REFUSED ((void *)(uintptr_t)1)
#define LIB_BUSY ((void *)(uintptr_t)2)
static pthread_cond_t g_lib_cv = PTHREAD_COND_INITIALIZER;
// PEANUTS begin: how: LM_MAKE as before; LM_FETCH (the frame path, gfx_obtain): from the maps or the driver's cache only (FAIL_ON_PIPELINE_COMPILE_REQUIRED), never a
// compile and never a wait for another thread's: VK_NULL_HANDLE then, the entry left free; LM_DISCARD (the preparing step and the prefetch, prog_parts): compiled
// into the driver's cache and destroyed, the maps untouched (a game has tens of thousands of shader parts and draws with a few hundred). The shader parts go into
// their own cache (g_pcl, pcl_open), saved apart from the pipelines' cache (pcl_save: every 30 s of the preparing step and at its end, then when the background thread has caught up)
enum { LM_MAKE, LM_FETCH, LM_DISCARD };
static VkPipelineCache g_pcl; static _Atomic uint64_t g_pcl_made, g_ft_n, g_ft_miss, g_ft_ns, g_ft_max_ns;
static _Atomic uint64_t g_ft_pre_miss, g_ft_fs_miss;   // PEANUTS: the fetches that missed by part: pre-rasterization (or both in one library), fragment shader (its pre-rasterization part found)
#define GPL_YES ((VkPipeline)(uintptr_t)1)
// PEANUTS: the in-game parts cache. Once the game runs (pcl_ingame, after the preparing step) the main parts cache is only read: a part it holds is made from it
// (FAIL_ON_PIPELINE_COMPILE_REQUIRED, no compile, nothing added), any other part compiles into g_pcl_dt, a small cache saved alone (<parts>.delta). A save copied
// and wrote the whole main cache while the game ran: Tears of the Kingdom's 418 MB seven times in seven minutes, and a frame-path fetch waited 78-129 ms behind
// the copy (vkGetPipelineCacheData holds the driver's cache). The next start merges the delta into the main cache before the game (pcl_open, pcl_fold)
static VkPipelineCache g_pcl_dt; static _Atomic int g_pcl_ig;
static VkResult parts_create(VkPipelineCache pc, const VkGraphicsPipelineCreateInfo *ci, VkPipeline *p) {
    if (!pc || pc != g_pcl || !atomic_load_explicit(&g_pcl_ig, memory_order_acquire)) return vk.vkCreateGraphicsPipelines(V.dev, pc, 1, ci, NULL, p);
    VkGraphicsPipelineCreateInfo c = *ci; c.flags |= VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
    VkResult r = vk.vkCreateGraphicsPipelines(V.dev, g_pcl, 1, &c, NULL, p);
    if (r != VK_PIPELINE_COMPILE_REQUIRED) return r;   // (made from the main cache, or refused)
    *p = VK_NULL_HANDLE;
    return vk.vkCreateGraphicsPipelines(V.dev, g_pcl_dt, 1, ci, NULL, p);   // (a fetch keeps its FAIL flag: from the delta or not at all)
}
// PEANUTS end
static VkPipeline lib_make(int kind, const void *key, size_t klen, VkGraphicsPipelineCreateInfo *ci, VkGraphicsPipelineLibraryFlagsEXT part, int *refused, uint64_t vs, uint64_t fs, int how) {   // PEANUTS: how
    uint64_t h = fnv(key, klen, 1469598103934665603ull);
    int shp = kind == L_PRE || kind == L_PREFS;
    // PEANUTS begin
    VkPipelineCache pc = (shp || kind == L_FS) && g_pcl ? g_pcl : g_pc;
    if (how == LM_DISCARD) {
        VkGraphicsPipelineLibraryCreateInfoEXT li = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT, .pNext = shp && (g_pre_adapt & A_NORI) ? NULL : ci->pNext, .flags = part};
        ci->pNext = &li; ci->flags |= VK_PIPELINE_CREATE_LIBRARY_BIT_KHR | (g_pre_adapt & A_RETAIN ? VK_PIPELINE_CREATE_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT : 0);
        VkPipeline p = VK_NULL_HANDLE; VkResult r = parts_create(pc, ci, &p);   // PEANUTS: parts_create (the in-game cache)
        ci->pNext = li.pNext;
        if (!r && p) { vk.vkDestroyPipeline(V.dev, p, NULL); atomic_fetch_add(&g_pcl_made, 1); return GPL_YES; }
        return VK_NULL_HANDLE;
    }
    pthread_mutex_lock(&g_mu);
    void *hit; void **sl;
    for (;;) {   // (looked up again after a wait: an adaptation may have emptied the map meanwhile)
        sl = km_slot(&g_lib[kind], key, h); hit = sl ? *sl : NULL;
        if (hit != LIB_BUSY) break;
        if (how == LM_FETCH) { pthread_mutex_unlock(&g_mu); return VK_NULL_HANDLE; }
        pthread_cond_wait(&g_lib_cv, &g_mu);
    }
    if (!hit) { if (sl) *sl = LIB_BUSY; else km_put(&g_lib[kind], key, h, LIB_BUSY); }   // (an entry a fetch left free is taken again)
    pthread_mutex_unlock(&g_mu);
    if (hit) return hit == LIB_REFUSED ? VK_NULL_HANDLE : (VkPipeline)hit;
    // PEANUTS end
    VkGraphicsPipelineLibraryCreateInfoEXT li = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT, .pNext = shp && (g_pre_adapt & A_NORI) ? NULL : ci->pNext, .flags = part};
    ci->pNext = &li; ci->flags |= VK_PIPELINE_CREATE_LIBRARY_BIT_KHR | (g_pre_adapt & A_RETAIN ? VK_PIPELINE_CREATE_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT : 0)
                                  | (how == LM_FETCH ? VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT : 0);   // PEANUTS: LM_FETCH
    uint64_t t0 = now_ns();
    int bs = how == LM_FETCH ? -1 : build_begin(g_lib_name[kind], vs, fs);   // PEANUTS: (a fetch compiles nothing)
    VkPipeline p = VK_NULL_HANDLE; VkResult r = parts_create(shp && (g_pre_adapt & A_NOCACHE) ? VK_NULL_HANDLE : pc, ci, &p);   // PEANUTS: pc, parts_create (the in-game cache)
    if (bs >= 0) build_end(bs);   // PEANUTS
    ci->pNext = li.pNext;
    double ms_ = (now_ns() - t0) / 1e6;
    int nofetch = how == LM_FETCH && (r || !p);   // PEANUTS: not in the driver's cache (VK_PIPELINE_COMPILE_REQUIRED): the entry is left free
    pthread_mutex_lock(&g_mu);
    if (r) p = VK_NULL_HANDLE; else g_nlib[kind]++;
    if (how != LM_FETCH) g_lib_ms += ms_;   // PEANUTS: (the fetches are counted apart, below)
    void **slot = km_slot(&g_lib[kind], key, h);   // (gone if an adaptation emptied the map while it was made: then not kept, as it was made without the adaptation)
    if (slot) *slot = p ? (void *)p : nofetch ? NULL : LIB_REFUSED;   // PEANUTS: nofetch
    pthread_cond_broadcast(&g_lib_cv);
    pthread_mutex_unlock(&g_mu);
    // PEANUTS begin
    if (how == LM_FETCH) {
        uint64_t d = now_ns() - t0, mx = atomic_load(&g_ft_max_ns);
        atomic_fetch_add(&g_ft_ns, d); while (d > mx && !atomic_compare_exchange_weak(&g_ft_max_ns, &mx, d)) {}
        if (p) atomic_fetch_add(&g_ft_n, 1); else { atomic_fetch_add(&g_ft_miss, 1); atomic_fetch_add(kind == L_FS ? &g_ft_fs_miss : &g_ft_pre_miss, 1); }
        return p;
    }
    if (!r && (shp || kind == L_FS)) atomic_fetch_add(&g_pcl_made, 1);
    // PEANUTS end
    if (r) { if (refused) *refused = r; static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("graphics pipeline library (%s): %d; the whole pipeline is made instead", g_lib_name[kind], r); }
    else if (ms_ > 50) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 100) VLOG("graphics pipeline library (%s) took %.0f ms", g_lib_name[kind], ms_); }
    return p;
}
// Each library names only the dynamic states of its own part (the Adreno 840's driver refused a pre-rasterization library given the whole list, VK_ERROR_UNKNOWN);
// the link takes them from the libraries
static int dyn_part(VkDynamicState d) {
    switch (d) {
    case VK_DYNAMIC_STATE_VERTEX_INPUT_EXT: case VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY: case VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE: return L_VI;
    case VK_DYNAMIC_STATE_VIEWPORT: case VK_DYNAMIC_STATE_SCISSOR: case VK_DYNAMIC_STATE_LINE_WIDTH: case VK_DYNAMIC_STATE_DEPTH_BIAS: case VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE:
    case VK_DYNAMIC_STATE_CULL_MODE: case VK_DYNAMIC_STATE_FRONT_FACE: case VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE: return L_PRE;
    case VK_DYNAMIC_STATE_BLEND_CONSTANTS: case VK_DYNAMIC_STATE_ATTACHMENT_FEEDBACK_LOOP_ENABLE_EXT: return L_FO;   // PEANUTS: feedback loops: fragment output state, as the feedback loop pipeline flags are
    default: return L_FS;   // depth and stencil tests, depth bounds
    }
}
static void dyn_of(const pstate *P, int part, VkDynamicState *out, VkPipelineDynamicStateCreateInfo *dy) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < P->dy.dynamicStateCount; i++) { int d = dyn_part(P->dyn[i]); if (d == part || (part == L_PREFS && (d == L_PRE || d == L_FS))) out[n++] = P->dyn[i]; }
    *dy = (VkPipelineDynamicStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = n, .pDynamicStates = out};
}
// One try of the probe: the library made (and destroyed), its result
static VkResult try_lib(VkGraphicsPipelineCreateInfo ci, VkGraphicsPipelineLibraryFlagsEXT part, VkPipelineCache pc, VkPipelineCreateFlags extra) {
    VkGraphicsPipelineLibraryCreateInfoEXT li = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT, .pNext = ci.pNext, .flags = part};
    ci.pNext = &li; ci.flags |= VK_PIPELINE_CREATE_LIBRARY_BIT_KHR | extra;
    int bs = build_begin("linked graphics pipeline", 0, 0);
    VkPipeline p = VK_NULL_HANDLE; VkResult r = vk.vkCreateGraphicsPipelines(V.dev, pc, 1, &ci, NULL, &p);
    build_end(bs);
    if (!r && p) vk.vkDestroyPipeline(V.dev, p, NULL);
    return r;
}
// The probe at the first refused pre-rasterization library (once a run): the same library with one thing changed at a time, then all the simplifications together. Logged as one
// line; returns the adaptation to use from now on (0 = none of the adoptable ones made it)
static unsigned pre_probe(const VkGraphicsPipelineCreateInfo *ci0, const pstate *P, const VkPipelineShaderStageCreateInfo *pre, uint32_t npre, const VkPipelineShaderStageCreateInfo *fs, VkResult first) {
    char line[900]; size_t o = 0; line[0] = 0;
#define NOTE(name, r) do { if (o < sizeof line) o += (size_t)snprintf(line + o, sizeof line - o, "%s%s %s", o ? ", " : "", name, (r) ? "refused" : "made"); \
                           if ((r) && o < sizeof line) o += (size_t)snprintf(line + o, sizeof line - o, " (%d)", (int)(r)); } while (0)
    VkPipelineCreateFlags RET = VK_PIPELINE_CREATE_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT;
    VkResult r_same = try_lib(*ci0, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, 0); NOTE("again as made", r_same);
    VkResult r_nc = try_lib(*ci0, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, VK_NULL_HANDLE, 0); NOTE("no pipeline cache", r_nc);
    VkResult r_ret = try_lib(*ci0, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, RET); NOTE("RETAIN_LINK_TIME_OPTIMIZATION_INFO", r_ret);
    VkGraphicsPipelineCreateInfo c = *ci0; c.pNext = NULL;
    VkResult r_nori = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, 0); NOTE("no VkPipelineRenderingCreateInfo", r_nori);
    VkViewport vp0 = {0, 0, 64, 64, 0, 1}; VkRect2D sc0 = {{0, 0}, {64, 64}};
    VkPipelineViewportStateCreateInfo vps = P->vp; vps.pViewports = &vp0; vps.pScissors = &sc0;
    c = *ci0; c.pViewportState = &vps; c.pDynamicState = NULL;
    VkResult r_nodyn = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, 0); NOTE("no dynamic state", r_nodyn);
    VkPipelineShaderStageCreateInfo st[4]; int pinned = 0;
    for (uint32_t i = 0; i < npre; i++) { st[i] = pre[i]; st[i].pSpecializationInfo = NULL; }
    c = *ci0; c.pStages = st;
    VkResult r_nospec = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, 0); NOTE("no specialization constants", r_nospec);
    for (uint32_t i = 0; i < npre; i++) { st[i] = pre[i]; if (st[i].pNext) pinned = 1; st[i].pNext = NULL; }
    if (pinned) { VkResult r = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, 0); NOTE("no subgroup size pins", r); }
    if (npre > 1) { c = *ci0; c.stageCount = 1; c.pStages = pre; c.pTessellationState = NULL; VkResult r = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, 0); NOTE("first stage only", r); }
    {   // The pipeline layout with independent sets (diagnostic: a pipeline of such a layout binds only with it, not adopted)
        VkDescriptorSetLayout sets[3] = {P->set0, vka_bindless_layout(), vka_pfb_layout()}; VkPipelineLayout il = VK_NULL_HANDLE;
        VkPipelineLayoutCreateInfo pi = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .flags = VK_PIPELINE_LAYOUT_CREATE_INDEPENDENT_SETS_BIT_EXT, .setLayoutCount = !sets[1] ? 1 : sets[2] ? 3 : 2, .pSetLayouts = sets};
        if (P->set0 && !vk.vkCreatePipelineLayout(V.dev, &pi, NULL, &il)) { c = *ci0; c.layout = il; VkResult r = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, 0); NOTE("independent-sets layout", r); vk.vkDestroyPipelineLayout(V.dev, il, NULL); }
    }
    VkResult r_comb = VK_ERROR_UNKNOWN;
    {   // Pre-rasterization and the fragment shader in one library
        VkPipelineShaderStageCreateInfo both[5]; uint32_t nb = 0; for (uint32_t i = 0; i < npre; i++) both[nb++] = pre[i]; if (fs) both[nb++] = *fs;
        VkDynamicState dl[24]; VkPipelineDynamicStateCreateInfo dy; dyn_of(P, L_PREFS, dl, &dy);
        c = *ci0; c.stageCount = nb; c.pStages = both; c.pMultisampleState = &P->ms; c.pDepthStencilState = &P->ds; c.pDynamicState = &dy;
        r_comb = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT | VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT, g_pc, 0); NOTE("with the fragment shader", r_comb);
        c.pDynamicState = NULL; c.pViewportState = &vps;
        VkResult r = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT | VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT, g_pc, 0); NOTE("with the fragment shader, no dynamic state", r);
    }
    {   // Everything at once: no cache, no rendering info, no dynamic state, no specialization constants, no pins, the first stage only
        VkPipelineShaderStageCreateInfo s1 = pre[0]; s1.pSpecializationInfo = NULL; s1.pNext = NULL;
        c = *ci0; c.pNext = NULL; c.pViewportState = &vps; c.pDynamicState = NULL; c.stageCount = 1; c.pStages = &s1; c.pTessellationState = NULL;
        VkResult r = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, VK_NULL_HANDLE, RET); NOTE("all simplified", r);
    }
#undef NOTE
    unsigned a = !r_same ? 0 : !r_nc ? A_NOCACHE : !r_ret ? A_RETAIN : !r_nori ? A_NORI : !r_comb ? A_COMBINED : 0;
    VLOG("graphics pipeline library probe (pre-rasterization refused with %d; vertex %s, %u stage%s): %s; %s", first, npre ? stage_name(pre[0].stage) : "-", npre, npre == 1 ? "" : "s", line,
         !r_same ? "the second try made it (a transient refusal)" : a == A_NOCACHE ? "adopted: libraries without the pipeline cache" : a == A_RETAIN ? "adopted: RETAIN_LINK_TIME_OPTIMIZATION_INFO"
         : a == A_NORI ? "adopted: no VkPipelineRenderingCreateInfo" : a == A_COMBINED ? "adopted: one library for pre-rasterization and the fragment shader" : "nothing adoptable");
    return a;
}
// The parts of P, each made once; then the link. VK_NULL_HANDLE = a part failed (the caller makes the whole pipeline)
// PEANUTS begin: mode GPL_FETCH (the frame path): the shader parts from the maps or the driver's cache only (lib_make LM_FETCH), then the link; VK_NULL_HANDLE when
// one of them would have to be compiled. GPL_SHADERS (prog_parts): only the shader parts, compiled into the driver's cache and destroyed; non-null when made
enum { GPL_LINK, GPL_FETCH, GPL_SHADERS };
// PEANUTS end
static VkPipeline gpl_link(pstate *P, const vka_gkey *k, int mode) {   // PEANUTS: mode
    int how = mode == GPL_FETCH ? LM_FETCH : mode == GPL_SHADERS ? LM_DISCARD : LM_MAKE;   // PEANUTS: the shader parts' (the other parts are always made)
    const vka_shader *pre0 = P->mesh ? P->sh[7] : P->sh[0];
    uint64_t vs_key = pre0 ? pre0->key : 0;
    uint64_t fs_key = P->sh[1] ? P->sh[1]->key : 0;
    VkDynamicState dl[NLIB][24]; VkPipelineDynamicStateCreateInfo dy[NLIB];
    for (int i = 0; i < NLIB; i++) dyn_of(P, i, dl[i], &dy[i]);
    VkPipeline part[4]; uint32_t nparts = 0;
    if (mode != GPL_SHADERS)   // PEANUTS: (the prepared parts are the shader ones)
    {   vikey key; memset(&key, 0, sizeof key); key.topo = k->topo; key.vin_static = k->vin_static;
        if (k->vin_static) { memcpy(key.va, k->va, sizeof key.va); memcpy(key.vb, k->vb, sizeof key.vb); }
        VkGraphicsPipelineCreateInfo ci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pVertexInputState = &P->vi, .pInputAssemblyState = &P->ia, .pDynamicState = &dy[L_VI]};
        if (!(part[nparts++] = lib_make(L_VI, &key, sizeof key, &ci, VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT, NULL, 0, 0, LM_MAKE))) return VK_NULL_HANDLE; }   // PEANUTS: LM_MAKE
    VkPipelineShaderStageCreateInfo pre[4], *fs = NULL; uint32_t npre = 0;
    for (uint32_t i = 0; i < P->ns; i++) { if (P->ss[i].stage == VK_SHADER_STAGE_FRAGMENT_BIT) fs = &P->ss[i]; else if (npre < 4) pre[npre++] = P->ss[i]; }
    VkPipelineRenderingCreateInfo ri0 = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};   // the shader parts take only the view mask (0); the formats are the output's
    prekey pk; memset(&pk, 0, sizeof pk);
    for (uint32_t i = 0; i < npre; i++) { pk.mod[i] = pre[i].module; pk.stage[i] = pre[i].stage; pk.gl[i] = pre[i].pSpecializationInfo != NULL;
                                          pk.pin[i] = pre[i].pNext ? ((const VkPipelineShaderStageRequiredSubgroupSizeCreateInfo *)pre[i].pNext)->requiredSubgroupSize : 0; }
    VkRenderPass rp = P->ci.renderPass;   // (VK_NULL_HANDLE with dynamic rendering; pstate_fill sets it for classic render passes)
    pk.layout = P->ci.layout; pk.rp = rp; pk.depth_clamp = (uint8_t)P->rs.depthClampEnable; pk.poly_mode = (uint8_t)P->rs.polygonMode; pk.tess = (uint8_t)P->tess; pk.vin_static = (uint8_t)k->vin_static;
    fskey fk; memset(&fk, 0, sizeof fk);
    if (fs) { fk.mod = fs->module; fk.afunc = fs->pSpecializationInfo ? P->afunc : 0; fk.pin = fs->pNext ? ((const VkPipelineShaderStageRequiredSubgroupSizeCreateInfo *)fs->pNext)->requiredSubgroupSize : 0; }
    fk.layout = P->ci.layout; fk.rp = rp; fk.samples = (uint8_t)P->ms.rasterizationSamples; fk.a2c = (uint8_t)P->ms.alphaToCoverageEnable; fk.vin_static = (uint8_t)k->vin_static;
    if (g_pre_adapt & A_COMBINED) {
        prefskey key; memset(&key, 0, sizeof key); key.pre = pk; key.fs = fk;
        VkPipelineShaderStageCreateInfo both[5]; uint32_t nb = 0; for (uint32_t i = 0; i < npre; i++) both[nb++] = pre[i]; if (fs) both[nb++] = *fs;
        VkGraphicsPipelineCreateInfo ci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri0, .stageCount = nb, .pStages = both, .pTessellationState = P->tess ? &P->ts : NULL,
                                           .pViewportState = &P->vp, .pRasterizationState = &P->rs, .pMultisampleState = &P->ms, .pDepthStencilState = &P->ds, .pDynamicState = &dy[L_PREFS], .layout = P->ci.layout,
                                           .renderPass = rp};
        if (!(part[nparts++] = lib_make(L_PREFS, &key, sizeof key, &ci, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT | VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT, NULL, vs_key, fs_key, how))) return VK_NULL_HANDLE;   // PEANUTS: how
    } else {
        VkGraphicsPipelineCreateInfo ci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri0, .stageCount = npre, .pStages = pre, .pTessellationState = P->tess ? &P->ts : NULL,
                                           .pViewportState = &P->vp, .pRasterizationState = &P->rs, .pDynamicState = &dy[L_PRE], .layout = P->ci.layout, .renderPass = rp};
        int refused = 0;
        VkGraphicsPipelineCreateInfo ci_probe = ci;   // (lib_make chains its own structure onto ci and restores it)
        if (!(part[nparts++] = lib_make(L_PRE, &pk, sizeof pk, &ci, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, &refused, vs_key, 0, how))) {   // PEANUTS: how
            if (refused && !__atomic_load_n(&g_nlib[L_PRE], __ATOMIC_RELAXED)) {
                int first = 0;
                pthread_mutex_lock(&g_mu); int nref = ++g_pre_refused; if (!g_pre_probed) { g_pre_probed = 1; first = 1; } pthread_mutex_unlock(&g_mu);
                // DM_VK_GPL_PROBE=1 (default 0 since 2026-11-03): the probe makes ~11-13 libraries synchronously on the replay thread, a 1-6 s hitch in the middle of a frame at
                // every run's first refusal; it is a one-off diagnostic run (android/STUTTER-TEST.md step 1), not something every run should pay for
                if (first && VKA_ENV("DM_VK_GPL_PROBE", 0)) {
                    unsigned a = pre_probe(&ci_probe, P, pre, npre, fs, (VkResult)refused);
                    if (a) { pthread_mutex_lock(&g_mu); g_pre_adapt = a; for (int i = L_PRE; i < NLIB; i += L_PREFS - L_PRE) { free(g_lib[i].e); g_lib[i].e = NULL; g_lib[i].cap = g_lib[i].n = 0; } pthread_mutex_unlock(&g_mu); }   // (the refused pre-rasterization entries: tried again with the adaptation)
                }
                int giveup = VKA_ENV("DM_VK_GPL_GIVEUP", 3);
                if (!g_pre_adapt && giveup > 0 && nref >= giveup && !atomic_exchange(&g_gpl_off, 1))
                    VLOG("graphics pipeline libraries: off for this run: %d pre-rasterization libraries refused and none made (the probe found nothing to adopt); a pipeline the cache lacks is made whole (DM_VK_GPL_GIVEUP=0 keeps trying)", nref);
            }
            return VK_NULL_HANDLE;
        }
        VkGraphicsPipelineCreateInfo cf = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri0, .stageCount = fs ? 1 : 0, .pStages = fs, .pMultisampleState = &P->ms,
                                           .pDepthStencilState = &P->ds, .pDynamicState = &dy[L_FS], .layout = P->ci.layout, .renderPass = rp};
        if (!(part[nparts++] = lib_make(L_FS, &fk, sizeof fk, &cf, VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT, NULL, 0, fs_key, how))) return VK_NULL_HANDLE;   // PEANUTS: how
    }
    if (mode == GPL_SHADERS) return GPL_YES;   // PEANUTS
    {   fokey key; memset(&key, 0, sizeof key);
        memcpy(key.cfmt, k->cfmt, sizeof key.cfmt); key.dfmt = k->dfmt; key.sfmt = k->sfmt; key.ncolor = k->ncolor; key.samples = (uint8_t)P->ms.rasterizationSamples; key.a2c = k->a2c;
        key.logic_en = k->logic_en; key.logic_op = k->logic_op; key.vin_static = (uint8_t)k->vin_static;
        // PEANUTS: the blend state as P->cb has it, not k->att: DM_VK_DEPTH_ONLY_BLEND (pstate_fill) edits it by the pixel shader, which this key does not hold
        for (int i = 0; i < k->ncolor && i < 8; i++) { const VkPipelineColorBlendAttachmentState *c = &P->cb[i];
            key.att[i][0] = (uint8_t)c->blendEnable; key.att[i][1] = (uint8_t)c->srcColorBlendFactor; key.att[i][2] = (uint8_t)c->dstColorBlendFactor; key.att[i][3] = (uint8_t)c->colorBlendOp;
            key.att[i][4] = (uint8_t)c->srcAlphaBlendFactor; key.att[i][5] = (uint8_t)c->dstAlphaBlendFactor; key.att[i][6] = (uint8_t)c->alphaBlendOp; key.att[i][7] = (uint8_t)c->colorWriteMask; }
        VkGraphicsPipelineCreateInfo ci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &P->ri, .pMultisampleState = &P->ms, .pColorBlendState = &P->bs, .pDynamicState = &dy[L_FO],
                                           .renderPass = rp};   // (with a render pass the formats come from it; P->ri is then ignored)
        if (!(part[nparts++] = lib_make(L_FO, &key, sizeof key, &ci, VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT, NULL, 0, 0, LM_MAKE))) return VK_NULL_HANDLE; }   // PEANUTS: LM_MAKE
    VkPipelineLibraryCreateInfoKHR libs = {VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR, .libraryCount = nparts, .pLibraries = part};
    VkGraphicsPipelineCreateInfo ci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &libs, .layout = P->ci.layout, .renderPass = rp};   // no LINK_TIME_OPTIMIZATION: the fast link
    uint64_t t0 = now_ns();
    int bs = build_begin("graphics pipeline (no cache)", vs_key, fs_key);
    VkPipeline p = VK_NULL_HANDLE; VkResult r = vk.vkCreateGraphicsPipelines(V.dev, VK_NULL_HANDLE, 1, &ci, NULL, &p);
    build_end(bs);
    pthread_mutex_lock(&g_mu); g_link_ms += (now_ns() - t0) / 1e6; if (!r) { g_nlinked++; __atomic_store_n(&g_nlinked_pub, g_nlinked, __ATOMIC_RELAXED); } pthread_mutex_unlock(&g_mu);
    if (r) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("graphics pipeline link: %d; the whole pipeline is made instead", r); return VK_NULL_HANDLE; }
    return p;
}

static int pso_heavy_ms(void) { return VKPG_HEAVY_MS; }
static uint64_t pso_heavy_ns(void) { int ms = pso_heavy_ms(); return ms > 0 ? (uint64_t)ms * 1000000ull : 0; }

// Whether a pipeline thread holds its next compile: while a build anywhere in the process (frame path, asynchronous, prewarm) has run for heavy_ns or more, or while
// another build of the same pre-rasterization or compute shader (key) runs.
static int pw_heavy_hold(uint64_t key, uint64_t heavy_ns) {
    uint64_t t = now_ns(); int mine = key && heavy_has(key);
    for (int i = 0; i < NBUILD; i++) {
        if (atomic_load(&g_build[i].tid) <= 0) continue;
        uint64_t vs = atomic_load(&g_build[i].vs);
        uint64_t fs = atomic_load(&g_build[i].fs);
        if (t - atomic_load(&g_build[i].t0) >= heavy_ns || (key && (vs == key || fs == key)) || (mine && ((vs && heavy_has(vs)) || (fs && heavy_has(fs))))) return 1;
    }
    return 0;
}
// The background compiles' gate (vka_psogate.h): the asynchronous threads' compiles (draws wait for them) first, the optimizer's and prewarm's after them, as many at once
// as MemAvailable and the memory maps' headroom allow (DM_VK_PSO_SLOTS at most, default 4; 1 on Turnip, gate_cap), a shader known to compile long (.heavy) alone. It replaced one mutex
// (g_pw_one) that on Turnip ran every background compile one at a time in whatever order the threads reached it: with Ocarina of Time's market, 431 pipelines that
// draws waited for queued behind 751 prewarm keys, and after them still drained at one pipeline at a time with 1.7 GB of memory and half the maps budget free.
// The memory and maps it reads are refreshed at most every 500 ms, by the thread that finds them stale, outside the gate's lock (/proc/self/maps takes milliseconds)
static uint64_t mem_avail_mb(void);
int plat_maps_count(int *max);
static pthread_mutex_t g_gate_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_gate_cv = PTHREAD_COND_INITIALIZER;
static vkpg_state g_gate; static _Atomic int g_gate_slots = 1, g_gate_slots_logged; static _Atomic uint64_t g_gate_t, g_gate_frame_wait_ns, g_gate_spec_wait_ns;
// DM_VK_PSO_SLOTS's default: 1 on Turnip (driverID), 4 elsewhere (vka_psogate.h vkpg_cap_default)
static int gate_cap(void) { return VKA_ENV("DM_VK_PSO_SLOTS", vkpg_cap_default(V.driver_id == VK_DRIVER_ID_MESA_TURNIP)); }
static int gate_slots(void) {
    uint64_t t = now_ns(), last = atomic_load(&g_gate_t);
    if ((!last || t - last >= 500000000ull) && atomic_compare_exchange_strong(&g_gate_t, &last, t)) {
        int mx = 0, maps = plat_maps_count(&mx);
        uint64_t av = mem_avail_mb();
        int cap = gate_cap(), n = vkpg_slots(av, maps, mx, cap), was = atomic_exchange(&g_gate_slots, n);
        if ((n != was || !last) && atomic_fetch_add(&g_gate_slots_logged, 1) < 32)
            VLOG("background pipeline compiles: %d at once (was %d): MemAvailable %llu MiB, memory maps %d of %d (DM_VK_PSO_SLOTS at most %d%s)", n, was, (unsigned long long)av, maps, mx,
                 cap, getenv("DM_VK_PSO_SLOTS") ? "" : V.driver_id == VK_DRIVER_ID_MESA_TURNIP ? ", 1 on Turnip by default" : "");
    }
    return atomic_load(&g_gate_slots);
}
// frame: a compile a draw waits for (an asynchronous thread's); heavy: its shader is in the .heavy list. Returns the token gate_leave takes (-1: not gated)
static int gate_enter(int frame, int heavy) {
    uint64_t t0 = now_ns(); int waited = 0;
    for (;;) {
        int slots = gate_slots();   // (outside the lock: a refresh reads /proc/self/maps)
        pthread_mutex_lock(&g_gate_mu);
        vkpg_state o = g_gate;   // the others: this thread's own wait left out
        if (waited) { if (frame) { if (heavy) o.frame_heavy_wait--; else o.frame_wait--; } else { if (heavy) o.spec_heavy_wait--; else o.spec_wait--; } }
        if (vkpg_may_enter(&o, slots, frame, heavy)) break;   // (with the lock held)
        if (!waited) { waited = 1; if (frame) { if (heavy) g_gate.frame_heavy_wait++; else g_gate.frame_wait++; } else { if (heavy) g_gate.spec_heavy_wait++; else g_gate.spec_wait++; } }
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_nsec += 250000000; if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
        pthread_cond_timedwait(&g_gate_cv, &g_gate_mu, &ts);   // (timed: memory freed elsewhere raises the slots without a gate_leave)
        pthread_mutex_unlock(&g_gate_mu);
        pause_point();
    }
    if (waited) { if (frame) { if (heavy) g_gate.frame_heavy_wait--; else g_gate.frame_wait--; } else { if (heavy) g_gate.spec_heavy_wait--; else g_gate.spec_wait--; } }
    g_gate.busy++; if (heavy) g_gate.heavy_busy++;
    pthread_mutex_unlock(&g_gate_mu);
    if (waited) atomic_fetch_add(frame ? &g_gate_frame_wait_ns : &g_gate_spec_wait_ns, now_ns() - t0);
    return heavy ? 1 : 0;
}
static void gate_leave(int tok) {
    if (tok < 0) return;
    pthread_mutex_lock(&g_gate_mu);
    g_gate.busy--; if (tok) g_gate.heavy_busy--;
    pthread_cond_broadcast(&g_gate_cv);
    pthread_mutex_unlock(&g_gate_mu);
}
// A job's shaders against the .heavy list: its pre-rasterization (or compute) shader or its fragment shader
static int gate_heavy(const vka_shader *pre, const vka_shader *fs) { return (pre && heavy_has(pre->key)) || (fs && heavy_has(fs->key)); }
// The hold of pw_heavy_hold inside the gate: another build of the same shader (the driver would compile it twice), or a known long one outside the gate (the frame
// path's own compute and mesh pipelines). Its age clause (any build past VKPG_HEAVY_MS) is the ungated threads' only: in the gate the slots already follow
// memory and the maps, and the age clause made every slot wait for any 1 s compile (most of the market's whole pipelines on Turnip took 1-3 s). The time held, ns
static uint64_t gate_hold(int tok, uint64_t key) {
    uint64_t h = pso_heavy_ns(), t0 = 0;
    if (!h) return 0;
    if (tok >= 0) h = UINT64_MAX;
    while (pw_heavy_hold(key, h)) { if (!t0) t0 = now_ns(); usleep(50000); pause_point(); }
    return t0 ? now_ns() - t0 : 0;
}

// The background thread that makes the optimized pipelines, one after another, oldest first; each takes its linked pipeline's place in its map entry
typedef struct opt_job { struct opt_job *next; gval *g; vka_shader *sh[VKA_NSTAGE]; vka_layout lay; vka_gkey k; } opt_job;
static opt_job *g_opt_head, **g_opt_tail = &g_opt_head; static pthread_mutex_t g_opt_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_opt_cv = PTHREAD_COND_INITIALIZER;
static _Atomic uint64_t g_opt_waiting;   // PEANUTS: _Atomic so pf_main yields to opt_main
static _Atomic int g_as_depth;   // PEANUTS: the asynchronous queue's depth (defined with the queue, below), for opt_main
static void *opt_main(void *a) {
    (void)a; pthread_setname_np(pthread_self(), "vk-psopt"); vka_fp_host("vk-psopt");
    // Under the game's threads, as the prewarm and asynchronous threads: nothing waits for an optimized pipeline (its linked one draws meanwhile). Before 2026-11-10 it kept
    // the priority of the thread that queued its first job: nice 10 when that was an asynchronous thread, but the replay thread's -8 without DM_VK_PSO_ASYNC (the default),
    // so every optimized compile (60-130 ms each on Turnip) competed with the recording and the game's threads for a core
    setpriority(PRIO_PROCESS, 0, 10);
    for (;;) {
        pause_point();
        pthread_mutex_lock(&g_opt_mu);
        while (!g_opt_head) pthread_cond_wait(&g_opt_cv, &g_opt_mu);
        opt_job *j = g_opt_head; g_opt_head = j->next; if (!g_opt_head) g_opt_tail = &g_opt_head;
        pthread_mutex_unlock(&g_opt_mu);
        const vka_shader *pre = j->sh[7] ? j->sh[7] : j->sh[0];
        uint64_t key = pre ? pre->key : (j->sh[1] ? j->sh[1]->key : 0);
        while (atomic_load(&g_as_depth) > 0) { usleep(2000); pause_point(); }   // PEANUTS: not while a draw waits for its pipeline (Turnip compiles one at a time)
        int tok = gate_enter(0, gate_heavy(pre, j->sh[1]));   // speculative: its linked pipeline draws meanwhile
        gate_hold(tok, key);
        pstate *P = malloc(sizeof *P);
        VkPipeline p = P && pstate_fill(P, j->sh, &j->lay, &j->k) ? full_pipeline(P, j->sh, " in the background") : VK_NULL_HANDLE;
        gate_leave(tok);
        pthread_mutex_lock(&g_mu);
        if (p) { __atomic_store_n(&j->g->p, p, __ATOMIC_RELEASE); __atomic_store_n(&j->g->linked, 0, __ATOMIC_RELEASE); g_nopt++; }   // a failure keeps the linked pipeline (logged)
        atomic_fetch_sub(&g_opt_waiting, 1);   // PEANUTS
        pthread_mutex_unlock(&g_mu);
        free(P); free(j);
    }
    return NULL;
}
static void opt_queue(gval *g, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k) {
    static int ok;
    if (!VKA_ENV("DM_VK_GPL_OPT", 1)) return;   // PEANUTS: 0: no optimized pipelines, the linked ones stay (they draw a little slower; the one background slot is the frame misses')
    opt_job *j = malloc(sizeof *j); if (!j) return;
    j->next = NULL; j->g = g; memcpy(j->sh, sh, sizeof j->sh); j->lay = *lay; j->k = *k;
    if (!ok) { pthread_t th; static _Atomic int tried; if (!atomic_exchange(&tried, 1)) { ok = !pthread_create(&th, NULL, opt_main, NULL); if (ok) pthread_detach(th); else VRED("pipeline optimizer thread not started: linked pipelines stay"); } }
    if (!ok) { free(j); return; }
    pthread_mutex_lock(&g_mu); atomic_fetch_add(&g_opt_waiting, 1); pthread_mutex_unlock(&g_mu);   // PEANUTS
    pthread_mutex_lock(&g_opt_mu); *g_opt_tail = j; g_opt_tail = &j->next; pthread_cond_signal(&g_opt_cv); pthread_mutex_unlock(&g_opt_mu);
}
void vka_gpl_line(char *out, size_t n) {
    pthread_mutex_lock(&g_mu);
    if (n) snprintf(out, n, "libraries %llu vertex input / %llu pre-rasterization / %llu fragment shader / %llu fragment output / %llu combined, %.0f ms; %llu linked (%.1f ms), %llu optimized in the background, %llu waiting; "
                    "cache-only tries %llu hit / %llu missed (%.0f ms in the misses)%s",
                    (unsigned long long)g_nlib[L_VI], (unsigned long long)g_nlib[L_PRE], (unsigned long long)g_nlib[L_FS], (unsigned long long)g_nlib[L_FO], (unsigned long long)g_nlib[L_PREFS], g_lib_ms,
                    (unsigned long long)g_nlinked, g_link_ms, (unsigned long long)g_nopt, (unsigned long long)atomic_load(&g_opt_waiting), (unsigned long long)g_probe_hit, (unsigned long long)g_probe_miss,   // PEANUTS
                    g_probe_miss_ns / 1e6, atomic_load(&g_gpl_off) ? "; OFF for this run (pre-rasterization refused)" : "");
    pthread_mutex_unlock(&g_mu);
}

// ---------- The prewarm list (2026-11-03) ----------
// The pipeline keys a run made on its frame path, kept beside the pipeline cache (vk_pipelines.keys) and made again by DM_VK_PREWARM background threads (default 2, nice 10)
// as soon as the next run makes its first pipeline: by the time the game reaches a scene, the pipelines it needs are in the map, and the frame path neither compiles nor
// even reads the cache for them. With the driver's pipeline cache warm each costs 1-4 ms on a background core; with it cold (a new driver) each is a compile, still off the
// frame path. A key names shaders by their library key and the state bytes (vka_gkey), not driver code, so one list serves every driver and survives a shader library
// change (a shader that is no longer in the library drops its records). Records whose shaders are missing are dropped at the next save; the list keeps at most
// DM_VK_PREWARM_KEEP records (default 16384), and a run makes at most DM_VK_PREWARM_MAX of them (default 8192): about 1 KB of host memory each, plus the driver's pipeline
// inst[0] / inst[1]: an instanced run's pipeline (vka_draw.c): its vertex / pixel shader is the variant of key[0] / key[1] for the uniform block in slot inst - 1 of the shader's
// own binding range (binding stage * DMSH_VK_STAGE_BINDINGS + slot; 0: the shader itself).
// Older lists have zeros there; an older build reading a newer list makes the plain pipeline of such a record, which is harmless
// The records' format, their check and the layout fingerprint: vka_pwlist.h
static pthread_mutex_t g_pw_mu = PTHREAD_MUTEX_INITIALIZER;
static uint8_t *g_pw_buf; static size_t g_pw_len, g_pw_cap; static uint32_t g_pw_n; static int g_pw_dirty;   // every record (loaded, then new), under g_pw_mu
static uint64_t *g_pw_set; static size_t g_pw_setcap, g_pw_setn;   // their hashes
static uint8_t *g_pw_load; static size_t g_pw_load_len; static uint32_t g_pw_load_n;   // the loaded records, read by the prewarm threads (not changed after pw_load)
// PEANUTS: share the ordered list and track progress across the workers.
static size_t *g_pw_offsets; static uint32_t g_pw_limit, g_pw_mesh_count;   // one ordered list shared by the workers
static _Atomic uint32_t g_pw_next, g_pw_next_mesh, g_pw_tix, g_pw_done, g_pw_made, g_pw_had, g_pw_bad; static uint64_t g_pw_t0; static uint32_t g_pw_seed_n;
static size_t pw_size(const pwrec *r) { return vka_pw_size(r); }
static int pw_set_add(uint64_t h) {   // 1 = new
    if (!h) h = 1;
    if (2 * (g_pw_setn + 1) > g_pw_setcap) {
        size_t nc = g_pw_setcap ? 2 * g_pw_setcap : 1024; uint64_t *n = calloc(nc, sizeof *n); if (!n) return 0;
        for (size_t i = 0; i < g_pw_setcap; i++) if (g_pw_set[i]) { size_t j = g_pw_set[i] & (nc - 1); while (n[j]) j = (j + 1) & (nc - 1); n[j] = g_pw_set[i]; }
        free(g_pw_set); g_pw_set = n; g_pw_setcap = nc;
    }
    size_t j = h & (g_pw_setcap - 1);
    for (; g_pw_set[j]; j = (j + 1) & (g_pw_setcap - 1)) if (g_pw_set[j] == h) return 0;
    g_pw_set[j] = h; g_pw_setn++; return 1;
}
// Every record is kept in memory for the run (the loaded ones first, then the new ones); DM_VK_PREWARM_KEEP applies when the list is written (pw_save keeps the newest).
// The cap was checked here against the count including the loaded records, so a list that had reached it took no new key ever again: it froze
static void pw_append(const pwrec *r, const void *kb) {   // caller holds g_pw_mu
    size_t sz = pw_size(r);
    if (g_pw_len + sz > g_pw_cap) { size_t nc = g_pw_cap ? 2 * g_pw_cap : 65536; while (nc < g_pw_len + sz) nc *= 2; uint8_t *n = realloc(g_pw_buf, nc); if (!n) return; g_pw_buf = n; g_pw_cap = nc; }
    memcpy(g_pw_buf + g_pw_len, r, sizeof *r); memset(g_pw_buf + g_pw_len + sizeof *r, 0, sz - sizeof *r); memcpy(g_pw_buf + g_pw_len + sizeof *r, kb, r->klen);
    g_pw_len += sz; g_pw_n++;
}
// A graphics pipeline's stages as a record's five slots (vka_pwlist.h): a vertex pipeline's are its first five, a mesh pipeline's mesh, fragment and task
static void pw_slots(vka_shader *const sh[VKA_NSTAGE], vka_shader *s5[5], int *kind) {
    if (sh[7]) { *kind = VKA_PW_MESH; s5[0] = sh[7]; s5[1] = sh[1]; s5[2] = sh[6]; s5[3] = s5[4] = NULL; }
    else { *kind = VKA_PW_GFX; for (int i = 0; i < 5; i++) s5[i] = sh[i]; }
}
// A pipeline the frame path made: into the list unless it is there. sh: the record's five slots (vertex: sh[0..4]; mesh: mesh, fragment, task; compute: the shader)
static void pw_note(int kind, vka_shader *const sh[5], const void *kb, uint32_t klen) {
    if (!g_pw_path[0]) return;
    pwrec r; memset(&r, 0, sizeof r); r.kind = (uint8_t)kind; r.klen = klen;
    for (int i = 0; i < 5; i++) {   // an instanced variant: its base key and its binding, so the next run makes it ahead too (its pipeline was a frame-path hitch every run)
        if (!vka_shader_is_variant(sh[i])) { r.key[i] = sh[i] ? sh[i]->key : 0; continue; }
        if (!i && kind == VKA_PW_GFX && vka_tf_is_variant(sh[0])) { sw_tf_note(sh, kb, klen); return; }   // PEANUTS: a capture variant's pipeline: never in the list, Smoother next start keeps it (sw_tf_note)
        uint32_t lo = sh[i]->e->stage * DMSH_VK_STAGE_BINDINGS, b = sh[i]->inst_bind - 1;
        if (kind != VKA_PW_GFX || i > 1 || !sh[i]->inst_bind || b < lo || b - lo >= DMSH_VK_STAGE_BINDINGS) return;
        r.key[i] = sh[i]->e->key; r.inst[i] = (uint8_t)(b - lo + 1);
    }
    uint64_t h = vka_pw_hash(&r, kb);
    pthread_mutex_lock(&g_pw_mu);
    if (pw_set_add(h)) { pw_append(&r, kb); g_pw_dirty = 1; atomic_fetch_add_explicit(&g_sw_new, 1, memory_order_relaxed); }   // PEANUTS: g_sw_new (vka_pso_watch)
    pthread_mutex_unlock(&g_pw_mu);
    if (sw_on()) sw_run_add(h, 1);   // PEANUTS: Smoother next start: made while the game ran
}
// The records of one list into the run's (caller holds g_pw_mu), those already there skipped: the count taken, *skipped those with impossible values. -1 = not read (*why)
static int pw_take(const uint8_t *d, size_t len, uint32_t *skipped, const char **why) {
    size_t o; uint32_t want, n = 0, took = 0; int e = vka_pw_header(d, len, &o, &want);
    if (e) { *why = e == VKA_PW_LAYOUT ? "another key layout (an older or newer host)" : e == VKA_PW_FORMAT ? "another format" : "too short"; return -1; }
    pwrec r; const uint8_t *kb; int ok;
    while (n < want && vka_pw_next(d, len, &o, &r, &kb, &ok)) {
        n++;
        if (!ok) { (*skipped)++; continue; }
        r.bad = 0;
        if (pw_set_add(vka_pw_hash(&r, kb))) { pw_append(&r, kb); took++; }
    }
    return (int)took;
}
// The run's list: this device's own (<cache>.keys, the keys of its earlier runs, in the order they were first made), then the profile's seed list for those it lacks
// (vka_pwlist.h; DM_VK_PREWARM_SEED=0 leaves it out). On a first start the seed is the whole list: the prewarm threads make the pipelines the game's first scenes need
// while the game plays its logos and menus, where before every one was made on the frame path at the first 3D frame (Ocarina of Time: 128 pipelines, 79 s)
static void pw_load(void) {
    if (!g_pw_path[0]) return;
    uint32_t skipped = 0; const char *why = NULL; int own = -1, seed = -1;
    FILE *f = fopen(g_pw_path, "rb");
    uint8_t *d = NULL; long sz = 0;
    if (f) { fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET); d = sz > 0 ? malloc((size_t)sz) : NULL; if (d && fread(d, 1, (size_t)sz, f) != (size_t)sz) { free(d); d = NULL; } fclose(f); }
    pthread_mutex_lock(&g_pw_mu);
    if (!f) VLOG("prewarm list %s: none yet (written as this run makes pipelines)", g_pw_path);
    else if ((own = d ? pw_take(d, (size_t)sz, &skipped, &why) : -1) < 0) { VLOG("prewarm list %s: %s, not used (rewritten as this run makes pipelines)", g_pw_path, d ? why : "unreadable"); g_pw_dirty = 1; }
    if (skipped) { VLOG("prewarm list %s: %u records with impossible values skipped (dropped at the next save)", g_pw_path, skipped); g_pw_dirty = 1; }
    free(d);
    if (dm_vk_prewarm_seed_len && VKA_ENV("DM_VK_PREWARM_SEED", 1)) {
        uint32_t sk = 0; const char *sw = NULL;
        seed = pw_take(dm_vk_prewarm_seed, dm_vk_prewarm_seed_len, &sk, &sw);
        if (seed < 0) VRED("prewarm seed of the profile (vk_prewarm.bin, %u bytes): %s, not used: dm/tools/vk_prewarm.py makes it again from a run of this host", (unsigned)dm_vk_prewarm_seed_len, sw);
        else { g_pw_seed_n = (uint32_t)seed; if (seed) g_pw_dirty = 1; }   // (kept in this device's list from now on: the next save writes them)
    }
    g_pw_load = malloc(g_pw_len ? g_pw_len : 1); if (g_pw_load) { memcpy(g_pw_load, g_pw_buf, g_pw_len); g_pw_load_len = g_pw_len; g_pw_load_n = g_pw_n; }
    pthread_mutex_unlock(&g_pw_mu);
    VLOG("prewarm list %s: %u pipeline keys (%d of earlier runs on this device, %d more from the profile's seed list%s)", g_pw_path, g_pw_load_n, own > 0 ? own : 0, seed > 0 ? seed : 0,
         !dm_vk_prewarm_seed_len ? ": the profile has none" : seed < 0 ? ": not used" : "");
}
static int pw_save(void) {   // the saver thread or a forced save: the list when it changed; -1 = not written
    if (!g_pw_path[0]) return 0;
    pthread_mutex_lock(&g_pw_mu);
    if (!g_pw_dirty) { pthread_mutex_unlock(&g_pw_mu); return 0; }
    // Records the prewarm threads found broken (a shader not in the library any more) are left out
    size_t len = 0; uint32_t n = 0; uint8_t *out = malloc(sizeof(pwhdr2) + g_pw_len);
    if (!out) { pthread_mutex_unlock(&g_pw_mu); return -1; }
    // At most DM_VK_PREWARM_KEEP records, the newest: the oldest loaded ones go first (a key no run has needed for a while)
    uint32_t good = 0; for (size_t o = 0; o < g_pw_len;) { pwrec r; memcpy(&r, g_pw_buf + o, sizeof r); if (!r.bad) good++; o += pw_size(&r); }
    int keep = VKA_ENV("DM_VK_PREWARM_KEEP", 16384); uint32_t drop = keep > 0 && good > (uint32_t)keep ? good - (uint32_t)keep : 0;
    for (size_t o = 0; o < g_pw_len;) { pwrec r; memcpy(&r, g_pw_buf + o, sizeof r); size_t sz = pw_size(&r);
        if (!r.bad) { if (drop) drop--; else { memcpy(out + sizeof(pwhdr2) + len, g_pw_buf + o, sz); len += sz; n++; } } o += sz; }
    g_pw_dirty = 0;
    pthread_mutex_unlock(&g_pw_mu);
    pwhdr2 h; memset(&h, 0, sizeof h); memcpy(h.magic, VKA_PW_MAGIC2, 8); h.gkey_size = sizeof(vka_gkey); h.n = n; h.layout = vka_pw_layout(); memcpy(out, &h, sizeof h);
    char tmp[1200]; snprintf(tmp, sizeof tmp, "%s.tmp", g_pw_path);
    int ok = pc_write_atomic(g_pw_path, tmp, out, sizeof h + len);   // PEANUTS(upstream-candidate): the prewarm list uses the same close-once transaction
    if (!ok) { static _Atomic int k; if (atomic_fetch_add(&k, 1) < 2) VRED("prewarm list not written to %s", g_pw_path); pthread_mutex_lock(&g_pw_mu); g_pw_dirty = 1; pthread_mutex_unlock(&g_pw_mu); }   // PEANUTS(upstream-candidate): failed writes stay dirty for retry
    free(out);
    return ok ? (int)n : -1;
}
static void pw_mark_bad(size_t off) {   // the record at off of the loaded list: dropped at the next save (the loaded records are the first ones of g_pw_buf, in the same order)
    pthread_mutex_lock(&g_pw_mu);
    if (off + sizeof(pwrec) <= g_pw_len) { g_pw_buf[off + offsetof(pwrec, bad)] = 1; g_pw_dirty = 1; }
    pthread_mutex_unlock(&g_pw_mu);
}
// PEANUTS begin: Smoother next start, learning on (the quick menu's Peanuts tab, a switch per game: PN_SHADERWATCH=1 from dev.peanuts.shaders.HostWatch at the start,
// Bridge.shaderWatchLearn while the game runs; dm/peanuts/peanuts_shaderwatch.c). The prewarm list above holds every pipeline any run made, and the next start makes all
// of it ahead, except where that is off: on Qualcomm's driver before 512.800 (V.qcom_old) a pipeline holds about 6 MB outside the process, so the whole list made ahead ran
// games out of memory, and every start there made its pipelines again while it played, its draws skipped until each was there (the AYN Thor's own driver, 512.676:
// 2,300-2,700 draws skipped in each of eight runs of one game with the pipeline cache warm, where those 226 pipelines took 59 ms to make; Pokemon Legends: Z-A 11,253 in
// 70 s; peanuts-docs/reference/rendering.md "Pipelines made again while playing at every start (Android)"). With learning on, each run also keeps the pipelines it used: those it made
// while it played (pw_note) and those the prewarm had made for it that a draw or dispatch then used (sw_used). They go into a file of this game and this driver beside the
// list (dm/peanuts/peanuts_swhot.h: record hashes, the runs since each was used, at most 4,096, 64 KB). The next start makes those records first, and before the game
// starts (behind "Preparing shaders": vka_pso_prepare_launch waits for them, the rest of the list goes on in the background where the driver prewarms it); where the driver
// does not prewarm, only those, by two threads that stop when the phone has less than DM_VK_PREWARM_MEM_MB available. An entry whose record is gone (a game update,
// another shader library) or another driver's matches nothing and ages out. With learning off nothing here runs: no file is read or written, the list is upstream's
static pthread_mutex_t g_sw_mu = PTHREAD_MUTEX_INITIALIZER;   // a leaf: taken under g_mu (sw_used) and g_pw_mu (vka_pso_watch_learn), it takes no other lock
static pn_sw_ent *g_sw_old; static size_t g_sw_oldn;   // the file as read: the runs before this one (under g_sw_mu)
static uint64_t *g_sw_run; static size_t g_sw_runcap, g_sw_runn;   // this run's records used (under g_sw_mu)
static _Atomic uint32_t g_sw_learned;   // of them, made while the game ran (not ahead)
static uint32_t g_sw_next;   // the entries the last save wrote, or the file's: what the next start makes first (under g_sw_mu)
static uint8_t *g_sw_mark;   // pw_start's order: 1 where it holds a record the runs before used (sw_step)
// The transform feedback capture pipelines (dm/peanuts/peanuts_swtf.h, <list>.<driver>.tf): the list never takes them (a capture variant's modules carry the layout
// the game's program notes while it runs, vka_tf.c), so each is kept with its layout, and the next start makes its variant (vka_tf_learned) and pipeline first, before
// the game starts; a draw's first use checks that this run's program notes the same layout. Each has an entry in the .hot file too and ages out with it
static char g_sw_tf_path[1200];
static pn_swtf_ent *g_sw_tfl; static size_t g_sw_tfln;   // the file as read (under g_sw_mu; pw_main reads the first g_sw_tf_n, which stay)
static pn_swtf_ent *g_sw_tfr; static size_t g_sw_tfrn, g_sw_tfrcap;   // this run's, made while the game ran (under g_sw_mu)
static uint32_t g_sw_tf_n; static _Atomic uint32_t g_sw_tf_next;   // pw_start: those the prewarm makes, and the next one a thread takes
static int sw_on(void) {
    int v = atomic_load_explicit(&g_sw_on, memory_order_relaxed);
    if (v < 0) { const char *e = getenv("PN_SHADERWATCH"); int want = -1; atomic_compare_exchange_strong(&g_sw_on, &want, e && !strcmp(e, "1")); v = atomic_load(&g_sw_on); }
    return v > 0;
}
static void sw_run_add(uint64_t h, int learned) {   // a record this run used; learned: made while the game ran
    pthread_mutex_lock(&g_sw_mu);
    int n = pn_sw_set_add(&g_sw_run, &g_sw_runcap, &g_sw_runn, h);
    pthread_mutex_unlock(&g_sw_mu);
    if (n) { atomic_store_explicit(&g_sw_dirty, 1, memory_order_relaxed); if (learned) atomic_fetch_add_explicit(&g_sw_learned, 1, memory_order_relaxed); }
}
// The first use of a pipeline the prewarm made from a record (gfx_obtain / cs_obtain, caller holds g_mu): that record is this run's too
static void sw_used(gval *g) {
    uint64_t h = __atomic_exchange_n(&g->swh, 0, __ATOMIC_RELAXED);
    if (h && sw_on()) sw_run_add(h, 0);
}
static void sw_path(void) {
    if (!g_pw_path[0]) return;
    const char *tag = vka_driver_tag();
    snprintf(g_sw_path, sizeof g_sw_path, "%s.%s.hot", g_pw_path, tag ? tag : "system");
    snprintf(g_sw_tf_path, sizeof g_sw_tf_path, "%s.%s.tf", g_pw_path, tag ? tag : "system");
}
static void sw_load_now(void) {   // the file of the runs before, once (sw_load, vka_pso_watch_learn)
    if (!g_sw_path[0] || atomic_exchange(&g_sw_loaded, 1)) return;
    size_t len = 0; uint8_t *d = pl_slurp(g_sw_path, &len);
    pn_sw_ent *e = NULL; size_t n = 0; uint64_t lib = 0;
    const char *why = d ? pn_sw_parse(d, len, vka_pw_layout(), &e, &n, &lib) : NULL;
    int had = d != NULL;
    free(d);
    if (!had) VLOG("Smoother next start: on, %s none yet (written as this run uses pipelines)", g_sw_path);
    else if (why) VLOG("Smoother next start: on, %s %s: not used (this run's replaces it)", g_sw_path, why);
    else VLOG("Smoother next start: on, %s: %zu pipelines of the runs before%s", g_sw_path, n, lib && g_pc_lib && lib != g_pc_lib ? " (another shader library: what it no longer has is skipped)" : "");
    pthread_mutex_lock(&g_sw_mu); free(g_sw_old); g_sw_old = e; g_sw_oldn = n; g_sw_next = (uint32_t)n; pthread_mutex_unlock(&g_sw_mu);
    size_t tl = 0; uint8_t *td = pl_slurp(g_sw_tf_path, &tl);
    pn_swtf_ent *te = NULL; size_t tn = 0, tskip = 0;
    const char *twhy = td ? pn_swtf_parse(td, tl, vka_pw_layout(), &te, &tn, &tskip) : NULL;
    if (td && twhy) VLOG("Smoother next start: %s %s: not used", g_sw_tf_path, twhy);
    else if (td) VLOG("Smoother next start: %s: %zu transform feedback capture pipelines of the runs before%s", g_sw_tf_path, tn, tskip ? " (some damaged: skipped)" : "");
    free(td);
    pthread_mutex_lock(&g_sw_mu); free(g_sw_tfl); g_sw_tfl = te; g_sw_tfln = tn; pthread_mutex_unlock(&g_sw_mu);
}
static void sw_load(void) { if (sw_on()) sw_load_now(); }   // pc_open_once, after the list: learning on from the start
// sw_save, after the .hot file is written: the capture pipelines whose entries it keeps (this run's, then the runs before's), written when there are any or were
static void sw_tf_save(const pn_sw_ent *keep, size_t kn) {
    pthread_mutex_lock(&g_sw_mu);
    size_t had = g_sw_tfln, want = g_sw_tfrn + g_sw_tfln, n = 0;
    pn_swtf_ent *e = want ? malloc(PN_SWTF_MAX * sizeof *e) : NULL;
    if (e) n = pn_swtf_keep(g_sw_tfr, g_sw_tfrn, g_sw_tfl, g_sw_tfln, keep, kn, e, PN_SWTF_MAX);
    pthread_mutex_unlock(&g_sw_mu);
    static _Atomic int wrote;   // (a file this run wrote, or read: rewritten when it empties)
    if (want && !e) return;   // (no memory: the file stays as it was)
    if (!n && !had && !atomic_load(&wrote)) { free(e); return; }
    size_t len = sizeof(pn_swtf_hdr) + n * sizeof(pn_swtf_ent); uint8_t *d = malloc(len);
    if (d) {
        pn_swtf_hdr h; memset(&h, 0, sizeof h); memcpy(h.magic, PN_SWTF_MAGIC, 8); h.n = (uint32_t)n; h.layout = vka_pw_layout(); h.ent_size = sizeof(pn_swtf_ent);
        memcpy(d, &h, sizeof h); if (n) memcpy(d + sizeof h, e, n * sizeof *e);
        char tmp[1300]; snprintf(tmp, sizeof tmp, "%s.tmp", g_sw_tf_path);
        if (pc_write_atomic(g_sw_tf_path, tmp, d, len)) atomic_store(&wrote, 1); else VRED_ONCE("Smoother next start: %s not written", g_sw_tf_path);
    }
    free(d); free(e);
}
// A capture pipeline the frame path made (pw_note, learning on): its record (key[0] the variant's base vertex shader), key bytes and the layout its variant was made
// with, into this run's table and the .hot file's run (sw_run_add)
static void sw_tf_note(vka_shader *const sh[5], const void *kb, uint32_t klen) {
    if (!sw_on() || klen > sizeof(vka_gkey) || !sh[0]->e) return;
    pn_swtf_ent e; memset(&e, 0, sizeof e);
    e.r.kind = VKA_PW_GFX; e.r.klen = klen; e.r.key[0] = sh[0]->e->key;
    for (int i = 1; i < 5; i++) { if (vka_shader_is_variant(sh[i])) return; e.r.key[i] = sh[i] ? sh[i]->key : 0; }
    memcpy(&e.k, kb, klen);
    if (!vka_tf_layout_of(sh[0], &e.L)) return;
    e.h = pn_swtf_hash(&e.r, &e.k);
    if (!pn_swtf_ok(&e)) return;
    pthread_mutex_lock(&g_sw_mu);
    int added = pn_swtf_add(&g_sw_tfr, &g_sw_tfrn, &g_sw_tfrcap, &e);
    pthread_mutex_unlock(&g_sw_mu);
    if (added) { static _Atomic int nlog; if (atomic_fetch_add(&nlog, 1) < 8) VLOG("Smoother next start: transform feedback capture pipeline of vertex shader %016llx kept for the next start", (unsigned long long)e.r.key[0]); }
    sw_run_add(e.h, 1);
}
static void sw_save(void) {   // save_now: this run's records and the runs before's (pn_sw_merge), when this run added any
    if (!g_sw_path[0] || !sw_on()) { atomic_store(&g_sw_dirty, 0); return; }   // (learning turned off: vka_pso_save's early return holds again)
    if (!atomic_exchange(&g_sw_dirty, 0)) return;
    pthread_mutex_lock(&g_sw_mu);
    size_t cap = g_sw_runn + g_sw_oldn; if (cap > PN_SW_MAX) cap = PN_SW_MAX;
    uint8_t *out = malloc(sizeof(pn_sw_hdr) + (cap ? cap : 1) * sizeof(pn_sw_ent));
    size_t n = out ? pn_sw_merge(g_sw_run, g_sw_runcap, g_sw_old, g_sw_oldn, (pn_sw_ent *)(out + sizeof(pn_sw_hdr)), cap, PN_SW_AGE_MAX) : 0;
    if (out) g_sw_next = (uint32_t)n;
    pthread_mutex_unlock(&g_sw_mu);
    if (!out) { atomic_store(&g_sw_dirty, 1); return; }
    pn_sw_hdr h; memset(&h, 0, sizeof h); memcpy(h.magic, PN_SW_MAGIC, 8); h.n = (uint32_t)n; h.layout = vka_pw_layout(); h.lib = g_pc_lib; memcpy(out, &h, sizeof h);
    char tmp[1300]; snprintf(tmp, sizeof tmp, "%s.tmp", g_sw_path);
    if (!pc_write_atomic(g_sw_path, tmp, out, sizeof h + n * sizeof(pn_sw_ent))) { atomic_store(&g_sw_dirty, 1); VRED_ONCE("Smoother next start: %s not written", g_sw_path); }
    else sw_tf_save((const pn_sw_ent *)(out + sizeof(pn_sw_hdr)), n);
    free(out);
}
// The switch turned while the game runs (Bridge.shaderWatchLearn): on, the pipelines this run added to the list so far count too; off, nothing more is kept and the
// file stays as it was. What this start made ahead was the start's: the next start follows the switch
void vka_pso_watch_learn(int on) {
    sw_on();   // (the environment's value read first, so the store below wins)
    int open = atomic_load_explicit(&g_sw_open, memory_order_acquire);
    if (on && open) sw_load_now();   // before learning counts as on: a save meanwhile would merge without the runs before's entries and lose them
    atomic_store(&g_sw_on, on ? 1 : 0);
    if (!on) atomic_store(&g_sw_dirty, 0);
    if (!on || !open) return;
    pthread_mutex_lock(&g_pw_mu);
    for (size_t o = g_pw_load_len; o + sizeof(pwrec) <= g_pw_len;) {
        pwrec r; memcpy(&r, g_pw_buf + o, sizeof r); const uint8_t *kb = g_pw_buf + o + sizeof r; o += pw_size(&r);
        if (!r.bad) sw_run_add(vka_pw_hash(&r, kb), 1);
    }
    pthread_mutex_unlock(&g_pw_mu);
}
// pw_start: the loaded records the runs before used go first in their kind's part, in the list's order (pn_sw_order); with only (a driver that does not prewarm),
// none of the others. *n and *nm follow. Returns their count; 0 and the order upstream's when not learning
static uint32_t sw_order(size_t *offs, uint32_t *n, uint32_t *nm, int only) {
    if (!sw_on() || !*n) return 0;
    pthread_mutex_lock(&g_sw_mu);
    uint64_t *set = NULL; size_t cap = 0, cnt = 0;
    for (size_t i = 0; i < g_sw_oldn; i++) pn_sw_set_add(&set, &cap, &cnt, g_sw_old[i].h);
    pthread_mutex_unlock(&g_sw_mu);
    uint8_t *hot = cnt ? calloc(*n, 1) : NULL, *mark = hot ? calloc(*n, 1) : NULL; uint32_t *order = mark ? malloc(*n * sizeof *order) : NULL;
    size_t *was = order ? malloc(*n * sizeof *was) : NULL;
    uint32_t hn = 0;
    if (was) {
        for (uint32_t i = 0; i < *n; i++) { pwrec r; memcpy(&r, g_pw_load + offs[i], sizeof r); hot[i] = (uint8_t)pn_sw_set_has(set, cap, vka_pw_hash(&r, g_pw_load + offs[i] + sizeof r)); }
        memcpy(was, offs, *n * sizeof *was);
        uint32_t m = pn_sw_order(hot, *n, nm, only, order, mark, &hn);
        for (uint32_t i = 0; i < m; i++) offs[i] = was[order[i]];
        *n = m;
        free(g_sw_mark); g_sw_mark = mark; mark = NULL;
    }
    free(hot); free(mark); free(order); free(was); free(set);
    return hn;
}
static void sw_step(uint32_t *cur) {   // pw_main, after each record: the start's count while it waits for the threads, and one of those done
    if (atomic_load(&g_pw_counting)) atomic_fetch_add(&g_pw_processed, 1);
    if (*cur != UINT32_MAX && g_sw_mark && *cur < g_pw_limit && g_sw_mark[*cur]) atomic_fetch_add(&g_sw_hot_done, 1);
    *cur = UINT32_MAX;
}
// vka_pso_prepare_launch: the start waits for those records only; the threads go on with the rest of the list in the background (where the driver prewarms it)
static void sw_wait_hot(void) {
    uint64_t t0 = now_ns();
    while (atomic_load(&g_sw_hot_done) < g_sw_hot_n && atomic_load(&g_pw_running) > 0 && !atomic_load(&g_pp_skip)) usleep(5000);
    for (int i = 0; i < g_pw_threads; i++) pthread_detach(g_pw_workers[i]);
    atomic_store(&g_pw_counting, 0); atomic_store(&g_sw_wait, 0);   // the start's progress is pp_prepare's from here (it counts in g_pw_processed); detached prewarm
                                                                     // workers keep running in the background without blocking pp_prepare
    uint32_t done = atomic_load(&g_sw_hot_done);
    VLOG("Smoother next start: %u of the %u pipelines the runs before used made before the game starts, in %.2f s%s%s", done, g_sw_hot_n, (now_ns() - t0) / 1e9,
         atomic_load(&g_pp_skip) ? " (Play anyway)" : done < g_sw_hot_n ? " (the threads stopped: memory)" : "",
         g_sw_only ? "; the rest of the list is not made ahead on this driver" : "; the rest of the list follows in the background");
}
// PEANUTS end
// Why a pipeline the frame path made was not made ahead (the first DM_VK_PREWARM_WHY of them, 64; 0 = none): the loaded list's records with the same shaders, and the
// fields in which the nearest of them differs from the key asked for. "no record with these shaders" = new to the list (an area or effect no earlier run reached: prewarm
// cannot help, only GPL or a faster compile); fields named = the list held a pipeline of the same shaders in another state (a state the key keeps that earlier runs did
// not meet, or a field the key should not keep because the pipeline does not depend on it)
// where: " on the frame path", or " in the background" for an asynchronous one (DM_VK_PSO_ASYNC; ms then counts from the miss)
static void pw_explain(int kind, vka_shader *const sh[5], const vka_gkey *k, uint32_t klen, double ms, int linked, const char *where) {
    static _Atomic int nlog; int lim = VKA_ENV("DM_VK_PREWARM_WHY", 64);
    if (!g_pw_load || atomic_load(&nlog) >= lim || atomic_fetch_add(&nlog, 1) >= lim) return;
    static const struct { const char *name; size_t lo, hi; } F[] = {
        {"colour formats", offsetof(vka_gkey, cfmt), offsetof(vka_gkey, dfmt)}, {"depth format", offsetof(vka_gkey, dfmt), offsetof(vka_gkey, sfmt)},
        {"stencil format", offsetof(vka_gkey, sfmt), offsetof(vka_gkey, ncolor)}, {"colour count", offsetof(vka_gkey, ncolor), offsetof(vka_gkey, samples)},
        {"samples", offsetof(vka_gkey, samples), offsetof(vka_gkey, topo)}, {"topology", offsetof(vka_gkey, topo), offsetof(vka_gkey, poly_mode)},
        {"polygon mode", offsetof(vka_gkey, poly_mode), offsetof(vka_gkey, depth_clamp)}, {"depth clamp", offsetof(vka_gkey, depth_clamp), offsetof(vka_gkey, a2c)},
        {"alpha to coverage", offsetof(vka_gkey, a2c), offsetof(vka_gkey, logic_en)}, {"logic op", offsetof(vka_gkey, logic_en), offsetof(vka_gkey, gl_depth)},
        {"GL depth", offsetof(vka_gkey, gl_depth), offsetof(vka_gkey, fs_variant)}, {"fragment variant", offsetof(vka_gkey, fs_variant), offsetof(vka_gkey, alpha_func)},
        {"alpha func", offsetof(vka_gkey, alpha_func), offsetof(vka_gkey, gs_fx)}, {"geometry claim", offsetof(vka_gkey, gs_fx), offsetof(vka_gkey, vin_u)},
        {"vertex input retype", offsetof(vka_gkey, vin_u), offsetof(vka_gkey, tex_u)}, {"texture retype", offsetof(vka_gkey, tex_u), offsetof(vka_gkey, att)}, {"blend", offsetof(vka_gkey, att), offsetof(vka_gkey, vin_static)},
        {"static vertex input", offsetof(vka_gkey, vin_static), sizeof(vka_gkey)}};
    enum { NF = sizeof F / sizeof F[0] };
    uint64_t want[5]; for (int i = 0; i < 5; i++) want[i] = sh[i] ? sh[i]->key : 0;
    int same_sh = 0, best = -1; unsigned bestmask = 0;
    for (size_t o = 0; o + sizeof(pwrec) <= g_pw_load_len;) {
        pwrec r; memcpy(&r, g_pw_load + o, sizeof r); const uint8_t *kb = g_pw_load + o + sizeof r; o += pw_size(&r);
        if (r.kind != kind || memcmp(r.key, want, sizeof want)) continue;
        same_sh++;
        vka_gkey rk; memset(&rk, 0, sizeof rk); memcpy(&rk, kb, r.klen < sizeof rk ? r.klen : sizeof rk);
        const uint8_t *a = (const uint8_t *)&rk, *b = (const uint8_t *)k; int nd = 0; unsigned mask = 0;
        for (int f = 0; f < NF; f++) { size_t hi = F[f].hi < klen ? F[f].hi : klen; if (F[f].lo < hi && memcmp(a + F[f].lo, b + F[f].lo, hi - F[f].lo)) { nd++; mask |= 1u << f; } }
        if (best < 0 || nd < best) { best = nd; bestmask = mask; }
    }
    char d[256] = ""; size_t q = 0;
    for (int f = 0; f < NF && q < sizeof d; f++) if (bestmask >> f & 1) q += (size_t)snprintf(d + q, sizeof d - q, "%s%s", q ? ", " : "", F[f].name);
    if (!same_sh) VLOG("pipeline made%s (%.1f ms%s), not in the prewarm list: no record with these shaders (%s %016llx fs %016llx; first met in this run)", where,
                       ms, linked ? ", linked" : "", kind == VKA_PW_MESH ? "mesh" : "vs", (unsigned long long)want[0], (unsigned long long)want[1]);
    else VLOG("pipeline made%s (%.1f ms%s), not in the prewarm list: %d records with these shaders, the nearest differs in %s", where,
              ms, linked ? ", linked" : "", same_sh, d[0] ? d : "nothing: the same key (the prewarm threads had not reached it yet)");
}
static gval *gfx_obtain(const gkey_full *fk, uint64_t h, size_t len, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k, int prewarm, int *made);
static VkPipeline cs_obtain(vka_shader *cs, const vka_layout *lay, int prewarm, int *made, uint64_t umask, uint64_t smask, uint64_t fmask, uint64_t h4mask, uint64_t h2mask, int frame);   // PEANUTS: fmask / h4mask / h2mask (vka_spv_img_floatize)
// MemAvailable in MiB (/proc/meminfo; 0 = not known)
static uint64_t mem_avail_mb(void) {
    FILE *f = fopen("/proc/meminfo", "r"); char line[128]; uint64_t kb = 0;
    while (f && fgets(line, sizeof line, f)) if (!strncmp(line, "MemAvailable:", 13)) { kb = strtoull(line + 13, NULL, 10); break; }
    if (f) fclose(f);
    return kb >> 10;
}
static _Atomic uint64_t g_pw_memwait_ns, g_pw_heavywait_ns;
// A record of a run that drew mesh draws through compute (vka_memu.c): a compute form or a vertex shader of a task / mesh shader, whose keys are no library keys
static int pw_memu_rec(const pwrec *r) {
    if (r->kind == VKA_PW_MESH) return 0;
    for (int s = 0; s < (r->kind == VKA_PW_CS ? 1 : 5); s++) if (r->key[s] && vka_shader_memu_key(r->key[s])) return 1;
    return 0;
}
// PEANUTS begin: Smoother next start (the quick menu's Peanuts tab: dev.peanuts.shaders.HostWatch through Bridge.shaderWatch, dm/peanuts/peanuts_shaderwatch.c).
// What the host learned while the game ran and what the next start makes ahead of the game, from the prewarm list itself, so the tab's numbers are this list's:
//   out[0]  1: this run keeps a prewarm list; 0: it keeps none (no DM_TEMP); -1: not read yet (the game has not drawn its first program)
//   out[1]  learning on: the pipelines this run made while the game ran (pw_note: on the frame path or in the background), which the next start makes first;
//           off: those of them new to the list
//   out[2]  the records the next start makes ahead on this driver: not dropped, of this driver's vertex input form (a record of the other form is another driver's),
//           no mesh record where mesh draws go through compute (pw_main skips those), at most DM_VK_PREWARM_MAX;
//           where the driver does not prewarm (DM_VK_PREWARM's default 0 on Qualcomm's driver before 512.800), with learning on the runs' records the next start
//           makes (sw_save), off 0
//   out[3]  the list's records in all (every driver's)
// A walk of the run's records under g_pw_mu: at most DM_VK_PREWARM_KEEP + this run's new ones, microseconds, called by the tab about once a second
void vka_pso_watch(int out[4]) {
    out[0] = -1; out[1] = out[2] = out[3] = 0;
    if (!atomic_load_explicit(&g_sw_open, memory_order_acquire)) return;
    out[0] = g_pw_path[0] ? 1 : 0;
    int sw = sw_on();
    out[1] = (int)atomic_load_explicit(sw ? &g_sw_learned : &g_sw_new, memory_order_relaxed);
    if (!out[0]) return;
    int ahead = VKA_ENV("DM_VK_PREWARM", V.qcom_old ? 0 : 4) > 0;
    uint32_t max = (uint32_t)VKA_ENV("DM_VK_PREWARM_MAX", 8192), here = 0, all = 0;
    pthread_mutex_lock(&g_pw_mu);
    for (size_t o = 0; o + sizeof(pwrec) <= g_pw_len;) {
        pwrec r; memcpy(&r, g_pw_buf + o, sizeof r); const uint8_t *kb = g_pw_buf + o + sizeof r; o += pw_size(&r);
        if (r.bad) continue;
        all++;
        if (!vka_pw_rec_ok(&r, kb) || (r.kind == VKA_PW_MESH && V.memu)) continue;
        if (r.kind == VKA_PW_GFX) { uint32_t vs = 0; if (r.klen >= offsetof(vka_gkey, vin_static) + sizeof vs) memcpy(&vs, kb + offsetof(vka_gkey, vin_static), sizeof vs);
                                    if (vs != (uint32_t)!V.vin_dyn) continue; }   // (as pw_main reads it: a short key has none)
        here++;
    }
    pthread_mutex_unlock(&g_pw_mu);
    if (ahead) { if (sw) { pthread_mutex_lock(&g_sw_mu); here += (uint32_t)(g_sw_tfrn > g_sw_tfln ? g_sw_tfrn : g_sw_tfln); pthread_mutex_unlock(&g_sw_mu); }   // (the capture pipelines: made too)
                 out[2] = (int)(here < max ? here : max); }
    else if (sw && !getenv("DM_VK_PREWARM")) { pthread_mutex_lock(&g_sw_mu); uint32_t nx = g_sw_next > g_sw_runn ? g_sw_next : (uint32_t)g_sw_runn; pthread_mutex_unlock(&g_sw_mu); out[2] = (int)(nx < max ? nx : max); }
    else out[2] = 0;
    out[3] = (int)all;
}
// PEANUTS end
// PEANUTS begin: Smoother next start (learning on): one of the capture pipelines the runs before made (sw_tf_*), by a prewarm thread before the list's records: its
// shaders from the library, the capture variant made with the layout it was learned with (vka_tf_learned), its pipeline as the frame path asks for it (the variant
// takes the base shader's layout, vka_draw.c). One whose shaders the library no longer has, which this device cannot capture, or of the other vertex input form, is
// skipped and ages out
static _Atomic uint32_t g_sw_tf_made, g_sw_tf_skip;
static void sw_tf_make(uint32_t t) {
    const pn_swtf_ent *e = &g_sw_tfl[t];
    vka_shader *sh[VKA_NSTAGE]; memset(sh, 0, sizeof sh);
    int bad = e->k.vin_static != (uint32_t)!V.vin_dyn;
    for (int s = 0; s < 5 && !bad; s++) if (e->r.key[s] && !(sh[s] = vka_shader_by_key(e->r.key[s]))) bad = 1;
    if (!bad && !(sh[0] = vka_tf_learned(sh[0], &e->L))) bad = 1;
    vka_layout lay;
    if (!bad && !vka_layout_of(sh, 0, &lay)) bad = 1;
    if (bad) { atomic_fetch_add(&g_sw_tf_skip, 1); atomic_fetch_add(&g_sw_hot_done, 1); return; }
    int tok = gate_enter(0, gate_heavy(sh[0], sh[1]));
    atomic_fetch_add(&g_pw_heavywait_ns, gate_hold(tok, sh[0]->key));
    t_sw_h = e->h;   // (the entry made notes it at its first use: sw_used)
    gkey_full fk; memset(&fk, 0, sizeof fk); memcpy(fk.sh, sh, sizeof fk.sh); fk.layout = lay.layout; fk.k = e->k;
    size_t len = e->k.vin_static ? sizeof fk : offsetof(gkey_full, k.va);
    int made = 0;
    gfx_obtain(&fk, fnv(&fk, len, 1469598103934665603ull), len, sh, &lay, &fk.k, 1, &made);
    gate_leave(tok);
    if (made) { atomic_fetch_add(&g_pw_made, 1); atomic_fetch_add(&g_sw_tf_made, 1); } else atomic_fetch_add(&g_pw_had, 1);
    atomic_fetch_add(&g_sw_hot_done, 1);
}
// PEANUTS end
static void *pw_main(void *a) {
    (void)a; pthread_setname_np(pthread_self(), "vk-prewarm"); vka_fp_host("vk-prewarm");
    setpriority(PRIO_PROCESS, 0, 10);   // this thread (Linux: per-thread nice), under the game's threads
    // PEANUTS: wait for the starter to publish how many threads it created.
    pthread_mutex_lock(&g_pw_start_mu); pthread_mutex_unlock(&g_pw_start_mu);
    const size_t *offs = g_pw_offsets;
    uint32_t n = g_pw_load_n, nm = g_pw_mesh_count, limit = g_pw_limit, me = atomic_fetch_add(&g_pw_tix, 1);
    // Every thread but the first waits while the phone has less than DM_VK_PREWARM_MEM_MB (default 2048) available: compiles take the driver hundreds of MB each, and
    // with the game's first 3D scene loaded the phone had 1.1-1.9 GB left; four threads then ran it out (Turnip run t-tur1c: MemAvailable 0.38 GB, mprotect failing with
    // ENOMEM, a crash at 83 s). The first thread goes on as the frame path would make the same pipelines one at a time anyway
    uint32_t mem_mb = (uint32_t)VKA_ENV("DM_VK_PREWARM_MEM_MB", 2048);
    // Each build goes through the gate (gate_enter: the frame's compiles first, as many at once as memory allows, a known long one alone) and holds while another build
    // of the same shader runs (gate_hold)
    uint32_t sw_cur = UINT32_MAX;   // PEANUTS: the record in hand, for sw_step (Smoother next start)
    for (;; sw_step(&sw_cur)) {   // PEANUTS: report each processed key while the start waits for them (sw_step, g_pw_counting)
        pause_point();
        vka_pwq_worker_yield(&g_pw_quiesce, &g_pp_skip);
        if (g_sw_only && mem_mb) { uint64_t av = mem_avail_mb(); if (av && av < mem_mb) { static _Atomic int once; if (!atomic_exchange(&once, 1)) VLOG("Smoother next start: the prewarm stopped at %llu MB available (DM_VK_PREWARM_MEM_MB=%u): this driver holds memory for each pipeline", (unsigned long long)av, mem_mb); break; } }   // PEANUTS: on a driver that does not prewarm, every thread stops (before the wait below, which would wait for a thread that stopped)
        if (me > 0 && mem_mb && !g_sw_only) { uint64_t t0 = 0, av; while ((av = mem_avail_mb()) && av < mem_mb && nm < limit && atomic_load(&g_pw_next) < limit - nm) { if (!t0) t0 = now_ns(); usleep(250000); pause_point(); }   // PEANUTS: !g_sw_only
                                if (t0) atomic_fetch_add(&g_pw_memwait_ns, now_ns() - t0); }
        if (g_sw_tf_n && !atomic_load(&g_pp_skip)) { uint32_t t = atomic_fetch_add(&g_sw_tf_next, 1); if (t < g_sw_tf_n) { if (!vka_pwq_worker_enter(&g_pw_quiesce, &g_pp_skip)) break; sw_tf_make(t); vka_pwq_worker_leave(&g_pw_quiesce); continue; } }   // PEANUTS: Smoother next start's capture pipelines first (sw_tf_make)
        uint32_t i = me == 0 ? atomic_fetch_add(&g_pw_next_mesh, 1) : nm;   // the mesh thread: the next mesh record while there is one
        if (i >= nm) { uint32_t q = atomic_fetch_add(&g_pw_next, 1); i = nm + q; }
        if (i >= limit || atomic_load(&g_pp_skip)) break;   // PEANUTS: match the startup progress total; Play anyway
        sw_cur = i;   // PEANUTS
        pwrec r; memcpy(&r, g_pw_load + offs[i], sizeof r);
        const uint8_t *kb = g_pw_load + offs[i] + sizeof r;
        vka_shader *sh[VKA_NSTAGE]; memset(sh, 0, sizeof sh); int bad = !vka_pw_rec_ok(&r, kb);
        if (bad) {}
        else if (!V.memu && pw_memu_rec(&r)) continue;   // (mesh draws native here: a run through compute's compute forms and vertex pipelines are not made, the record kept)
        else if (r.kind == VKA_PW_CS) { if (!(sh[5] = vka_shader_by_key(r.key[0]))) bad = 1; }
        else if (r.kind == VKA_PW_MESH && V.memu) continue;   // (mesh draws through compute: no mesh pipeline, the record kept; their compute forms and vertex pipelines have records of their own)
        else if (r.kind == VKA_PW_MESH) {   // the frame path's stages of a mesh draw (vka_draw.c): task 6, mesh 7, fragment 1
            if (!(sh[7] = vka_shader_by_key(r.key[0])) || !(sh[1] = vka_shader_by_key(r.key[1])) || (r.key[2] && !(sh[6] = vka_shader_by_key(r.key[2])))) bad = 1;
        }
        else {
            for (int s = 0; s < 5; s++) if (r.key[s] && vka_shader_variant_key(r.key[s])) bad = 2;   // an older list's instanced variant: dropped quietly
            for (int s = 0; s < 5 && !bad; s++) if (r.key[s] && !(sh[s] = vka_shader_by_key(r.key[s]))) bad = 1;
            // A mesh shader's generated vertex shader with a pixel shader whose inputs it does not write: no draw pairs them, so a record of an older host (before
            // 73ed0b5c a draw met twice in a look-ahead took its first meeting's vertex shader: peanuts-docs/reference/rendering.md "Mesh draws through compute matched to the
            // wrong meeting of a record"), which Qualcomm's driver refuses with -13 at every start. Dropped
            if (!bad && sh[0] && sh[0]->memu == 2 && !vka_memu_vs_feeds(sh[0], sh[1])) {
                bad = 3; static _Atomic int n; if (atomic_fetch_add(&n, 1) < 4) VLOG("prewarm: record of vertex %016llx and pixel %016llx dropped: the mesh shader's vertex shader does not write the pixel shader's inputs (a record of an older host)",
                                                                                (unsigned long long)sh[0]->key, (unsigned long long)sh[1]->key);
            }
        }
        vka_layout lay;
        if (!bad && !vka_layout_of(sh, r.kind == VKA_PW_CS, &lay)) bad = 1;
        int skip = 0;   // an instanced run's pipeline with instancing off: not made, kept in the list
        for (int s = 0; s < 2 && !bad && !skip && r.kind == VKA_PW_GFX; s++) if (r.inst[s] && !(sh[s] = vka_inst_variant(sh[s], sh[s]->e->stage * DMSH_VK_STAGE_BINDINGS + r.inst[s] - 1u))) skip = 1;
        if (skip) continue;
        int tok = -1;
        if (!bad) {   // through the gate after the frame's compiles (gate_enter), then held while another build of this shader runs (gate_hold)
            const vka_shader *pre = r.kind == VKA_PW_CS ? sh[5] : r.kind == VKA_PW_MESH ? sh[7] : sh[0];
            uint64_t key = pre ? pre->key : 0;
            while (atomic_load(&g_as_depth) > 0 && !atomic_load(&g_pw_counting)) { usleep(2000); pause_point(); }   // PEANUTS: while the game runs, not while a draw waits for its pipeline (as pf_main, opt_main)
            tok = gate_enter(0, gate_heavy(pre, r.kind == VKA_PW_CS ? NULL : sh[1]));
            atomic_fetch_add(&g_pw_heavywait_ns, gate_hold(tok, key));
        }
        int made = 0;
        t_sw_h = !bad && sw_on() ? vka_pw_hash(&r, kb) : 0;   // PEANUTS: the entry made from this record notes it (sw_used)
        if (bad) { atomic_fetch_add(&g_pw_bad, 1); pw_mark_bad(offs[i]); }
        else if (!vka_pwq_worker_enter(&g_pw_quiesce, &g_pp_skip)) { gate_leave(tok); break; }
        else {
            if (r.kind == VKA_PW_CS) { uint64_t m5[5] = {0, 0, 0, 0, 0}; if (r.klen == 16 || r.klen == 40) memcpy(m5, kb, r.klen); cs_obtain(sh[5], &lay, 1, &made, m5[0], m5[1], m5[2], m5[3], m5[4], 0); }   // PEANUTS: the retyped variant's masks (40: with float images)
            else {
                vka_gkey k; memset(&k, 0, sizeof k); memcpy(&k, kb, r.klen < sizeof k ? r.klen : sizeof k);
                if (k.vin_static != (uint32_t)!V.vin_dyn) {
                    // PEANUTS: count this as dropped on this driver, and keep the other vertex-input mode's key on disk.
                    bad = 1;
                    atomic_fetch_add(&g_pw_bad, 1);
                } else {
                    gkey_full fk; memset(&fk, 0, sizeof fk); memcpy(fk.sh, sh, sizeof fk.sh); fk.layout = lay.layout; fk.k = k;
                    size_t len = k.vin_static ? sizeof fk : offsetof(gkey_full, k.va);
                    gfx_obtain(&fk, fnv(&fk, len, 1469598103934665603ull), len, sh, &lay, &k, 1, &made);
                }
            }
            vka_pwq_worker_leave(&g_pw_quiesce);
        }
        gate_leave(tok);
        if (made) atomic_fetch_add(&g_pw_made, 1); else if (!bad) atomic_fetch_add(&g_pw_had, 1);
        setpriority(PRIO_PROCESS, 0, 10);   // back under the game's threads if a waiting frame path raised it (busy_wait)
    }
    if (atomic_fetch_add(&g_pw_done, 1) + 1 == (uint32_t)g_pw_threads) {
        free(g_pw_offsets);   // PEANUTS: the last worker releases the shared list
        free(g_sw_mark); g_sw_mark = NULL;   // PEANUTS: and Smoother next start's marks
        VLOG("prewarm: %u of %u pipeline keys in %.1f s on %d threads: %u made, %u already there, %u dropped (shaders no longer in the library, another device's keys); the frame path waited %.0f ms for them; "
             "threads waited %.1f s for memory (DM_VK_PREWARM_MEM_MB), %.1f s for a long compile (VKPG_HEAVY_MS)",
             (unsigned)(atomic_load(&g_pw_made) + atomic_load(&g_pw_had) + atomic_load(&g_pw_bad)), n, (now_ns() - g_pw_t0) / 1e9, g_pw_threads, (unsigned)atomic_load(&g_pw_made),
             (unsigned)atomic_load(&g_pw_had), (unsigned)atomic_load(&g_pw_bad), atomic_load(&g_pw_wait_ns) / 1e6, atomic_load(&g_pw_memwait_ns) / 1e9,
             atomic_load(&g_pw_heavywait_ns) / 1e9);
    }   // PEANUTS: end of the last-worker block
    atomic_fetch_sub(&g_pw_running, 1);   // PEANUTS
    return NULL;
}
// DM_VK_PREWARM threads (default 4, at most 4; 2 before 2026-11-08). With the pipeline cache warm a key costs a few milliseconds (297 in 0.1 s on 2 threads); with it
// cold each is a compile of 60-100 ms, some vertex and mesh ones 2-9 s on Qualcomm's compiler, and Ocarina of Time's title scene alone needs about 130, so the list is
// done before the game's first 3D frame only on more threads. They run at nice 10, under the game's threads, during logos and menus that leave most cores idle.
// Default off on Qualcomm's driver before 512.800 (V.qcom_old): 512.676 appears to keep about 6 MB of memory outside the process per pipeline (MemAvailable against the pipeline count), and the list's ~650 pipelines
// took MemAvailable from 3.3 GB to 1.1-1.6 GB in Fire Emblem Fortune's Weave's opening (321 made without it); the low-memory killer then ended the game in the class showcase. DM_VK_PREWARM=<n> wins
// PEANUTS: prepare one ordered list, then either detach or join its workers.
static void pw_start(int wait) {
    int nt = VKA_ENV("DM_VK_PREWARM", V.qcom_old ? 0 : 4);
    g_sw_tf_n = sw_on() && V.xfb ? (uint32_t)g_sw_tfln : 0;   // PEANUTS: Smoother next start's capture pipelines (sw_tf_make; none where the device cannot capture)
    int sw_only = nt <= 0 && !getenv("DM_VK_PREWARM") && sw_on() && g_sw_oldn && g_pw_load_n;   // PEANUTS: Smoother next start on a driver that does not prewarm
    if (sw_only) nt = 2;   // PEANUTS: the pipelines the runs before used, only, on two threads (sw_order; pw_main stops them when memory is short)
    uint32_t max = (uint32_t)VKA_ENV("DM_VK_PREWARM_MAX", 8192);
    if (nt <= 0 || !g_pw_load_n || !max) { if (g_pw_load_n) VLOG("prewarm: off (%s): %u keys not made ahead", getenv("DM_VK_PREWARM") ? "DM_VK_PREWARM=0" : "default on Qualcomm's driver before 512.800; DM_VK_PREWARM=4 on", g_pw_load_n); return; }
    if (nt > 4) nt = 4;
    g_pw_limit = max < g_pw_load_n ? max : g_pw_load_n;
    if (sw_on()) g_pw_limit = g_pw_load_n;   // PEANUTS: Smoother next start: every record ordered, the cap after sw_order (the runs before's records are never the ones it cuts)
    g_pw_offsets = malloc(g_pw_limit * sizeof *g_pw_offsets);
    if (!g_pw_offsets) return;
    // Mesh first (compiled by one worker), then compute, then graphics. Within each kind keep the first-use order.
    static const uint8_t rank[] = {VKA_PW_MESH, VKA_PW_CS, VKA_PW_GFX};
    uint32_t iout = 0;
    for (unsigned k = 0; k < sizeof rank; k++) {
        for (size_t off = 0; off < g_pw_load_len && iout < g_pw_limit;) {
            pwrec rec;
            memcpy(&rec, g_pw_load + off, sizeof rec);
            if (rec.kind == rank[k] || (rank[k] == VKA_PW_GFX && rec.kind > VKA_PW_MESH)) g_pw_offsets[iout++] = off;
            off += pw_size(&rec);
        }
        if (!k) g_pw_mesh_count = iout;
    }
    g_pw_limit = iout;
    // PEANUTS begin: Smoother next start (learning on): the records the runs before used first, and the start waits for them alone (sw_wait_hot), with a cold
    // pipeline cache too; on a driver that does not prewarm, only those are made
    g_sw_hot_n = sw_order(g_pw_offsets, &g_pw_limit, &g_pw_mesh_count, sw_only);
    if (g_pw_limit > max) { g_pw_limit = max; if (g_pw_mesh_count > max) g_pw_mesh_count = max; }
    if (g_sw_mark) { uint32_t c = 0; for (uint32_t i = 0; i < g_pw_limit; i++) c += g_sw_mark[i]; g_sw_hot_n = c; }
    g_sw_hot_n += g_sw_tf_n;   // (the capture pipelines are the runs before's too: made first, waited for)
    g_sw_only = sw_only; g_sw_wait = g_pw_startup && g_sw_hot_n > 0;
    if (g_sw_wait) wait = 0;   // (a cold cache too: the start waits for those, the rest is made in the background)
    if (sw_on()) VLOG("Smoother next start: %u of the list's %u pipelines are ones the runs before used, and %u transform feedback capture pipelines: made first%s%s", g_sw_hot_n - g_sw_tf_n, g_pw_load_n, g_sw_tf_n,
                      g_sw_wait ? ", before the game starts" : wait ? ", the start waits for the whole list (a cold pipeline cache)" : "", sw_only ? ", and only they (this driver does not prewarm)" : "");
    if (!g_pw_limit && !g_sw_tf_n) { free(g_pw_offsets); g_pw_offsets = NULL; return; }
    // PEANUTS end
    heavy_load();   // the shaders earlier runs found long on this driver (build_end)
    g_pw_t0 = now_ns();
    pthread_mutex_lock(&g_pw_start_mu);   // PEANUTS: publish worker count before workers enter the loop
    for (int i = 0; i < nt; i++) {
        pthread_t *thread = &g_pw_workers[g_pw_threads];
        atomic_fetch_add(&g_pw_running, 1);   // PEANUTS
        if (pthread_create(thread, NULL, pw_main, NULL)) { atomic_fetch_sub(&g_pw_running, 1); continue; }   // PEANUTS: g_pw_running
        if (!wait && !g_sw_wait) pthread_detach(*thread);   // PEANUTS: g_sw_wait (sw_wait_hot detaches them)
        g_pw_threads++;
    }
    if ((wait || g_sw_wait) && g_pw_threads) {   // PEANUTS: g_sw_wait
        atomic_store(&g_pw_counting, 1);   // PEANUTS (the threads wait on g_pw_start_mu until it is unlocked below)
        atomic_store(&g_pw_start_total, (int)(wait ? g_pw_limit : g_sw_hot_n));   // PEANUTS: g_sw_hot_n
        VLOG("startup prewarm: preparing %u pipeline keys before guest entry", wait ? g_pw_limit : g_sw_hot_n);   // PEANUTS: g_sw_hot_n (the rest of the list goes on in the background)
    }
    if (!g_pw_threads) free(g_pw_offsets);
    pthread_mutex_unlock(&g_pw_start_mu);
    VLOG("prewarm: %u pipeline keys made ahead on %d background threads (DM_VK_PREWARM=0 off)", g_pw_load_n, g_pw_threads);
}

// ---------- Graphics pipelines: the lookup ----------
// The entry of a key, made by this thread when no one has it (made = 1). A key another thread is making (busy): the frame path waits for it (the time goes to the [longframe]
// line's prewarm wait), a prewarm thread goes on to its next key
// The frame path waits for another thread making the same key (caller holds g_mu). A prewarm thread runs at nice 10, under the game's threads, so the frame waited for a
// low-priority build (a priority inversion, worse than making it itself): that thread is raised to the waiter's priority for the rest of its build (pw_main puts itself back
// at nice 10 before its next key)
static void busy_wait(gval *g) {
    uint64_t t0 = now_ns();
    if (g->pw && g->tid > 0) { errno = 0; int me = getpriority(PRIO_PROCESS, 0); if (!(me == -1 && errno)) setpriority(PRIO_PROCESS, (id_t)g->tid, me); }
    while (g->busy) pthread_cond_wait(&g_busy_cv, &g_mu);
    atomic_fetch_add(&g_pw_wait_ns, now_ns() - t0);
}
// DM_VK_PSO_ASYNC=N (restart; default 0 = off): a stopgap for frame-path pipelines on slow compilers (Turnip on the Adreno 740 made Donkey Kong Bananza's fragment shader
// libraries in 77-213 ms, 96 pipelines and 13.7 s of frame waits in 40 s of wall punching). The frame path still makes the cache-only try (a fraction of a millisecond when
// the pipeline cache has it); on a miss the entry is made on one of N background threads (at most 4) and its draws are skipped until it is there, as Eden's asynchronous
// shaders do. A skipped draw is missing from that frame only, except where the game keeps what it drew (a texture drawn once and reused): that stays wrong until redrawn.
// Mesh pipelines are still made on the frame path; compute pipelines go through the same queue (DM_VK_CS_ASYNC, cs_obtain). Open: the cause, slow library compiles on
// Turnip, is not addressed. cs: a compute job (sh[5] its shader, g an entry of g_cs; len, k unused)
typedef struct as_job { struct as_job *next; gval *g; size_t len; vka_shader *sh[VKA_NSTAGE]; vka_layout lay; vka_gkey k; uint64_t t0, cost; int cs; uint64_t um, sm, fm, h4, h2; } as_job;   // PEANUTS: um, sm (a retyped compute variant)
static as_job *g_as_head, **g_as_tail = &g_as_head; static pthread_mutex_t g_as_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_as_cv = PTHREAD_COND_INITIALIZER;
static _Atomic uint64_t g_as_queued, g_as_made, g_as_skips, g_as_ns, g_as_lat_max_ns; static _Atomic int g_as_depth, g_as_depth_max;
// PEANUTS begin: whether the frame path's last lookup that returned no pipeline did so because a background thread is to make it, not because the driver refused it
// (the replay thread's only, as the lookups), and how many pipelines the asynchronous threads have queued or are making: vka_draw.c counts those skips apart from the
// driver's refusals, and the "Preparing graphics" notice says while they happen (vka_warmnote.h)
static int g_last_pending;
int vka_pso_last_pending(void) { return g_last_pending; }
// (a draw may also be skipped for a pipeline a prewarm thread is making, which is in no queue: counted as one while those threads run, so the notice stays up)
int vka_pso_waiting(void) { int d = atomic_load_explicit(&g_as_depth, memory_order_relaxed); if (d < 0) d = 0; return d + (atomic_load_explicit(&g_pw_running, memory_order_relaxed) > 0 && !d ? 1 : 0); }
// PEANUTS end
// The queue's order (vka_psogate.h vkpg_take_oldest): the job of least predicted cost first, the oldest in its turn; after VKPG_FAIR_MS the oldest job takes turns with the cheapest. Under g_as_mu: g_as_credit (ns)
// PEANUTS: the draws not skipped (vka_gfx_pipeline_now): their pipelines by reason (vka_psosync.h: a small target, memory written), the frame time they took, and
// of them those the pipeline cache held after all and those a background thread was already making (waited for)
static _Atomic uint64_t g_sp_n[2], g_sp_ns, g_sp_cached, g_sp_waited;
static int64_t g_as_credit; static uint64_t g_as_cheap_n, g_as_old_n, g_as_lat_cheap_ns, g_as_lat_old_ns;
// A job's predicted cost: the SPIR-V bytes of its stages (a library part's compile on Turnip grew with them: ~25-170 ms under 70 KB, 1.6-3.8 s for the market's
// shaders of 88-130 KB), a shader in the .heavy list (it took VKPG_HEAVY_MS or more before) counted as 64 MiB more, so after every unknown one
static uint64_t as_cost(vka_shader *const sh[VKA_NSTAGE]) {
    uint64_t c = 0;
    for (int i = 0; i < VKA_NSTAGE; i++) {   // every stage: a mesh pipeline's task and mesh shaders (6, 7) too
        const vka_shader *s = sh[i]; if (!s) continue;
        const dmsh_vk_module *m = s->lib && s->e ? vka_shlib_module(s->lib, s->e, DMSH_VK_MOD_BASE) : NULL;
        c += m ? m->size : 65536;
        if (heavy_has(s->key)) c += 64ull << 20;
    }
    return c;
}
static void gfx_build(gval *g, size_t len, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k, int prewarm, int async, uint64_t t_make);
static int gfx_fetch_link(gval *g, size_t len, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k, uint64_t t_make);   // PEANUTS
static _Atomic uint64_t g_as_fetched;   // PEANUTS: queued misses linked from parts that came into the cache meanwhile, without the gate (gfx_fetch_link)
static void cs_build(gval *g, vka_shader *cs, const vka_layout *lay, VkShaderModule csm, uint64_t umask, uint64_t smask, uint64_t fmask, uint64_t h4mask, uint64_t h2mask, int prewarm, int async);   // PEANUTS: fmask / h4mask / h2mask (vka_spv_img_floatize)
// PEANUTS begin: the compute warm-up (2026-11-21, after nx2androidX's compute_warm, gfx_vk_exec_xfb.inc). A compute pipeline depends only on its shader and the layout
// its bindings give, so every compute shader of the game's library can be made before the game first dispatches it, with no recording: a first dispatch otherwise made
// it on the frame path (45-105 ms each on Adreno by nx2androidX's count, Ocarina of Time's 3d0d6d61bb9076e7 3.1 s) or, asynchronous, skipped the dispatch until it was
// there. The prewarm list covers only what earlier runs met (none on a first run of a title without a seed). One thread at nice 10 through the gate after the frame's
// compiles (gate_enter 0), cheapest first (as_cost), after the startup prewarm and the list's threads are done; shaders in the .heavy list (long on this driver before) and
// retyped variants (integer images: their masks are known at the dispatch only; the prewarm list's klen 16 records hold those) are left out. A library with more than
// DM_VK_CS_WARM max=<n> (default 256) compute shaders is left alone: nx2androidX's Monster Hunter Rise (4096 or more) ran a phone out of GPU memory. DM_VK_CS_WARM: 1 on
// Turnip, 0 elsewhere (measured on Turnip only; on Qualcomm's driver before 512.800 a pipeline also holds ~6 MB outside the process); 0 / 1 to choose
typedef struct { vka_shader *sh; uint64_t cost; } cw_item;
static int cw_cmp(const void *a, const void *b) { uint64_t x = ((const cw_item *)a)->cost, y = ((const cw_item *)b)->cost; return x < y ? -1 : x > y; }
static void *cw_main(void *a) {
    (void)a; pthread_setname_np(pthread_self(), "vk-cswarm"); vka_fp_host("vk-cswarm");
    setpriority(PRIO_PROCESS, 0, 10);
    while (atomic_load(&g_pw_running) > 0 || atomic_load(&g_pp_busy)) usleep(200000);   // PEANUTS: the prewarm list and pp_prepare first (its compute records are what the game met; the startup wait is theirs)
    int cap = (int)VKA_ENV_OPT("DM_VK_CS_WARM", "max", 256); if (cap < 1) return NULL;
    uint64_t *keys = malloc((size_t)cap * sizeof *keys); cw_item *it = malloc((size_t)cap * sizeof *it);
    int n = keys && it ? vka_shader_lib_stage_keys(DMSH_VK_STAGE_CS, keys, cap) : -1;
    if (n > cap) { VLOG("compute warm-up: none, the library has %d compute shaders (more than DM_VK_CS_WARM=1,max=%d)", n, cap); n = -1; }
    if (n <= 0) { free(keys); free(it); return NULL; }
    heavy_load();
    uint64_t t0 = now_ns(); int m = 0, made = 0, had = 0, heavy = 0, bad = 0;
    for (int i = 0; i < n; i++) {
        if (heavy_has(keys[i])) { heavy++; continue; }
        vka_shader *sh = vka_shader_by_key(keys[i]); if (!sh) { bad++; continue; }
        vka_shader *s7[VKA_NSTAGE] = {0}; s7[5] = sh;
        it[m].sh = sh; it[m].cost = as_cost(s7); m++;
    }
    qsort(it, (size_t)m, sizeof *it, cw_cmp);
    uint32_t mem_mb = (uint32_t)VKA_ENV("DM_VK_PREWARM_MEM_MB", 2048);
    uint64_t stop_ms = (uint64_t)VKA_ENV_OPT("DM_VK_CS_WARM", "stop", 1000); int stopped = 0;
    for (int i = 0; i < m && !atomic_load(&g_pp_skip); i++) {
        pause_point();
        uint64_t av; while (mem_mb && (av = mem_avail_mb()) && av < mem_mb / 2) { usleep(250000); pause_point(); }   // (half the prewarm's threshold: one thread)
        vka_shader *s7[VKA_NSTAGE] = {0}; s7[5] = it[i].sh; vka_layout lay;
        if (!vka_layout_of(s7, 1, &lay)) { bad++; continue; }
        while (atomic_load(&g_as_depth) > 0) { usleep(2000); pause_point(); }   // PEANUTS: not while a draw or dispatch waits for its pipeline (as pf_main, opt_main)
        int tok = gate_enter(0, 0); gate_hold(tok, it[i].sh->key);
        int mk = 0; uint64_t tb = now_ns(); cs_obtain(it[i].sh, &lay, 1, &mk, 0, 0, 0, 0, 0, 0);   // PEANUTS: fmask / h4mask / h2mask (vka_spv_img_floatize)
        gate_leave(tok);
        if (mk) made++; else had++;
        // Cheapest first, so one build past DM_VK_CS_WARM stop=<ms> (default 1000; 0 never) means the rest cost as much or more: stopped there. Hyrule Warriors: Age of
        // Calamity's library has 241 compute shaders, and the warm-up took 17 s of the one background slot on Turnip, builds of 1.2-2.6 s among them, of shaders
        // the game dispatches retyped (a variant of its own) or not at all; Super Mario Odyssey's 41 take 51-103 ms each (2026-11-21)
        if (mk && stop_ms && now_ns() - tb > stop_ms * 1000000ull) { stopped = m - i - 1; break; }
        setpriority(PRIO_PROCESS, 0, 10);   // (a waiting frame path may have raised it: busy_wait)
    }
    VLOG("compute warm-up: %d of the library's %d compute shaders made ahead in %.1f s (%d already there, %d left out as long on this driver, %d not made, %d left after a "
         "build past DM_VK_CS_WARM stop=%llu)", made, n, (now_ns() - t0) / 1e9, had, heavy, bad, stopped, (unsigned long long)stop_ms);
    free(keys); free(it);
    return NULL;
}
static void cw_start(void) {
    if (!VKA_ENV("DM_VK_CS_WARM", V.driver_id == VK_DRIVER_ID_MESA_TURNIP)) return;   // PEANUTS: Turnip only by default (above)
    pthread_t th; if (!pthread_create(&th, NULL, cw_main, NULL)) pthread_detach(th);
}
// PEANUTS end
static void *as_main(void *a) {
    (void)a; pthread_setname_np(pthread_self(), "vk-psoasync"); vka_fp_host("vk-psoasync");
    setpriority(PRIO_PROCESS, 0, 10);   // under the game's threads, as the prewarm threads: no frame waits for these builds (their draws are skipped instead)
    for (;;) {
        pause_point();
        pthread_mutex_lock(&g_as_mu);
        while (!g_as_head) pthread_cond_wait(&g_as_cv, &g_as_mu);
        // The oldest (the head) in its turn, else the cheapest (the first of least cost: arrival order among equals)
        as_job **pp = &g_as_head; int oldest = 1;
        if (!vkpg_take_oldest(now_ns() - g_as_head->t0, VKPG_FAIR_NS, g_as_credit)) {
            for (as_job **q = &g_as_head; *q; q = &(*q)->next) if ((*q)->cost < (*pp)->cost) pp = q;
            oldest = pp == &g_as_head;   // (the cheapest is the oldest: counted as an oldest pick)
        }
        as_job *j = *pp; *pp = j->next;
        if (g_as_tail == &j->next) g_as_tail = pp;
        pthread_mutex_unlock(&g_as_mu);
        const vka_shader *pre = j->cs ? j->sh[5] : j->sh[7] ? j->sh[7] : j->sh[0];
        uint64_t key = pre ? pre->key : (j->sh[1] ? j->sh[1]->key : 0);
        pthread_mutex_lock(&g_mu); j->g->tid = gettid(); pthread_mutex_unlock(&g_mu);   // PEANUTS: a draw that is not skipped may wait for this build and raise this thread (vka_gfx_pipeline_now)
        if (!j->cs && gfx_fetch_link(j->g, j->len, j->sh, &j->lay, &j->k, j->t0)) {   // PEANUTS: its parts came into the cache while it was queued: linked without the gate
            atomic_fetch_sub(&g_as_depth, 1); atomic_fetch_add(&g_as_made, 1); atomic_fetch_add(&g_as_fetched, 1); free(j); continue;
        }
        int tok = gate_enter(1, gate_heavy(pre, j->cs ? NULL : j->sh[1]));   // the frame's: its draws (dispatches) are skipped until it is made, so it goes before the speculative ones
        gate_hold(tok, key);
        uint64_t t0 = now_ns();
        if (j->cs) cs_build(j->g, j->sh[5], &j->lay, j->um | j->sm | j->fm ? vka_shader_img_module(j->sh[5], j->um, j->sm, j->fm, j->h4, j->h2) : vka_shader_cs_module(j->sh[5]), j->um, j->sm, j->fm, j->h4, j->h2, 0, 1);   // PEANUTS: a retyped variant's module
        else gfx_build(j->g, j->len, j->sh, &j->lay, &j->k, 0, 1, j->t0);
        gate_leave(tok);
        setpriority(PRIO_PROCESS, 0, 10);   // PEANUTS: back under the game's threads if a waiting draw raised it (vka_gfx_pipeline_now)
        uint64_t t1 = now_ns(), lat = t1 - j->t0, cur = atomic_load(&g_as_lat_max_ns);
        while (lat > cur && !atomic_compare_exchange_weak(&g_as_lat_max_ns, &cur, lat)) {}
        pthread_mutex_lock(&g_as_mu);
        if (oldest) { g_as_credit -= (int64_t)(t1 - t0); g_as_old_n++; g_as_lat_old_ns += lat; } else { g_as_credit += (int64_t)(t1 - t0); g_as_cheap_n++; g_as_lat_cheap_ns += lat; }
        if (g_as_credit > (int64_t)VKPG_FAIR_NS) g_as_credit = (int64_t)VKPG_FAIR_NS;   // (cheap time saved up while nothing was old does not buy a run of oldest picks later)
        pthread_mutex_unlock(&g_as_mu);
        atomic_fetch_add(&g_as_ns, t1 - t0); atomic_fetch_add(&g_as_made, 1); atomic_fetch_sub(&g_as_depth, 1);
        free(j);
    }
    return NULL;
}
static int g_as_n;
static void as_start(void) {
    int v = VKA_ENV("DM_VK_PSO_ASYNC", 0); v = v < 0 ? 0 : v > 4 ? 4 : v;
    for (int i = 0; i < v; i++) { pthread_t th; if (!pthread_create(&th, NULL, as_main, NULL)) { pthread_detach(th); g_as_n++; } }
    if (v) VLOG("asynchronous pipelines: %d of %d background threads (DM_VK_PSO_ASYNC): a pipeline the cache lacks is made off the frame path and its draws are skipped until then", g_as_n, v);
}
static int as_threads(void) { static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, as_start); return g_as_n; }
static void as_queue(gval *g, size_t len, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k, uint64_t t0) {
    as_job *j = malloc(sizeof *j);
    if (!j) { gfx_build(g, len, sh, lay, k, 0, 0, t0); return; }
    j->next = NULL; j->g = g; j->len = len; memcpy(j->sh, sh, sizeof j->sh); j->lay = *lay; j->k = *k; j->t0 = t0; j->cost = as_cost(sh); j->cs = 0;
    int d = atomic_fetch_add(&g_as_depth, 1) + 1, m = atomic_load(&g_as_depth_max);
    while (d > m && !atomic_compare_exchange_weak(&g_as_depth_max, &m, d)) {}
    atomic_fetch_add(&g_as_queued, 1);
    pthread_mutex_lock(&g_as_mu); *g_as_tail = j; g_as_tail = &j->next; pthread_cond_signal(&g_as_cv); pthread_mutex_unlock(&g_as_mu);
}
void vka_pso_async_line(char *out, size_t n) {
    if (!n) return;
    out[0] = 0;
    if (as_threads() <= 0) return;
    pthread_mutex_lock(&g_as_mu);
    uint64_t cn = g_as_cheap_n, on = g_as_old_n; double cl = cn ? g_as_lat_cheap_ns / 1e6 / cn : 0.0, ol = on ? g_as_lat_old_ns / 1e6 / on : 0.0;
    pthread_mutex_unlock(&g_as_mu);
    // PEANUTS: "not skipped ..." (the pipelines of the draws that are not skipped: made on the frame path), after the skipped count so a cut line still has it
    snprintf(out, n, "asynchronous: %llu queued, %llu made (%llu of them linked from parts without the gate; %.0f ms in all, longest wait from the miss %.0f ms), deepest queue %d, draws skipped waiting %llu, "
             "not skipped %llu pipelines of small targets + %llu writing memory (%.0f ms of frame time, %llu were in the cache, %llu waited for a background thread); "   // PEANUTS
             "background compiles %d at once (%s), their gate held the frame's %.0f ms and the speculative ones %.0f ms; "
             "taken least cost first, the oldest in turn: %llu cheapest (mean wait %.0f ms), %llu oldest (mean wait %.0f ms)",
             (unsigned long long)atomic_load(&g_as_queued), (unsigned long long)atomic_load(&g_as_made), (unsigned long long)atomic_load(&g_as_fetched), atomic_load(&g_as_ns) / 1e6, atomic_load(&g_as_lat_max_ns) / 1e6,   // PEANUTS: g_as_fetched
             atomic_load(&g_as_depth_max), (unsigned long long)atomic_load(&g_as_skips),
             (unsigned long long)atomic_load(&g_sp_n[0]), (unsigned long long)atomic_load(&g_sp_n[1]), atomic_load(&g_sp_ns) / 1e6,   // PEANUTS
             (unsigned long long)atomic_load(&g_sp_cached), (unsigned long long)atomic_load(&g_sp_waited), atomic_load(&g_gate_slots), "by memory, DM_VK_PSO_SLOTS",
             atomic_load(&g_gate_frame_wait_ns) / 1e6, atomic_load(&g_gate_spec_wait_ns) / 1e6,
             (unsigned long long)cn, cl, (unsigned long long)on, ol);
}
// PEANUTS begin: programs prepared before they are drawn.
// The build translates a game's shaders to SPIR-V, but the GPU driver still compiles each to its own code, and until 2026-11-20 it did so at a program's first draw:
// with DM_VK_PSO_ASYNC that draw, and every draw of the program until its parts were compiled, was skipped (black or missing geometry on a first run), and without it
// the frame waited (10-30 ms a shader part on the AYN Thor's Turnip, one compile at a time). The compile of a shader part needs the shaders and their layout, not the
// draw's state (the state is in the vertex input and fragment output parts, which compile nothing), so it is done ahead:
//  - the profile lists the game's programs (dm/games/<id>/shader_pairs.tsv, pso_pairs.tsv: the vertex and pixel shader of every variation in the game's files; the
//    launcher makes them into <id>.pairs, DM_PROFILE_PAIRS). vka_pso_prepare_launch compiles their shader parts into the driver's cache before the game starts, behind the launcher's
//    "Preparing shaders" progress (pp_prepare): once per driver and shader library, minutes for a large game (Super Mario Odyssey: 20,741 pairs);
//  - a program the game sets that the list lacks (nvnProgramSetShaders, mtl_prog_prefetch) is kept in a list beside the prewarm list (<prewarm list>.programs2) and its
//    parts are compiled on a background thread while no draw waits for a pipeline (pf_main); the next start prepares what that thread did not reach;
//  - a draw whose pipeline is missing fetches its shader parts from the driver's cache and links them on the frame path (gfx_obtain: no compile, the link 0.02 ms).
// The parts are compiled for the state most draws have (the base modules, one sample, no alpha test, filled polygons, no depth clamp, the depth mode of the last run):
// a draw with another state misses as before (queued, skipped until made). Super Mario Odyssey sets 26,874 programs while it boots and draws with about 300 of them
// in its first minute and a half: compiled as they were set, in order, the first run's draws waited behind them (14,156 skipped against 1,507), hence the list.
// Switches (restart): DM_VK_PSO_PREP=0 no preparing step, DM_VK_PSO_PREP_THREADS (default 4) its threads, DM_VK_PSO_PREFETCH=0 no background compiles of the
// programs the game sets, DM_VK_PSO_LINK_NOW=0 no fetch and link on the frame path
// A program: its stage keys as nvnProgramSetShaders makes them (prog_key), and the state its shader parts are keyed by when a draw asked for other than the usual
// (all zero, samples 1: what a program set by the game or listed by the profile is prepared with). 64 bytes in the learned programs' file
typedef struct { uint8_t md[6][8]; uint8_t n, fs_variant, alpha_func, a2c, samples, depth_clamp, poly_mode, pad; uint32_t vin_u, vin_s; } prec;
_Static_assert(sizeof(prec) == 64, "prec is a file record");
typedef struct { prec p; uint64_t tex_u[5], tex_s[5]; } lrec;
_Static_assert(sizeof(lrec) == 144, "lrec is a PNTPGRP3 file record");
_Static_assert(offsetof(lrec, tex_s) == offsetof(lrec, tex_u) + sizeof(((lrec *)0)->tex_u), "no padding between tex_u and tex_s");
typedef struct { uint64_t magic, rec_size; } plearn_hdr;
_Static_assert(sizeof(plearn_hdr) == 16, "plearn_hdr is 16 bytes");
#define PLEARN_MAGIC 0x3350524750544e50ull   // "PNTPGRP3"; an older build reading a PNTPGRP3 .programs2 reads it as 64-byte prec records (misaligned entries fail n > 6 or shader lookup harmlessly)
typedef struct { uint64_t magic, lib, pairs_id; uint32_t pairs_done, learn_done, depth_zero, learn_main; } pstamp;   // PEANUTS: learn_main (was pad, 0): of learn_done, those in the main file (the rest in <parts>.delta)
#define PSTAMP_MAGIC 0x3250524750544e50ull   // "PNTPGRP2"
#define PSTAMP_LM_SET 0x80000000u   // PEANUTS: learn_main written by a host with the in-game cache (an older stamp has 0 there: its pad)
static lrec *g_pairs, *g_learn; static size_t g_npairs, g_nlearn, g_learn_cap, g_learn_saved; static uint64_t g_pairs_id; static int g_learn_upgraded;
static uint64_t *g_pl_set; static size_t g_pl_cap, g_pl_n;   // the programs known (pairs and learned), by a hash free of the stages' order; under g_pl_mu
static pthread_mutex_t g_pl_mu = PTHREAD_MUTEX_INITIALIZER;
static _Atomic uint32_t g_pairs_done, g_learn_done; static _Atomic int g_prep_depth_zero = -1;   // -1: no run has said yet
static char g_pcl_path[1100], g_pl_path[1200]; static uint64_t g_pcl_saved, g_pcl_save_ns;
static char g_pcd_path[1200]; static uint32_t g_learn_main; static int g_pcl_fold;   // PEANUTS: the in-game parts cache's file, the learned programs the main file holds, a delta merged at the start (pcl_fold saves the main file)
static _Atomic uint64_t g_pp_made, g_pp_none, g_pp_ns, g_pp_quick;   // PEANUTS: g_pp_quick
static _Atomic uint64_t g_pf_set, g_pf_new, g_pf_made, g_pf_ns;
static _Atomic uint64_t g_ln_n, g_ln_ns, g_ln_max_ns, g_ln_unready;   // the frame path's links (gfx_obtain) and the misses whose shader parts the cache lacked
// PEANUTS: those misses by what the lists held (every one, not only the 60 logged): the program in no list, listed but drawn with another state (a vertex format retype,
// more samples, an alpha test...), listed with the state drawn (prepared for another depth mode or layout, or not prepared yet). And the pipeline state the frame path
// fills before its tries (pstate_fill: the shader modules made again after the preparing step dropped them), untimed before
static _Atomic uint64_t g_mr_unlisted, g_mr_state, g_mr_listed, g_pfill_n, g_pfill_ns, g_pfill_max_ns;
// The whole lists are prepared only where memory allows: the driver keeps a parts cache in memory once read (Super Mario Odyssey's 251 MB of parts: 460 MB more
// at the end of the same route on the AYN Thor). Under 10000 MiB of RAM only the programs whose draws missed are learned and
// prepared, not the profile's lists nor every program the game sets. DM_VK_PSO_PREP=2: the whole lists whatever the memory
static int prep_full(void) {
    static _Atomic int v = -1; int r = atomic_load(&v);
    if (r >= 0) return r;
    FILE *f = fopen("/proc/meminfo", "r"); char line[128]; uint64_t kb = 0;
    while (f && fgets(line, sizeof line, f)) if (!strncmp(line, "MemTotal:", 9)) { kb = strtoull(line + 9, NULL, 10); break; }
    if (f) fclose(f);
    r = VKA_ENV("DM_VK_PSO_PREP", 1) >= 2 || (kb >> 10) >= (uint64_t)10000;
    atomic_store(&v, r);
    return r;
}
static int link_now_on(void) { static int v = -1; if (v < 0) v = VKA_ENV("DM_VK_PSO_LINK_NOW", 1) != 0; return v; }
static uint64_t prec_hash(const prec *r) {
    uint64_t h = 0;
    for (unsigned i = 0; i < r->n && i < 6; i++) h += fnv(r->md[i], 8, 1469598103934665603ull) * 0x9e3779b97f4a7c15ull;
    h ^= fnv(&r->fs_variant, sizeof *r - offsetof(prec, fs_variant), 1469598103934665603ull) * ((r->fs_variant | r->alpha_func | r->a2c | r->depth_clamp | r->poly_mode | r->pad | r->vin_u | r->vin_s | (r->samples > 1)) ? 1 : 0);
    return h ? h : 1;
}
static uint64_t lrec_hash(const lrec *r) {
    uint64_t h = prec_hash(&r->p), tx = 0;
    for (int i = 0; i < 5; i++) tx |= r->tex_u[i] | r->tex_s[i];
    if (tx) { h ^= fnv(r->tex_u, sizeof r->tex_u + sizeof r->tex_s, 1469598103934665603ull); if (!h) h = 1; }
    return h;
}
static size_t plearn_parse(const uint8_t *buf, size_t len, lrec *dst, size_t cap, int *is_legacy) {
    if (is_legacy) *is_legacy = 0;
    if (!buf || !len) return 0;
    if (len >= 8) {
        uint64_t magic = 0; memcpy(&magic, buf, 8);
        if (magic == PLEARN_MAGIC) {
            if (len < sizeof(plearn_hdr)) return 0;
            plearn_hdr hdr; memcpy(&hdr, buf, sizeof hdr);
            if (hdr.rec_size != sizeof(lrec) || (len - sizeof hdr) % sizeof(lrec) != 0) return 0;
            size_t n = (len - sizeof hdr) / sizeof(lrec);
            size_t cp = n < cap ? n : cap;
            if (dst && cp) memcpy(dst, buf + sizeof hdr, cp * sizeof(lrec));
            return n;
        }
    }
    size_t n = len / sizeof(prec);
    if (is_legacy && n > 0) *is_legacy = 1;
    size_t cp = n < cap ? n : cap;
    if (dst && cp) {
        const prec *op = (const prec *)buf;
        for (size_t i = 0; i < cp; i++) { memset(&dst[i], 0, sizeof dst[i]); dst[i].p = op[i]; }
    }
    return n;
}
static int pl_add(uint64_t h) {   // 1 = new; under g_pl_mu
    if (2 * (g_pl_n + 1) > g_pl_cap) {
        size_t nc = g_pl_cap ? 2 * g_pl_cap : 4096; uint64_t *n = calloc(nc, sizeof *n); if (!n) return 0;
        for (size_t i = 0; i < g_pl_cap; i++) if (g_pl_set[i]) { size_t j = g_pl_set[i] & (nc - 1); while (n[j]) j = (j + 1) & (nc - 1); n[j] = g_pl_set[i]; }
        free(g_pl_set); g_pl_set = n; g_pl_cap = nc;
    }
    size_t j = h & (g_pl_cap - 1);
    while (g_pl_set[j]) { if (g_pl_set[j] == h) return 0; j = (j + 1) & (g_pl_cap - 1); }
    g_pl_set[j] = h; g_pl_n++;
    return 1;
}
static void *pl_slurp(const char *path, size_t *n) {
    *n = 0;
    FILE *f = path && *path ? fopen(path, "rb") : NULL; if (!f) return NULL;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz >= (1024l << 20)) VRED_ONCE("%s is %ld MiB: not read (over 1024 MiB)", path, sz >> 20);   // (never silently: a parts cache not read is prepared again at every start)
    void *d = sz > 0 && sz < (1024l << 20) ? malloc((size_t)sz) : NULL;
    if (d && fread(d, 1, (size_t)sz, f) == (size_t)sz) *n = (size_t)sz; else { free(d); d = NULL; }
    fclose(f);
    return d;
}
// The shader parts' cache, the profile's pairs and the learned programs, read once (pc_open_once, after the pipelines' cache)
// PEANUTS: the depth mode the profile's seed was made in (its graphics keys' gl_depth, the majority; 1 = near = 0), -1 without a seed or graphics keys. Before a first
// start's stamp says it, the parts were prepared for near = -w and pf_main threw them away when the game set near = 0: 18 of the 24 seeds of 2026-11-21 are near = 0
// (Hyrule Warriors: Age of Calamity: 3,441 programs prepared in 77 s for nothing, 1,182 compiled again in the session), Super Mario Odyssey's is near = -w
// PEANUTS: a list's graphics keys counted by gl_depth (zero: near = 0 keys, gl: near = -w keys); a list that does not read adds nothing
static void prep_depth_count(const uint8_t *d, size_t len, long *zero, long *gl) {
    size_t o = 0; uint32_t n = 0;
    if (!d || !len || vka_pw_header(d, len, &o, &n) != VKA_PW_OK) return;
    pwrec r; const uint8_t *kb; int ok;
    while (vka_pw_next(d, len, &o, &r, &kb, &ok))
        if (ok && r.kind != VKA_PW_CS && r.klen > offsetof(vka_gkey, gl_depth)) { if (kb[offsetof(vka_gkey, gl_depth)]) (*gl)++; else (*zero)++; }
}
static int prep_depth_seed(void) {
    long zero = 0, gl = 0;
    prep_depth_count(dm_vk_prewarm_seed, dm_vk_prewarm_seed_len, &zero, &gl);
    return zero + gl ? zero > gl : -1;
}
// PEANUTS: the same from this device's prewarm list (<cache>.keys of earlier runs, or the file DM_VK_PREWARM_FILE names: a seed tried without a reinstall), -1 without
// one or graphics keys. Yoshi's Crafted World run with its seed from DM_VK_PREWARM_FILE (2026-11-22) still prepared for near = -w: only the compiled-in seed was read
static int prep_depth_list(void) {
    if (!g_pw_path[0]) return -1;
    FILE *f = fopen(g_pw_path, "rb"); if (!f) return -1;
    long zero = 0, gl = 0, sz = 0; uint8_t *d = NULL;
    if (!fseek(f, 0, SEEK_END) && (sz = ftell(f)) > 0 && sz < (64l << 20) && !fseek(f, 0, SEEK_SET) && (d = malloc((size_t)sz)) && fread(d, 1, (size_t)sz, f) == (size_t)sz)
        prep_depth_count(d, (size_t)sz, &zero, &gl);
    free(d); fclose(f);
    return zero + gl ? zero > gl : -1;
}
// PEANUTS: the pixel-input cover pairs (vka_ppcover.h) are prepared by default: their vertex shaders' parts are reused by the real programs' background builds. Hyrule
// Warriors: Age of Calamity unseeded on the AYN Thor (2026-12-06): with them 22 misses, 681 draws skipped, longest wait 91 ms, ~7 ms a background build; without
// them 115 misses, 42,240 draws skipped, longest wait 6.0 s, ~150 ms a build. Yoshi's Crafted World (seeded) lost nothing without them but gained 29 s of start.
// DM_VK_PSO_PREP_COVER=0 leaves them out
static void pcl_open(void) {
    if (!V.gpl) return;
    if (g_pc_path[0]) snprintf(g_pcl_path, sizeof g_pcl_path, "%s.parts", g_pc_path);
    if (g_pw_path[0]) snprintf(g_pl_path, sizeof g_pl_path, "%s.programs2", g_pw_path);
    size_t n = 0; void *data = pl_slurp(g_pcl_path, &n);
    if (n > 32) {
        uint32_t hl, ver, vendor, devid; uint8_t uuid[VK_UUID_SIZE];
        memcpy(&hl, data, 4); memcpy(&ver, (uint8_t *)data + 4, 4); memcpy(&vendor, (uint8_t *)data + 8, 4); memcpy(&devid, (uint8_t *)data + 12, 4); memcpy(uuid, (uint8_t *)data + 16, VK_UUID_SIZE);
        if (hl < 32 || ver != VK_PIPELINE_CACHE_HEADER_VERSION_ONE || vendor != V.props.vendorID || devid != V.props.deviceID || memcmp(uuid, V.props.pipelineCacheUUID, VK_UUID_SIZE)) n = 0;
    } else n = 0;
    // The pairs: 16 bytes a row (the vertex key, the pixel key, each its 16 hexadecimal digits as bytes)
    size_t pn = 0; uint8_t *pd = prep_full() ? pl_slurp(getenv("DM_PROFILE_PAIRS"), &pn) : NULL;
    // and the profile's program list (DM_PROFILE_PROGRAMS: dm/games/<id>/vk_programs.bin, PNTPGRP3 16-byte header + 144-byte records or legacy 64-byte records): the
    // programs the game sets that its files do not pair, and the states its draws asked for; after the pairs, as one list
    size_t qn = 0; uint8_t *qd = prep_full() ? pl_slurp(getenv("DM_PROFILE_PROGRAMS"), &qn) : NULL; size_t nq = plearn_parse(qd, qn, NULL, 0, NULL);
    // PEANUTS: and the programs the profile's pso_manifest.tsv recorded in real play (DM_PROFILE_MANIFEST, made by the launcher from its R rows: dev.peanuts.build.ProfileManifest,
    // the same 64-byte records with their samples and alpha to coverage): the real pixel shaders where the pairs hold only a cover. 12,465 programs over 55 profiles,
    // 7,510 of them in no pair table (2026-12-06). Appended to the program list, so they share its hash in the stamp
    size_t mn = 0; uint8_t *md = prep_full() ? pl_slurp(getenv("DM_PROFILE_MANIFEST"), &mn) : NULL; size_t nm = mn / sizeof(prec);
    size_t ncps = 0, all_pairs = pn / 16; g_npairs = pd ? (VKA_ENV("DM_VK_PSO_PREP_COVER", 1) ? all_pairs : vkpc_drop_cover(pd, all_pairs, &ncps)) : 0;   // PEANUTS: the pixel-input cover pairs left out
    if (nm) VLOG("shader parts: %zu programs of the profile's real-play manifest (DM_PROFILE_MANIFEST) added to the preparing step", nm);   // PEANUTS
    if (g_npairs < all_pairs) VLOG("shader parts: %zu of the profile's %zu pairs left out of the preparing step: vertex shaders paired only with %zu pixel-input cover shader(s) "
                                   "(vertex output padding, not programs the game draws; DM_VK_PSO_PREP_COVER=0)", all_pairs - g_npairs, all_pairs, ncps);
    g_pairs = g_npairs + nq + nm ? calloc(g_npairs + nq + nm, sizeof *g_pairs) : NULL; if (!g_pairs) g_npairs = nq = nm = 0;
    for (size_t i = 0; i < g_npairs; i++) { memcpy(g_pairs[i].p.md[0], pd + 16 * i, 8); memcpy(g_pairs[i].p.md[1], pd + 16 * i + 8, 8); g_pairs[i].p.n = 2; g_pairs[i].p.samples = 1; }
    g_pairs_id = g_npairs ? fnv(pd, g_npairs * 16, 1469598103934665603ull) : 0;
    if (nq) {
        plearn_parse(qd, qn, g_pairs + g_npairs, nq, NULL);
        for (size_t i = 0; i < nq; i++) if (g_pairs[g_npairs + i].p.n > 6) g_pairs[g_npairs + i].p.n = 0;
        g_pairs_id = fnv(qd, qn, g_pairs_id ? g_pairs_id : 1469598103934665603ull);
        g_npairs += nq;
    }
    if (nm) {
        const prec *mp = (const prec *)md;
        for (size_t i = 0; i < nm; i++) { g_pairs[g_npairs + i].p = mp[i]; if (g_pairs[g_npairs + i].p.n > 6) g_pairs[g_npairs + i].p.n = 0; }
        g_pairs_id = fnv(md, nm * sizeof(prec), g_pairs_id ? g_pairs_id : 1469598103934665603ull);
        g_npairs += nm;
    }
    free(pd); free(qd); free(md);
    size_t ln = 0; uint8_t *ld = pl_slurp(g_pl_path, &ln);
    pthread_mutex_lock(&g_pl_mu);
    for (size_t i = 0; i < g_npairs; i++) pl_add(lrec_hash(&g_pairs[i]));
    int l_leg = 0;
    g_nlearn = plearn_parse(ld, ln, NULL, 0, &l_leg); g_learn_cap = g_nlearn + 1024; g_learn = calloc(g_learn_cap, sizeof *g_learn);
    if (g_learn && g_nlearn) { plearn_parse(ld, ln, g_learn, g_nlearn, NULL); g_learn_upgraded = l_leg; } else g_nlearn = 0;
    for (size_t i = 0; i < g_nlearn; i++) { if (g_learn[i].p.n > 6) g_learn[i].p.n = 0; pl_add(lrec_hash(&g_learn[i])); }
    g_learn_saved = g_nlearn;
    pthread_mutex_unlock(&g_pl_mu);
    free(ld);
    // The stamp: how far the lists were compiled into this cache file, for which library and pairs
    char sp[1200]; snprintf(sp, sizeof sp, "%s.done", g_pcl_path);
    size_t sn = 0; pstamp *st = g_pcl_path[0] ? pl_slurp(sp, &sn) : NULL;
    uint32_t pdone = 0, ldone = 0;
    // PEANUTS: a cache of another library or list, or one whose stamp is gone, is kept (it was started empty): the driver keys the parts by their shaders' bytes and state,
    // so the lists are walked again and the parts of unchanged shaders are found in it instead of compiled (a fraction of a millisecond each against 10-22 ms); only
    // what changed compiles. Every app update changes the library and often the lists (6 shader chain changes and 101 pair table commits from 2026-11-12 to 11-30),
    // and each one prepared every program again: Tears of the Kingdom's 20,016 in 303 s. Over DM_VK_PSO_PARTS_KEEP_MB (default 640; 0 = never kept) it starts empty,
    // so stale parts cannot pile up toward the 1024 MiB read limit (pl_slurp)
    size_t keep_max = (size_t)VKA_ENV("DM_VK_PSO_PARTS_KEEP_MB", 640) << 20; int kept = 0;
    if (st && sn == sizeof *st && st->magic == PSTAMP_MAGIC) {
        atomic_store(&g_prep_depth_zero, st->depth_zero ? 1 : 0);   // (the last run's depth mode holds whatever the cache)
        if (n && st->lib == vka_shader_lib_id() && st->pairs_id == g_pairs_id) { pdone = st->pairs_done; ldone = st->learn_done; uint32_t lm = st->learn_main & PSTAMP_LM_SET ? st->learn_main & ~PSTAMP_LM_SET : ldone; g_learn_main = lm <= ldone ? lm : ldone; }   // PEANUTS: an older host's stamp (no flag): all in the main file
        else if (n && n <= keep_max) kept = 1;   // PEANUTS: another library's or another list's parts: kept, walked again (above)
        else n = 0;   // started empty
    } else if (n && n <= keep_max) kept = 1; else n = 0;   // PEANUTS: kept (above)
    if (kept) VLOG("shader parts cache %s (%zu bytes) is of another shader library or list, or its stamp is gone: kept, the lists are walked again; the parts of unchanged "
                   "shaders are found in it, not compiled (over DM_VK_PSO_PARTS_KEEP_MB it starts empty)", g_pcl_path, n);
    free(st);
    if (atomic_load(&g_prep_depth_zero) < 0) {   // PEANUTS: a first start: the depth mode from this device's prewarm list or the profile's seed, else near = 0, so the parts are not prepared for the other one
        int dz = VKA_ENV("DM_VK_PSO_PREP_DEPTH0", -1); const char *src = "DM_VK_PSO_PREP_DEPTH0";
        if (dz < 0) { dz = prep_depth_list(); src = "this device's prewarm list"; }   // PEANUTS: then the list, the seed, the profile's depth_mode, else near = 0 (the mode of most games)
        if (dz < 0) { dz = prep_depth_seed(); src = "the profile's seed"; }
        if (dz < 0 && DM_GAME_DEPTH_MODE) { dz = DM_GAME_DEPTH_MODE == 2 ? 1 : 0; src = DM_GAME_DEPTH_MODE == 2 ? "the profile's depth_mode zero" : "the profile's depth_mode gl"; }   // PEANUTS: avoid compiling launch-1 shader parts for the wrong depth mode on unseeded titles
        if (dz < 0) { dz = 1; src = "no list or seed says: near = 0, the mode of 18 of the 24 seeded games; DM_VK_PSO_PREP_DEPTH0=0 for near = -w"; }   // PEANUTS
        if (dz >= 0) { atomic_store(&g_prep_depth_zero, dz ? 1 : 0); VLOG("shader parts: prepared for depth mode %s (%s)", dz ? "near = 0" : "near = -w", src); }
    }
    if (pdone > g_npairs) pdone = (uint32_t)g_npairs;
    if (ldone > g_nlearn) ldone = (uint32_t)g_nlearn;
    atomic_store(&g_pairs_done, pdone); atomic_store(&g_learn_done, ldone);
    VkPipelineCacheCreateInfo ci = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO, .initialDataSize = n, .pInitialData = n ? data : NULL};
    VkResult r = vk.vkCreatePipelineCache(V.dev, &ci, NULL, &g_pcl);
    if (r && n) { ci.initialDataSize = 0; ci.pInitialData = NULL; n = 0; atomic_store(&g_pairs_done, 0); atomic_store(&g_learn_done, 0); r = vk.vkCreatePipelineCache(V.dev, &ci, NULL, &g_pcl); }
    if (r) g_pcl = VK_NULL_HANDLE;
    if (!n) { atomic_store(&g_pairs_done, 0); atomic_store(&g_learn_done, 0); }
    free(data);
    // PEANUTS: the parts the last runs compiled while the game ran (<parts>.delta, pcl_save): merged into the main cache, which pcl_fold saves before the game. A delta that
    // does not read or merge: the learned programs it held count as not prepared (the stamp's learn_main), so this start prepares them again
    if (g_pcl_path[0]) snprintf(g_pcd_path, sizeof g_pcd_path, "%s.delta", g_pcl_path);
    size_t dn = 0; void *dd = g_pcl ? pl_slurp(g_pcd_path, &dn) : NULL; int dok = 0;
    if (dd && dn > 32 && vk.vkMergePipelineCaches && vk.vkDestroyPipelineCache) {
        uint32_t hl, ver, vendor, devid; uint8_t uuid[VK_UUID_SIZE];
        memcpy(&hl, dd, 4); memcpy(&ver, (uint8_t *)dd + 4, 4); memcpy(&vendor, (uint8_t *)dd + 8, 4); memcpy(&devid, (uint8_t *)dd + 12, 4); memcpy(uuid, (uint8_t *)dd + 16, VK_UUID_SIZE);
        VkPipelineCache tmp = VK_NULL_HANDLE; VkPipelineCacheCreateInfo di = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO, .initialDataSize = dn, .pInitialData = dd};
        if (hl >= 32 && ver == VK_PIPELINE_CACHE_HEADER_VERSION_ONE && vendor == V.props.vendorID && devid == V.props.deviceID && !memcmp(uuid, V.props.pipelineCacheUUID, VK_UUID_SIZE)
            && !vk.vkCreatePipelineCache(V.dev, &di, NULL, &tmp)) {
            dok = !vk.vkMergePipelineCaches(V.dev, g_pcl, 1, &tmp);
            vk.vkDestroyPipelineCache(V.dev, tmp, NULL);
        }
    }
    free(dd);
    if (dok) { g_pcl_fold = 1; atomic_fetch_add(&g_pcl_made, 1); g_learn_main = atomic_load(&g_learn_done); VLOG("shader parts cache: %zu bytes compiled in earlier runs' play (%s) merged", dn, g_pcd_path); }
    else if (atomic_load(&g_learn_done) > g_learn_main) { VLOG("shader parts cache: %s %s: %u learned programs prepared again", g_pcd_path, dn ? "did not merge" : "is gone", atomic_load(&g_learn_done) - g_learn_main);
                                                          atomic_store(&g_learn_done, g_learn_main); }
    VLOG("shader parts cache %s: %zu bytes read; programs: %zu of the profile (%u prepared), %zu set by the game in earlier runs (%u prepared)%s%s", g_pcl_path[0] ? g_pcl_path : "(not kept)", n,
         g_npairs, (unsigned)atomic_load(&g_pairs_done), g_nlearn, (unsigned)atomic_load(&g_learn_done), g_pcl ? "" : "; no cache made: the parts go into the pipelines' cache",
         prep_full() ? "" : "; under 10000 MiB of memory: only the programs whose draws missed are prepared, not the profile's lists");
}
// The shader parts' cache, its stamp and the learned programs to their files: force 1 now, else when parts were made since and the last save is a minute old
static void pcl_save(int force) {
    uint64_t t = now_ns();
    if (g_pl_path[0]) {
        pthread_mutex_lock(&g_pl_mu);
        size_t nl = g_nlearn; int dirty = nl != g_learn_saved || (g_learn_upgraded && nl > 0);
        uint8_t *cp = dirty ? malloc(sizeof(plearn_hdr) + nl * sizeof(lrec)) : NULL;
        if (cp) {
            plearn_hdr hdr = {PLEARN_MAGIC, sizeof(lrec)}; memcpy(cp, &hdr, sizeof hdr);
            if (nl) memcpy(cp + sizeof hdr, g_learn, nl * sizeof(lrec));
        }
        pthread_mutex_unlock(&g_pl_mu);
        if (cp) {
            char tmp[1300]; snprintf(tmp, sizeof tmp, "%s.tmp", g_pl_path);
            if (pc_write_atomic(g_pl_path, tmp, cp, sizeof(plearn_hdr) + nl * sizeof(lrec))) {
                pthread_mutex_lock(&g_pl_mu); g_learn_saved = nl; g_learn_upgraded = 0; pthread_mutex_unlock(&g_pl_mu);
            }
            free(cp);
        }
    }
    if (!g_pcl || !g_pcl_path[0]) return;
    uint64_t made = atomic_load(&g_pcl_made);
    if (made == g_pcl_saved) return;
    // (the copy holds the driver's cache for its 250 MB: a fetch on the frame path waited 78 ms for one. Not every minute: when the background thread has caught
    // up with the game's programs (pf_main), at a forced save, else every ten minutes)
    // PEANUTS: once the game runs, only the in-game cache is copied and written (<parts>.delta, small): no ten-minute floor then, a minute
    int ig = atomic_load(&g_pcl_ig) && g_pcl_dt && g_pcd_path[0];
    if (!force && t - g_pcl_save_ns < (ig ? 60000000000ull : 600000000000ull)) return;
    g_pcl_save_ns = t;
    uint32_t ld = atomic_load(&g_learn_done);
    pstamp st = {PSTAMP_MAGIC, vka_shader_lib_id(), g_pairs_id, atomic_load(&g_pairs_done), ld, (uint32_t)(atomic_load(&g_prep_depth_zero) > 0), (ig ? g_learn_main : ld) | PSTAMP_LM_SET};   // (read before the copy: no more than it holds)   // PEANUTS: learn_main
    VkPipelineCache c = ig ? g_pcl_dt : g_pcl; const char *path = ig ? g_pcd_path : g_pcl_path;   // PEANUTS
    size_t n = 0; void *d = NULL; VkResult gr = VK_INCOMPLETE;
    for (int tr = 0; tr < 3 && gr == VK_INCOMPLETE; tr++) {
        size_t q = 0; if (vk.vkGetPipelineCacheData(V.dev, c, &q, NULL) || !q) { gr = VK_ERROR_UNKNOWN; break; }
        n = q + q / 4; free(d); d = malloc(n); if (!d) { gr = VK_ERROR_OUT_OF_HOST_MEMORY; break; }
        gr = vk.vkGetPipelineCacheData(V.dev, c, &n, d);
    }
    if (gr == VK_SUCCESS) {
        char tmp[1300], sp[1200], stt[1300]; snprintf(tmp, sizeof tmp, "%s.tmp", path); snprintf(sp, sizeof sp, "%s.done", g_pcl_path); snprintf(stt, sizeof stt, "%s.done.tmp", g_pcl_path);
        if (!ig) unlink(sp);   // (a cache file without its stamp is walked again: never a stamp ahead of its file)   // PEANUTS: a delta is written before its stamp instead (an older stamp holds less)
        if (pc_write_atomic(path, tmp, d, n) && pc_write_atomic(sp, stt, &st, sizeof st)) {
            g_pcl_saved = made;
            if (!ig) { g_learn_main = ld; if (g_pcd_path[0]) unlink(g_pcd_path); g_pcl_fold = 0; }   // PEANUTS: the main file holds the merged delta now
            VLOG("shader parts cache: %zu bytes written to %s (%u of the profile's programs and %u of the game's own prepared), %.0f ms", n, path, st.pairs_done, st.learn_done, (now_ns() - t) / 1e6);
        } else VRED_ONCE("shader parts cache not written to %s", path);
    }
    free(d);
}
// PEANUTS: before the game (vka_pso_prepare_launch): a delta merged at the start is saved into the main file (when the preparing step did not save it already), then the
// in-game cache is made: from here on parts compile into it (parts_create) and saves write it alone
static void pcl_fold(void) {
    if (!getenv("DM_GLSLC_CAPTURE") && vka_init()) pc_open();   // (the preparing step may not have opened it: DM_VK_PSO_PREP=0)
    if (!g_pcl || !g_pcl_path[0]) return;
    if (g_pcl_fold) { pthread_mutex_lock(&g_save_mu); pcl_save(1); pthread_mutex_unlock(&g_save_mu); }
    // A merged delta the main file could not take (a full disk): one cache this run, written whole as before, so the next delta save cannot replace the old one's parts
    if (g_pcl_fold) { VRED_ONCE("shader parts cache: the main file was not written: no in-game cache this run"); return; }
    if (atomic_load(&g_pcl_ig) || !VKA_ENV("DM_VK_PSO_PARTS_DELTA", 1)) return;
    VkPipelineCacheCreateInfo ci = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    if (!vk.vkCreatePipelineCache(V.dev, &ci, NULL, &g_pcl_dt)) atomic_store_explicit(&g_pcl_ig, 1, memory_order_release);
    else g_pcl_dt = VK_NULL_HANDLE;
}
// The shader parts of one program, compiled into the driver's cache (or found there). 1 = made; 0 = not a program of this kind (a missing shader, mesh, compute) or refused
static int prog_parts(const lrec *lr) {
    const prec *r = &lr->p;
    vka_shader *sh[VKA_NSTAGE] = {0}; vka_layout lay;
    if (!r->n || r->n > 6 || !vka_shaders_by_keys(r->md, r->n, sh) || !sh[0] || sh[5] || sh[6] || sh[7]) return 0;
    if (!vka_layout_of(sh, 0, &lay)) return 0;
    vka_gkey k; memset(&k, 0, sizeof k);
    k.samples = r->samples ? r->samples : 1; k.topo = (uint8_t)VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST; k.gl_depth = atomic_load(&g_prep_depth_zero) <= 0; k.vin_static = !V.vin_dyn;
    k.fs_variant = r->fs_variant; k.alpha_func = r->alpha_func; k.a2c = r->a2c; k.depth_clamp = r->depth_clamp; k.poly_mode = r->poly_mode; k.vin_u = r->vin_u; k.vin_s = r->vin_s;
    k.patch_cp = r->pad;
    memcpy(k.tex_u, lr->tex_u, sizeof k.tex_u); memcpy(k.tex_s, lr->tex_s, sizeof k.tex_s);
    if (k.fs_variant >= VKA_FS_RETYPE) return 0;   // (retyped by the targets' formats: not a state kept here)
    pstate *P = malloc(sizeof *P); int ok = 0;
    if (P && pstate_fill(P, sh, &lay, &k)) ok = gpl_link(P, &k, GPL_SHADERS) != VK_NULL_HANDLE;
    free(P);
    return ok;
}
// The preparing step (vka_pso_prepare_launch, before the game's code runs): the programs of the lists this cache file lacks, on DM_VK_PSO_PREP_THREADS threads. The
// launcher shows nxhost_prewarm_progress. Every 30 s what is finished so far is saved (a step that is stopped goes on from there)
#define PP_MAXT 8
static _Atomic uint32_t g_pp_next; static uint32_t g_pp_total, g_pp_base_pairs, g_pp_base_learn; static _Atomic uint32_t g_pp_cur[PP_MAXT];
static _Atomic uint32_t g_pp_left = UINT32_MAX;   // the first program a thread left unmade when the step was skipped (those before it are all made)
static const lrec *pp_rec(uint32_t i) {   // the i-th program to prepare: the pairs left, then the learned ones left
    uint32_t np = (uint32_t)g_npairs - g_pp_base_pairs;
    return i < np ? &g_pairs[g_pp_base_pairs + i] : &g_learn[g_pp_base_learn + (i - np)];
}
// The guard (vka_psoguard.h): the program each thread is in is written to <parts>.inflight, those a killed run left in it go to <parts>.skip and are left out
static int g_pg_fd = -1; static uint64_t g_pg_skip[VKPG_SKIP_MAX]; static size_t g_pg_nskip; static _Atomic uint32_t g_pg_skipped; static _Atomic int g_pg_lowmem; static uint64_t g_pg_floor;
static void pg_slot(int me, uint64_t h) { if (g_pg_fd >= 0 && me < VKPG_SLOTS) (void)!pwrite(g_pg_fd, &h, sizeof h, (off_t)(offsetof(vkpg_inflight, slot) + 8 * me)); }
static void pg_open(void) {
    char p[1200]; vkpg_inflight f; memset(&f, 0, sizeof f);
    g_pg_floor = (uint64_t)VKA_ENV("DM_VK_PSO_PREP_MIN_AVAIL_MB", VKPG_MIN_AVAIL_MB);
    if (!VKA_ENV("DM_VK_PSO_PREP_GUARD", 1)) return;
    snprintf(p, sizeof p, "%s.skip", g_pcl_path);
    int sf = open(p, O_RDONLY);
    if (sf >= 0) { uint64_t m = 0, n = 0; if (read(sf, &m, 8) == 8 && read(sf, &n, 8) == 8 && m == VKPG_MAGIC) { if (n > VKPG_SKIP_MAX) n = VKPG_SKIP_MAX; g_pg_nskip = (size_t)(read(sf, g_pg_skip, n * 8) / 8); } close(sf); }
    snprintf(p, sizeof p, "%s.inflight", g_pcl_path);
    g_pg_fd = open(p, O_RDWR | O_CREAT, 0600);
    if (g_pg_fd < 0) return;
    if (pread(g_pg_fd, &f, sizeof f, 0) != (ssize_t)sizeof f) memset(&f, 0, sizeof f);
    size_t added = 0; g_pg_nskip = vkpg_absorb(&f, g_pg_skip, g_pg_nskip, &added);
    if (added) {
        VLOG("preparing shaders: the last run ended inside %zu program(s) (killed while compiling: the phone ran out of memory?): left out of this step, compiled when the game draws with them (%zu left out in all)", added, g_pg_nskip);
        snprintf(p, sizeof p, "%s.skip", g_pcl_path);
        int o = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (o >= 0) { uint64_t m = VKPG_MAGIC, n = g_pg_nskip; (void)!write(o, &m, 8); (void)!write(o, &n, 8); (void)!write(o, g_pg_skip, n * 8); close(o); }
    }
    memset(&f, 0, sizeof f); f.magic = VKPG_MAGIC;
    (void)!pwrite(g_pg_fd, &f, sizeof f, 0);
}
static void *pp_main(void *a) {
    int me = (int)(intptr_t)a; char nm[16]; snprintf(nm, sizeof nm, "vk-psoprep%d", me); pthread_setname_np(pthread_self(), nm); vka_fp_host("vk-psoprep");
    for (;;) {
        uint32_t i = atomic_fetch_add(&g_pp_next, 1);
        if (i < g_pp_total && !atomic_load(&g_pp_skip) && !atomic_load(&g_pg_lowmem) && vkpg_low_mem(mem_avail_mb(), g_pg_floor)) {
            if (!atomic_exchange(&g_pg_lowmem, 1)) VLOG("preparing shaders: MemAvailable %llu MiB, under %llu MiB (DM_VK_PSO_PREP_MIN_AVAIL_MB): stopped before program %u; the rest is prepared at the next start", (unsigned long long)mem_avail_mb(), (unsigned long long)g_pg_floor, i);
        }
        if (i < g_pp_total && (atomic_load(&g_pp_skip) || atomic_load(&g_pg_lowmem))) { uint32_t l = atomic_load(&g_pp_left); while (i < l && !atomic_compare_exchange_weak(&g_pp_left, &l, i)) {} i = g_pp_total; }
        if (i >= g_pp_total) { atomic_store(&g_pp_cur[me], UINT32_MAX); break; }
        atomic_store(&g_pp_cur[me], i);
        uint64_t t0 = now_ns();
        uint64_t ph = lrec_hash(pp_rec(i));
        if (g_pg_nskip && vkpg_has(g_pg_skip, g_pg_nskip, ph)) { atomic_fetch_add(&g_pg_skipped, 1); atomic_fetch_add(&g_pw_processed, 1); continue; }
        pg_slot(me, ph);
        int pm = prog_parts(pp_rec(i));
        pg_slot(me, 0);
        if (pm) atomic_fetch_add(&g_pp_made, 1); else atomic_fetch_add(&g_pp_none, 1);
        uint64_t dpp = now_ns() - t0; if (pm && dpp < 3000000ull) atomic_fetch_add(&g_pp_quick, 1);   // PEANUTS: under 3 ms: found in the driver's cache (a kept cache walked again)
        atomic_fetch_add(&g_pp_ns, dpp);
        atomic_fetch_add(&g_pw_processed, 1);
    }
    return NULL;
}
static void pp_mark(uint32_t upto) {   // the first upto programs of this step are in the cache
    uint32_t np = (uint32_t)g_npairs - g_pp_base_pairs;
    atomic_store(&g_pairs_done, g_pp_base_pairs + (upto < np ? upto : np));
    atomic_store(&g_learn_done, g_pp_base_learn + (upto < np ? 0 : upto - np));
}
static void pp_prepare(void) {
    if (!VKA_ENV("DM_VK_PSO_PREP", 1) || getenv("DM_GLSLC_CAPTURE") || !vka_init()) return;
    pc_open();
    if (!gpl_on() || !g_pcl || !g_pcl_path[0]) return;
    if (vka_classic_rp()) { VLOG("preparing shaders: skipped under classic render passes (DM_VK_CLASSIC_RP=1)"); return; }
    g_pp_base_pairs = atomic_load(&g_pairs_done); g_pp_base_learn = atomic_load(&g_learn_done);
    g_pp_total = (uint32_t)(g_npairs - g_pp_base_pairs) + (uint32_t)(g_nlearn - g_pp_base_learn);
    if (!g_pp_total) return;
    pg_open();
    int nt = VKA_ENV("DM_VK_PSO_PREP_THREADS", 4); nt = nt < 1 ? 1 : nt > PP_MAXT ? PP_MAXT : nt;
    uint64_t t0 = now_ns(), last = t0;
    VLOG("preparing shaders: the shader parts of %u programs (%u of the profile, %u set by the game in earlier runs) on %d threads, before the game starts", g_pp_total,
         (unsigned)(g_npairs - g_pp_base_pairs), (unsigned)(g_nlearn - g_pp_base_learn), nt);
    atomic_store(&g_pw_processed, 0); atomic_store(&g_pp_next, 0); atomic_store(&g_pw_start_total, (int)g_pp_total);
    pthread_t th[PP_MAXT]; int up = 0;
    for (int i = 0; i < nt; i++) { atomic_store(&g_pp_cur[i], 0); if (!pthread_create(&th[up], NULL, pp_main, (void *)(intptr_t)i)) up++; else atomic_store(&g_pp_cur[i], UINT32_MAX); }
    // Play anyway (g_pp_skip): a thread ends once the program it is at is made, and the step waits for that: a single large shader takes 40 s of it in Super
    // Mario Odyssey. Leaving that thread to finish beside the game's start was tried (2026-11-20): the game crashed in its own code in one of two starts
    if (!up) { VRED_ONCE("preparing shaders: no thread could be started: nothing prepared"); return; }   // (nothing is marked made)
    vka_pwq_pause(&g_pw_quiesce);
    while (up) {
        usleep(200000);
        uint32_t low = atomic_load(&g_pp_next); int live = 0;
        if (low > g_pp_total) low = g_pp_total;
        for (int i = 0; i < nt; i++) { uint32_t c = atomic_load(&g_pp_cur[i]); if (c != UINT32_MAX) { live = 1; if (c < low) low = c; } }
        if (!live) break;
        if (atomic_load(&g_pp_skip)) continue;   // (no more saves: the threads are ending)
        if (now_ns() - last > 30000000000ull) {
            last = now_ns(); pp_mark(low);
            pthread_mutex_lock(&g_save_mu); pcl_save(1); pthread_mutex_unlock(&g_save_mu);
            VLOG("preparing shaders: %u of %u programs, %.0f s", low, g_pp_total, (last - t0) / 1e9);
        }
    }
    for (int i = 0; i < up; i++) pthread_join(th[i], NULL);
    uint32_t made_to = atomic_load(&g_pp_left) < g_pp_total ? atomic_load(&g_pp_left) : g_pp_total;
    pp_mark(made_to);
    if (atomic_load(&g_pg_skipped)) VLOG("preparing shaders: %u program(s) left out (a run ended inside them)", (unsigned)atomic_load(&g_pg_skipped));
    if (made_to < g_pp_total) VLOG("preparing shaders: stopped at %u of %u programs (Play anyway): the rest is prepared at the next start", made_to, g_pp_total);
    pthread_mutex_lock(&g_save_mu); pcl_save(1); pthread_mutex_unlock(&g_save_mu);
    // PEANUTS: pause detached vk-prewarm workers during pp_prepare and wait only for any already-in-flight build
    // (at most one key on 1-slot Turnip, typically already 0), drop shader modules while quiesced, then resume prewarm
    int quiesced = vka_pwq_wait_quiesced(&g_pw_quiesce, &g_pp_skip);
    pthread_mutex_lock(&g_mu); int kept = g_lib[L_PRE].n || g_lib[L_FS].n || g_lib[L_PREFS].n; pthread_mutex_unlock(&g_mu);
    size_t dropped = (kept || !quiesced) ? 0 : vka_shader_drop_modules();
    vka_pwq_resume(&g_pw_quiesce);
    VLOG("preparing shaders: done, %u programs in %.1f s (%llu with their shader parts made, %llu of them in under 3 ms: found in the cache; %llu without: a shader the library lacks or the driver refused; %.0f ms of compiles over %d threads); "
         "%zu shader modules made for it dropped", g_pp_total, (now_ns() - t0) / 1e9, (unsigned long long)atomic_load(&g_pp_made), (unsigned long long)atomic_load(&g_pp_quick), (unsigned long long)atomic_load(&g_pp_none),
         atomic_load(&g_pp_ns) / 1e6, up, dropped);   // PEANUTS: g_pp_quick
}
// The programs the game sets (nvnProgramSetShaders): one the lists lack is added to the learned list and its shader parts are compiled here, while no draw waits for
// a pipeline (the asynchronous queue is empty: Turnip compiles one at a time, and a draw's pipeline goes first)
typedef struct pf_job { struct pf_job *next; lrec r; } pf_job;
static pf_job *g_pf_head, **g_pf_tail = &g_pf_head; static pthread_mutex_t g_pf_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_pf_cv = PTHREAD_COND_INITIALIZER;
static uint64_t pf_pace_us(uint64_t compile_ns, size_t rem) {
    uint64_t sl = (compile_ns / 1000) * (rem > 64 ? 4 : 3);
    uint64_t lo = rem > 64 ? 20000 : 5000, hi = rem > 64 ? 150000 : 100000;
    return sl < lo ? lo : sl > hi ? hi : sl;
}
static int pf_drain(void) {
    pthread_mutex_lock(&g_pf_mu);
    pf_job *head = g_pf_head; g_pf_head = NULL; g_pf_tail = &g_pf_head;
    pthread_mutex_unlock(&g_pf_mu);
    if (!head) return 0;
    while (!V.dev) usleep(50000);   // (a program set before the device is there)
    pc_open();
    // The depth mode the game runs with picks the vertex shaders' entry: parts prepared for the other one are of no use, so the lists are prepared again
    int dz = vka_depth_zero() != 0, was = atomic_exchange(&g_prep_depth_zero, dz);
    if ((was > 0) != dz) {   // (no run has said yet, -1: prog_parts prepared for near = -w, as for 0)
        atomic_store(&g_pairs_done, 0); atomic_store(&g_learn_done, 0); atomic_fetch_add(&g_pcl_made, 1);
        VLOG("shader parts: the game's depth mode (%s) is not the one they were prepared for: prepared again at the next start", dz ? "near = 0" : "near = -w");
    }
    // Record the whole burst into g_learn immediately so .programs2 never loses programs if the run ends early
    pthread_mutex_lock(&g_pl_mu);
    for (pf_job *j = head; j; ) {
        pf_job *nx = j->next;
        if (pl_add(lrec_hash(&j->r))) {
            if (g_nlearn == g_learn_cap) { size_t nc = g_learn_cap ? 2 * g_learn_cap : 1024; lrec *n = realloc(g_learn, nc * sizeof *n); if (n) { g_learn = n; g_learn_cap = nc; } }
            if (g_nlearn < g_learn_cap) { g_learn[g_nlearn++] = j->r; atomic_fetch_add(&g_pf_new, 1); }
        }
        free(j); j = nx;
    }
    pthread_mutex_unlock(&g_pl_mu);
    return 1;
}
static void pf_pace_sleep(uint64_t sl_us) {
    uint64_t end = now_ns() + sl_us * 1000ull;
    for (;;) {
        pf_drain();
        pause_point();
        uint64_t now = now_ns();
        if (now >= end) break;
        uint64_t rem_us = (end - now) / 1000;
        usleep((useconds_t)(rem_us > 10000 ? 10000 : rem_us ? rem_us : 1));
    }
}
static void *pf_main(void *a) {
    (void)a; pthread_setname_np(pthread_self(), "vk-psopre"); vka_fp_host("vk-psopre");
    setpriority(PRIO_PROCESS, 0, 10);
    for (;;) {
        pause_point();
        pthread_mutex_lock(&g_pf_mu);
        while (!g_pf_head) {
            pthread_mutex_lock(&g_pl_mu); size_t nl = g_nlearn; pthread_mutex_unlock(&g_pl_mu);
            int do_prep = V.dev && gpl_on() && g_pcl && !vka_classic_rp() && VKA_ENV("DM_VK_PSO_PREFETCH", 1);   // PEANUTS: no parts under classic render passes (#3127)
            if (do_prep && atomic_load(&g_learn_done) < nl) break;
            pthread_cond_wait(&g_pf_cv, &g_pf_mu);
        }
        pthread_mutex_unlock(&g_pf_mu);
        pf_drain();
        int pf_mode = VKA_ENV("DM_VK_PSO_PREFETCH", 1);
        if (!V.dev || !gpl_on() || !g_pcl || vka_classic_rp() || !pf_mode) continue;   // PEANUTS: drained into the learned list above, compiled only with dynamic rendering (#3127)
        pthread_mutex_lock(&g_pl_mu); size_t nl = g_nlearn; pthread_mutex_unlock(&g_pl_mu);
        if (atomic_load(&g_learn_done) >= nl) continue;
        // Yield to frame misses, linked->optimized upgrades, and startup prewarm while continuing to drain nvnProgramSetShaders bursts
        while (atomic_load(&g_as_depth) > 0 || atomic_load(&g_opt_waiting) > 0 || atomic_load(&g_pw_running) > 0) {
            pf_drain();
            usleep(5000);
            pause_point();
        }
        pf_drain();
        lrec rec; int have = 0; uint32_t at = atomic_load(&g_learn_done);
        pthread_mutex_lock(&g_pl_mu);
        nl = g_nlearn;
        if (at < nl) { rec = g_learn[at]; have = 1; }
        pthread_mutex_unlock(&g_pl_mu);
        if (!have) continue;
        uint64_t t0 = now_ns();
        int tok = gate_enter(0, 0);
        if (prog_parts(&rec)) atomic_fetch_add(&g_pf_made, 1);
        gate_leave(tok);
        uint64_t dt = now_ns() - t0;
        atomic_fetch_add(&g_pf_ns, dt);
        if (atomic_load(&g_learn_done) == at) atomic_store(&g_learn_done, at + 1);
        pthread_mutex_lock(&g_pf_mu); int idle = !g_pf_head; pthread_mutex_unlock(&g_pf_mu);
        pthread_mutex_lock(&g_pl_mu); nl = g_nlearn; pthread_mutex_unlock(&g_pl_mu);
        if (idle && at + 1 >= nl) atomic_store(&g_pcl_due, 1);   // caught up: what it compiled is saved at the next save (vka_pso_save)
        else if (pf_mode == 1) pf_pace_sleep(pf_pace_us(dt, nl > at + 1 ? nl - (at + 1) : 0));
    }
    return NULL;
}
// From the game's threads (nvnProgramSetShaders): the program's stage keys, as made there. Nothing else is done on that thread (its stack is the game's)
static void pf_push(const lrec *r, int set) {
    static _Atomic int started;
    pf_job *j = calloc(1, sizeof *j); if (!j) return;
    j->r = *r;
    if (!atomic_exchange(&started, 1)) { pthread_t th; if (!pthread_create(&th, NULL, pf_main, NULL)) pthread_detach(th); else atomic_store(&started, 2); }
    if (atomic_load(&started) == 2) { free(j); return; }
    if (set) atomic_fetch_add(&g_pf_set, 1);
    pthread_mutex_lock(&g_pf_mu); *g_pf_tail = j; g_pf_tail = &j->next; pthread_cond_signal(&g_pf_cv); pthread_mutex_unlock(&g_pf_mu);
}
void vka_pso_prefetch(const uint8_t md[6][8], unsigned n) {
    if (!n || n > 6 || !prep_full()) return;
    lrec r; memset(&r, 0, sizeof r); memcpy(r.p.md, md, sizeof r.p.md); r.p.n = (uint8_t)n; r.p.samples = 1;
    pf_push(&r, 1);
}
// A draw whose shader parts the cache lacked (gfx_obtain): its program with the state its parts are keyed by goes into the learned list, so the next start prepares
// it (the vertex shader retyped for a mesh's integer vertex formats, retyped textures, patch control points, an alpha test, depth clamp, more samples). Not the kinds no record holds
// (outputs retyped by the targets' formats, a geometry claim)
static void pf_learn_draw(vka_shader *const sh[VKA_NSTAGE], const vka_gkey *k) {
    if (k->fs_variant >= VKA_FS_RETYPE || k->gs_fx) return;
    lrec r; memset(&r, 0, sizeof r);
    for (int st = 0; st < VKA_NSTAGE; st++) if (sh[st]) { if (r.p.n == 6) return; uint64_t kk = sh[st]->key; for (int b = 0; b < 8; b++) r.p.md[r.p.n][b] = (uint8_t)(kk >> (56 - 8 * b)); r.p.n++; }
    r.p.fs_variant = k->fs_variant; r.p.alpha_func = k->alpha_func; r.p.a2c = k->a2c; r.p.samples = k->samples ? k->samples : 1; r.p.depth_clamp = k->depth_clamp; r.p.poly_mode = k->poly_mode;
    r.p.pad = k->patch_cp;
    r.p.vin_u = k->vin_u; r.p.vin_s = k->vin_s;
    memcpy(r.tex_u, k->tex_u, sizeof r.tex_u); memcpy(r.tex_s, k->tex_s, sizeof r.tex_s);
    pf_push(&r, 0);
}
// On a line of its own beside the pipelines line (mtl_pso_line)
void vka_pso_prefetch_line(char *out, size_t n) {
    if (!n) return;
    out[0] = 0;
    uint64_t q = atomic_load(&g_pf_set), ln = atomic_load(&g_ln_n), un = atomic_load(&g_ln_unready), fn = atomic_load(&g_ft_n), fm = atomic_load(&g_ft_miss);
    if (!q && !ln && !un) return;
    snprintf(out, n, "shader parts: %zu programs of the profile (%u prepared), %llu set by the game, %llu of them new to the lists (%llu compiled in the background, %.0f ms); "
             "pipelines linked on the frame path %llu (%.1f ms in all, longest %.2f ms), misses the cache had no parts for %llu; parts fetched from the cache %llu, not there %llu "
             "(%.1f ms in all, longest %.2f ms; missing: pre-rasterization %llu, fragment shader %llu); misses by the lists: program in none %llu, listed with another state %llu, "
             "listed as drawn %llu; pipeline states filled on the frame path %llu (%.1f ms in all, longest %.2f ms)",
             g_npairs, (unsigned)atomic_load(&g_pairs_done), (unsigned long long)q, (unsigned long long)atomic_load(&g_pf_new), (unsigned long long)atomic_load(&g_pf_made),
             atomic_load(&g_pf_ns) / 1e6, (unsigned long long)ln, atomic_load(&g_ln_ns) / 1e6, atomic_load(&g_ln_max_ns) / 1e6, (unsigned long long)un,
             (unsigned long long)fn, (unsigned long long)fm, atomic_load(&g_ft_ns) / 1e6, atomic_load(&g_ft_max_ns) / 1e6,
             (unsigned long long)atomic_load(&g_ft_pre_miss), (unsigned long long)atomic_load(&g_ft_fs_miss),   // PEANUTS
             (unsigned long long)atomic_load(&g_mr_unlisted), (unsigned long long)atomic_load(&g_mr_state), (unsigned long long)atomic_load(&g_mr_listed),
             (unsigned long long)atomic_load(&g_pfill_n), atomic_load(&g_pfill_ns) / 1e6, atomic_load(&g_pfill_max_ns) / 1e6);
}
// PEANUTS: for the [longframe] line (vka_perf.c mtl_frame_extra), cumulative: the frame path's waits for kept-result draws' pipelines (vka_gfx_pipeline_now), the draws and
// dispatches skipped for a pipeline not made yet, and the pipeline states the frame path filled (with the shader modules made again)
void vka_pso_frame_waits(uint64_t *kept_ns, uint64_t *skips, uint64_t *fill_ns) {
    if (kept_ns) *kept_ns = atomic_load(&g_sp_ns);
    if (skips) *skips = atomic_load_explicit(&g_as_skips, memory_order_relaxed);
    if (fill_ns) *fill_ns = atomic_load(&g_pfill_ns);
}
// PEANUTS end
static void ln_miss_note(vka_shader *const sh[VKA_NSTAGE], const vka_gkey *k) {
    // PEANUTS: every miss by what the lists held (g_mr_*); the first 60 logged
    prec r; memset(&r, 0, sizeof r); r.samples = 1;
    for (int st = 0; st < VKA_NSTAGE; st++) if (sh[st] && r.n < 6) { uint64_t kk = sh[st]->key; for (int b = 0; b < 8; b++) r.md[r.n][b] = (uint8_t)(kk >> (56 - 8 * b)); r.n++; }
    uint64_t hh = prec_hash(&r); int known = 0; size_t nl = 0;
    pthread_mutex_lock(&g_pl_mu); nl = g_nlearn; if (g_pl_cap) for (size_t jj = hh & (g_pl_cap - 1); g_pl_set[jj]; jj = (jj + 1) & (g_pl_cap - 1)) if (g_pl_set[jj] == hh) { known = 1; break; } pthread_mutex_unlock(&g_pl_mu);
    uint64_t tx = 0; for (int i = 0; i < 5; i++) tx |= k->tex_u[i] | k->tex_s[i];
    int other = k->fs_variant || k->alpha_func || k->a2c || k->samples > 1 || k->depth_clamp || k->poly_mode || k->vin_u || k->vin_s || tx != 0 || k->patch_cp;
    atomic_fetch_add(!known ? &g_mr_unlisted : other ? &g_mr_state : &g_mr_listed, 1);
    uint64_t unready = atomic_fetch_add(&g_ln_unready, 1);
    if (!vka_classic_rp() && unready < 60) {   // (what the preparing step should have covered: the program, and the state its parts are keyed by)
        int pending = known && (atomic_load(&g_pairs_done) < g_npairs || atomic_load(&g_learn_done) < nl);
        VLOG("shader parts: not in the cache for vertex %016llx pixel %016llx (%u stages; program %s): variant %u alpha %u a2c %u samples %u clamp %u poly %u gl %u vin %x/%x tex %d gs %u",
             (unsigned long long)(sh[0] ? sh[0]->key : 0), (unsigned long long)(sh[1] ? sh[1]->key : 0), (unsigned)r.n,
             pending ? "in the lists, not yet prepared" : known ? "in the lists" : "not in the lists",
             k->fs_variant, k->alpha_func, k->a2c, k->samples, k->depth_clamp, k->poly_mode, k->gl_depth, k->vin_u, k->vin_s,
             (int)(tx != 0), k->gs_fx);
    }
}
static gval *gfx_obtain(const gkey_full *fk, uint64_t h, size_t len, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k, int prewarm, int *made) {
    *made = 0;
    int async = !prewarm && !sh[7] && as_threads() > 0;
    pthread_mutex_lock(&g_mu);
    gval *g = km_get(&g_gfx, fk, h);
    if (g) {
        if (!prewarm && g->swh) sw_used(g);   // PEANUTS: Smoother next start: a pipeline made ahead from the list, used
        if (g->busy && (prewarm || async)) { pthread_mutex_unlock(&g_mu); return prewarm ? NULL : g; }
        if (g->busy) busy_wait(g);
        pthread_mutex_unlock(&g_mu);
        return g;
    }
    g = calloc(1, sizeof *g); g->busy = 1; g->pw = (uint8_t)(prewarm != 0); g->tid = prewarm ? gettid() : 0; km_put(&g_gfx, fk, h, g);
    if (g && prewarm) g->swh = t_sw_h;   // PEANUTS: the record it is made from (Smoother next start)
    pthread_mutex_unlock(&g_mu);
    uint64_t t_make = now_ns();
    if (async) {
        pc_open();
        VkPipeline p = VK_NULL_HANDLE;
        pstate *P = malloc(sizeof *P);
        int filled = 0;   // PEANUTS: P is whole (pstate_fill counts its stages before it can fail: a count alone does not say so)
        uint64_t tf = now_ns();   // PEANUTS: the fill's time (g_pfill_ns)
        if (P && gpl_on()) { filled = pstate_fill(P, sh, lay, k); uint64_t d = now_ns() - tf, mx = atomic_load(&g_pfill_max_ns);
                             atomic_fetch_add(&g_pfill_n, 1); atomic_fetch_add(&g_pfill_ns, d); while (d > mx && !atomic_compare_exchange_weak(&g_pfill_max_ns, &mx, d)) {} }
        if (filled) {   // PEANUTS: filled   // (the cache-only try needs pipelineCreationCacheControl, which GPL is on with)
            P->ci.flags |= VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
            uint64_t t0 = now_ns();
            VkResult r = vk.vkCreateGraphicsPipelines(V.dev, g_pc, 1, &P->ci, NULL, &p);
            uint64_t dns = now_ns() - t0;
            if (r != VK_SUCCESS) p = VK_NULL_HANDLE;
            pthread_mutex_lock(&g_mu);
            if (p) { g_ngfx++; g_made++; g_frame_made++; g_probe_hit++; g_create_ms += dns / 1e6; } else { g_probe_miss++; g_probe_miss_ns += dns; }
            g_create_ns += dns;
            pthread_mutex_unlock(&g_mu);
        }
        // PEANUTS begin: the cache lacks the whole pipeline, but its shader parts are in the maps or in the driver's cache (compiled by the preparing step, the
        // prefetch or an earlier run: prog_parts): fetched and linked here, on the frame path, without a compile (the link itself: 0.02 ms each in the AYN Thor's
        // Turnip logs), so the draw is neither skipped nor waited for; the optimized twin follows in the background as after any link. A part the driver would have
        // to compile: queued and skipped as before. DM_VK_PSO_LINK_NOW=0: always queued
        if (!p && filled && gpl_on() && !P->mesh && link_now_on()) {
            uint64_t t1 = now_ns();
            p = gpl_link(P, k, GPL_FETCH);
            uint64_t d2 = now_ns() - t1;
            pthread_mutex_lock(&g_mu); g_create_ns += d2; if (p) { g_ngfx++; g_frame_made++; g_create_ms += d2 / 1e6; } pthread_mutex_unlock(&g_mu);
            atomic_fetch_add(&g_ln_ns, d2); uint64_t mx = atomic_load(&g_ln_max_ns); while (d2 > mx && !atomic_compare_exchange_weak(&g_ln_max_ns, &mx, d2)) {}
            if (!p) {
                pf_learn_draw(sh, k);
                ln_miss_note(sh, k);
            }
            if (p) {
                atomic_fetch_add(&g_ln_n, 1);
                free(P);
                pw_note(VKA_PW_GFX, sh, k, (uint32_t)(len - offsetof(gkey_full, k))); pw_explain(VKA_PW_GFX, sh, k, (uint32_t)(len - offsetof(gkey_full, k)), (now_ns() - t_make) / 1e6, 1, " on the frame path");
                pthread_mutex_lock(&g_mu);
                __atomic_store_n(&g->linked, 1, __ATOMIC_RELEASE); __atomic_store_n(&g->p, p, __ATOMIC_RELEASE); __atomic_store_n(&g->busy, 0, __ATOMIC_RELEASE);
                pthread_cond_broadcast(&g_busy_cv);
                pthread_mutex_unlock(&g_mu);
                opt_queue(g, sh, lay, k);
                *made = 1;
                return g;
            }
        }
        // PEANUTS end
        free(P);
        if (p) {
            pw_note(VKA_PW_GFX, sh, k, (uint32_t)(len - offsetof(gkey_full, k))); pw_explain(VKA_PW_GFX, sh, k, (uint32_t)(len - offsetof(gkey_full, k)), (now_ns() - t_make) / 1e6, 0, " on the frame path");
            pthread_mutex_lock(&g_mu); __atomic_store_n(&g->p, p, __ATOMIC_RELEASE); __atomic_store_n(&g->busy, 0, __ATOMIC_RELEASE); pthread_cond_broadcast(&g_busy_cv); pthread_mutex_unlock(&g_mu);
            *made = 1;
            return g;
        }
        as_queue(g, len, sh, lay, k, t_make);
        *made = 1;
        return g;
    }
    gfx_build(g, len, sh, lay, k, prewarm, 0, t_make);
    *made = 1;
    return g;
}
// A new entry g (busy) made and published. async: a frame-path miss made on a background thread (as_main): linked from parts like the frame path, its time not the frame's
static void gfx_build(gval *g, size_t len, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k, int prewarm, int async, uint64_t t_make) {
    pc_open();
    VkPipeline p = VK_NULL_HANDLE; int linked = 0;
    pstate *P = malloc(sizeof *P);
    if (P && pstate_fill(P, sh, lay, k)) {   // (else logged by vka_shader_module)
        if (async && gpl_on() && !P->mesh) {
            uint64_t t1 = now_ns();
            p = gpl_link(P, k, GPL_LINK);   /* PEANUTS: GPL_LINK */
            if (p) { linked = 1; pthread_mutex_lock(&g_mu); g_ngfx++; g_create_ms += (now_ns() - t1) / 1e6; pthread_mutex_unlock(&g_mu); }
        }
        else if (!prewarm && !async && gpl_on() && !P->mesh) {   // (a mesh pipeline is made whole: the libraries here are cut for vertex input pipelines)
            // The pipeline cache may already hold the optimized one (made in an earlier run): then it is made at once (a fraction of a millisecond), else linked from parts
            P->ci.flags |= VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
            uint64_t t0 = now_ns();
            int bs = build_begin("graphics pipeline (cache probe)", 0, 0);
            VkResult r = vk.vkCreateGraphicsPipelines(V.dev, g_pc, 1, &P->ci, NULL, &p);
            build_end(bs);
            P->ci.flags &= ~VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
            uint64_t dns = now_ns() - t0;
            if (r == VK_SUCCESS && p) { pthread_mutex_lock(&g_mu); g_ngfx++; g_made++; g_frame_made++; g_probe_hit++; g_create_ms += dns / 1e6; g_create_ns += dns; pthread_mutex_unlock(&g_mu); }
            else {
                // A miss that took long: the driver compiled before answering COMPILE_REQUIRED (the try then costs a compile and saves nothing)
                pthread_mutex_lock(&g_mu); g_probe_miss++; g_probe_miss_ns += dns; g_create_ns += dns; pthread_mutex_unlock(&g_mu);
                p = VK_NULL_HANDLE;
                uint64_t t1 = now_ns();
                p = gpl_link(P, k, GPL_LINK);   /* PEANUTS: GPL_LINK */
                if (p) { uint64_t d2 = now_ns() - t1; linked = 1; pthread_mutex_lock(&g_mu); g_ngfx++; g_frame_made++; g_create_ms += d2 / 1e6; g_create_ns += d2; pthread_mutex_unlock(&g_mu); }
                else { uint64_t d2 = now_ns() - t1; pthread_mutex_lock(&g_mu); g_create_ns += d2; pthread_mutex_unlock(&g_mu); }   // the refused parts' time is the frame's too
            }
        }
        if (!p && !linked) p = full_pipeline(P, sh, prewarm ? " (prewarm)" : async ? " in the background (asynchronous)" : NULL);
    }
    free(P);
    if (!prewarm) { int kind; vka_shader *s5[5]; pw_slots(sh, s5, &kind); pw_note(kind, s5, k, (uint32_t)(len - offsetof(gkey_full, k)));
                    pw_explain(kind, s5, k, (uint32_t)(len - offsetof(gkey_full, k)), (now_ns() - t_make) / 1e6, linked, async ? " in the background" : " on the frame path"); }
    pthread_mutex_lock(&g_mu);
    __atomic_store_n(&g->linked, (uint8_t)linked, __ATOMIC_RELEASE); __atomic_store_n(&g->p, p, __ATOMIC_RELEASE); __atomic_store_n(&g->busy, 0, __ATOMIC_RELEASE);
    pthread_cond_broadcast(&g_busy_cv);
    pthread_mutex_unlock(&g_mu);
    if (linked) opt_queue(g, sh, lay, k);
}
// PEANUTS: an asynchronous job before the gate (as_main): its parts from the maps or the caches only, then the link (0.02 ms), as the frame path tried at the miss. A part
// another job or the prefetch made while it was queued lets it skip the wait for the one background slot. 1 = made and published (linked; the optimized twin queued)
static int gfx_fetch_link(gval *g, size_t len, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k, uint64_t t_make) {
    if (!gpl_on() || sh[7] || !link_now_on()) return 0;
    pstate *P = malloc(sizeof *P); VkPipeline p = VK_NULL_HANDLE;
    if (P && pstate_fill(P, sh, lay, k) && !P->mesh) p = gpl_link(P, k, GPL_FETCH);
    free(P);
    if (!p) return 0;
    pw_note(VKA_PW_GFX, sh, k, (uint32_t)(len - offsetof(gkey_full, k))); pw_explain(VKA_PW_GFX, sh, k, (uint32_t)(len - offsetof(gkey_full, k)), (now_ns() - t_make) / 1e6, 1, " in the background, from its parts");
    pthread_mutex_lock(&g_mu);
    g_ngfx++;
    __atomic_store_n(&g->linked, 1, __ATOMIC_RELEASE); __atomic_store_n(&g->p, p, __ATOMIC_RELEASE); __atomic_store_n(&g->busy, 0, __ATOMIC_RELEASE);
    pthread_cond_broadcast(&g_busy_cv);
    pthread_mutex_unlock(&g_mu);
    opt_queue(g, sh, lay, k);
    return 1;
}
static inline VkPipeline gval_use(gval *g) {
    g_last_pending = 0;   // PEANUTS
    if (!g) return VK_NULL_HANDLE;
    if (__atomic_load_n(&g->linked, __ATOMIC_ACQUIRE)) atomic_fetch_add_explicit(&g_hy_draws, 1, memory_order_relaxed);
    VkPipeline p = __atomic_load_n(&g->p, __ATOMIC_ACQUIRE);
    if (!p && __atomic_load_n(&g->busy, __ATOMIC_ACQUIRE)) { atomic_fetch_add_explicit(&g_as_skips, 1, memory_order_relaxed); g_last_pending = 1; }   // PEANUTS: g_last_pending
    return p;
}
static gval *last_g;   // PEANUTS: at file scope (was vka_gfx_pipeline's own): vka_gfx_pipeline_now makes the entry of the last lookup
VkPipeline vka_gfx_pipeline(vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k) {
    static gkey_full fk, last;
    // With vertex input dynamic state the key's static vertex input (va, vb: two thirds of it) stays zero: only what comes before it is hashed and compared with the
    // previous draw's key (draws in a row often share their pipeline). The entry's pipeline is read at each draw: the optimized one replaces a linked one in place
    size_t len = k->vin_static ? sizeof fk : offsetof(gkey_full, k.va);
    memset(&fk, 0, len);   // (the rest stays zero: vin_static is the device's, the same for every key)
    memcpy(fk.sh, sh, sizeof fk.sh); fk.layout = lay->layout; memcpy(&fk.k, k, len - offsetof(gkey_full, k));
    if (last_g && !memcmp(&fk, &last, len)) return gval_use(last_g);
    int made;
    gval *g = gfx_obtain(&fk, fnv(&fk, len, 1469598103934665603ull), len, sh, lay, k, 0, &made);
    memcpy(&last, &fk, len); last_g = g;
    return gval_use(g);
}
// PEANUTS begin: the pipeline of the last vka_gfx_pipeline call made now, on the frame path, when that call returned none because a background thread is to make it
// (DM_VK_PSO_ASYNC). For the draws whose result the game keeps (vka_psosync.h vkps_why, decided in vka_draw.c draw_body): skipped, they
// left Super Mario Odyssey black for a whole first run. The queued job is taken back from the asynchronous threads and built here as with DM_VK_PSO_ASYNC=0 (the
// cache-only try, then linked from parts); when a thread has it already, the frame waits for that build, the thread raised to the frame's priority meanwhile (as
// busy_wait does for a prewarm thread). The replay thread's only, as vka_gfx_pipeline. why: the VKPS_ reason; count, w, h: for the log (the first of each reason)
VkPipeline vka_gfx_pipeline_now(vka_shader *const sh[VKA_NSTAGE], int why, long long count, uint32_t w, uint32_t h) {
    gval *g = last_g;
    if (!g) return VK_NULL_HANDLE;
    if (!__atomic_load_n(&g->busy, __ATOMIC_ACQUIRE)) return __atomic_load_n(&g->p, __ATOMIC_ACQUIRE);   // made since, or the driver refused it
    atomic_fetch_sub_explicit(&g_as_skips, 1, memory_order_relaxed);   // (gval_use counted this draw as skipped)
    pthread_mutex_lock(&g_mu); uint64_t hit0 = g_probe_hit; pthread_mutex_unlock(&g_mu);
    uint64_t t0 = now_ns(); int waited = 0;
    pthread_mutex_lock(&g_as_mu);
    as_job **pp = &g_as_head; while (*pp && (*pp)->g != g) pp = &(*pp)->next;
    as_job *j = *pp;
    if (j) { *pp = j->next; if (g_as_tail == &j->next) g_as_tail = pp; }
    pthread_mutex_unlock(&g_as_mu);
    if (j) { atomic_fetch_sub(&g_as_depth, 1); gfx_build(g, j->len, j->sh, &j->lay, &j->k, 0, 0, j->t0); free(j); }
    else {
        pthread_mutex_lock(&g_mu);
        if (g->busy) {
            waited = 1;
            if (g->tid > 0) { errno = 0; int me = getpriority(PRIO_PROCESS, 0); if (!(me == -1 && errno)) setpriority(PRIO_PROCESS, (id_t)g->tid, me); }
            while (g->busy) pthread_cond_wait(&g_busy_cv, &g_mu);
        }
        pthread_mutex_unlock(&g_mu);
    }
    uint64_t dns = now_ns() - t0;
    pthread_mutex_lock(&g_mu); int cached = g_probe_hit != hit0; pthread_mutex_unlock(&g_mu);
    int ri = why == VKPS_SMALL ? 0 : 1;
    uint64_t nth = atomic_fetch_add(&g_sp_n[ri], 1); atomic_fetch_add(&g_sp_ns, dns);
    if (cached) atomic_fetch_add(&g_sp_cached, 1);
    if (waited) atomic_fetch_add(&g_sp_waited, 1);
    VkPipeline p = __atomic_load_n(&g->p, __ATOMIC_ACQUIRE);
    if (!nth) VLOG("asynchronous pipelines: a draw not skipped, its pipeline made on the frame path (%s; first of this kind): vertex %016llx pixel %016llx "
                   "geometry %016llx, %lld vertices or indices, target %ux%u, %.1f ms%s%s%s", vkps_name(why), (unsigned long long)(sh[0] ? sh[0]->key : 0),
                   (unsigned long long)(sh[1] ? sh[1]->key : 0), (unsigned long long)(sh[2] ? sh[2]->key : 0), count, w, h, dns / 1e6, cached ? ", from the pipeline cache" : "",
                   waited ? ", waited for a background thread that had it" : "", p ? "" : ", refused");
    return p;
}
// PEANUTS end

// ---------- Compute pipelines ----------
typedef struct { vka_shader *cs; VkPipelineLayout layout; uint64_t umask, smask, fmask, h4mask, h2mask; } ckey;   // masks: storage images retyped for integer textures (vka_shader_img_module)   // PEANUTS: fmask / h4mask / h2mask (vka_spv_img_floatize)
static kmap g_cs = {.klen = sizeof(ckey)};
// DM_VK_CS_ASYNC (live; default 1, effective only with DM_VK_PSO_ASYNC threads; 0 = the frame waits): a compute pipeline a dispatch needs and the map lacks is made on the
// asynchronous threads (as_main, the graphics misses' queue and its order: least predicted cost first, a .heavy shader last), its dispatches skipped until
// it is there, as the graphics misses' draws are. With pipelineCreationCacheControl the frame path first asks the pipeline cache alone (FAIL_ON_PIPELINE_COMPILE_REQUIRED):
// a pipeline an earlier run made costs no skip. Until 2026-11-15 compute pipelines were always made on the frame path: Ocarina of Time's effect shaders (3,587 compute
// programs in cs_effect.bin, too many to prewarm them all) took 3.5-4.4 s each on Qualcomm's driver the first time an effect appeared (9e52219432f52a98, the Deku Seed
// shot: a 3.7 s frame mid-play). A skipped dispatch leaves its outputs as they were: a particle effect is missing or frozen for those frames; work the game keeps (a
// buffer written once, indirect arguments) stays stale until dispatched again. Pipelines with retyped images (umask / smask) stay on the frame path (the base pipeline in
// their place would read the integer texels as floats)
// PEANUTS begin: the compute lane (DM_VK_CS_LANE, default 2 threads). A dispatch's compute pipeline made in the background goes to a queue of its own, built by one thread outside the
// graphics gate, so one compute and the gate's graphics builds run at once. On Turnip the gate has one slot (vka_psogate.h): Hyrule Warriors: Age of Calamity's
// retyped compute variants (1.5-2.4 s each, asynchronous since DM_VK_CS_ASYNC_RETYPE) held it while the draws' graphics pipelines queued behind them, 88,553 draws skipped
// and one waiting 16.6 s in its first battle without a seed (2026-11-21). The lane waits while the phone has less than DM_VK_CS_LANE mem=<MiB> (default 1024) available
static as_job *g_cq_head; static pthread_mutex_t g_cq_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_cq_cv = PTHREAD_COND_INITIALIZER;
static void *cq_main(void *a) {
    (void)a; pthread_setname_np(pthread_self(), "vk-cslane"); vka_fp_host("vk-cslane");
    setpriority(PRIO_PROCESS, 0, 10);
    uint32_t mem_mb = (uint32_t)VKA_ENV_OPT("DM_VK_CS_LANE", "mem", 1024);
    for (;;) {
        pause_point();
        pthread_mutex_lock(&g_cq_mu);
        while (!g_cq_head) pthread_cond_wait(&g_cq_cv, &g_cq_mu);
        as_job **pp = &g_cq_head; for (as_job **q = &g_cq_head; *q; q = &(*q)->next) if ((*q)->cost < (*pp)->cost) pp = q;   // the cheapest first
        as_job *j = *pp; *pp = j->next;
        pthread_mutex_unlock(&g_cq_mu);
        uint64_t av; while (mem_mb && (av = mem_avail_mb()) && av < mem_mb) { usleep(100000); pause_point(); }
        pthread_mutex_lock(&g_mu); j->g->tid = gettid(); pthread_mutex_unlock(&g_mu);
        uint64_t t0 = now_ns();
        cs_build(j->g, j->sh[5], &j->lay, j->um | j->sm | j->fm ? vka_shader_img_module(j->sh[5], j->um, j->sm, j->fm, j->h4, j->h2) : vka_shader_cs_module(j->sh[5]), j->um, j->sm, j->fm, j->h4, j->h2, 0, 1);   // PEANUTS: fmask / h4mask / h2mask (vka_spv_img_floatize)
        setpriority(PRIO_PROCESS, 0, 10);
        uint64_t t1 = now_ns(), lat = t1 - j->t0, cur = atomic_load(&g_as_lat_max_ns);
        while (lat > cur && !atomic_compare_exchange_weak(&g_as_lat_max_ns, &cur, lat)) {}
        atomic_fetch_add(&g_as_ns, t1 - t0); atomic_fetch_add(&g_as_made, 1); atomic_fetch_sub(&g_as_depth, 1);
        free(j);
    }
    return NULL;
}
static int g_cq_up;
// DM_VK_CS_LANE=<n>: the lane's threads (2 by default, at most 2; 0 = no lane, compute through the graphics queue as before). AoC without a seed: longest wait 15.4 s on one, 8.1-8.5 s on two
static void cq_start(void) {
    int n = VKA_ENV("DM_VK_CS_LANE", 2); n = n > 2 ? 2 : n;
    for (int i = 0; i < n; i++) { pthread_t th; if (!pthread_create(&th, NULL, cq_main, NULL)) { pthread_detach(th); g_cq_up++; } }
    if (!g_cq_up) VRED("compute lane: no thread; compute pipelines go through the graphics queue"); else VLOG("compute lane: %d thread%s beside the graphics gate (DM_VK_CS_LANE)", g_cq_up, g_cq_up > 1 ? "s" : "");
}
static int cq_on(void) { static int on = -1; if (on < 0) on = VKA_ENV("DM_VK_CS_LANE", 2) != 0; return on; }
// PEANUTS end
static int cs_async_on(void) { return VKA_ENV("DM_VK_CS_ASYNC", 1) && as_threads() > 0; }
static void cs_queue(gval *g, vka_shader *cs, const vka_layout *lay, VkShaderModule csm, uint64_t um, uint64_t sm, uint64_t fm, uint64_t h4, uint64_t h2) {   // PEANUTS: csm, um, sm
    as_job *j = calloc(1, sizeof *j);
    if (!j) { cs_build(g, cs, lay, csm, um, sm, fm, h4, h2, 0, 0); return; }   // PEANUTS: fmask / h4mask / h2mask (vka_spv_img_floatize)
    j->g = g; j->sh[5] = cs; j->lay = *lay; j->t0 = now_ns(); j->cost = as_cost(j->sh); j->cs = 1; j->um = um; j->sm = sm; j->fm = fm; j->h4 = h4; j->h2 = h2;
    int d = atomic_fetch_add(&g_as_depth, 1) + 1, m = atomic_load(&g_as_depth_max);
    while (d > m && !atomic_compare_exchange_weak(&g_as_depth_max, &m, d)) {}
    atomic_fetch_add(&g_as_queued, 1);
    if (cq_on()) {   // PEANUTS: the compute lane
        static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, cq_start);
        if (g_cq_up) {
        pthread_mutex_lock(&g_cq_mu); j->next = g_cq_head; g_cq_head = j; pthread_cond_signal(&g_cq_cv); pthread_mutex_unlock(&g_cq_mu);
        return;
        }
    }
    pthread_mutex_lock(&g_as_mu); *g_as_tail = j; g_as_tail = &j->next; pthread_cond_signal(&g_as_cv); pthread_mutex_unlock(&g_as_mu);
}
// A compute pipeline the frame path made, into the prewarm list: no masks (klen 0), the integer retype's {umask, smask} (16), or with float images all five (40)
static void cs_note(vka_shader *cs, uint64_t um, uint64_t sm, uint64_t fm, uint64_t h4, uint64_t h2) {
    vka_shader *s5[5] = {cs, NULL, NULL, NULL, NULL}; uint64_t m[5] = {um, sm, fm, h4, h2};
    pw_note(VKA_PW_CS, s5, m, fm ? 40 : um | sm ? 16 : 0);
}
static VkPipeline cs_obtain(vka_shader *cs, const vka_layout *lay, int prewarm, int *made, uint64_t umask, uint64_t smask, uint64_t fmask, uint64_t h4mask, uint64_t h2mask, int frame) {   // PEANUTS: fmask / h4mask / h2mask (vka_spv_img_floatize)
    *made = 0;
    if (VKA_ENV("DM_VK_SKIP_NDVE", 1) && vka_is_ndve_key(cs->key)) return VK_NULL_HANDLE;
    VkShaderModule csm = umask | smask | fmask ? vka_shader_img_module(cs, umask, smask, fmask, h4mask, h2mask) : vka_shader_cs_module(cs);   // PEANUTS: fmask / h4mask / h2mask (vka_spv_img_floatize)
    if (!csm) return VK_NULL_HANDLE;   // (a retyped module that cannot be made: the caller takes the base pipeline)
    ckey k; memset(&k, 0, sizeof k); k.cs = cs; k.layout = lay->layout; k.umask = umask; k.smask = smask; k.fmask = fmask; k.h4mask = h4mask; k.h2mask = h2mask;   // PEANUTS: fmask / h4mask / h2mask (vka_spv_img_floatize)
    uint64_t h = fnv(&k, sizeof k, 1469598103934665603ull);
    // PEANUTS: a retyped variant too (DM_VK_CS_ASYNC_RETYPE, default 1): its dispatch is skipped while it is made (vka_draw.c img_retype answers no pipeline then, not the
    // base one, which would read the integer texels as floats). Before 2026-11-21 it was made on the frame path: Hyrule Warriors: Age of Calamity's seven heavy compute
    // shaders froze its first battle for 1.3-2.4 s each on a first launch without a seed
    int async = frame && !prewarm && (!(umask | smask | fmask) || VKA_ENV("DM_VK_CS_ASYNC_RETYPE", 1)) && cs_async_on();   // (a variant with float images too: vka_spv_img_floatize, its job and prewarm record carry the five masks)
    pthread_mutex_lock(&g_mu);
    gval *g = km_get(&g_cs, &k, h);
    if (g) {
        if (!prewarm && g->swh) sw_used(g);   // PEANUTS: Smoother next start: a pipeline made ahead from the list, used
        if (g->busy && (prewarm || async)) {   // (a frame dispatch: skipped while another thread makes it)
            pthread_mutex_unlock(&g_mu);
            if (async) atomic_fetch_add_explicit(&g_as_skips, 1, memory_order_relaxed);
            return VK_NULL_HANDLE;
        }
        if (g->busy) busy_wait(g);
        VkPipeline p = g->p; pthread_mutex_unlock(&g_mu); return p;
    }
    g = calloc(1, sizeof *g); g->busy = 1; g->pw = (uint8_t)(prewarm != 0); g->tid = prewarm ? gettid() : 0; km_put(&g_cs, &k, h, g);
    if (g && prewarm) g->swh = t_sw_h;   // PEANUTS: the record it is made from (Smoother next start)
    pthread_mutex_unlock(&g_mu);
    *made = 1;
    if (async) {
        pc_open();
        uint32_t smax = V.props.limits.maxComputeSharedMemorySize;
        if (V.cache_ctl && !(smax && cs->e->shared > smax)) {   // the cache-only try (one over the shared memory limit: cs_build says why it is not made)
            uint32_t pin = (cs->e->flags & DMSH_VK_F_SUBGROUP) ? vka_shader_sg_pin(DMSH_VK_STAGE_CS) : 0;
            VkPipelineShaderStageRequiredSubgroupSizeCreateInfo rsg = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO, .requiredSubgroupSize = pin};
            int spill = 0; for (unsigned i = 0; i < cs->e->bind_count; i++) if (cs->b[i].kind == DMSH_VK_KIND_SHARED_SPILL) spill = 1;
            VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .flags = (spill ? VK_PIPELINE_CREATE_DISPATCH_BASE_BIT : 0) | VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT,
                .layout = lay->layout, .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .pNext = pin ? &rsg : NULL, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = csm, .pName = "main"}};
            VkPipeline p = VK_NULL_HANDLE; uint64_t t0 = now_ns();
            VkResult r = vk.vkCreateComputePipelines(V.dev, g_pc, 1, &ci, NULL, &p);
            uint64_t dns = now_ns() - t0;
            if (r != VK_SUCCESS) p = VK_NULL_HANDLE;
            pthread_mutex_lock(&g_mu);
            g_create_ns += dns;
            if (p) { g_ncs++; g_made++; g_frame_made++; g_probe_hit++; g_create_ms += dns / 1e6; g->p = p; g->busy = 0; pthread_cond_broadcast(&g_busy_cv); }
            else { g_probe_miss++; g_probe_miss_ns += dns; }
            pthread_mutex_unlock(&g_mu);
            if (p) { cs_note(cs, umask, smask, fmask, h4mask, h2mask); return p; }   // PEANUTS: a retyped one's masks
        }
        cs_queue(g, cs, lay, csm, umask, smask, fmask, h4mask, h2mask);
        atomic_fetch_add_explicit(&g_as_skips, 1, memory_order_relaxed);
        return VK_NULL_HANDLE;
    }
    cs_build(g, cs, lay, csm, umask, smask, fmask, h4mask, h2mask, prewarm, 0);   // PEANUTS: fmask / h4mask / h2mask (vka_spv_img_floatize)
    return __atomic_load_n(&g->p, __ATOMIC_ACQUIRE);
}
// A new compute entry g (busy) made and published. async: a frame-path miss made on an asynchronous thread (cs_queue), its time not the frame's
static void cs_build(gval *g, vka_shader *cs, const vka_layout *lay, VkShaderModule csm, uint64_t umask, uint64_t smask, uint64_t fmask, uint64_t h4mask, uint64_t h2mask, int prewarm, int async) {   // PEANUTS: fmask / h4mask / h2mask (vka_spv_img_floatize)
    pc_open();
    uint64_t t0 = now_ns();
    uint32_t pin = (cs->e->flags & DMSH_VK_F_SUBGROUP) ? vka_shader_sg_pin(DMSH_VK_STAGE_CS) : 0;
    VkPipelineShaderStageRequiredSubgroupSizeCreateInfo rsg = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO, .requiredSubgroupSize = pin};
    int spill = 0;   // shared memory in the spill buffer (vka_draw.c spill_dispatch): dispatched in parts with a base workgroup
    for (unsigned i = 0; i < cs->e->bind_count; i++) if (cs->b[i].kind == DMSH_VK_KIND_SHARED_SPILL) spill = 1;
    VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .flags = spill ? VK_PIPELINE_CREATE_DISPATCH_BASE_BIT : 0, .layout = lay->layout,
        .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .pNext = pin ? &rsg : NULL, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = csm, .pName = "main"}};
    VkPipeline p = VK_NULL_HANDLE; VkResult r; int over = 0;
    // Shared memory past the device's limit is invalid usage (the driver may refuse, crash or run it with less). The translator keeps a program's shared memory past
    // DMSH_VK_SHARED_MAX in a storage buffer (DMSH_VK_KIND_SHARED_SPILL), and e->shared is then what stays in workgroup memory; a program still over this device's
    // limit (a library built before the spill, or a device under DMSH_VK_SHARED_MAX) is not made and its dispatches are skipped. peanuts-docs/reference/shaders.md "Compute
    // programs over the device's shared memory".
    uint32_t smax = V.props.limits.maxComputeSharedMemorySize;
    if (smax && cs->e->shared > smax) {
        r = VK_ERROR_FEATURE_NOT_PRESENT; over = 1;
        static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16) VRED("compute program %016llx takes %u bytes of shared memory, the device at most %u: not made, its dispatches are skipped (the first 16 are logged; the count is in the pipeline line)", (unsigned long long)cs->key, cs->e->shared, smax);
    } else if (!csm) { r = VK_ERROR_INITIALIZATION_FAILED; }
    else { int bs = build_begin("compute pipeline", cs->key, 0); r = vk.vkCreateComputePipelines(V.dev, g_pc, 1, &ci, NULL, &p); build_end(bs); }
    pthread_mutex_lock(&g_mu);
    if (over) { p = VK_NULL_HANDLE; g_ncs_over++; } else if (r) { p = VK_NULL_HANDLE; g_nfail++; } else { g_ncs++; g_made++; if (!prewarm && !async) g_frame_made++; }
    { uint64_t dns = now_ns() - t0; g_create_ms += dns / 1e6; if (!prewarm && !async) g_create_ns += dns; }
    __atomic_store_n(&g->p, p, __ATOMIC_RELEASE); __atomic_store_n(&g->busy, 0, __ATOMIC_RELEASE); pthread_cond_broadcast(&g_busy_cv);
    pthread_mutex_unlock(&g_mu);
    if (r && !over) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16) VRED("compute pipeline %016llx: %d; its dispatches are skipped", (unsigned long long)cs->key, r); }
    { double ms_ = (now_ns() - t0) / 1e6; static _Atomic int n; if (!r && ms_ > 50 && atomic_fetch_add(&n, 1) < 200) VLOG("compute pipeline %016llx took %.0f ms%s", (unsigned long long)cs->key, ms_, prewarm ? " (prewarm)" : async ? " in the background (asynchronous)" : "");
      // (noted before the save, so the save that follows a long one has its key: until 2026-11-15 the save came first and the key waited for the next one)
      if (!prewarm && !over && !(umask | smask | fmask)) cs_note(cs, 0, 0, 0, 0, 0);   // (one not made stays out of the prewarm list)
      // PEANUTS: a retyped variant (integer images bound) as a record with its masks: before, it never reached the list, so no seed made it ahead and every first start built it
      // on the frame path (Hyrule Warriors: Age of Calamity: 7 programs, 0.8-3.9 s each, ~15 s of frozen frames at its first battle) while the prewarm made the base variant no draw used
      // A variant with float images (vka_spv_img_floatize) as a record of klen 40 with its five masks; an older host skips it
      if (!prewarm && !over && (umask | smask | fmask) && !r) cs_note(cs, umask, smask, fmask, h4mask, h2mask);
      if (!prewarm && !r && ms_ > 1000) vka_pso_save(2); }
}
VkPipeline vka_cs_pipeline(vka_shader *cs, const vka_layout *lay) { int made; return cs_obtain(cs, lay, 0, &made, 0, 0, 0, 0, 0, 0); }   // PEANUTS: fmask / h4mask / h2mask (vka_spv_img_floatize)
VkPipeline vka_cs_pipeline_frame(vka_shader *cs, const vka_layout *lay) {   // PEANUTS: g_last_pending, from the skips cs_obtain counted for this dispatch
    int made; uint64_t s0 = atomic_load_explicit(&g_as_skips, memory_order_relaxed);
    VkPipeline p = cs_obtain(cs, lay, 0, &made, 0, 0, 0, 0, 0, 1);   // PEANUTS: fmask / h4mask / h2mask (vka_spv_img_floatize)
    g_last_pending = !p && atomic_load_explicit(&g_as_skips, memory_order_relaxed) != s0;
    return p;
}
VkPipeline vka_cs_pipeline_img(vka_shader *cs, const vka_layout *lay, uint64_t umask, uint64_t smask, uint64_t fmask, uint64_t h4mask, uint64_t h2mask) {   // PEANUTS: a dispatch's (frame 1): g_last_pending as vka_cs_pipeline_frame
    int made; uint64_t s0 = atomic_load_explicit(&g_as_skips, memory_order_relaxed);
    VkPipeline p = cs_obtain(cs, lay, 0, &made, umask, smask, fmask, h4mask, h2mask, 1);   // PEANUTS: fmask / h4mask / h2mask (vka_spv_img_floatize)
    g_last_pending = !p && atomic_load_explicit(&g_as_skips, memory_order_relaxed) != s0;
    return p;
}
#endif
