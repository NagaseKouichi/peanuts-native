// nn::codec video decoders (the Switch 2's SDK): taken over on the host, VP9 decoded with libvpx as in hle_movie.c. The SDK sends every call to a decoder service (IPC) the host
// does not serve: nn::codec::video::Initialize crashed in it (Donkey Kong Bananza, sdk+0x2de99c, after its first punch, when the guide movie starts). The SDK's protocol, read from
// its implementation (sdk 20.5.19 Ounce):
//   - the client makes one image pool per output picture (MakeDecodeImagePreference → CalculateDecoderImagePoolBuffer → InitializeDecoderImagePool) and registers each with the
//     decoder under an index (RegisterVp9DecoderBuffer). Registering puts the index in the decoder's queue of acquirable buffers (8 deep), with a sync handle already signalled.
//   - Acquire takes the oldest index and its sync handle (description 3604 when the queue is empty); ReleaseVp9DecoderOutputBuffer gives the buffer to the decoder to fill and puts
//     it back in the queue at once, with a new sync handle that signals when the decoder has written a picture into it. The client polls nn::gs::TryWaitNativeSync on that handle,
//     then reads the picture's properties (description 3604 until it is filled) and the picture (ReadDecoderOutputImageRgba / Nv12, the CPU route; Bananza's player takes that one)
//   - SubmitVp9DecoderInputBuffer takes one packet with its time and an end-of-stream flag; description 3603 when the decoder cannot take more (the client retries after the
//     submission-ready event).
// Pictures go into the released buffers in release order. Packets decode on a thread of the decoder's own (cv_worker; DM_CODEC_THREAD=0: on the submitting thread); pictures
// with no released buffer to go into wait in a short queue, and a full queue (pictures and packets not yet decoded together) refuses packets. The SDK's opaque types hold a host pointer at +0 (pool: 0x20 bytes are the SDK's; decoder: 0x400), the decoder's event lives in its type at +0x100.
// VP8, VP9, H.264 and AV1 decoders share it all (cv_dec_*). Not served: encrypted input and alias pools.
// SDK 22 (Fire Emblem Fortune's Weave's movie module, subsdk2) reaches the same protocol through other names: ByTransferMemory / ByRemoteMemory initializers, a preference with an image tiling mode,
// a pool without its mode, and a submission event returned rather than written out. Its player can take pictures the GPU route: GetDecoderImagePoolNativeImageHandle's handle goes through
// nvnNativeImage to an RGBA texture (hle_nvn.c "Native images"), so a pool whose handle was asked for keeps each picture as RGBA in the pool's own memory, which the texture is made over
#include "hle.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <sys/mman.h>
#include "vpx/vpx_decoder.h"
#include "vpx/vp8dx.h"
#include "hle_movie_yuv.h"
#include "hle_movie_avc.h"   // H.264 on VideoToolbox
#include "hle_movie_av1.h"   // AV1 on VideoToolbox

#define CV_MAGIC 0x56436d44u        // 'DmCV'
#define CV_SYNC 0x53436d44u         // 'DmCS': a sync handle the host made (dec id, index, generation)
#define CV_BUFS 32
#define CV_READY 4                  // decoded pictures waiting for a released buffer at which the submission-ready event goes down
#define CV_HOLD 12                  // and at which packets are refused. Mario Tennis Fever's player sends one packet per signal and ignores the result (nro0+0xd16130), so a signal in flight when the
                                    // event goes down must still find room: refused at 4, a packet about 6 s into the title movie was lost, and libvpx found every frame after it corrupt
#define CV_HOLDMAX (CV_HOLD + 16)  // room past CV_HOLD for frame-parallel dav1d (DM_AV1_DAV1D=fp): its pictures in flight (up to DM_DAV1D_FRAME_DELAY) come at once at the end of a stream
// With the decode thread, compressed packets queue apart from the decoded pictures: up to CV_QMAX packets (the event goes down at CV_QREADY), while the thread decodes only
// as long as the pictures have room (CV_HOLD). Counted together against CV_HOLD, 5 pictures and 7 packets refused every video packet, and the movie library's demuxer waited
// on it with the audio packets behind it unread: Super Mario Bros. Wonder's program 1 starved its movie's AudioOut stream (1,520 underruns in 2,000 callbacks) and its
// player, which paces the pictures by the sound, stuttered. A hardware decoder takes compressed input well ahead of the pictures it keeps; CV_QMAX - CV_QREADY leaves room
// for the signals in flight when the event goes down, as CV_HOLD - CV_READY did (Mario Tennis Fever counts each signal as a packet it may send)
#define CV_QMAX 64
#define CV_QREADY (CV_QMAX - 8)
#define CV_EVENT_OFF 0x100          // the submission-ready SystemEventType inside the decoder type
#define CV_STAT_N 512               // samples a DM_CODEC_STATS window keeps (5 s of a 60 fps stream is 300)
#define CV_R(desc) ((Result)(0x6f | ((desc) << 9)))   // nn::codec results (module 111)
#define CV_BUSY CV_R(3603)          // the decoder cannot take the packet now
#define CV_NONE CV_R(3604)          // no buffer to acquire / no picture in the buffer yet

typedef struct { uint16_t w, h; uint32_t fmt, mode, magic; uint32_t pad[2]; } cv_pref;   // VideoDecoderImagePreference as the host fills it (returned in x8)
typedef struct { uint32_t magic; uint16_t w, h; uint32_t fmt, count; vpx_image_t **img; uint8_t *mem; uint64_t size; int slot; _Atomic int native; _Atomic uint64_t gen; } cv_pool;   // mem, size: the game's pool memory; native: a handle was asked for (RGBA kept in mem); slot: its place in g_cv_pools + 1
typedef struct { uint32_t magic, dec, idx, gen; } cv_sync;   // nn::gs::NativeSyncHandle (16 bytes)
enum { CV_VP8, CV_VP9, CV_H264, CV_AV1 };
static const char *const k_cv_name[] = {"VP8", "VP9", "H.264", "AV1"};
typedef struct {
    uint32_t magic, id; pthread_mutex_t mu; vpx_codec_ctx_t vpx; int vpx_ok; void *event; uint64_t submits, pictures;
    int codec; uint16_t w, h; mavc *avc; uint8_t *csd; size_t csd_n;   // H.264: VideoToolbox and the parameter sets Initialize gave
    mav1 *av1;   // AV1: VideoToolbox, or dav1d where the chip has no AV1 decoder (hle_movie_av1.c)
    struct { cv_pool *pool; uint32_t pidx; int reg, filled; uint32_t gen, filled_gen; uint16_t w, h; int64_t ts; uint8_t eos; } buf[CV_BUFS];
    uint32_t fifo[8], fhead, fcount;          // acquirable indices
    uint32_t pend[CV_BUFS], phead, pcount;    // released, waiting for a picture
    vpx_image_t *held[CV_HOLDMAX]; int64_t held_ts[CV_HOLDMAX]; uint8_t held_eos[CV_HOLDMAX]; int nheld;
    int eos_pending;
    int seq, skipped; uint64_t stream_pkts;   // DM_MOVIE_SKIP: the decoder's place in the session; the stream was ended by it (later packets dropped until Stop / Flush); packets since Stop / Flush
    int ref_pending; int64_t ref_ts; uint64_t ref_size;   // the last packet refused (CV_BUSY), until a packet is taken: that one sent again, or another (the refused one lost)
    struct {   // DM_CODEC_STATS (=1): one log line every 5 s of a stream (cv_stat_*)
        uint64_t t0, last_pic_ns; uint32_t ndec, ngap, nfill, none, refused, held_n, held_max; uint64_t held_sum; float dec_ms[CV_STAT_N], gap_ms[CV_STAT_N];
    } st;
    uint8_t seen[CV_BUFS];   // the game read this fill's properties already (a fill counts once in st.gap_ms)
    // The decode thread (cv_worker; DM_CODEC_THREAD=0: on the submitting thread, as before): packets wait in q (copies), nq counts them and the one being decoded,
    // qgen moves on at Stop / Flush and Finalize so a packet decoded across one gives its pictures up
    pthread_t th; int th_ok, quit, busy; pthread_cond_t qcv, idle; struct cv_pkt *q, **qtail; int nq; uint32_t qgen;
} cv_dec;
typedef struct cv_pkt { struct cv_pkt *next; uint64_t size; int64_t ts; bool eos; uint8_t data[]; } cv_pkt;
static int cv_thread_on(void); static void *cv_worker(void *a); static void cv_qwait(cv_dec *d);   // the decode thread (below cv_dec_submit)

static cv_dec *g_cv[16];
static int g_cv_dec_seq;
static pthread_mutex_t g_cv_mu = PTHREAD_MUTEX_INITIALIZER;   // lock order: g_cv_mu, then a decoder's mu, then g_spt_mu
static cv_pool *g_active_pools[64];
static pthread_mutex_t g_active_pools_mu = PTHREAD_MUTEX_INITIALIZER;
// Read without the lock by the Vulkan replay's texture cache, which asked dm_codec_is_video_mem for every live image at each submission and at each texture lookup (a lock
// and 64 slots each: about 5 ms a frame with 2,600 images and 9 submissions, Mario Kart World on the Adreno 840): how many pools are registered (0: no memory is a video
// pool, answered at once), a count raised at each registration or release (dm_codec_video_epoch: an image checked at this count need not be checked again until it moves)
// and one raised at each picture written into a pool (dm_codec_video_writes: no video texture changed while it stands still)
static _Atomic int g_vpool_n;
static _Atomic uint64_t g_vpool_epoch = 1, g_vpool_writes;
uint64_t dm_codec_video_epoch(void) { return atomic_load_explicit(&g_vpool_epoch, memory_order_acquire); }
uint64_t dm_codec_video_writes(void) { return atomic_load_explicit(&g_vpool_writes, memory_order_acquire); }

static cv_dec *cv_of(void *t) { cv_dec *d = t ? *(cv_dec **)t : NULL; return d && d->magic == CV_MAGIC ? d : NULL; }
static cv_pool *pool_of(const void *t) { cv_pool *p = t ? *(cv_pool *const *)t : NULL; return p && p->magic == CV_MAGIC ? p : NULL; }

static vpx_image_t *img_copy(const vpx_image_t *im) {   // an owned I420 copy of a libvpx picture (its buffers are reused by the next decode)
    vpx_image_t *c = vpx_img_alloc(NULL, VPX_IMG_FMT_I420, im->d_w, im->d_h, 1);
    if (!c) return NULL;
    c->cs = im->cs; c->range = im->range;
    for (int p = 0; p < 3; p++) {
        unsigned w = p ? (im->d_w + 1) / 2 : im->d_w, h = p ? (im->d_h + 1) / 2 : im->d_h;
        for (unsigned y = 0; y < h; y++) memcpy(c->planes[p] + (size_t)y * c->stride[p], im->planes[p] + (size_t)y * im->stride[p], w);
    }
    return c;
}

// Sync point events (nn::syncpt::sdk): the player's worker waits on one (in a MultiWait) for the sync handle of the picture it expects. Their library is set up by the graphics
// initialisation the host replaces, so CreateSyncPointEvent jumped through its null table (pc 0). The event type (0x80 bytes in Bananza's layout) holds a SystemEvent the host
// binds at +0 (0x30 bytes) and the awaited handle at +0x40; an armed one is signalled when its buffer is filled
typedef struct { uint32_t magic, armed; cv_sync want; } cv_spt;
#define SPT(e) ((cv_spt *)((uint8_t *)(e) + 0x40))
static void *g_spt[64];   // armed events (g_spt_mu)
static pthread_mutex_t g_spt_mu = PTHREAD_MUTEX_INITIALIZER;
static bool sync_reached(const cv_sync *s);
static void spt_fire(cv_dec *d, uint32_t i) {   // buffer i of d filled: signal the events waiting for it (decoder lock held)
    pthread_mutex_lock(&g_spt_mu);
    for (int k = 0; k < 64; k++) { void *e = g_spt[k]; cv_spt *t = e ? SPT(e) : NULL;
        if (t && t->want.dec == d->id && t->want.idx == i && d->buf[i].filled_gen >= t->want.gen) { t->armed = 0; g_spt[k] = NULL; hle_signal_system_event(e); } }
    pthread_mutex_unlock(&g_spt_mu);
}
static void spt_unarm(void *e) { pthread_mutex_lock(&g_spt_mu); for (int k = 0; k < 64; k++) if (g_spt[k] == e) g_spt[k] = NULL; pthread_mutex_unlock(&g_spt_mu); SPT(e)->armed = 0; }

