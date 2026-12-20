// The Android H.264 decoder (plat/movie_avc_android.c) on Linux against a stand-in MediaCodec (stub_media/), for the measured reorder bound: which streams are held and
// measured, the SPS the decoder is configured with, and that every picture still comes out, in presentation order. The stand-in decoder orders pictures by their packet
// time and keeps as many as its SPS allows (bitstream_restriction max_num_reorder_frames, else the level's DPB, as c2.qti.avc.decoder did; 0 in low latency).
#include "../dm.h"
#include <sys/wait.h>
#include <unistd.h>
__thread _Atomic int dm_host_work;
#include "../plat/movie_avc_android.c"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// ---- the stand-in MediaCodec ----
struct AMediaFormat { int32_t w, h, low_latency; uint8_t csd0[700]; size_t ncsd0; };
AMediaFormat *AMediaFormat_new(void) { return calloc(1, sizeof(AMediaFormat)); }
media_status_t AMediaFormat_delete(AMediaFormat *f) { free(f); return 0; }
void AMediaFormat_setString(AMediaFormat *f, const char *k, const char *v) { (void)f; (void)k; (void)v; }
void AMediaFormat_setInt32(AMediaFormat *f, const char *k, int32_t v) { if (!strcmp(k, "width")) f->w = v; else if (!strcmp(k, "height")) f->h = v; else if (!strcmp(k, "low-latency")) f->low_latency = v; }
void AMediaFormat_setBuffer(AMediaFormat *f, const char *k, const void *d, size_t n) { if (!strcmp(k, "csd-0") && n <= sizeof f->csd0) { memcpy(f->csd0, d, n); f->ncsd0 = n; } }
bool AMediaFormat_getInt32(AMediaFormat *f, const char *k, int32_t *v) { if (!strcmp(k, "width")) { *v = f->w; return 1; } if (!strcmp(k, "height")) { *v = f->h; return 1; } if (!strcmp(k, "color-format")) { *v = 21; return 1; } return 0; }
bool AMediaFormat_getRect(AMediaFormat *f, const char *k, int32_t *l, int32_t *t, int32_t *r, int32_t *b) { (void)f; (void)k; (void)l; (void)t; (void)r; (void)b; return 0; }
struct AMediaCodec { AMediaFormat f; int keep, started, fmt_sent, eos_in, eos_out; int64_t wait[64]; int nwait; int64_t ready[64]; int nready; uint8_t in[1 << 16]; uint8_t *out; };
static struct { int made, configured; AMediaFormat last; } mc;   // decoders made, configured; the last configuration
AMediaCodec *AMediaCodec_createDecoderByType(const char *mime) { (void)mime; mc.made++; return calloc(1, sizeof(AMediaCodec)); }
media_status_t AMediaCodec_configure(AMediaCodec *c, const AMediaFormat *f, void *s, void *cr, uint32_t fl) {
    (void)s; (void)cr; (void)fl; c->f = *f; mc.configured++; mc.last = *f;
    avc_sps_facts sf; const uint8_t *sps = f->csd0 + 4; size_t n = f->ncsd0 - 4;
    if (!avc_sps_facts_read(sps, n, &sf)) return -1;
    c->keep = f->low_latency ? 0 : sf.restriction ? (int)sf.own_reorder : (int)avc_level_dpb(&sf);
    c->out = calloc(1, (size_t)f->w * f->h * 3 / 2);
    return 0;
}
media_status_t AMediaCodec_start(AMediaCodec *c) { c->started = 1; return 0; }
media_status_t AMediaCodec_stop(AMediaCodec *c) { c->started = 0; return 0; }
media_status_t AMediaCodec_delete(AMediaCodec *c) { free(c->out); free(c); return 0; }
media_status_t AMediaCodec_flush(AMediaCodec *c) { c->nwait = c->nready = c->eos_in = c->eos_out = 0; return 0; }
media_status_t AMediaCodec_getName(AMediaCodec *c, char **name) { (void)c; *name = (char *)"c2.test.avc.decoder"; return 0; }
void AMediaCodec_releaseName(AMediaCodec *c, char *name) { (void)c; (void)name; }
ssize_t AMediaCodec_dequeueInputBuffer(AMediaCodec *c, int64_t t) { (void)t; return c->eos_in ? -1 : 0; }
uint8_t *AMediaCodec_getInputBuffer(AMediaCodec *c, size_t i, size_t *size) { (void)i; *size = sizeof c->in; return c->in; }
static void bump(AMediaCodec *c) {   // the smallest time waiting goes out
    int k = 0; for (int i = 1; i < c->nwait; i++) if (c->wait[i] < c->wait[k]) k = i;
    c->ready[c->nready++] = c->wait[k]; c->wait[k] = c->wait[--c->nwait];
}
media_status_t AMediaCodec_queueInputBuffer(AMediaCodec *c, size_t i, off_t o, size_t size, uint64_t pts, uint32_t flags) {
    (void)i; (void)o;
    if (flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) { while (c->nwait) bump(c); c->eos_in = 1; return 0; }
    if (size) { c->wait[c->nwait++] = (int64_t)pts; while (c->nwait > c->keep) bump(c); }
    return 0;
}
ssize_t AMediaCodec_dequeueOutputBuffer(AMediaCodec *c, AMediaCodecBufferInfo *info, int64_t t) {
    (void)t;
    if (!c->fmt_sent && (c->nready || c->eos_in)) { c->fmt_sent = 1; return AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED; }
    if (c->nready) { info->offset = 0; info->size = c->f.w * c->f.h * 3 / 2; info->presentationTimeUs = c->ready[0]; info->flags = 0; memmove(c->ready, c->ready + 1, (size_t)--c->nready * sizeof *c->ready); return 1; }
    if (c->eos_in && !c->eos_out) { c->eos_out = 1; info->offset = 0; info->size = 0; info->presentationTimeUs = 0; info->flags = AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM; return 2; }
    return -1;
}
uint8_t *AMediaCodec_getOutputBuffer(AMediaCodec *c, size_t i, size_t *size) { (void)i; *size = (size_t)c->f.w * c->f.h * 3 / 2; return c->out; }
media_status_t AMediaCodec_releaseOutputBuffer(AMediaCodec *c, size_t i, bool r) { (void)c; (void)i; (void)r; return 0; }
AMediaFormat *AMediaCodec_getOutputFormat(AMediaCodec *c) { AMediaFormat *f = AMediaFormat_new(); f->w = c->f.w; f->h = c->f.h; return f; }

// ---- streams from a bit writer of the test's own ----
typedef struct { uint8_t b[256]; size_t bit; } tw;
static void tw_u(tw *w, unsigned v, unsigned n) { while (n--) { if ((v >> n) & 1) w->b[w->bit / 8] |= (uint8_t)(0x80 >> (w->bit % 8)); w->bit++; } }
static void tw_ue(tw *w, unsigned v) { unsigned x = v + 1, z = 0; while ((x >> z) > 1) z++; tw_u(w, 0, z); tw_u(w, x, z + 1); }
static size_t tw_nal(tw *w, uint8_t head, uint8_t *o) {
    tw_u(w, 1, 1); while (w->bit % 8) tw_u(w, 0, 1);
    size_t n = 0; int zeros = 0; o[n++] = head;
    for (size_t i = 0; i < w->bit / 8; i++) { if (zeros >= 2 && w->b[i] <= 3) { o[n++] = 3; zeros = 0; } o[n++] = w->b[i]; zeros = w->b[i] ? 0 : zeros + 1; }
    return n;
}
typedef struct { unsigned profile, level, poc, refs, wmb, hmu, restrict_reorder; } sps_t;   // restrict_reorder: 0 none, else bitstream_restriction with max_num_reorder_frames - 1
static size_t mk_sps(const sps_t *s, uint8_t *o) {
    tw w; memset(&w, 0, sizeof w);
    tw_u(&w, s->profile, 8); tw_u(&w, 0, 8); tw_u(&w, s->level, 8); tw_ue(&w, 0);
    tw_ue(&w, 0); tw_ue(&w, s->poc); if (s->poc == 0) tw_ue(&w, 4);   // log2_max_frame_num 4, log2_max_pic_order_cnt_lsb 8
    tw_ue(&w, s->refs); tw_u(&w, 0, 1); tw_ue(&w, s->wmb - 1); tw_ue(&w, s->hmu - 1); tw_u(&w, 1, 1); tw_u(&w, 1, 1); tw_u(&w, 0, 1);
    tw_u(&w, s->restrict_reorder != 0, 1);
    // VUI: aspect ... timing absent, no HRD, no pic_struct; bitstream_restriction with motion_vectors_over_pic_boundaries and the inferred limits
    if (s->restrict_reorder) { tw_u(&w, 0, 5); tw_u(&w, 0, 3); tw_u(&w, 1, 1); tw_u(&w, 1, 1); tw_ue(&w, 2); tw_ue(&w, 1); tw_ue(&w, 16); tw_ue(&w, 16); tw_ue(&w, s->restrict_reorder - 1); tw_ue(&w, s->refs); }
    return tw_nal(&w, 0x67, o);
}
static size_t mk_pps(uint8_t *o) { tw w; memset(&w, 0, sizeof w); tw_ue(&w, 0); tw_ue(&w, 0); tw_u(&w, 1, 1); tw_u(&w, 0, 1); tw_ue(&w, 0); tw_ue(&w, 0); tw_ue(&w, 0); tw_u(&w, 0, 3); tw_ue(&w, 0); tw_ue(&w, 0); tw_ue(&w, 0); tw_u(&w, 1, 1); tw_u(&w, 0, 2); return tw_nal(&w, 0x68, o); }
static size_t mk_slice(const sps_t *s, int idr, int ref, unsigned fn, unsigned poc, uint8_t *o) {
    tw w; memset(&w, 0, sizeof w);
    tw_ue(&w, 0); tw_ue(&w, idr ? 7 : ref ? 5 : 6); tw_ue(&w, 0); tw_u(&w, fn & 15, 4);
    if (idr) tw_ue(&w, 0);
    if (s->poc == 0) tw_u(&w, poc & 255, 8);
    tw_u(&w, 0xa5a5, 16);
    return tw_nal(&w, (uint8_t)((idr ? 3 : ref ? 2 : 0) << 5 | (idr ? 5 : 1)), o);
}
// an access unit in Annex B: SPS / PPS before an IDR when sps is given, then the slice
static int au(const sps_t *s, const sps_t *sps, int idr, int ref, unsigned fn, unsigned poc, uint8_t *o) {
    size_t n = 0; static const uint8_t sc[4] = {0, 0, 0, 1};
    if (sps) { memcpy(o + n, sc, 4); n += 4; n += mk_sps(sps, o + n); memcpy(o + n, sc, 4); n += 4; n += mk_pps(o + n); }
    memcpy(o + n, sc, 4); n += 4; n += mk_slice(s, idr, ref, fn, poc, o + n);
    return (int)n;
}
// a GOP pattern as POCs in decode order (2 a frame) and their reference flags; time = POC * 8333 us (60 fps)
typedef struct { int poc, ref; } fr;
static int gop_pbbb(fr *f, int base) { int n = 0; f[n++] = (fr){base + 8, 1}; for (int k = 1; k <= 3; k++) f[n++] = (fr){base + 2 * k, 0}; return n; }   // P then three B: reorder 1
static int gop_pyr(fr *f, int base) { fr g[] = {{base + 8, 1}, {base + 4, 1}, {base + 2, 0}, {base + 6, 0}}; memcpy(f, g, sizeof g); return 4; }   // a B pyramid: reorder 2