// A native image: one picture's RGBA in the pool's memory, tight rows when 4 w is on the 64-byte stride NVN's linear textures take, and each picture on a 16 KB page, as a Metal buffer over it needs
#define CV_NATIVE_ALIGN 0x4000ull
static uint32_t native_stride(uint32_t w) { return (w * 4 + 63) & ~63u; }
static uint64_t native_size(uint32_t w, uint32_t h) { return ((uint64_t)native_stride(w) * h + CV_NATIVE_ALIGN - 1) & ~(CV_NATIVE_ALIGN - 1); }
// Frame-parallel dav1d (DM_AV1_DAV1D=fp, mav1_async): its pictures are converted to RGBA on the decode thread (into user_priv), so the buffer release, which Fire Emblem
// Fortune's Weave makes on its main thread, only copies them into the pool (Pad 3, 2560x1440: md_rgba 7-13 ms against a 2 ms copy).
// Costs 4 w h bytes per picture waiting for a buffer (14.7 MB at 2560x1440)
static void cv_img_free(vpx_image_t *im) { if (!im) return; free(im->user_priv); im->user_priv = NULL; vpx_img_free(im); }
// The pool's memory is the game's, under the GPU replay's write tracking (nvn_dirty.c, Android): its pages are read-only after each upload of the texture made over it, and a write
// faults once per page. A 2560x1440 picture took about 2,500 faults and 16-17 ms a frame on the releasing thread (Fire Emblem Fortune's Weave, Pad 3: 8.3 million faults in one
// 110 s movie). With hold (frame-parallel dav1d's pictures) the pages are released (and stamped written) in one go first, as a host read into guest memory does
#ifdef __ANDROID__
__attribute__((weak)) void nvn_dirty_hold(const void *addr, size_t len);
__attribute__((weak)) void nvn_dirty_unhold(void);
#define CV_HOLD_PAGES(a, n) do { if (&nvn_dirty_hold) nvn_dirty_hold((a), (n)); } while (0)
#define CV_UNHOLD_PAGES() do { if (&nvn_dirty_unhold) nvn_dirty_unhold(); } while (0)
#else   // Mach-O has no undefined weak reference without -U (as MD_SWAP_RB): the Mac's replay tracks no pages this way
#define CV_HOLD_PAGES(a, n) ((void)0)
#define CV_UNHOLD_PAGES() ((void)0)
#endif
static void pool_native_write(cv_pool *p, uint32_t i, const vpx_image_t *im, int hold) {
    if (!p->mem || (i + 1) * native_size(p->w, p->h) > p->size) return;
    uint8_t *dst = p->mem + i * native_size(p->w, p->h);
    uint32_t stride = native_stride(p->w);
    if (hold) CV_HOLD_PAGES(dst, (size_t)stride * p->h);
    if (im->user_priv && im->d_w == p->w && im->d_h == p->h) {   // converted already (on the decode thread)
        if (stride == (uint32_t)p->w * 4) memcpy(dst, im->user_priv, (size_t)p->w * p->h * 4);
        else for (uint32_t y = 0; y < p->h; y++) memcpy(dst + (size_t)y * stride, (uint8_t *)im->user_priv + (size_t)y * p->w * 4, (size_t)p->w * 4);
    }
    else if (stride == (uint32_t)p->w * 4) { md_rgba(im, dst, p->w, p->h); }
    else {
        uint8_t *tmp = malloc((size_t)p->w * p->h * 4);
        if (!tmp) return;
        md_rgba(im, tmp, p->w, p->h);
        for (uint32_t y = 0; y < p->h; y++) memcpy(dst + (size_t)y * stride, tmp + (size_t)y * p->w * 4, (size_t)p->w * 4);
        free(tmp);
    }
    if (hold) CV_UNHOLD_PAGES();
    atomic_fetch_add_explicit(&p->gen, 1, memory_order_release);
    atomic_fetch_add_explicit(&g_vpool_writes, 1, memory_order_release);
}
// Pictures and end of stream into the released buffers, in order (decoder lock held). The event says a packet can come: it rises when one was taken (took) or room came back, not at every release.
// Mario Tennis Fever's player counts each signal as one packet it may send: raised at every release, its count grew while a seek held back the samples (a skipped cutscene),
// and the packets it then sent overran CV_HOLD
// DM_CODEC_STATS (diagnostic, off; 1 on): where a movie's pictures lose time. With DM_CODEC_THREAD=0 packets decode on the game's submitting thread, where a slow decode holds the movie player
// itself. Every 5 s of a stream one line: the decode time a packet (p50 / p95 / max), how evenly the game takes pictures (the gap between the first properties reads of two
// fills, and how many gaps passed 1.5 times the median: the visible stutter), the game's reads that found no picture yet (the decoder behind), the decoded pictures waiting
// for a released buffer (the decoder ahead) and the packets refused for it. Ocarina of Time's AV1 opening (dav1d on the CPU, Galaxy S25) stuttered while the renderer held 60 fps
static int cv_stat_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_CODEC_STATS"); on = e && *e && *e != '0'; } return on; }
static int cv_fcmp(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }
static void cv_pct(float *v, uint32_t n, float *p50, float *p95, float *mx) {
    if (!n) { *p50 = *p95 = *mx = 0; return; }
    qsort(v, n, sizeof *v, cv_fcmp); *p50 = v[n / 2]; *p95 = v[n * 95 / 100 < n ? n * 95 / 100 : n - 1]; *mx = v[n - 1];
}
static void cv_stat_flush(cv_dec *d, uint64_t now, const char *why) {   // decoder lock held
    if (!d->st.ndec && !d->st.ngap && !d->st.nfill) { d->st.t0 = now; return; }
    float d50, d95, dmx, g50, g95, gmx; uint32_t late = 0;
    cv_pct(d->st.dec_ms, d->st.ndec, &d50, &d95, &dmx);
    cv_pct(d->st.gap_ms, d->st.ngap, &g50, &g95, &gmx);
    for (uint32_t k = 0; k < d->st.ngap; k++) if (d->st.gap_ms[k] > 1.5f * g50) late++;
    LOG("[codec] %s decoder %u, %.1f s%s: %u packets decoded in p50 %.1f / p95 %.1f / max %.1f ms (%s, %s); %u pictures filled, the game took them every p50 %.1f / p95 %.1f / "
        "max %.1f ms (%u gaps over 1.5x the median); the game found no picture %u times; pictures waiting for a buffer %.1f on average, %u at most; %u packets refused (DM_CODEC_STATS)",
        k_cv_name[d->codec], d->id, (now - d->st.t0) / 1e9, why, d->st.ndec, d50, d95, dmx, d->th_ok ? "on the decode thread" : "on the game's thread", d->codec == CV_AV1 ? mav1_backend(d->av1) : d->codec == CV_H264 ? "VideoToolbox" : "libvpx",
        d->st.nfill, g50, g95, gmx, late, d->st.none, d->st.held_n ? (double)d->st.held_sum / d->st.held_n : 0.0, d->st.held_max, d->st.refused);
    uint64_t last = d->st.last_pic_ns; memset(&d->st, 0, sizeof d->st); d->st.t0 = now; d->st.last_pic_ns = last;
}
static void cv_stat_tick(cv_dec *d, uint64_t now) { if (!d->st.t0) d->st.t0 = now; else if (now - d->st.t0 >= 5000000000ull) cv_stat_flush(d, now, ""); }
// before: pictures waiting and packets queued before the caller's change (-1: as drain finds them). The decode thread passes its count from before it took the packet: a packet
// that gave no picture yet (MediaCodec's first ones) is room come back, and the packet itself was signalled for at Submit
// The load the submission-ready event and the refusal look at, and its two levels: with the decode thread the packets queued for it (CV_QREADY / CV_QMAX: the pictures
// have their own room, which the thread waits for); without it pictures and packets together (CV_READY / CV_HOLD), as before
static int cv_load(const cv_dec *d) { return d->th_ok ? d->nq : d->nheld + d->nq; }
static int cv_ready_at(const cv_dec *d) { return d->th_ok ? CV_QREADY : CV_READY; }
static int cv_full_at(const cv_dec *d) { return d->th_ok ? CV_QMAX : CV_HOLD; }
static void drain_from(cv_dec *d, int took, int before) {
    if (before < 0) before = cv_load(d);
    int held0 = d->nheld;
    while (d->pcount && (d->nheld || d->eos_pending)) {
        uint32_t i = d->pend[d->phead]; d->phead = (d->phead + 1) % CV_BUFS; d->pcount--;
        typeof(d->buf[0]) *b = &d->buf[i];
        if (d->nheld) {
            vpx_image_t *im = d->held[0]; int64_t ts = d->held_ts[0]; uint8_t eos = d->held_eos[0];
            memmove(d->held, d->held + 1, sizeof d->held[0] * (CV_HOLDMAX - 1)); memmove(d->held_ts, d->held_ts + 1, sizeof d->held_ts[0] * (CV_HOLDMAX - 1));
            memmove(d->held_eos, d->held_eos + 1, CV_HOLDMAX - 1); d->nheld--;
            b->w = (uint16_t)im->d_w; b->h = (uint16_t)im->d_h; b->ts = ts; b->eos = eos;
            if (b->pool && b->pidx < b->pool->count) { pool_native_write(b->pool, b->pidx, im, d->codec == CV_AV1 && mav1_async(d->av1)); free(im->user_priv); im->user_priv = NULL;
                if (b->pool->img[b->pidx]) cv_img_free(b->pool->img[b->pidx]); b->pool->img[b->pidx] = im; } else cv_img_free(im);
            if (!d->pictures++) LOG("[codec] %s decoder %u: first picture %ux%u into buffer %u", k_cv_name[d->codec], d->id, b->w, b->h, i);
        } else { b->w = b->h = 0; b->ts = 0; b->eos = 1; d->eos_pending = 0; }
        if (b->eos) LOG("[codec] %s decoder %u: end of stream after %llu pictures", k_cv_name[d->codec], d->id, (unsigned long long)d->pictures);
        b->filled = 1; b->filled_gen = b->gen; d->seen[i] = 0; d->st.nfill++;
        spt_fire(d, i);
    }
    if (d->nheld < held0 && d->th_ok) pthread_cond_signal(&d->qcv);   // pictures went to buffers: the decode thread may have room again (cv_worker)
    if (d->event) { if (cv_load(d) >= cv_ready_at(d)) hle_clear_system_event(d->event); else if (took || before >= cv_ready_at(d)) hle_signal_system_event(d->event); }
}
static void drain(cv_dec *d, int took) { drain_from(d, took, -1); }

HLE_FORCE("_ZN2nn5codec5video10InitializeEv", "the decoder service is the host's (hle_codec_video.c)", Result, h_cv_init, void) { return 0; }
HLE_FORCE("_ZN2nn5codec5video8FinalizeEv", "the decoder service is the host's", Result, h_cv_fin, void) { return 0; }

HLE_FORCE("_ZN2nn5codec25MakeDecodeImagePreferenceEttNS0_24VideoDecoderOutputFormatENS0_9CodecModeE", "the preference only carries the size and format to the host's pool",
          cv_pref, h_cv_pref, uint16_t w, uint16_t h, uint32_t fmt, uint32_t mode) {
    return (cv_pref){w, h, fmt, mode, CV_MAGIC, {0, 0}};
}
HLE_FORCE("_ZN2nn5codec25MakeDecodeImagePreferenceEttNS0_24VideoDecoderOutputFormatENS0_15ImageTilingModeE", "the preference only carries the size and format to the host's pool (SDK 22's name)",
          cv_pref, h_cv_pref22, uint64_t w, uint64_t h, uint32_t fmt, uint32_t tiling) {
    return (cv_pref){(uint16_t)w, (uint16_t)h, fmt, tiling, CV_MAGIC, {0, 0}};
}
HLE_FORCE("_ZN2nn5codec31CalculateDecoderImagePoolBufferEPmS1_RKNS0_27VideoDecoderImagePreferenceEj", "pool memory: room for RGBA pictures (a native image's texture is made over it; otherwise the host keeps its own copies)",
          Result, h_cv_poolsize, uint64_t *size, uint64_t *align, const cv_pref *p, uint32_t n) {
    *size = native_size(p->w, p->h) * (n ? n : 1); *align = CV_NATIVE_ALIGN;
    return 0;
}
static cv_pool *g_cv_pools[256];   // what a native image handle names (g_cv_mu): (slot + 1) << 8 | picture
static Result cv_pool_init(void *t, void *mem, uint64_t size, const cv_pref *p, uint32_t n) {
    cv_pool *o = calloc(1, sizeof *o); o->magic = CV_MAGIC; o->w = p->w; o->h = p->h; o->fmt = p->fmt; o->count = n ? n : 1; o->img = calloc(o->count, sizeof *o->img); o->mem = mem; o->size = size;
    *(cv_pool **)t = o;
    pthread_mutex_lock(&g_active_pools_mu);
    for (int i = 0; i < 64; i++) {
        if (!g_active_pools[i]) { g_active_pools[i] = o; atomic_fetch_add_explicit(&g_vpool_n, 1, memory_order_release); break; }
    }
    atomic_fetch_add_explicit(&g_vpool_epoch, 1, memory_order_release);
    pthread_mutex_unlock(&g_active_pools_mu);
    LOG("[codec] pool registered: mem=%p size=%#llx w=%u h=%u count=%u", mem, (unsigned long long)size, p->w, p->h, o->count);
    static int once; if (!once++) LOG("[codec] image pool %ux%u format %u, tiling or mode %u, %u picture(s): the host keeps the decoded pictures", p->w, p->h, p->fmt, p->mode, o->count);
    return 0;
}
HLE_FORCE("_ZN2nn5codec26InitializeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeEPvmRKNS0_27VideoDecoderImagePreferenceEjNS0_9CodecModeE", "a host pool of decoded pictures",
          Result, h_cv_pool, void *t, void *mem, uint64_t size, const cv_pref *p, uint32_t n, uint32_t mode) { (void)mode; return cv_pool_init(t, mem, size, p, n); }
HLE_FORCE("_ZN2nn5codec26InitializeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeEPvmRKNS0_27VideoDecoderImagePreferenceEj", "a host pool of decoded pictures (SDK 22's name)",
          Result, h_cv_pool22, void *t, void *mem, uint64_t size, const cv_pref *p, uint32_t n) { return cv_pool_init(t, mem, size, p, n); }
HLE_FORCE("_ZN2nn5codec24FinalizeDecoderImagePoolEPNS0_25VideoDecoderImagePoolTypeE", "frees the host pool", void, h_cv_poolfin, void *t) {
    cv_pool *p = pool_of(t); if (!p) return;
    pthread_mutex_lock(&g_active_pools_mu);
    for (int i = 0; i < 64; i++) {
        if (g_active_pools[i] == p) { g_active_pools[i] = NULL; atomic_fetch_sub_explicit(&g_vpool_n, 1, memory_order_release); break; }
    }
    atomic_fetch_add_explicit(&g_vpool_epoch, 1, memory_order_release);
    pthread_mutex_unlock(&g_active_pools_mu);
    pthread_mutex_lock(&g_cv_mu);   // a decoder still holding a buffer of this pool keeps it, with no pool to write its picture into
    for (int k = 0; k < 16; k++) if (g_cv[k]) { pthread_mutex_lock(&g_cv[k]->mu); for (int i = 0; i < CV_BUFS; i++) if (g_cv[k]->buf[i].pool == p) g_cv[k]->buf[i].pool = NULL; pthread_mutex_unlock(&g_cv[k]->mu); }
    if (p->slot) g_cv_pools[p->slot - 1] = NULL;
    pthread_mutex_unlock(&g_cv_mu);
    for (uint32_t i = 0; i < p->count; i++) if (p->img[i]) cv_img_free(p->img[i]);
    free(p->img); p->magic = 0; free(p); *(cv_pool **)t = NULL;
}
HLE_FORCE("_ZN2nn5codec36GetDecoderImagePoolNativeImageHandleEPKNS0_25VideoDecoderImagePoolTypeEj", "a handle the host's nvnNativeImage knows; the pool keeps its pictures as RGBA from now on",
          uint32_t, h_cv_native, const void *t, uint32_t i) {
    cv_pool *p = pool_of(t); if (!p || i >= p->count) return 0;
    pthread_mutex_lock(&g_cv_mu);
    if (!p->slot) for (int k = 0; k < 256; k++) if (!g_cv_pools[k]) { g_cv_pools[k] = p; p->slot = k + 1; break; }
    pthread_mutex_unlock(&g_cv_mu);
    if (!p->slot) { static int once; if (!once++) LOG("[RED] nn::codec: more than 256 pools with native images"); return 0; }
    p->native = 1;
    return (uint32_t)p->slot << 8 | i;
}
// Blank native images: a picture the system would fill that the host has no source for (GameChat's camera pictures, hle_misc.c), all zeros. Their handles have the top bit set, apart from
// the decoder pools' (slot << 8 | image). The storage holds any uncompressed format up to 16 bytes a pixel, as the texture's format is known only when the game makes it
#define BLANK_MAX 32
static struct { uint32_t w, h; uint8_t *mem; uint64_t size; } g_blank[BLANK_MAX];
static uint32_t blank_stride(uint32_t w) { return (w * 16 + 63) & ~63u; }
uint32_t dm_native_image_blank(uint32_t w, uint32_t h) {   // a blank image's handle; 0 when there is no room
    uint64_t size = ((uint64_t)blank_stride(w) * h + CV_NATIVE_ALIGN - 1) & ~(CV_NATIVE_ALIGN - 1);
    void *mem = size ? mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0) : MAP_FAILED;
    if (mem == MAP_FAILED) return 0;
    pthread_mutex_lock(&g_cv_mu);
    uint32_t k = 0; while (k < BLANK_MAX && g_blank[k].mem) k++;
    if (k < BLANK_MAX) { g_blank[k].w = w; g_blank[k].h = h; g_blank[k].mem = mem; g_blank[k].size = size; }
    pthread_mutex_unlock(&g_cv_mu);
    if (k == BLANK_MAX) { munmap(mem, size); LOG("[RED] native images: more than %d blank images", BLANK_MAX); return 0; }
    return 0x80000000u | (k + 1);
}
void dm_native_image_blank_free(uint32_t handle) {   // a texture on it must be finalized first, as on the console
    uint32_t k = (handle & 0x7fffffffu) - 1;
    if (!(handle >> 31) || k >= BLANK_MAX) return;
    pthread_mutex_lock(&g_cv_mu);
    uint8_t *mem = g_blank[k].mem; uint64_t size = g_blank[k].size; memset(&g_blank[k], 0, sizeof g_blank[k]);
    pthread_mutex_unlock(&g_cv_mu);
    if (mem) munmap(mem, size);
}
// A native image handle's picture for hle_nvn.c: 1 and its memory, size and layout; 0 for a handle no pool or blank image holds
int dm_native_image(uint32_t handle, uint8_t **mem, uint64_t *size, uint32_t *w, uint32_t *h, uint32_t *stride) {
    uint32_t slot = handle >> 8, i = handle & 0xff; int ok = 0;
    pthread_mutex_lock(&g_cv_mu);
    uint32_t k = (handle & 0x7fffffffu) - 1;
    if (handle >> 31 && k < BLANK_MAX && g_blank[k].mem) {
        *mem = g_blank[k].mem; *size = g_blank[k].size; *w = g_blank[k].w; *h = g_blank[k].h; *stride = blank_stride(g_blank[k].w);
        pthread_mutex_unlock(&g_cv_mu); return 1;
    }
    cv_pool *p = slot && slot <= 256 ? g_cv_pools[slot - 1] : NULL;
    if (p && p->mem && i < p->count && (i + 1) * native_size(p->w, p->h) <= p->size) {
        *mem = p->mem + i * native_size(p->w, p->h); *size = native_size(p->w, p->h); *w = p->w; *h = p->h; *stride = native_stride(p->w); ok = 1;
    }
    pthread_mutex_unlock(&g_cv_mu);
    return ok;
}
int dm_codec_is_video_mem(const void *mem, uint64_t size, uint32_t *stride) {
    (void)size;
    if (!mem || !atomic_load_explicit(&g_vpool_n, memory_order_acquire)) return 0;
    pthread_mutex_lock(&g_active_pools_mu);
    for (int i = 0; i < 64; i++) {
        cv_pool *p = g_active_pools[i];
        if (p && p->mem && (const uint8_t *)mem >= p->mem && (const uint8_t *)mem < p->mem + p->size) {
            if (stride) *stride = native_stride(p->w);
            pthread_mutex_unlock(&g_active_pools_mu);
            return 1;
        }
    }
    pthread_mutex_unlock(&g_active_pools_mu);
    return 0;
}
uint64_t dm_codec_video_gen(const void *mem) {
    if (!atomic_load_explicit(&g_vpool_n, memory_order_acquire)) return 0;   // (no pool: 0, as the scan below says)
    pthread_mutex_lock(&g_active_pools_mu);
    if (mem) {
        for (int i = 0; i < 64; i++) {
            cv_pool *p = g_active_pools[i];
            if (p && p->mem && (const uint8_t *)mem >= p->mem && (const uint8_t *)mem < p->mem + p->size) {
                uint64_t g = atomic_load_explicit(&p->gen, memory_order_acquire);
                pthread_mutex_unlock(&g_active_pools_mu);
                return g ? g : 1;
            }
        }
    }
    uint64_t latest = 0;
    for (int i = 0; i < 64; i++) {
        cv_pool *p = g_active_pools[i];
        if (p) {
            uint64_t g = atomic_load_explicit(&p->gen, memory_order_acquire);
            if (g > latest) latest = g;
        }
    }
    pthread_mutex_unlock(&g_active_pools_mu);
    return latest;
}
HLE_FORCE("_ZN2nn5codec29ReadDecoderOutputImageRgbaHdrEPKNS0_25VideoDecoderImagePoolTypeEjttttPvmm", "HDR pictures are not served: black",
          Result, h_cv_rgbahdr, const void *t, uint32_t i, uint64_t x, uint64_t y, uint64_t w, uint64_t h, void *dst, uint64_t stride, uint64_t size) {
    (void)t; (void)i; (void)x; (void)y; (void)w; (void)h; (void)stride;
    static int once; if (!once++) LOG("[RED] nn::codec::ReadDecoderOutputImageRgbaHdr: HDR pictures are not served, black");
    memset(dst, 0, size); return 0;
}
HLE_FORCE("_ZN2nn5codec34ReadDecoderOutputImageRgbaHdrFloatEPKNS0_25VideoDecoderImagePoolTypeEjttttPvmm", "HDR pictures are not served: black",
          Result, h_cv_rgbahdrf, const void *t, uint32_t i, uint64_t x, uint64_t y, uint64_t w, uint64_t h, void *dst, uint64_t stride, uint64_t size) {
    (void)t; (void)i; (void)x; (void)y; (void)w; (void)h; (void)stride;
    static int once; if (!once++) LOG("[RED] nn::codec::ReadDecoderOutputImageRgbaHdrFloat: HDR pictures are not served, black");
    memset(dst, 0, size); return 0;
}
HLE_FORCE("_ZN2nn5codec31InitializeDecoderAliasImagePoolEPNS0_25VideoDecoderImagePoolTypeENS_2gs17NativeImageHandleEj", "alias pools (the GPU route) are not served",
          Result, h_cv_aliaspool, void *t) {
    *(void **)t = NULL; static int once; if (!once++) LOG("[RED] nn::codec::InitializeDecoderAliasImagePool: alias pools (the GPU route) are not served, Initialize fails");
    return CV_R(2004);
}
// The picture of pool image i (the region x, y, w, h; Bananza reads it whole) as RGBA or as NV12
HLE_FORCE("_ZN2nn5codec26ReadDecoderOutputImageRgbaEPKNS0_25VideoDecoderImagePoolTypeEjttttPvmm", "converts the host's picture (md_rgba)",
          Result, h_cv_rgba, const void *t, uint32_t i, uint16_t x, uint16_t y, uint16_t w, uint16_t h, void *dst, uint64_t stride, uint64_t size) {
    cv_pool *p = pool_of(t); const vpx_image_t *im = p && i < p->count ? p->img[i] : NULL;
    if (!im) { memset(dst, 0, size); return 0; }
    if (x || y || stride != (uint64_t)w * 4 || size < (uint64_t)w * h * 4) { static int once; if (!once++) LOG("[RED] nn::codec::ReadDecoderOutputImageRgba: region %u,%u stride %llu: only whole tight pictures are served", x, y, (unsigned long long)stride); return 0; }
    md_rgba(im, dst, w, h);
    return 0;
}
HLE_FORCE("_ZN2nn5codec26ReadDecoderOutputImageNv12EPKNS0_25VideoDecoderImagePoolTypeEjttttPvmmS4_mm", "converts the host's picture (md_nv12)",
          Result, h_cv_nv12, const void *t, uint32_t i, uint16_t x, uint16_t y, uint16_t w, uint16_t h, void *ydst, uint64_t ystride, uint64_t ysize, void *uvdst, uint64_t uvstride, uint64_t uvsize) {
    cv_pool *p = pool_of(t); const vpx_image_t *im = p && i < p->count ? p->img[i] : NULL;
    if (x || y || ystride != w || uvstride != w || ysize < (uint64_t)w * h || uvsize < (uint64_t)w * h / 2) { static int once; if (!once++) LOG("[RED] nn::codec::ReadDecoderOutputImageNv12: region %u,%u strides %llu / %llu: only whole tight pictures are served", x, y, (unsigned long long)ystride, (unsigned long long)uvstride); return 0; }
    if (!im) { memset(ydst, 16, ysize); memset(uvdst, 128, uvsize); return 0; }
    if ((uint8_t *)uvdst == (uint8_t *)ydst + (size_t)w * h) { md_nv12(im, ydst, w, h); return 0; }
    uint8_t *tmp = malloc((size_t)w * h * 3 / 2); md_nv12(im, tmp, w, h);
    memcpy(ydst, tmp, (size_t)w * h); memcpy(uvdst, tmp + (size_t)w * h, (size_t)w * h / 2); free(tmp);
    return 0;
}