static mavc *a;
static int64_t outs[512]; static int nout;
static void take_all(int flush) { uint8_t px[16 * 16 * 3 / 2]; int64_t t; while (mavc_take(a, flush, px, 16, 16, &t) == 1) outs[nout++] = t; }
static int in_order(void) { for (int i = 1; i < nout; i++) if (outs[i] <= outs[i - 1]) return 0; return 1; }
// decodes frames (the first an IDR with the parameter sets), taking pictures after each packet as the movie pump does
static void play(const sps_t *s, const fr *f, int n, int first_idr, int fn0) {
    uint8_t buf[1024]; unsigned fn = (unsigned)fn0;
    for (int i = 0; i < n; i++) {
        int idr = first_idr && i == 0, len = au(s, idr ? s : NULL, idr, f[i].ref || idr, fn, (unsigned)f[i].poc, buf);
        if (idr) fn = 0;
        if (f[i].ref || idr) fn++;
        CHECK(mavc_decode(a, buf, len, (int64_t)f[i].poc * 8333) == 0, "decode %d", i);
        take_all(0);
    }
}
static void reset(void) { if (a) mavc_free(a); a = mavc_new(); nout = 0; memset(&mc, 0, sizeof mc); }
static fr frames[512];
static int stream(int (*gop)(fr *, int), int gops) { int n = 0; frames[n++] = (fr){0, 1}; for (int g = 0; g < gops; g++) n += gop(frames + n, g * 8); return n; }