// One host decoder for every codec the SDK has a decoder type for (Vp8 / Vp9 / H264 / Av1DecoderType: the same layout, its event at +8 in the SDK, all calls taken over here):
// VP8 and VP9 through libvpx, H.264 through VideoToolbox and AV1 through VideoToolbox or dav1d (hle_movie_avc.c, hle_movie_av1.c, whose NV12 pictures are copied into the pool as I420)
static void cv_open(cv_dec *d) {   // (re)creates the codec state: a new stream starts at the next key frame
    if (d->codec == CV_AV1) {
        if (!d->av1) d->av1 = mav1_new(); else mav1_reset(d->av1);
        d->vpx_ok = 1;
        return;
    }
    if (d->codec == CV_H264) { if (!d->avc) d->avc = mavc_new(); else mavc_drop(d->avc); if (d->csd_n) mavc_param_sets(d->avc, d->csd, d->csd_n); d->vpx_ok = 1; return; }
    if (d->vpx_ok) vpx_codec_destroy(&d->vpx);
    vpx_codec_dec_cfg_t cfg = {.threads = 2, .w = d->w, .h = d->h};
    d->vpx_ok = vpx_codec_dec_init(&d->vpx, d->codec == CV_VP8 ? vpx_codec_vp8_dx() : vpx_codec_vp9_dx(), &cfg, 0) == VPX_CODEC_OK;
    if (!d->vpx_ok) LOG("[RED] nn::codec %s decoder: libvpx init failed", k_cv_name[d->codec]);
}
static Result cv_dec_init(void *t, int codec, uint16_t w, uint16_t h, uint32_t in, uint32_t out, const void *csd, uint64_t csd_n) {
    cv_dec *d = calloc(1, sizeof *d);
    d->magic = CV_MAGIC; d->codec = codec; d->w = w; d->h = h; pthread_mutex_init(&d->mu, NULL);
    d->seq = ++g_cv_dec_seq;
    if (csd && csd_n && csd_n < (1u << 20)) { d->csd = malloc((size_t)csd_n); memcpy(d->csd, csd, (size_t)csd_n); d->csd_n = (size_t)csd_n; }
    cv_open(d);
    pthread_cond_init(&d->qcv, NULL); pthread_cond_init(&d->idle, NULL); d->qtail = &d->q;
    pthread_mutex_lock(&g_cv_mu);
    for (int i = 0; i < 16; i++) if (!g_cv[i]) { g_cv[i] = d; d->id = (uint32_t)i + 1; break; }
    pthread_mutex_unlock(&g_cv_mu);
    if (!d->id) die("nn::codec: more than 16 video decoders");
    d->event = (uint8_t *)t + CV_EVENT_OFF; hle_bind_system_event(d->event, 0); hle_signal_system_event(d->event);
    if (cv_thread_on()) { if (!pthread_create(&d->th, NULL, cv_worker, d)) d->th_ok = 1; else LOG("[RED] nn::codec: the decode thread did not start: packets decode on the submitting thread"); }
    *(cv_dec **)t = d;
    LOG("[codec] %s decoder %u: %ux%u, input format %u, output format %u%s (%s on the host, %s)", k_cv_name[codec], d->id, w, h, in, out,
        d->csd_n ? ", with parameter sets" : "", codec == CV_AV1 ? mav1_backend(d->av1) : codec == CV_H264 ? "VideoToolbox" : "libvpx",
        d->th_ok ? "on a decode thread of its own" : "on the submitting thread (DM_CODEC_THREAD=0)");
    return 0;
}
static Result cv_dec_fin(void *t) {
    cv_dec *d = cv_of(t); if (!d) return 0;
    if (d->th_ok) {   // the decode thread ends first: a packet it is decoding gives its pictures up, queued ones are dropped
        pthread_mutex_lock(&d->mu); cv_qwait(d); d->quit = 1; pthread_cond_broadcast(&d->qcv); pthread_mutex_unlock(&d->mu);
        pthread_join(d->th, NULL);   // (th_ok stays set: the last stats line still names the decode thread)
    }
    pthread_mutex_lock(&g_cv_mu); g_cv[d->id - 1] = NULL; pthread_mutex_lock(&d->mu); if (cv_stat_on()) cv_stat_flush(d, now_ns(), " (the last, at Finalize)"); pthread_mutex_unlock(&d->mu); pthread_mutex_unlock(&g_cv_mu);   // no sync handle lookup is still inside
    if (d->codec != CV_H264 && d->codec != CV_AV1 && d->vpx_ok) vpx_codec_destroy(&d->vpx);
    if (d->avc) mavc_free(d->avc);
    if (d->av1) mav1_free(d->av1);
    for (int i = 0; i < d->nheld; i++) cv_img_free(d->held[i]);
    free(d->csd); d->magic = 0;
    // The submission-ready event goes with the decoder, as in the SDK. Kept, it stayed in the host's bound-event table, so the next decoder initialised in the same memory found its
    // event "bound" and was not given one: the game had cleared that memory, and nn::os aborted on the uninitialised event (Donkey Kong Bananza, its second movie)
    static void (*destroy)(void *); if (!destroy && !(destroy = guest_sym("_ZN2nn2os18DestroySystemEventEPNS0_15SystemEventTypeE"))) die("nn::os::DestroySystemEvent missing");
    destroy(d->event);
    pthread_cond_destroy(&d->qcv); pthread_cond_destroy(&d->idle); pthread_mutex_destroy(&d->mu); free(d); *(cv_dec **)t = NULL;
    return 0;
}
static Result cv_dec_reg(void *t, uint32_t i, void *pool, uint32_t pidx) {
    cv_dec *d = cv_of(t); if (!d || i >= CV_BUFS) { LOG("[RED] nn::codec::Register…DecoderBuffer index %u", i); return CV_R(2004); }
    pthread_mutex_lock(&d->mu);
    d->buf[i].pool = pool_of(pool); d->buf[i].pidx = pidx; d->buf[i].reg = 1; d->buf[i].filled = 0; d->buf[i].gen = 0; d->buf[i].filled_gen = 0;
    if (d->fcount < 8) { d->fifo[(d->fhead + d->fcount) % 8] = i; d->fcount++; } else LOG("[RED] nn::codec: acquirable queue full at register %u", i);
    pthread_mutex_unlock(&d->mu);
    return 0;
}
static void cv_drop_index(uint32_t *q, uint32_t *head, uint32_t *count, uint32_t cap, uint32_t i) {   // removes i from a ring of indices, keeping the others' order
    uint32_t n = 0, tmp[CV_BUFS];
    for (uint32_t k = 0; k < *count; k++) { uint32_t v = q[(*head + k) % cap]; if (v != i) tmp[n++] = v; }
    for (uint32_t k = 0; k < n; k++) q[k] = tmp[k];
    *head = 0; *count = n;
}
static Result cv_dec_unreg(void *t, uint32_t i) {   // the buffer leaves the decoder: no longer acquirable, filled or waited for
    cv_dec *d = cv_of(t); if (!d || i >= CV_BUFS) return CV_R(2004);
    pthread_mutex_lock(&d->mu);
    d->buf[i].reg = 0; d->buf[i].filled = 0; d->buf[i].pool = NULL; d->buf[i].gen++;
    cv_drop_index(d->fifo, &d->fhead, &d->fcount, 8, i); cv_drop_index(d->pend, &d->phead, &d->pcount, CV_BUFS, i);
    pthread_mutex_unlock(&d->mu);
    return 0;
}
static Result cv_dec_reset(void *t) {   // Stop / Flush: pictures not yet given to a buffer and a pending end of stream are dropped, the decoder starts over at the next key frame
    cv_dec *d = cv_of(t); if (!d) return 0;
    pthread_mutex_lock(&d->mu);
    if (d->th_ok) cv_qwait(d);   // queued packets dropped, a decode running finishes (its pictures given up) before the codec starts over
    for (int i = 0; i < d->nheld; i++) cv_img_free(d->held[i]);
    if (cv_stat_on()) { cv_stat_flush(d, now_ns(), " (to Stop / Flush)"); d->st.last_pic_ns = 0; }
    d->nheld = 0; d->eos_pending = 0; d->skipped = 0; d->stream_pkts = 0; d->ref_pending = 0;
    cv_open(d);
    if (d->event) hle_signal_system_event(d->event);
    pthread_mutex_unlock(&d->mu);
    return 0;
}
// A started decoder that has room takes packets, whatever became of the signal Initialize gave. Mario Tennis Fever's player (nro0+0xd19d18) clears that one and drops it while it is not yet started,
// then counts only later signals: with none at Start it never sent a packet, and every movie stayed black, with the game waiting behind it
static Result cv_dec_start(void *t) {
    cv_dec *d = cv_of(t); if (!d) return CV_R(2004);
    pthread_mutex_lock(&d->mu);
    if (d->event && cv_load(d) < cv_ready_at(d)) hle_signal_system_event(d->event);
    pthread_mutex_unlock(&d->mu);
    return 0;
}
static Result cv_dec_event(void **out, void *t) { cv_dec *d = cv_of(t); *out = d ? d->event : NULL; return d ? 0 : CV_R(2004); }
static int cv_hold(cv_dec *d, vpx_image_t *c, int64_t ts) {   // a decoded picture waits for a released buffer (decoder lock held); 0 when the host holds no more
    if (d->nheld >= CV_HOLDMAX) { static int n; if (n++ < 4) LOG("[RED] nn::codec %s: a packet gave more pictures than the host holds: one dropped", k_cv_name[d->codec]); cv_img_free(c); return 0; }
    d->held[d->nheld] = c; d->held_ts[d->nheld] = ts; d->held_eos[d->nheld] = 0; d->nheld++; return 1;
}
static vpx_image_t *nv12_to_i420(const uint8_t *nv12, unsigned w, unsigned h) {   // VideoToolbox's NV12 as the I420 the pool keeps
    vpx_image_t *c = vpx_img_alloc(NULL, VPX_IMG_FMT_I420, w, h, 1); if (!c) return NULL;
    for (unsigned y = 0; y < h; y++) memcpy(c->planes[0] + (size_t)y * c->stride[0], nv12 + (size_t)y * w, w);
    const uint8_t *uv = nv12 + (size_t)w * h;
    for (unsigned y = 0; y < (h + 1) / 2; y++) for (unsigned x = 0; x < (w + 1) / 2; x++) {
        c->planes[1][(size_t)y * c->stride[1] + x] = uv[(size_t)y * w + 2 * x];
        c->planes[2][(size_t)y * c->stride[2] + x] = uv[(size_t)y * w + 2 * x + 1]; }
    return c;
}
static vpx_image_t *av1_to_i420(const mav1_picture *p) {   // the decoder's NV12 (or its three planes: u / v, frame-parallel dav1d), rows at its strides, as the I420 the pool keeps
    vpx_image_t *c = vpx_img_alloc(NULL, VPX_IMG_FMT_I420, (unsigned)p->w, (unsigned)p->h, 1); if (!c) return NULL;
    c->cs = p->matrix == 2 ? VPX_CS_BT_709 : p->matrix == 5 ? VPX_CS_BT_2020 : VPX_CS_BT_601; c->range = p->full_range ? VPX_CR_FULL_RANGE : VPX_CR_STUDIO_RANGE;
    for (int y = 0; y < p->h; y++) memcpy(c->planes[0] + (size_t)y * c->stride[0], p->y + (size_t)y * p->ystride, (size_t)p->w);
    if (p->u) {
        for (int y = 0; y < (p->h + 1) / 2; y++) { memcpy(c->planes[1] + (size_t)y * c->stride[1], p->u + (size_t)y * p->cstride, (size_t)(p->w + 1) / 2);
                                                   memcpy(c->planes[2] + (size_t)y * c->stride[2], p->v + (size_t)y * p->cstride, (size_t)(p->w + 1) / 2); }
        return c;
    }
    for (int y = 0; y < (p->h + 1) / 2; y++) {
        const uint8_t *uv = p->uv + (size_t)y * p->uvstride; uint8_t *u = c->planes[1] + (size_t)y * c->stride[1], *v = c->planes[2] + (size_t)y * c->stride[2];
        for (int x = 0; x < (p->w + 1) / 2; x++) { u[x] = uv[2 * x]; v[x] = uv[2 * x + 1]; }
    }
    return c;
}
// DM_MOVIE_SKIP (a diagnostic, off by default): `all` ends every stream after 4 packets, `1` those of the session's second decoder and later. The decoder then reports the end of
// stream once, on the packet it ended, and drops the packets the player still sends until Stop / Flush. It is not what the console does (the player did not send the end of stream
// and keeps feeding the file), so a player that checks its frames can abort on it. On by default, with an end of stream made for every later packet as well, it aborted Donkey Kong
// Bananza at its second guide movie (main+0xe1ae94, peanuts-docs/reference/movies.md "A movie ended by the host aborts the player")
static int cv_skip_mode(void) { const char *s = getenv("DM_MOVIE_SKIP"); return !s ? 0 : !strcmp(s, "all") ? 2 : !strcmp(s, "1") ? 1 : 0; }
// One packet's pictures, at most cap of them, into pic / pts. Touches only the codec state: the decode thread runs it without the decoder lock (Stop / Flush and Finalize
// wait for it to finish, cv_qwait); the synchronous path holds the lock
// Frame-parallel dav1d's pictures (mav1_send / mav1_flush): copied, converted to RGBA here on the decode thread, at most cap of them
typedef struct { vpx_image_t **pic; int64_t *pts; int cap, n; } cv_fp;
static void cv_fp_take(void *c_, const mav1_picture *p, int64_t ts) {
    cv_fp *c = c_; vpx_image_t *im = av1_to_i420(p);
    if (!im) return;
    if (c->n >= c->cap) { static int k; if (k++ < 4) LOG("[RED] nn::codec AV1: a packet gave more pictures than the host holds: one dropped"); vpx_img_free(im); return; }
    if ((im->user_priv = malloc((size_t)im->d_w * im->d_h * 4))) md_rgba(im, im->user_priv, (int)im->d_w, (int)im->d_h);
    c->pic[c->n] = im; c->pts[c->n++] = ts;
}
static int cv_room(cv_dec *d) { return d->codec == CV_AV1 && mav1_async(d->av1) ? CV_HOLDMAX : CV_HOLD; }   // pictures a decoder may hold (CV_HOLDMAX: frame-parallel dav1d)
static int cv_decode(cv_dec *d, const void *data, uint64_t size, int64_t ts, bool eos, vpx_image_t **pic, int64_t *pts, int cap) {
    int n = 0;
    if (d->codec == CV_AV1 && mav1_async(d->av1)) {   // DM_AV1_DAV1D=fp: pictures leave some packets after their own, each with its packet's time; all of them at the end of the stream
        cv_fp c = {pic, pts, cap, 0};
        if (size) mav1_send(d->av1, data, (size_t)size, ts, cv_fp_take, &c);
        if (eos) mav1_flush(d->av1, cv_fp_take, &c);
        return c.n;
    }
    if (d->codec == CV_H264 && d->avc) {   // VideoToolbox reorders: pictures leave in presentation order, all of them at the end of the stream
        if (size && mavc_decode(d->avc, data, (int)size, ts / 1000) < 0) { static int k; if (k++ < 4) LOG("[RED] nn::codec H.264: VideoToolbox could not decode a packet"); }
        uint8_t *nv12 = malloc((size_t)d->w * d->h * 3 / 2); int64_t p = 0;
        while (nv12 && n < cap && mavc_take(d->avc, eos, nv12, d->w, d->h, &p) == 1) { vpx_image_t *c = nv12_to_i420(nv12, d->w, d->h); if (c) { pic[n] = c; pts[n++] = p * 1000; } }
        free(nv12);
    } else if (d->codec == CV_AV1) {
        mav1_picture mp; mav1_set_time(d->av1, ts);   // (a backend whose pictures come some packets late gives each its own packet's time: has_pts)
        while (size && n < cap && mav1_decode(d->av1, data, (size_t)size, &mp) == 1) { vpx_image_t *c = av1_to_i420(&mp); if (c) { pic[n] = c; pts[n++] = mp.has_pts ? mp.pts : ts; } data = NULL; size = 0; }
        while (eos && n < cap && mav1_decode(d->av1, NULL, 0, &mp) == 1) { vpx_image_t *c = av1_to_i420(&mp); if (c) { pic[n] = c; pts[n++] = mp.has_pts ? mp.pts : ts; } }
    } else if (size && d->vpx_ok) {
        if (vpx_codec_decode(&d->vpx, data, (unsigned)size, NULL, 0) != VPX_CODEC_OK) { static int k; if (k++ < 4) LOG("[RED] nn::codec %s: %s (%s)", k_cv_name[d->codec], vpx_codec_error(&d->vpx), vpx_codec_error_detail(&d->vpx) ? vpx_codec_error_detail(&d->vpx) : ""); }
        vpx_codec_iter_t it = NULL; const vpx_image_t *im;
        while ((im = vpx_codec_get_frame(&d->vpx, &it))) {
            vpx_image_t *c = img_copy(im); if (!c) continue;
            if (n < cap) { pic[n] = c; pts[n++] = ts; }
            else { static int k; if (k++ < 4) LOG("[RED] nn::codec %s: a packet gave more pictures than the host holds: one dropped", k_cv_name[d->codec]); vpx_img_free(c); }
        }
    }
    return n;
}
// A packet's pictures wait for released buffers (end of stream marks the last one, or comes as a buffer of its own); decoder lock held
static void cv_deliver(cv_dec *d, vpx_image_t **pic, const int64_t *pts, int n, bool eos, uint64_t dec_ns, int counted) {
    int got = 0; for (int k = 0; k < n; k++) got += cv_hold(d, pic[k], pts[k]);
    if (eos) { if (got) d->held_eos[d->nheld - 1] = 1; else d->eos_pending = 1; }
    if (cv_stat_on()) {
        if (counted && d->st.ndec < CV_STAT_N) d->st.dec_ms[d->st.ndec++] = (float)(dec_ns / 1e6);
        d->st.held_sum += (uint32_t)d->nheld; d->st.held_n++; if ((uint32_t)d->nheld > d->st.held_max) d->st.held_max = (uint32_t)d->nheld;
        cv_stat_tick(d, now_ns());
    }
}
// The decode thread (one a decoder; DM_CODEC_THREAD=0: none, packets decode on the submitting thread as before). Submit used to decode on the game's thread, which is the
// movie player's: Ocarina of Time's AV1 opening (dav1d, Galaxy S25 at 2 GHz) took 47 ms a packet at the median and up to 234 ms, and while the player sat in Submit it took
// none of the 8 pictures already waiting: the gaps between its pictures reached 241-395 ms, each as long as the slowest decode before it (DM_CODEC_STATS). Now Submit copies the
// packet and returns; this thread decodes it, while its pictures have room (CV_HOLD), and hands them to released buffers. The packets queue apart: up to CV_QMAX (drain, cv_load)
static int cv_thread_on(void) { const char *e = getenv("DM_CODEC_THREAD"); return !(e && *e == '0'); }   // read at each Initialize (t_codec_video.c takes both paths)
static void cv_qdrop(cv_dec *d) {   // packets not yet taken by the decode thread; decoder lock held
    for (cv_pkt *p = d->q, *nx; p; p = nx) { nx = p->next; free(p); d->nq--; }
    d->q = NULL; d->qtail = &d->q;
}
static void *cv_worker(void *a) {
    cv_dec *d = a; char name[16]; snprintf(name, sizeof name, "dm-codec%u", d->id); plat_thread_set_name(name);
    pthread_mutex_lock(&d->mu);
    for (;;) {
        // A packet is taken once its pictures have room (the packets wait queued meanwhile, CV_QMAX; drain_from wakes this thread when pictures go to buffers)
        while (!d->quit && (!d->q || cv_room(d) - d->nheld <= 0)) pthread_cond_wait(&d->qcv, &d->mu);
        if (d->quit) break;
        cv_pkt *p = d->q; d->q = p->next; if (!d->q) d->qtail = &d->q;
        // The room the pictures have, taken under the lock as the synchronous path does: only this thread adds pictures and releases only take them, so it holds until
        // they are delivered. With CV_HOLD here, a packet's pictures beyond the room were dropped at delivery (cv_hold), most likely the last ones of a stream
        uint32_t gen = d->qgen; int cap = cv_room(d) - d->nheld; d->busy = 1;
        pthread_mutex_unlock(&d->mu);
        vpx_image_t *pic[CV_HOLDMAX]; int64_t pts[CV_HOLDMAX]; uint64_t t0 = now_ns();
        int n = cap > 0 ? cv_decode(d, p->data, p->size, p->ts, p->eos, pic, pts, cap) : 0;
        uint64_t dns = now_ns() - t0;
        pthread_mutex_lock(&d->mu);
        // Submit signalled for this packet when it took it (drain took = 1); here the event rises only if room came back. Signalling again (took = 1) gave two signals for one
        // packet, and Mario Tennis Fever's player counts each as a packet it may send (CV_HOLD)
        int before = cv_load(d); d->nq--; d->busy = 0;
        if (gen == d->qgen && !d->quit) { cv_deliver(d, pic, pts, n, p->eos, dns, p->size || p->eos); drain_from(d, 0, before); }
        else for (int k = 0; k < n; k++) cv_img_free(pic[k]);   // decoded across a Stop / Flush or Finalize: given up
        pthread_cond_broadcast(&d->idle);
        free(p);
    }
    pthread_mutex_unlock(&d->mu);
    return NULL;
}
static void cv_qwait(cv_dec *d) { d->qgen++; cv_qdrop(d); while (d->busy) pthread_cond_wait(&d->idle, &d->mu); }   // decoder lock held: queue dropped, no decode running
// One packet. With the decode thread: copied, queued and decoded there, Submit returns at once; without it: decoded here. The decoder reports an end of stream only for a
// packet the client flagged, once: after it, the client stops (or Stop / Flush starts a new stream)
static Result cv_dec_submit(uint64_t *out, void *t, const void *data, uint64_t size, int64_t ts, bool eos) {
    cv_dec *d = cv_of(t); if (!d) return CV_R(2004);
    pthread_mutex_lock(&d->mu);
    if (d->skipped) { *out = ++d->submits; pthread_mutex_unlock(&d->mu); return 0; }   // DM_MOVIE_SKIP ended this stream: dropped, no picture and no second end of stream
    int skip = cv_skip_mode();
    if (skip && (skip == 2 || d->seq >= 2) && d->stream_pkts >= 4 && d->nheld + d->nq < CV_HOLD) {
        d->skipped = 1; eos = true;
        LOG("[codec] DM_MOVIE_SKIP: %s decoder %u (session decoder %d) ends its stream at packet %llu", k_cv_name[d->codec], d->id, d->seq, (unsigned long long)d->stream_pkts + 1);
    }
    // A full queue refuses the packet (CV_BUSY, description 3603), the protocol's flow control: a client sends it again after the submission-ready event. The SDK's movie
    // library takes 3603 as a busy result, not a failure (Super Mario Bros. Wonder's program 1, subsdk0+0xfe00: it becomes the library's own result 0x7a, any other
    // failure aborts), so the decoder running ahead of a player that takes its pictures at the movie's pace is no fault by itself. A client that drops the refused packet
    // loses its pictures, and libvpx finds the frames after it corrupt (Mario Tennis Fever, CV_HOLD): that shows as the next packet taken not being the refused one, which
    // is what the [RED] line below reports
    if (cv_load(d) >= cv_full_at(d)) {
        static int n; if (n++ < 2) LOG("[codec] %s decoder %u ahead of the player: a packet refused (busy) with %d pictures waiting for a released buffer and %d packets for the decode thread",
                                      k_cv_name[d->codec], d->id, d->nheld, d->nq);
        d->ref_pending = 1; d->ref_ts = ts; d->ref_size = size;
        if (d->event) hle_clear_system_event(d->event);
        d->st.refused++; pthread_mutex_unlock(&d->mu); return CV_BUSY;
    }
    if (d->ref_pending) {
        if (ts != d->ref_ts || size != d->ref_size) {
            static int n; if (n++ < 4) LOG("[RED] nn::codec %s decoder %u: a refused packet (time %lld, %llu bytes) was not sent again; the client went on with another (time %lld, %llu bytes): "
                                          "its pictures are lost, and the frames after it may decode corrupt until the next key frame", k_cv_name[d->codec], d->id,
                                          (long long)d->ref_ts, (unsigned long long)d->ref_size, (long long)ts, (unsigned long long)size);
        }
        d->ref_pending = 0;
    }
    if (d->th_ok) {
        cv_pkt *p = malloc(sizeof *p + (size_t)size);
        if (!p) { pthread_mutex_unlock(&d->mu); return CV_BUSY; }
        p->next = NULL; p->size = size; p->ts = ts; p->eos = eos; if (size) memcpy(p->data, data, (size_t)size);
        *d->qtail = p; d->qtail = &p->next; d->nq++;
        pthread_cond_signal(&d->qcv);
    } else {
        vpx_image_t *pic[CV_HOLDMAX]; int64_t pts[CV_HOLDMAX]; uint64_t t0 = now_ns();
        int n = cv_decode(d, data, size, ts, eos, pic, pts, cv_room(d) - d->nheld);
        cv_deliver(d, pic, pts, n, eos, now_ns() - t0, size || eos);
    }
    *out = ++d->submits; d->stream_pkts++;
    drain(d, 1);
    pthread_mutex_unlock(&d->mu);
    return 0;
}
static Result cv_dec_acq(uint32_t *idx, cv_sync *sync, void *t) {
    cv_dec *d = cv_of(t); if (!d) return CV_R(2004);
    pthread_mutex_lock(&d->mu);
    if (!d->fcount) { pthread_mutex_unlock(&d->mu); return CV_NONE; }
    uint32_t i = d->fifo[d->fhead]; d->fhead = (d->fhead + 1) % 8; d->fcount--;
    *idx = i; *sync = (cv_sync){CV_SYNC, d->id, i, d->buf[i].gen};
    pthread_mutex_unlock(&d->mu);
    return 0;
}
static void cv_dec_rel(void *t, uint32_t i, cv_sync sync) {
    (void)sync; cv_dec *d = cv_of(t); if (!d || i >= CV_BUFS || !d->buf[i].reg) { LOG("[RED] nn::codec::Release…DecoderOutputBuffer index %u", i); return; }
    pthread_mutex_lock(&d->mu);
    d->buf[i].gen++; d->buf[i].filled = 0;
    if (d->pcount < CV_BUFS) { d->pend[(d->phead + d->pcount) % CV_BUFS] = i; d->pcount++; }
    if (d->fcount < 8) { d->fifo[(d->fhead + d->fcount) % 8] = i; d->fcount++; } else LOG("[RED] nn::codec: acquirable queue full at release %u", i);
    drain(d, 0);
    pthread_mutex_unlock(&d->mu);
}
static Result cv_dec_props(uint16_t *w, uint16_t *h, uint16_t *cw, uint16_t *ch, int64_t *ts, bool *eos, void *t, uint32_t i) {
    cv_dec *d = cv_of(t); if (!d || i >= CV_BUFS) return CV_R(2004);
    pthread_mutex_lock(&d->mu);
    int ok = d->buf[i].filled;
    if (ok) { *w = *cw = d->buf[i].w; *h = *ch = d->buf[i].h; *ts = d->buf[i].ts; *eos = d->buf[i].eos != 0; }
    if (cv_stat_on()) {   // the game taking a picture (the first read of a fill), or asking before the decoder filled the buffer
        if (!ok) d->st.none++;
        else if (!d->seen[i]) {
            uint64_t t = now_ns(); d->seen[i] = 1;
            if (d->st.last_pic_ns && d->st.ngap < CV_STAT_N) d->st.gap_ms[d->st.ngap++] = (float)((t - d->st.last_pic_ns) / 1e6);
            d->st.last_pic_ns = t; cv_stat_tick(d, t);
        }
    }
    pthread_mutex_unlock(&d->mu);
    return ok ? 0 : CV_NONE;
}
static Result cv_dec_encrypted(void) { static int once; if (!once++) LOG("[RED] nn::codec: an encrypted input buffer: protected streams are not served"); return CV_R(2004); }
// Each decoder type's entry points, by their names in the SDK (the work buffer, the two Initialize overloads without the H.264 parameter sets, …)
#define CV_FAMILY(tag, codec, s_work, s_init, s_init2, s_fin, s_reg, s_unreg, s_start, s_stop, s_flush, s_ev, s_sub, s_enc, s_acq, s_rel, s_props) \
    HLE_FORCE(s_work, "the host decoder needs no work memory", Result, h_cv_##tag##work, uint64_t *size, uint64_t *align, uint64_t bs, uint16_t w, uint16_t h) { (void)bs; (void)w; (void)h; *size = 0x1000; *align = 0x1000; return 0; } \
    HLE_FORCE(s_init, "decoded on the host", Result, h_cv_##tag##init, void *t, void *work, uint64_t wsize, uint64_t bs, uint16_t w, uint16_t h, uint32_t refs, uint32_t in, uint32_t out) { (void)work; (void)wsize; (void)bs; (void)refs; return cv_dec_init(t, codec, w, h, in, out, NULL, 0); } \
    HLE_FORCE(s_init2, "decoded on the host", Result, h_cv_##tag##init2, void *t, uint64_t bs, uint16_t w, uint16_t h, uint32_t refs, uint32_t in, uint32_t out) { (void)bs; (void)refs; return cv_dec_init(t, codec, w, h, in, out, NULL, 0); } \
    HLE_FORCE(s_fin, "frees the host decoder", Result, h_cv_##tag##fin, void *t) { return cv_dec_fin(t); } \
    HLE_FORCE(s_reg, "a buffer of the host decoder, acquirable at once", Result, h_cv_##tag##reg, void *t, uint32_t i, void *pool, uint32_t pidx) { return cv_dec_reg(t, i, pool, pidx); } \
    HLE_FORCE(s_unreg, "the buffer leaves the host decoder", Result, h_cv_##tag##unreg, void *t, uint32_t i) { return cv_dec_unreg(t, i); } \
    HLE_FORCE(s_start, "the host decoder decodes on submission; ready for packets from here on", Result, h_cv_##tag##start, void *t) { return cv_dec_start(t); } \
    HLE_FORCE(s_stop, "drops undelivered pictures", Result, h_cv_##tag##stop, void *t) { return cv_dec_reset(t); } \
    HLE_FORCE(s_flush, "drops undelivered pictures", Result, h_cv_##tag##flush, void *t) { return cv_dec_reset(t); } \
    HLE_FORCE(s_ev, "signalled while the host decoder takes packets", Result, h_cv_##tag##event, void **out, void *t) { return cv_dec_event(out, t); } \
    HLE_FORCE(s_sub, "decodes the packet on the submitting thread", Result, h_cv_##tag##submit, uint64_t *out, void *t, const void *data, uint64_t size, int64_t ts, bool eos) { return cv_dec_submit(out, t, data, size, ts, eos); } \
    HLE_FORCE(s_enc, "protected streams are not served", Result, h_cv_##tag##enc, void) { return cv_dec_encrypted(); } \
    HLE_FORCE(s_acq, "the oldest acquirable buffer and its sync handle", Result, h_cv_##tag##acq, uint32_t *idx, cv_sync *sync, void *t) { return cv_dec_acq(idx, sync, t); } \
    HLE_FORCE(s_rel, "the buffer waits for the next picture and is acquirable again", void, h_cv_##tag##rel, void *t, uint32_t i, cv_sync sync) { cv_dec_rel(t, i, sync); } \
    HLE_FORCE(s_props, "the filled buffer's picture size, time and end of stream", Result, h_cv_##tag##props, uint16_t *w, uint16_t *h, uint16_t *cw, uint16_t *ch, int64_t *ts, bool *eos, void *t, uint32_t i) { return cv_dec_props(w, h, cw, ch, ts, eos, t, i); }
CV_FAMILY(vp9, CV_VP9, "_ZN2nn5codec29CalculateVp9DecoderWorkBufferEPmS1_mtt",
    "_ZN2nn5codec20InitializeVp9DecoderEPNS0_14Vp9DecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE",
    "_ZN2nn5codec20InitializeVp9DecoderEPNS0_14Vp9DecoderTypeEmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE",
    "_ZN2nn5codec18FinalizeVp9DecoderEPNS0_14Vp9DecoderTypeE", "_ZN2nn5codec24RegisterVp9DecoderBufferEPNS0_14Vp9DecoderTypeEjPNS0_25VideoDecoderImagePoolTypeEj",
    "_ZN2nn5codec26UnregisterVp9DecoderBufferEPNS0_14Vp9DecoderTypeEj", "_ZN2nn5codec15StartVp9DecoderEPNS0_14Vp9DecoderTypeE", "_ZN2nn5codec14StopVp9DecoderEPNS0_14Vp9DecoderTypeE",
    "_ZN2nn5codec15FlushVp9DecoderEPNS0_14Vp9DecoderTypeE", "_ZN2nn5codec33GetVp9DecoderSubmissionReadyEventEPPNS_2os15SystemEventTypeEPNS0_14Vp9DecoderTypeE",
    "_ZN2nn5codec27SubmitVp9DecoderInputBufferEPmPNS0_14Vp9DecoderTypeEPKvmNS_8TimeSpanEb",
    "_ZN2nn5codec36SubmitEncryptedVp9DecoderInputBufferEPmPNS0_14Vp9DecoderTypeEPKNS0_18EncryptionPropertyEPKvmNS_8TimeSpanEb",
    "_ZN2nn5codec29AcquireVp9DecoderOutputBufferEPjPNS_2gs16NativeSyncHandleEPNS0_14Vp9DecoderTypeE", "_ZN2nn5codec29ReleaseVp9DecoderOutputBufferEPNS0_14Vp9DecoderTypeEjNS_2gs16NativeSyncHandleE",
    "_ZN2nn5codec35GetVp9DecoderOutputBufferPropertiesEPtS1_S1_S1_PNS_8TimeSpanEPbPNS0_14Vp9DecoderTypeEj")
CV_FAMILY(vp8, CV_VP8, "_ZN2nn5codec29CalculateVp8DecoderWorkBufferEPmS1_mtt",
    "_ZN2nn5codec20InitializeVp8DecoderEPNS0_14Vp8DecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE",
    "_ZN2nn5codec20InitializeVp8DecoderEPNS0_14Vp8DecoderTypeEmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE",
    "_ZN2nn5codec18FinalizeVp8DecoderEPNS0_14Vp8DecoderTypeE", "_ZN2nn5codec24RegisterVp8DecoderBufferEPNS0_14Vp8DecoderTypeEjPNS0_25VideoDecoderImagePoolTypeEj",
    "_ZN2nn5codec26UnregisterVp8DecoderBufferEPNS0_14Vp8DecoderTypeEj", "_ZN2nn5codec15StartVp8DecoderEPNS0_14Vp8DecoderTypeE", "_ZN2nn5codec14StopVp8DecoderEPNS0_14Vp8DecoderTypeE",
    "_ZN2nn5codec15FlushVp8DecoderEPNS0_14Vp8DecoderTypeE", "_ZN2nn5codec33GetVp8DecoderSubmissionReadyEventEPPNS_2os15SystemEventTypeEPNS0_14Vp8DecoderTypeE",
    "_ZN2nn5codec27SubmitVp8DecoderInputBufferEPmPNS0_14Vp8DecoderTypeEPKvmNS_8TimeSpanEb",
    "_ZN2nn5codec36SubmitEncryptedVp8DecoderInputBufferEPmPNS0_14Vp8DecoderTypeEPKNS0_18EncryptionPropertyEPKvmNS_8TimeSpanEb",
    "_ZN2nn5codec29AcquireVp8DecoderOutputBufferEPjPNS_2gs16NativeSyncHandleEPNS0_14Vp8DecoderTypeE", "_ZN2nn5codec29ReleaseVp8DecoderOutputBufferEPNS0_14Vp8DecoderTypeEjNS_2gs16NativeSyncHandleE",
    "_ZN2nn5codec35GetVp8DecoderOutputBufferPropertiesEPtS1_S1_S1_PNS_8TimeSpanEPbPNS0_14Vp8DecoderTypeEj")
// H.264: its Initialize overloads also take the stream's parameter sets (SPS / PPS, a pointer and a size), one of them an output mode too
CV_FAMILY(h264, CV_H264, "_ZN2nn5codec30CalculateH264DecoderWorkBufferEPmS1_mtt",
    "_ZN2nn5codec21InitializeH264DecoderEPNS0_15H264DecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatEPKvm",
    "_ZN2nn5codec21InitializeH264DecoderEPNS0_15H264DecoderTypeEmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatEPKvm",
    "_ZN2nn5codec19FinalizeH264DecoderEPNS0_15H264DecoderTypeE", "_ZN2nn5codec25RegisterH264DecoderBufferEPNS0_15H264DecoderTypeEjPNS0_25VideoDecoderImagePoolTypeEj",
    "_ZN2nn5codec27UnregisterH264DecoderBufferEPNS0_15H264DecoderTypeEj", "_ZN2nn5codec16StartH264DecoderEPNS0_15H264DecoderTypeE", "_ZN2nn5codec15StopH264DecoderEPNS0_15H264DecoderTypeE",
    "_ZN2nn5codec16FlushH264DecoderEPNS0_15H264DecoderTypeE", "_ZN2nn5codec34GetH264DecoderSubmissionReadyEventEPPNS_2os15SystemEventTypeEPNS0_15H264DecoderTypeE",
    "_ZN2nn5codec28SubmitH264DecoderInputBufferEPmPNS0_15H264DecoderTypeEPKvmNS_8TimeSpanEb",
    "_ZN2nn5codec37SubmitEncryptedH264DecoderInputBufferEPmPNS0_15H264DecoderTypeEPKNS0_18EncryptionPropertyEPKvmNS_8TimeSpanEb",
    "_ZN2nn5codec30AcquireH264DecoderOutputBufferEPjPNS_2gs16NativeSyncHandleEPNS0_15H264DecoderTypeE", "_ZN2nn5codec30ReleaseH264DecoderOutputBufferEPNS0_15H264DecoderTypeEjNS_2gs16NativeSyncHandleE",
    "_ZN2nn5codec36GetH264DecoderOutputBufferPropertiesEPtS1_S1_S1_PNS_8TimeSpanEPbPNS0_15H264DecoderTypeEj")
CV_FAMILY(av1, CV_AV1, "_ZN2nn5codec29CalculateAv1DecoderWorkBufferEPmS1_mtt",
    "_ZN2nn5codec20InitializeAv1DecoderEPNS0_14Av1DecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE",
    "_ZN2nn5codec20InitializeAv1DecoderEPNS0_14Av1DecoderTypeEmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE",
    "_ZN2nn5codec18FinalizeAv1DecoderEPNS0_14Av1DecoderTypeE", "_ZN2nn5codec24RegisterAv1DecoderBufferEPNS0_14Av1DecoderTypeEjPNS0_25VideoDecoderImagePoolTypeEj",
    "_ZN2nn5codec26UnregisterAv1DecoderBufferEPNS0_14Av1DecoderTypeEj", "_ZN2nn5codec15StartAv1DecoderEPNS0_14Av1DecoderTypeE", "_ZN2nn5codec14StopAv1DecoderEPNS0_14Av1DecoderTypeE",
    "_ZN2nn5codec15FlushAv1DecoderEPNS0_14Av1DecoderTypeE", "_ZN2nn5codec33GetAv1DecoderSubmissionReadyEventEPPNS_2os15SystemEventTypeEPNS0_14Av1DecoderTypeE",
    "_ZN2nn5codec27SubmitAv1DecoderInputBufferEPmPNS0_14Av1DecoderTypeEPKvmNS_8TimeSpanEb",
    "_ZN2nn5codec36SubmitEncryptedAv1DecoderInputBufferEPmPNS0_14Av1DecoderTypeEPKNS0_18EncryptionPropertyEPKvmNS_8TimeSpanEb",
    "_ZN2nn5codec29AcquireAv1DecoderOutputBufferEPjPNS_2gs16NativeSyncHandleEPNS0_14Av1DecoderTypeE", "_ZN2nn5codec29ReleaseAv1DecoderOutputBufferEPNS0_14Av1DecoderTypeEjNS_2gs16NativeSyncHandleE",
    "_ZN2nn5codec35GetAv1DecoderOutputBufferPropertiesEPtS1_S1_S1_PNS_8TimeSpanEPbPNS0_14Av1DecoderTypeEj")
#undef CV_FAMILY
HLE_FORCE("_ZN2nn5codec21InitializeH264DecoderEPNS0_15H264DecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatENS0_22VideoDecoderOutputModeEPKvm",
          "decoded with VideoToolbox on the host", Result, h_cv_h264init3, void *t, void *work, uint64_t wsize, uint64_t bs, uint64_t w, uint64_t h, uint32_t refs, uint32_t in, uint64_t out,
          uint64_t mode, const void *csd, uint64_t csd_n) {   // past the registers: 8-byte slots, as the SDK 22 forms below
    (void)work; (void)wsize; (void)bs; (void)refs; (void)mode; return cv_dec_init(t, CV_H264, (uint16_t)w, (uint16_t)h, in, (uint32_t)out, csd, csd_n);
}
// SDK 22's forms of the entry points (the movie module's), for every codec. ByTransferMemory has ten arguments and ByRemoteMemory eight (H.264 two more: the parameter sets): past the eight registers
// the guest's AAPCS64 gives each its own 8-byte slot where Apple's arm64 packs them, so those are declared 64 bits wide; the 16-bit size arguments are masked, as the guest does not extend them
#define CV_SDK22(tag, codec, s_tm, s_rm, s_ev) \
    HLE_FORCE(s_tm, "decoded on the host", Result, h_cv_##tag##tm, void *t, void *work, uint64_t wsize, uint64_t bs, uint64_t w, uint64_t h, uint32_t refs, uint32_t in, uint64_t out, uint64_t mode) { (void)work; (void)wsize; (void)bs; (void)refs; (void)mode; return cv_dec_init(t, codec, (uint16_t)w, (uint16_t)h, in, (uint32_t)out, NULL, 0); } \
    HLE_FORCE(s_rm, "decoded on the host", Result, h_cv_##tag##rm, void *t, uint64_t bs, uint64_t w, uint64_t h, uint32_t refs, uint32_t in, uint32_t out, uint32_t mode) { (void)bs; (void)refs; (void)mode; return cv_dec_init(t, codec, (uint16_t)w, (uint16_t)h, in, out, NULL, 0); } \
    HLE_FORCE(s_ev, "signalled while the host decoder takes packets", void *, h_cv_##tag##ev22, void *t) { cv_dec *d = cv_of(t); return d ? d->event : NULL; }
CV_SDK22(vp9, CV_VP9, "_ZN2nn5codec36InitializeVp9DecoderByTransferMemoryEPNS0_14Vp9DecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatENS0_22VideoDecoderOutputModeE",
    "_ZN2nn5codec34InitializeVp9DecoderByRemoteMemoryEPNS0_14Vp9DecoderTypeEmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatENS0_22VideoDecoderOutputModeE",
    "_ZN2nn5codec33GetVp9DecoderSubmissionReadyEventEPNS0_14Vp9DecoderTypeE")
CV_SDK22(vp8, CV_VP8, "_ZN2nn5codec36InitializeVp8DecoderByTransferMemoryEPNS0_14Vp8DecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatENS0_22VideoDecoderOutputModeE",
    "_ZN2nn5codec34InitializeVp8DecoderByRemoteMemoryEPNS0_14Vp8DecoderTypeEmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatENS0_22VideoDecoderOutputModeE",
    "_ZN2nn5codec33GetVp8DecoderSubmissionReadyEventEPNS0_14Vp8DecoderTypeE")
CV_SDK22(av1, CV_AV1, "_ZN2nn5codec36InitializeAv1DecoderByTransferMemoryEPNS0_14Av1DecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatENS0_22VideoDecoderOutputModeE",
    "_ZN2nn5codec34InitializeAv1DecoderByRemoteMemoryEPNS0_14Av1DecoderTypeEmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatENS0_22VideoDecoderOutputModeE",
    "_ZN2nn5codec33GetAv1DecoderSubmissionReadyEventEPNS0_14Av1DecoderTypeE")
#undef CV_SDK22
HLE_FORCE("_ZN2nn5codec37InitializeH264DecoderByTransferMemoryEPNS0_15H264DecoderTypeEPvmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatENS0_22VideoDecoderOutputModeEPKvm",
          "decoded with VideoToolbox on the host", Result, h_cv_h264tm, void *t, void *work, uint64_t wsize, uint64_t bs, uint64_t w, uint64_t h, uint32_t refs, uint32_t in, uint64_t out, uint64_t mode, const void *csd, uint64_t csd_n) {
    (void)work; (void)wsize; (void)bs; (void)refs; (void)mode; return cv_dec_init(t, CV_H264, (uint16_t)w, (uint16_t)h, in, (uint32_t)out, csd, csd_n);
}
HLE_FORCE("_ZN2nn5codec35InitializeH264DecoderByRemoteMemoryEPNS0_15H264DecoderTypeEmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatENS0_22VideoDecoderOutputModeEPKvm",
          "decoded with VideoToolbox on the host", Result, h_cv_h264rm, void *t, uint64_t bs, uint64_t w, uint64_t h, uint32_t refs, uint32_t in, uint32_t out, uint32_t mode, const void *csd, uint64_t csd_n) {
    (void)bs; (void)refs; (void)mode; return cv_dec_init(t, CV_H264, (uint16_t)w, (uint16_t)h, in, out, csd, csd_n);
}
HLE_FORCE("_ZN2nn5codec34GetH264DecoderSubmissionReadyEventEPNS0_15H264DecoderTypeE", "signalled while the host decoder takes packets", void *, h_cv_h264ev22, void *t) { cv_dec *d = cv_of(t); return d ? d->event : NULL; }
// SDK 19's forms (Mario Kart World's base game, SDK 19.3.3 Ounce, whose movie player is in main). Initialize by remote memory takes two sizes before the picture size (`mmttj`), eight
// arguments in registers (H.264 two more past them: the parameter sets, 8-byte slots as above). The output buffer properties take a nn::movie::ColorSpace* before the time (nine
// arguments: the index is the first stack slot; the sdk's own wrapper, sdk+0x2ca110, reorders them for the implementation that writes it as 32 bits). The game reads neither the colour space
// near either call (main+0x19e63d4, +0x19e702c), and it converts the NV12 pictures it reads itself, so it gets 0. MakeDecodeImagePreferenceForCompat is MakeDecodeImagePreference with fewer
// output formats (sdk+0x2c6040); the game picks one of the two per decoder (main+0x19e7860)
#define CV_SDK19(tag, codec, s_rm, s_props) \
    HLE_FORCE(s_rm, "decoded on the host", Result, h_cv_##tag##rm19, void *t, uint64_t bs, uint64_t mem, uint64_t w, uint64_t h, uint32_t refs, uint32_t in, uint32_t out) { \
        (void)bs; (void)mem; (void)refs; return cv_dec_init(t, codec, (uint16_t)w, (uint16_t)h, in, out, NULL, 0); } \
    HLE_FORCE(s_props, "the filled buffer's picture size, time and end of stream; colour space 0", Result, h_cv_##tag##props19, uint16_t *w, uint16_t *h, uint16_t *cw, uint16_t *ch, uint32_t *cs, \
              int64_t *ts, bool *eos, void *t, uint64_t i) { *cs = 0; return cv_dec_props(w, h, cw, ch, ts, eos, t, (uint32_t)i); }
CV_SDK19(vp9, CV_VP9, "_ZN2nn5codec20InitializeVp9DecoderEPNS0_14Vp9DecoderTypeEmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE",
    "_ZN2nn5codec35GetVp9DecoderOutputBufferPropertiesEPtS1_S1_S1_PNS_5movie10ColorSpaceEPNS_8TimeSpanEPbPNS0_14Vp9DecoderTypeEj")
CV_SDK19(vp8, CV_VP8, "_ZN2nn5codec20InitializeVp8DecoderEPNS0_14Vp8DecoderTypeEmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE",
    "_ZN2nn5codec35GetVp8DecoderOutputBufferPropertiesEPtS1_S1_S1_PNS_5movie10ColorSpaceEPNS_8TimeSpanEPbPNS0_14Vp8DecoderTypeEj")
CV_SDK19(av1, CV_AV1, "_ZN2nn5codec20InitializeAv1DecoderEPNS0_14Av1DecoderTypeEmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatE",
    "_ZN2nn5codec35GetAv1DecoderOutputBufferPropertiesEPtS1_S1_S1_PNS_5movie10ColorSpaceEPNS_8TimeSpanEPbPNS0_14Av1DecoderTypeEj")
#undef CV_SDK19
HLE_FORCE("_ZN2nn5codec21InitializeH264DecoderEPNS0_15H264DecoderTypeEmmttjNS0_23VideoDecoderInputFormatENS0_24VideoDecoderOutputFormatEPKvm",
          "decoded with VideoToolbox on the host", Result, h_cv_h264rm19, void *t, uint64_t bs, uint64_t mem, uint64_t w, uint64_t h, uint32_t refs, uint32_t in, uint32_t out, const void *csd, uint64_t csd_n) {
    (void)bs; (void)mem; (void)refs; return cv_dec_init(t, CV_H264, (uint16_t)w, (uint16_t)h, in, out, csd, csd_n);
}
HLE_FORCE("_ZN2nn5codec36GetH264DecoderOutputBufferPropertiesEPtS1_S1_S1_PNS_5movie10ColorSpaceEPNS_8TimeSpanEPbPNS0_15H264DecoderTypeEj",
          "the filled buffer's picture size, time and end of stream; colour space 0", Result, h_cv_h264props19, uint16_t *w, uint16_t *h, uint16_t *cw, uint16_t *ch, uint32_t *cs, int64_t *ts, bool *eos,
          void *t, uint64_t i) { *cs = 0; return cv_dec_props(w, h, cw, ch, ts, eos, t, (uint32_t)i); }
HLE_FORCE("_ZN2nn5codec3sdk34MakeDecodeImagePreferenceForCompatEttNS0_24VideoDecoderOutputFormatENS0_9CodecModeE", "the preference only carries the size and format to the host's pool (SDK 19)",
          cv_pref, h_cv_pref19, uint64_t w, uint64_t h, uint32_t fmt, uint32_t mode) {
    return (cv_pref){(uint16_t)w, (uint16_t)h, fmt, mode, CV_MAGIC, {0, 0}};
}
// The host's sync handles signal when their buffer holds the picture of that release (GameChat's never: DM_SYNC_NEVER); a handle the host did not make (another nn::gs user) reads as signalled
static bool sync_reached(const cv_sync *s) {
    if (s->magic == DM_SYNC_NEVER) return false;   // GameChat's camera pictures: no camera (hle_misc.c)
    if (s->magic != CV_SYNC) { static int once; if (!once++ && (s->magic || s->dec)) LOG("[RED] nn::codec: a sync handle the host did not make (%#x): signalled", s->magic); return true; }
    if (!s->gen) return true;
    pthread_mutex_lock(&g_cv_mu);   // held until the decoder's lock is: FinalizeVp9Decoder cannot free it in between
    cv_dec *d = s->dec && s->dec <= 16 ? g_cv[s->dec - 1] : NULL;
    bool r = true;
    if (d && s->idx < CV_BUFS) { pthread_mutex_lock(&d->mu); r = d->buf[s->idx].filled && d->buf[s->idx].filled_gen >= s->gen; if (!r && cv_stat_on()) d->st.none++; pthread_mutex_unlock(&d->mu); }
    pthread_mutex_unlock(&g_cv_mu);
    return r;
}
HLE_FORCE("_ZN2nn2gs17TryWaitNativeSyncERKNS0_16NativeSyncHandleE", "decoder sync handles are the host's (hle_codec_video.c)", bool, h_gs_trywait, const cv_sync *s) {
    return sync_reached(s);
}
HLE_FORCE("_ZN2nn6syncpt3sdk20CreateSyncPointEventEPNS1_18SyncPointEventTypeE", "a host-bound SystemEvent inside the event type", Result, h_spt_create, void *e) {
    memset(e, 0, 0x58); hle_bind_system_event(e, 0); SPT(e)->magic = CV_SYNC;
    return 0;
}
HLE_FORCE("_ZN2nn6syncpt3sdk25InitializeMultiWaitHolderEPNS_2os19MultiWaitHolderTypeEPNS1_18SyncPointEventTypeE", "links the event's SystemEvent", void, h_spt_holder, void *holder, void *e) {
    static void (*init)(void *, void *); if (!init && !(init = guest_sym("_ZN2nn2os25InitializeMultiWaitHolderEPNS0_19MultiWaitHolderTypeEPNS0_15SystemEventTypeE"))) die("nn::os::InitializeMultiWaitHolder(SystemEventType) missing");
    init(holder, e);
}
HLE_FORCE("_ZN2nn6syncpt3sdk21RequestSyncPointEventEPNS1_18SyncPointEventTypeERKNS1_15SyncPointHandleE", "signalled when the decoder fills the awaited buffer",
          Result, h_spt_request, void *e, const cv_sync *s) {
    spt_unarm(e); hle_clear_system_event(e);
    SPT(e)->want = *s; SPT(e)->armed = 1;
    pthread_mutex_lock(&g_spt_mu); int k = 0; while (k < 64 && g_spt[k]) k++; if (k < 64) g_spt[k] = e; pthread_mutex_unlock(&g_spt_mu);
    if (k == 64) { LOG("[RED] nn::syncpt: more than 64 armed events: signalled at once"); hle_signal_system_event(e); return 0; }
    if (sync_reached(s)) { spt_unarm(e); hle_signal_system_event(e); }
    return 0;
}
HLE_FORCE("_ZN2nn6syncpt3sdk20CancelSyncPointEventEPNS1_18SyncPointEventTypeE", "disarms the event", void, h_spt_cancel, void *e) { spt_unarm(e); hle_clear_system_event(e); }
// Whether the awaited picture is in its buffer: the event's SystemEvent is signalled (manual clear, so the look leaves it signalled). Mario Kart World's base game asks it before each
// request (main+0x19e779c, SDK 19.3.3); the SDK's own went through the same null table as CreateSyncPointEvent (pc 0)
HLE_FORCE("_ZN2nn6syncpt3sdk21TryWaitSyncPointEventEPKNS1_18SyncPointEventTypeE", "the event's SystemEvent is signalled", bool, h_spt_trywait, const void *e) {
    static uint32_t (*tw)(void *); if (!tw && !(tw = guest_sym("_ZN2nn2os18TryWaitSystemEventEPNS0_15SystemEventTypeE"))) die("nn::os::TryWaitSystemEvent missing");
    return (tw((void *)e) & 0xff) != 0;
}
HLE_FORCE("_ZN2nn6syncpt3sdk21DestroySyncPointEventEPNS1_18SyncPointEventTypeE", "destroys the event's SystemEvent", void, h_spt_destroy, void *e) {
    spt_unarm(e);
    static void (*destroy)(void *); if (!destroy && !(destroy = guest_sym("_ZN2nn2os18DestroySystemEventEPNS0_15SystemEventTypeE"))) die("nn::os::DestroySystemEvent missing");
    destroy(e); SPT(e)->magic = 0;
}