static void t_measured(void) {
    const sps_t mp = {77, 42, 0, 4, 100, 57, 0};   // Metroid Prime Remastered's menu movie: 1600x900 Main, level 4.2, POC type 0, no VUI: the level's DPB is 6
    uint8_t sps[64]; size_t ns = mk_sps(&mp, sps);
    reset(); int n = stream(gop_pbbb, 10);
    play(&mp, frames, 5, 1, 0);
    CHECK(mc.made == 0 && nout == 0, "the first 5 pictures are held: decoders %d, pictures %d", mc.made, nout);
    play(&mp, frames + 5, 1, 0, 2);
    avc_sps_facts f; CHECK(mc.configured == 1 && avc_sps_facts_read(mc.last.csd0 + 4, mc.last.ncsd0 - 4, &f) && f.restriction && f.own_reorder == 1 && f.own_decbuf == 5, "at the 6th the decoder is configured with bound 1 (got %u, buffering %u)", f.own_reorder, f.own_decbuf);
    CHECK(nout == 5, "and the held pictures but the last come out at once: %d", nout);
    play(&mp, frames + 6, n - 6, 0, 2); take_all(1);
    CHECK(nout == n && in_order(), "measured bound: %d of %d pictures, in order %d", nout, n, in_order());
    // the stream ends inside the window: measured whole at the flush
    reset(); play(&mp, frames, 3, 1, 0); CHECK(mc.made == 0, "3 pictures held"); take_all(1);
    CHECK(mc.configured == 1 && nout == 3 && in_order(), "a 3-picture stream at its end: %d pictures, in order %d", nout, in_order());
    // a seek while held: the held packets go, the measurement goes on from the new position
    reset(); play(&mp, frames, 3, 1, 0); mavc_drop(a); play(&mp, frames, n, 1, 0); take_all(1);
    CHECK(nout == n && in_order() && mc.configured == 1, "a seek while held: %d of %d pictures", nout, n);
    // other parameter sets while held: the held packets go to a decoder with the stream's first SPS as it is, the new stream is measured on its own
    {   reset(); play(&mp, frames, 3, 1, 0);
        const sps_t hd = {77, 40, 0, 4, 120, 68, 0}; uint8_t s2[64]; size_t n2 = mk_sps(&hd, s2);
        play(&hd, frames, 1, 1, 0);
        CHECK(mc.configured == 1 && mc.last.ncsd0 == 4 + ns && !memcmp(mc.last.csd0 + 4, sps, ns), "the held packets: a decoder with the first SPS as it is (configured %d)", mc.configured);
        CHECK(a->rm_state == RM_HOLD && !memcmp(a->hsps, s2, n2), "the new stream is held and measured");
        play(&hd, frames + 1, 3, 0, 1);
        avc_sps_facts f2; CHECK(mc.configured == 2 && avc_sps_facts_read(mc.last.csd0 + 4, mc.last.ncsd0 - 4, &f2) && f2.own_reorder == 1, "1080p level 4.0: its window of 4, bound 1 (configured %d)", mc.configured);
        take_all(1); CHECK(nout == 4, "the new stream's 4 pictures: %d (a new SPS closes the decoder with the pictures it keeps, as before: the first stream's 3 are inside)", nout); }
    // a deeper reorder after the window: a red line, pictures possibly out of order until the next IDR, where the decoder is made again with the stream's own SPS
    reset(); n = stream(gop_pbbb, 2); for (int g = 2; g < 4; g++) n += gop_pyr(frames + n, g * 8);
    play(&mp, frames, n, 1, 0);
    CHECK(mc.configured == 1 && a->rm_over, "the pyramid goes past bound 1: over %d", a->rm_over);
    take_all(0); int before = nout;
    {   uint8_t buf[1024]; int len = au(&mp, NULL, 1, 1, 0, 0, buf); CHECK(mavc_decode(a, buf, len, 1000000) == 0, "the next IDR"); }
    CHECK(mc.configured == 2 && mc.last.ncsd0 == 4 + ns && !memcmp(mc.last.csd0 + 4, sps, ns) && a->rm_failed, "at the IDR the decoder is made again with the stream's SPS (configured %d)", mc.configured);
    take_all(1);
    CHECK(nout == n + 1 && before == n - 1, "every picture still out: %d of %d (before the IDR %d: the one the bound kept came out at the drain)", nout, n + 1, before);
}
static void t_unchanged(void) {   // streams not measured: configured at their first packet with their own SPS, as before
    static const struct { sps_t s; int low_latency; const char *what; } k[] = {
        {{77, 40, 2, 1, 120, 68, 0}, 1, "Main, POC type 2 (Donkey Kong Country Returns HD's GI.mp4): low latency"},
        {{66, 30, 0, 1, 40, 30, 0}, 1, "Baseline: low latency"},
        {{77, 40, 0, 4, 120, 68, 2}, 0, "Main, POC type 0, its own bitstream_restriction"},
    };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) {
        reset(); uint8_t sps[64]; size_t ns = mk_sps(&k[i].s, sps);
        fr f[8] = {{0, 1}, {2, 1}, {4, 1}, {6, 1}, {8, 1}, {10, 1}, {12, 1}, {14, 1}};
        if (k[i].s.restrict_reorder) { fr g[8] = {{0, 1}, {4, 1}, {2, 0}, {8, 1}, {6, 0}, {12, 1}, {10, 0}, {14, 1}}; memcpy(f, g, sizeof f); }
        play(&k[i].s, f, 1, 1, 0);
        CHECK(mc.configured == 1 && mc.last.ncsd0 == 4 + ns && !memcmp(mc.last.csd0 + 4, sps, ns) && mc.last.low_latency == k[i].low_latency, "%s: configured %d, csd-0 as the stream's, low latency %d", k[i].what, mc.configured, mc.last.low_latency);
        play(&k[i].s, f + 1, 7, 0, 1); take_all(1);
        CHECK(nout == 8 && in_order(), "%s: %d pictures, in order %d", k[i].what, nout, in_order());
    }
}
static int env_off_child(void) {   // DM_AVC_REORDER_AUTO=0 (read once: this binary run again with it)
        const sps_t mp = {77, 42, 0, 4, 100, 57, 0}; uint8_t sps[64]; size_t ns = mk_sps(&mp, sps);
        reset(); int n = stream(gop_pbbb, 4); play(&mp, frames, 1, 1, 0);
        int ok = mc.configured == 1 && mc.last.ncsd0 == 4 + ns && !memcmp(mc.last.csd0 + 4, sps, ns);
        play(&mp, frames + 1, n - 1, 0, 1); take_all(1);
        return ok && nout == n && in_order() ? 0 : 1;
}
static const char *self;
static void t_env_off(void) {
    pid_t p = fork();
    if (!p) { setenv("DM_AVC_REORDER_AUTO", "0", 1); execl(self, self, (char *)NULL); _exit(2); }
    int st = 0; waitpid(p, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "DM_AVC_REORDER_AUTO=0: configured at the first packet with the stream's SPS, every picture in order");
}
int main(int argc, char **argv) {
    (void)argc; self = argv[0];
    const char *e = getenv("DM_AVC_REORDER_AUTO"); if (e && e[0] == '0') return env_off_child();
    t_measured(); t_unchanged(); t_env_off();
    mavc_free(a);
    if (fails) { printf("t_android_mavc: %d failures\n", fails); return 1; }
    printf("t_android_mavc: ok\n");
    return 0;
}
