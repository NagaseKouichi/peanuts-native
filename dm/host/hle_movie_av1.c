// AV1 for the nn::codec decoders (hle_codec_video.c): Fire Emblem Fortune's Weave's 82 movies are AV1 in WebM (2560x1440). Two backends behind one interface: Apple's VideoToolbox, whose AV1
// decoder is hardware only (Apple M3 and A17 Pro on), and dav1d (dm/third_party/dav1d) on older chips, for a stream VideoToolbox refuses, or with DM_AV1_DAV1D=1 on any chip. The movie module
// aborts on a decoder that does not initialize (movie::detail::InitializeDecoderByTransferMemory, subsdk2+0xf9b4), so without one a game with AV1 movies could not run there.
// VideoToolbox wants a format description holding the stream's av1C record (ISO-BMFF AV1 binding, 2.3.3): four bytes read from the sequence header, then that header's OBU. The decoder API takes no
// configuration for AV1, so the sequence header comes from the stream, where every key frame carries one (AV1 5.5); a changed one makes a new session. A temporal unit goes in whole, its OBUs in
// the low-overhead format WebM and the SDK's demuxer keep them in (each with its size). Decoding is synchronous and a temporal unit shows at most one frame, in presentation order, so no queue.
// On Android a third backend: the phone's hardware AV1 decoder through AMediaCodec ("video/av01"; Qualcomm's c2.qti.av1.decoder on the Snapdragon 8 Gen 2 on), configured as VideoToolbox is,
// from the stream's first sequence header (its av1C record as csd-0), output as NV12 in a ByteBuffer read through its stride, slice height and crop (android/av_android.h). dav1d on the CPU could
// not keep up with Ocarina of Time's 1920x1080 60 fps opening once the phone throttled (a Galaxy S25 at 2 GHz: 87-216 pictures in 5 s, the movie player waiting for them), the hardware
// decoder costs the CPU nothing. Only a hardware decoder is taken: Android's own software ones (c2.android.*, OMX.google.*) are not faster than dav1d. MediaCodec gives a picture a few
// packets after its packet, so a picture carries its packet's time (mav1_picture.has_pts); the end of a stream drains them all. DM_AV1_DAV1D=1 keeps dav1d
#include "hle.h"
#include <unistd.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <stdatomic.h>
#include <math.h>
#include "android/av_android.h"
#include "dav1d/dav1d.h"
#include "hle_movie_av1.h"

#define MC_QMAX 40   // pictures waiting to be given: the hardware decoder's, or after it failed the CPU decoder's of the packets it held (mc_fail)
struct mav1 {
    uint8_t seq[512]; size_t nseq;
    AMediaCodec *mc; char mcname[64]; nx_yuv_layout L; int bt709, full, eos_sent, eos_done, pending, ndiag; int64_t next_pts;   // pending: packets in without a picture out; ndiag: pictures probed (mc_keep); next_pts: mav1_set_time
    struct { uint8_t *nv12; int w, h, matrix, full; int64_t pts; } q[MC_QMAX]; int nq;   // pictures taken from the decoder, in order
    uint8_t *cur;   // the picture the last call gave (freed at the next)
    nx_mck keep; const char *fail; long fail_code; uint64_t pkts;   // packets since the last key frame (mc_fail); why and with what the hardware decoder failed; packets of the stream
    int64_t spts[64]; int sh, sn;   // after a failure, while pictures wait in q: the times of the packets given to dav1d, one a picture
    int soft;                     // dav1d decodes: no hardware decoder, DM_AV1_DAV1D=1, or a stream the hardware decoder refused (until mav1_reset)
    Dav1dContext *dav1d; Dav1dPicture pic; int has_pic;
    uint8_t *y8, *uv; size_t ny8, nuv;   // dav1d's picture as NV12: the chroma interleaved, and the luma of a 10- or 12-bit stream shifted to 8 bits
    int red;
};
static _Atomic int g_mc_av1 = -1;   // the phone has a hardware AV1 decoder: -1 not known yet (the first stream finds out), 0 no, 1 yes
// DM_AV1_DAV1D=fp: movies decode on dav1d frame-parallel (mav1_send), never on the phone's hardware decoder. Fire Emblem Fortune's
// Weave's 2560x1440 movies on the Thor's c2.qti.av1.decoder: 22-23 fps with 521 of 1200 frames dropped (NR14_00), dav1d frame-parallel at 30 fps, 0 dropped in 1,500-1,800. Off by default; DM_AV1_DAV1D=0 keeps the hardware decoder
static int av1_env(void) { const char *e = getenv("DM_AV1_DAV1D"); return e && *e ? (!strcmp(e, "fp") ? 2 : *e != '0') : -1; }   // -1 unset, 0 hardware (no frame-parallel), 1 dav1d, 2 dav1d frame-parallel
static int fp_dav1d(void) { return av1_env() == 2; }
static int hw_av1(void) { return av1_env() <= 0 && atomic_load(&g_mc_av1) != 0 && !fp_dav1d(); }
mav1 *mav1_new(void) { mav1 *a = calloc(1, sizeof *a); if (!a) die("movie: AV1 decoder allocation failed"); a->soft = !hw_av1(); return a; }
const char *mav1_backend(const mav1 *a) { return a->soft ? "dav1d" : a->mcname[0] ? a->mcname : "MediaCodec"; }
static void unlock_picture(mav1 *a) {
    free(a->cur); a->cur = NULL;
    if (a->has_pic) { dav1d_picture_unref(&a->pic); a->has_pic = 0; }
}
static void av1_close(mav1 *a) {
    if (a->mc) { AMediaCodec_stop(a->mc); AMediaCodec_delete(a->mc); a->mc = NULL; }
    for (int i = 0; i < a->nq; i++) free(a->q[i].nv12);
    a->nq = 0; a->eos_sent = a->eos_done = a->pending = 0; a->fail = NULL; a->fail_code = 0; a->sn = 0;
}
void mav1_reset(mav1 *a) {
    unlock_picture(a); av1_close(a); a->nseq = 0; if (a->dav1d) dav1d_flush(a->dav1d); a->soft = !hw_av1();
    nx_mck_clear(&a->keep); a->pkts = 0;
}
void mav1_free(mav1 *a) {
    if (!a) return;
    mav1_reset(a); if (a->dav1d) dav1d_close(&a->dav1d); free(a->y8); free(a->uv);
    nx_mck_free(&a->keep);
    free(a);
}

// ---- The sequence header (AV1 5.5), read as far as the colour config ----
typedef struct { const uint8_t *p; size_t n, bit; int bad; } av1_bits;
static uint32_t rb(av1_bits *b, unsigned n) {
    uint32_t v = 0;
    if (b->bit + n > b->n * 8) { b->bad = 1; return 0; }
    while (n--) { v = v << 1 | ((b->p[b->bit / 8] >> (7 - b->bit % 8)) & 1); b->bit++; }
    return v;
}
static void uvlc(av1_bits *b) { unsigned z = 0; while (!b->bad && !rb(b, 1)) if (++z >= 32) return; if (z < 32) rb(b, z); }
static size_t leb128(const uint8_t *p, size_t n, uint64_t *v) {
    *v = 0;
    for (size_t i = 0; i < n && i < 8; i++) { *v |= (uint64_t)(p[i] & 0x7f) << (i * 7); if (!(p[i] & 0x80)) return i + 1; }
    return 0;
}
int mav1_av1c(const uint8_t *obu, size_t n, uint8_t c[4], int *w, int *h) {
    if (n < 2 || (obu[0] >> 3 & 15) != 1 || !(obu[0] & 2)) return 0;   // a sequence header with a size field
    size_t at = obu[0] & 4 ? 2 : 1; uint64_t size;
    size_t l = at < n ? leb128(obu + at, n - at, &size) : 0;
    if (!l || size > n - at - l) return 0;
    av1_bits b = {obu + at + l, (size_t)size, 0, 0};
    unsigned profile = rb(&b, 3); rb(&b, 1); unsigned reduced = rb(&b, 1), level = 0, tier = 0;
    unsigned decoder_model = 0, delay_len = 0;
    if (reduced) level = rb(&b, 5);
    else {
        if (rb(&b, 1)) {   // timing_info
            rb(&b, 32); rb(&b, 32); if (rb(&b, 1)) uvlc(&b);
            if ((decoder_model = rb(&b, 1))) { delay_len = rb(&b, 5) + 1; rb(&b, 32); rb(&b, 5); rb(&b, 5); }
        }
        unsigned display_delay = rb(&b, 1), points = rb(&b, 5) + 1;
        for (unsigned i = 0; i < points && !b.bad; i++) {
            rb(&b, 12); unsigned lv = rb(&b, 5), t = lv > 7 ? rb(&b, 1) : 0;
            if (!i) { level = lv; tier = t; }
            if (decoder_model && rb(&b, 1)) { rb(&b, delay_len); rb(&b, delay_len); rb(&b, 1); }
            if (display_delay && rb(&b, 1)) rb(&b, 4);
        }
    }
    unsigned wb = rb(&b, 4) + 1, hb = rb(&b, 4) + 1;
    *w = (int)rb(&b, wb) + 1; *h = (int)rb(&b, hb) + 1;
    if (!reduced && rb(&b, 1)) { rb(&b, 4); rb(&b, 3); }   // frame ids
    rb(&b, 3);   // 128x128 superblocks, filter intra, intra edge filter
    if (!reduced) {
        rb(&b, 4);   // inter-intra, masked compound, warped motion, dual filter
        unsigned order_hint = rb(&b, 1);
        if (order_hint) rb(&b, 2);   // jnt_comp, ref_frame_mvs
        unsigned tools = rb(&b, 1) ? 2 : rb(&b, 1);
        if (tools && !rb(&b, 1)) rb(&b, 1);   // force_integer_mv
        if (order_hint) rb(&b, 3);
    }
    rb(&b, 3);   // superres, cdef, restoration
    unsigned hbd = rb(&b, 1), twelve = profile == 2 && hbd ? rb(&b, 1) : 0, mono = profile == 1 ? 0 : rb(&b, 1), cp = 2, tc = 2, mc = 2, ssx = 1, ssy = 1, pos = 0;
    if (rb(&b, 1)) { cp = rb(&b, 8); tc = rb(&b, 8); mc = rb(&b, 8); }
    if (!mono) {
        if (cp == 1 && tc == 13 && mc == 0) ssx = ssy = 0;   // sRGB
        else {
            rb(&b, 1);   // colour range
            if (profile == 1) ssx = ssy = 0;
            else if (profile == 2) { if (twelve) { ssx = rb(&b, 1); ssy = ssx ? rb(&b, 1) : 0; } else { ssx = 1; ssy = 0; } }
            if (ssx && ssy) pos = rb(&b, 2);
        }
    }
    if (b.bad) return 0;
    c[0] = 0x81;   // marker, version 1
    c[1] = (uint8_t)(profile << 5 | (level & 31));
    c[2] = (uint8_t)(tier << 7 | hbd << 6 | twelve << 5 | mono << 4 | ssx << 3 | ssy << 2 | pos);
    c[3] = 0;
    return 1;
}
// The sequence header OBU of a temporal unit, or none
static const uint8_t *find_seq(const uint8_t *p, size_t n, size_t *len) {
    for (size_t i = 0; i < n;) {
        if (!(p[i] & 2)) return NULL;   // no size field: not the low-overhead format
        size_t hdr = p[i] & 4 ? 2 : 1; uint64_t size;
        size_t l = i + hdr < n ? leb128(p + i + hdr, n - i - hdr, &size) : 0;
        if (!l || size > n - i - hdr - l) return NULL;
        if ((p[i] >> 3 & 15) == 1) { *len = hdr + l + (size_t)size; return p + i; }
        i += hdr + l + (size_t)size;
    }
    return NULL;
}
// ---- MediaCodec (the phone's hardware AV1 decoder) ----
#define MC_PENDING_MAX 8   // packets in the decoder without a picture out before a decode waits for one
static int mc_soft_name(const char *n) { return !strncmp(n, "c2.android.", 11) || !strncmp(n, "OMX.google.", 11) || strstr(n, "dav1d") || strstr(n, "gav1") || strstr(n, ".sw."); }
static int mc_open(mav1 *a, const uint8_t *seq, size_t n) {
    av1_close(a);
    uint8_t rec[4 + sizeof a->seq]; int w = 0, h = 0;
    if (n > sizeof a->seq || !mav1_av1c(seq, n, rec, &w, &h)) { if (!a->red++) LOG("[RED] movie: an AV1 sequence header the host cannot read (%zu bytes)", n); return 0; }
    memcpy(rec + 4, seq, n);
    a->mc = AMediaCodec_createDecoderByType("video/av01");
    // NULL is also a decoder the phone has but could not give now (its instances taken): this stream stays on dav1d and the next one asks again. A software decoder is the
    // phone's own answer and is kept for the session (below)
    if (!a->mc) { static int k; if (!k++) LOG("[movie] AV1: MediaCodec gave no AV1 decoder: dav1d decodes this stream"); return 0; }
    char *name = NULL; AMediaCodec_getName(a->mc, &name); snprintf(a->mcname, sizeof a->mcname, "%s", name ? name : "MediaCodec"); if (name) AMediaCodec_releaseName(a->mc, name);
    if (mc_soft_name(a->mcname)) {
        LOG("[movie] AV1: the phone's AV1 decoder is %s, a software one: dav1d decodes", a->mcname);
        AMediaCodec_delete(a->mc); a->mc = NULL; a->mcname[0] = 0; atomic_store(&g_mc_av1, 0); return 0;
    }
    AMediaFormat *f = AMediaFormat_new();
    AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, "video/av01");
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_WIDTH, w); AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_HEIGHT, h);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, 21);   // COLOR_FormatYUV420SemiPlanar: NV12 in the ByteBuffer
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_MAX_INPUT_SIZE, w * h * 3 / 2 > (1 << 20) ? w * h * 3 / 2 : 1 << 20);
    AMediaFormat_setBuffer(f, "csd-0", rec, 4 + n);   // the av1C record with the sequence header OBU (AV1 in ISO-BMFF 2.3.3), as MediaCodec takes it
    media_status_t st = AMediaCodec_configure(a->mc, f, NULL, NULL, 0);
    AMediaFormat_delete(f);
    if (st == AMEDIA_OK) st = AMediaCodec_start(a->mc);
    if (st != AMEDIA_OK) {
        LOG("[RED] movie: %s refuses the AV1 stream (%d, %dx%d, profile %d): dav1d decodes it", a->mcname, (int)st, w, h, rec[1] >> 5);
        AMediaCodec_delete(a->mc); a->mc = NULL; a->mcname[0] = 0; return 0;
    }
    atomic_store(&g_mc_av1, 1);
    a->L = (nx_yuv_layout){NXYUV_NV12, w, h, 0, 0, w, h}; a->bt709 = h >= 720; a->full = 0; a->eos_sent = a->eos_done = 0; a->nq = 0; a->ndiag = 0;
    memcpy(a->seq, seq, n); a->nseq = n;
    LOG("[movie] AV1: %s (hardware) decoding %dx%d, profile %d level %d", a->mcname, w, h, rec[1] >> 5, rec[1] & 31);
    return 1;
}
static void mc_out_format(mav1 *a) {
    AMediaFormat *f = AMediaCodec_getOutputFormat(a->mc); int32_t v, w = a->L.cw, h = a->L.ch, stride, slice, cf = 21;
    AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_WIDTH, &w); AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_HEIGHT, &h);
    AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, &cf);
    if (!AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_STRIDE, &stride) || stride < w) stride = w;
    if (!AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_SLICE_HEIGHT, &slice) || slice < h) slice = h;
    int32_t l = 0, t = 0, r = w - 1, b = h - 1;
    if (!AMediaFormat_getRect(f, AMEDIAFORMAT_KEY_DISPLAY_CROP, &l, &t, &r, &b)) {
        AMediaFormat_getInt32(f, "crop-left", &l); AMediaFormat_getInt32(f, "crop-top", &t); AMediaFormat_getInt32(f, "crop-right", &r); AMediaFormat_getInt32(f, "crop-bottom", &b);
    }
    if (l < 0 || t < 0 || r < l || b < t || r >= stride || b >= slice) { l = t = 0; r = w - 1; b = h - 1; }
    a->L = (nx_yuv_layout){nx_yuv_kind(cf), stride, slice, l, t, r - l + 1, b - t + 1};
    a->bt709 = a->L.ch >= 720; if (AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_COLOR_STANDARD, &v)) a->bt709 = v == 1 ? 1 : v == 6 ? 2 : 0;   // BT709, BT2020 (2), else BT.601
    a->full = AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_COLOR_RANGE, &v) && v == 1;
    AMediaFormat_delete(f);
    if (a->L.kind == NXYUV_NONE && !a->fail) { a->fail = "an output colour format the host cannot read"; a->fail_code = cf; }
    LOG("[movie] AV1 output: %d×%d (crop %d,%d %d×%d), stride %d, slice height %d, colour format %#x, %s %s range", w, h, l, t, a->L.cw, a->L.ch, stride, slice, cf,
        a->bt709 == 2 ? "BT.2020" : a->bt709 ? "BT.709" : "BT.601", a->full ? "full" : "limited");
}
// Mean and spread of the 8 rows from byte off (the probe below); -1 when the buffer does not reach them
static void mc_rows(const uint8_t *p, size_t n, size_t off, size_t stride, double *mean, double *sd) {
    size_t len = stride * 8; *mean = *sd = -1; if (!stride || off + len > n) return;
    double s = 0, s2 = 0; for (size_t i = 0; i < len; i++) { double v = p[off + i]; s += v; s2 += v * v; }
    *mean = s / len; double var = s2 / len - *mean * *mean; *sd = var > 0 ? sqrt(var) : 0;
}
static void mc_q_add(mav1 *a, uint8_t *f, int W, int H, int matrix, int full, int64_t pts) {   // a tight NV12 picture of W x H behind the others
    if (a->nq == MC_QMAX) { if (!a->red++) LOG("[RED] movie: AV1 picture queue full, the oldest picture dropped"); free(a->q[0].nv12); memmove(a->q, a->q + 1, (size_t)--a->nq * sizeof a->q[0]); }
    a->q[a->nq].nv12 = f; a->q[a->nq].w = W; a->q[a->nq].h = H; a->q[a->nq].matrix = matrix; a->q[a->nq].full = full; a->q[a->nq].pts = pts; a->nq++;
}
static void mc_q_add_pic(mav1 *a, const mav1_picture *p, int64_t pts) {   // a copy of dav1d's picture (valid only until its next call) as tight NV12
    int W = (p->w + 1) & ~1, H = (p->h + 1) & ~1, ch = (p->h + 1) / 2; uint8_t *f = malloc((size_t)W * H * 3 / 2); if (!f) return;
    for (int y = 0; y < H; y++) {
        uint8_t *o = f + (size_t)y * W; memcpy(o, p->y + (size_t)(y < p->h ? y : p->h - 1) * p->ystride, (size_t)p->w);
        if (W > p->w) o[W - 1] = o[p->w - 1];
    }
    for (int y = 0; y < H / 2; y++) memcpy(f + (size_t)W * H + (size_t)y * W, p->uv + (size_t)(y < ch ? y : ch - 1) * p->uvstride, (size_t)W);
    mc_q_add(a, f, W, H, p->matrix, p->full_range, pts);
}
static void mc_keep(mav1 *a, const uint8_t *p, size_t n, size_t cap, int64_t pts) {
    nx_yuv_layout L = a->L;
    if (L.kind == NXYUV_NONE) return;
    // The first pictures of each stream, where the decoder's first output format (slice height 1088) and the next one (1080) disagree, and green stripes showed before
    // Ocarina of Time's movies (Galaxy S25, c2.qti.av1.decoder): the buffer's size, and the 8 rows where the chroma plane starts under each slice height. Chroma in a
    // movie sits near 128 with a small spread; luma, or padding, does not
    if (a->ndiag < 3) {
        a->ndiag++;
        double m1, s1, m2, s2; size_t r1 = (size_t)L.stride * (size_t)(L.ct + L.ch), r2 = (size_t)L.stride * (size_t)L.slice;
        mc_rows(p, n, r1, (size_t)L.stride, &m1, &s1); mc_rows(p, n, r2, (size_t)L.stride, &m2, &s2);
        LOG("[movie] AV1 picture %d of the stream: %zu bytes (buffer %zu), layout stride %d slice %d crop %d,%d %dx%d needs %zu; after row %d: mean %.1f spread %.1f; after row %d: mean %.1f spread %.1f",
            a->ndiag, n, cap, L.stride, L.slice, L.cl, L.ct, L.cw, L.ch, nx_yuv_bytes(&L), L.ct + L.ch, m1, s1, L.slice, m2, s2);
    }
    if (n < nx_yuv_bytes(&L) && L.slice > L.ct + L.ch) L.slice = L.ct + L.ch;   // a decoder whose slice height overstates its buffer: the picture's own height
    int W = (L.cw + 1) & ~1, H = (L.ch + 1) & ~1;
    uint8_t *f = malloc((size_t)W * H * 3 / 2); if (!f) return;
    if (nx_yuv_to_nv12(p, n, &L, f)) { free(f); if (!a->fail) { a->fail = "a picture smaller than its output format"; a->fail_code = (long)n; } return; }
    nx_mck_picture(&a->keep);
    mc_q_add(a, f, W, H, a->bt709 == 2 ? 5 : a->bt709 ? 2 : 1, a->full, pts);
}
static void mc_drain(mav1 *a, int64_t wait_us) {
    while (a->mc && !a->fail) {
        AMediaCodecBufferInfo info; ssize_t i = AMediaCodec_dequeueOutputBuffer(a->mc, &info, wait_us);
        if (i == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) { mc_out_format(a); continue; }
        if (i == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) continue;
        if (nx_mc_failed((long)i)) { a->fail = "dequeueOutputBuffer returned an error"; a->fail_code = (long)i; return; }
        if (i < 0) return;
        wait_us = 0;
        size_t sz = 0; uint8_t *b = AMediaCodec_getOutputBuffer(a->mc, (size_t)i, &sz);
        if (b && info.size > 0 && (size_t)info.offset + (size_t)info.size <= sz) { mc_keep(a, b + info.offset, (size_t)info.size, sz - (size_t)info.offset, (int64_t)info.presentationTimeUs); if (a->pending) a->pending--; }
        if (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) a->eos_done = 1;
        AMediaCodec_releaseOutputBuffer(a->mc, (size_t)i, false);
        if (a->eos_done) return;
    }
}
static ssize_t mc_input_slot(mav1 *a) {   // an input buffer, taking pictures out meanwhile (a full decoder frees inputs only when its outputs are taken); about a second at most
    for (int k = 0; k < 50 && !a->fail; k++) {
        ssize_t i = AMediaCodec_dequeueInputBuffer(a->mc, 10000);
        if (i >= 0) return i;
        if (nx_mc_failed((long)i)) { a->fail = "dequeueInputBuffer returned an error"; a->fail_code = (long)i; return -1; }
        mc_drain(a, 10000);
    }
    if (!a->fail) { a->fail = "no input buffer for a second"; a->fail_code = a->pending; }
    return -1;
}
static int decode_dav1d(mav1 *a, const uint8_t *data, size_t n, mav1_picture *out);
// DM_AV1_MC_FAIL=<n> (a diagnostic, off): the hardware decoder is taken as failed at the n-th packet of each stream, to check the way back to dav1d on a phone whose decoder works
static uint64_t mc_fail_at(void) { const char *e = getenv("DM_AV1_MC_FAIL"); return e && *e ? strtoull(e, NULL, 10) : 0; }
#define MC_STALL 32   // packets in the hardware decoder with no picture out (after the waits for one) at which it is taken as failed
static _Atomic int g_mc_fails;   // streams whose hardware decoder failed this session; at the second, the session's later streams go to dav1d from their start
// The hardware decoder failed inside a stream (an error from MediaCodec, an output the host cannot read, no input buffer, or no picture for MC_STALL packets): before, an
// error read as "no picture yet" and every packet after it gave nothing, so the game's movie player waited for pictures that never came, at a black movie, for good.
// Now dav1d decodes the stream: the packets since its last key frame go to dav1d again (a->keep), the pictures the hardware decoder gave from them are dropped, the rest
// wait in q behind the pictures already there, and the stream goes on on dav1d until Stop / Flush (mav1_reset)
static void mc_fail(mav1 *a) {
    int k = atomic_fetch_add(&g_mc_fails, 1) + 1;
    LOG("[RED] movie: %s failed at packet %llu of the stream (%s, %ld): dav1d decodes the stream from its last key frame (%d packets again, %llu of their pictures already given)%s%s",
        a->mcname, (unsigned long long)a->pkts, a->fail, a->fail_code, a->keep.lost ? 0 : a->keep.n, (unsigned long long)a->keep.given,
        a->keep.lost ? "; more packets than kept came since that key frame: the pictures start again at the next one" : "", k == 2 ? "; the session's later AV1 streams go to dav1d" : "");
    if (k == 2) atomic_store(&g_mc_av1, 0);
    AMediaCodec_stop(a->mc); AMediaCodec_delete(a->mc); a->mc = NULL;
    a->eos_sent = a->eos_done = a->pending = 0; a->soft = 1; a->sn = 0; a->sh = 0;
    if (a->dav1d) dav1d_flush(a->dav1d);
    // Picture j of the replay is packet j's (one shown picture a temporal unit); the last ones come out of dav1d's frame threads when it is drained (no data)
    uint64_t j = 0; mav1_picture p;
    for (int i = 0; !a->keep.lost && i <= a->keep.n; i++) {
        int last = i == a->keep.n;
        while ((last ? decode_dav1d(a, NULL, 0, &p) : decode_dav1d(a, a->keep.p[i].d, a->keep.p[i].n, &p)) == 1) {
            uint64_t at = j++;
            if (at >= a->keep.given) mc_q_add_pic(a, &p, at < (uint64_t)a->keep.n ? a->keep.p[at].pts : a->next_pts);
            if (!last) break;
        }
    }
    nx_mck_clear(&a->keep);
}
static int mc_pop(mav1 *a, mav1_picture *out) {
    if (!a->nq) return 0;
    a->cur = a->q[0].nv12; int W = a->q[0].w, H = a->q[0].h, m = a->q[0].matrix, full = a->q[0].full; int64_t pts = a->q[0].pts;
    memmove(a->q, a->q + 1, (size_t)--a->nq * sizeof a->q[0]);
    *out = (mav1_picture){a->cur, a->cur + (size_t)W * H, (size_t)W, (size_t)W, W, H, m, full, 1, pts};
    return 1;
}
// dav1d after a failure, while pictures wait in q: a new picture goes behind them with the time of the packet it came from (packets and shown pictures are one to one)
static int soft_after_fail(mav1 *a, const uint8_t *data, size_t n, mav1_picture *out) {
    if (data && n && a->sn < 64) { a->spts[(a->sh + a->sn) % 64] = a->next_pts; a->sn++; }
    mav1_picture p; int r = decode_dav1d(a, data, n, &p);
    if (r == 1) {
        int64_t pts = a->next_pts; if (a->sn) { pts = a->spts[a->sh]; a->sh = (a->sh + 1) % 64; a->sn--; }
        mc_q_add_pic(a, &p, pts);
    }
    int got = mc_pop(a, out);
    if (!a->nq) a->sn = 0;   // q empty: dav1d's pictures go straight to the caller again, with the caller's times
    return got ? 1 : r < 0 ? -1 : 0;
}
static int decode_mc(mav1 *a, const uint8_t *data, size_t n, mav1_picture *out) {
    if (data && n) {
        if (a->eos_sent) { AMediaCodec_flush(a->mc); for (int i = 0; i < a->nq; i++) free(a->q[i].nv12); a->nq = 0; a->eos_sent = a->eos_done = 0; a->pending = 0; }   // packets after an end of stream: a new stream
        size_t sl; nx_mck_packet(&a->keep, data, n, a->next_pts, find_seq(data, n, &sl) != NULL); a->pkts++;
        uint64_t fail_at = mc_fail_at();
        if (fail_at && a->pkts == fail_at && !a->fail) { a->fail = "DM_AV1_MC_FAIL"; a->fail_code = (long)fail_at; }
        ssize_t i = a->fail ? -1 : mc_input_slot(a);
        if (i >= 0) {
            size_t cap = 0; uint8_t *b = AMediaCodec_getInputBuffer(a->mc, (size_t)i, &cap);
            if (!b || n > cap) { AMediaCodec_queueInputBuffer(a->mc, (size_t)i, 0, 0, 0, 0); a->fail = "a temporal unit larger than the input buffer"; a->fail_code = (long)n; }
            else {
                memcpy(b, data, n);
                media_status_t st = AMediaCodec_queueInputBuffer(a->mc, (size_t)i, 0, n, (uint64_t)a->next_pts, 0);
                if (st != AMEDIA_OK) { a->fail = "queueInputBuffer returned an error"; a->fail_code = st; }
                else {
                    a->pending++;
                    mc_drain(a, a->nq ? 0 : 8000);
                    for (int k = 0; k < 10 && a->pending > MC_PENDING_MAX && !a->nq && !a->fail; k++) mc_drain(a, 20000);
                    if (!a->fail && a->pending >= MC_STALL) { a->fail = "no picture out"; a->fail_code = a->pending; }
                }
            }
        }
    } else if (!a->eos_done) {   // the end of the stream: every picture still inside comes out, one a call
        if (!a->eos_sent) { ssize_t i = mc_input_slot(a); if (i >= 0) { AMediaCodec_queueInputBuffer(a->mc, (size_t)i, 0, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM); a->eos_sent = 1; } }
        for (int k = 0; k < 50 && !a->eos_done && !a->nq && !a->fail; k++) mc_drain(a, 20000);
    }
    if (a->fail) { mc_fail(a); return soft_after_fail(a, NULL, 0, out); }
    return mc_pop(a, out);
}
// ---- dav1d ----
static void d_log(void *cookie, const char *fmt, va_list ap) {
    (void)cookie; char b[256]; vsnprintf(b, sizeof b, fmt, ap);
    size_t l = strlen(b); if (l && b[l - 1] == '\n') b[l - 1] = 0;
    LOG("[movie] dav1d: %s", b);
}
static int grow(uint8_t **p, size_t *have, size_t want) {
    if (*have >= want) return 1;
    uint8_t *q = realloc(*p, want); if (!q) return 0;
    *p = q; *have = want; return 1;
}
// dav1d's planar picture as the NV12 the interface gives: the luma in place for 8 bits, else shifted down into y8; the chroma interleaved into uv (subsampled from 4:2:2 and 4:4:4, grey for 4:0:0)
static int dav1d_nv12(mav1 *a, const Dav1dPicture *p, mav1_picture *out) {
    int w = p->p.w, h = p->p.h, sh = p->p.bpc - 8, l = p->p.layout, cw = (w + 1) / 2, ch = (h + 1) / 2;
    int sx = l != DAV1D_PIXEL_LAYOUT_I444, sy = l == DAV1D_PIXEL_LAYOUT_I420;
    if (!grow(&a->uv, &a->nuv, (size_t)cw * 2 * ch) || (sh && !grow(&a->y8, &a->ny8, (size_t)w * h))) return 0;
    const uint8_t *y = p->data[0]; size_t ys = (size_t)p->stride[0];
    if (sh) {
        for (int r = 0; r < h; r++) { const uint16_t *s = (const uint16_t *)((const uint8_t *)p->data[0] + (ptrdiff_t)r * p->stride[0]); uint8_t *o = a->y8 + (size_t)r * w; for (int x = 0; x < w; x++) o[x] = (uint8_t)(s[x] >> sh); }
        y = a->y8; ys = (size_t)w;
    }
    for (int r = 0; r < ch; r++) {
        uint8_t *o = a->uv + (size_t)r * cw * 2;
        if (l == DAV1D_PIXEL_LAYOUT_I400) { memset(o, 128, (size_t)cw * 2); continue; }
        const uint8_t *u = (const uint8_t *)p->data[1] + (ptrdiff_t)(sy ? r : 2 * r) * p->stride[1], *v = (const uint8_t *)p->data[2] + (ptrdiff_t)(sy ? r : 2 * r) * p->stride[1];
        for (int x = 0; x < cw; x++) {
            int c = sx ? x : 2 * x;
            o[2 * x] = sh ? (uint8_t)(((const uint16_t *)u)[c] >> sh) : u[c]; o[2 * x + 1] = sh ? (uint8_t)(((const uint16_t *)v)[c] >> sh) : v[c];
        }
    }
    unsigned mc = p->seq_hdr->mtrx;   // matrix coefficients (AV1 6.4.2); unspecified, BT.601 below 720 lines and BT.709 from there, as VideoToolbox attaches to such a stream's pictures
    if (mc == DAV1D_MC_UNKNOWN) mc = h < 720 ? DAV1D_MC_BT601 : DAV1D_MC_BT709;
    *out = (mav1_picture){y, a->uv, ys, (size_t)cw * 2, w, h, mc == DAV1D_MC_BT709 ? 2 : mc == DAV1D_MC_BT2020_NCL || mc == DAV1D_MC_BT2020_CL ? 5 : 1, p->seq_hdr->color_range};
    return 1;
}
static int decode_dav1d(mav1 *a, const uint8_t *data, size_t n, mav1_picture *out) {
    if (!a->dav1d) {
        Dav1dSettings st; dav1d_default_settings(&st);
        int nth = 4;
        const char *env_th = getenv("DM_DAV1D_THREADS");
        if (env_th && *env_th) nth = atoi(env_th);
        else { long ncpu = sysconf(_SC_NPROCESSORS_ONLN); if (ncpu >= 8) nth = 8; else if (ncpu >= 4) nth = 4; }
        st.n_threads = nth > 0 ? nth : 4;
        const char *env_del = getenv("DM_DAV1D_FRAME_DELAY");
        if (env_del && *env_del) st.max_frame_delay = atoi(env_del);
        else st.max_frame_delay = 0;   // 0 = automatic frame multithreading across CPU cores
        st.logger.cookie = a; st.logger.callback = d_log;
        if (dav1d_open(&a->dav1d, &st)) { a->dav1d = NULL; if (!a->red++) LOG("[RED] movie: dav1d could not be opened"); return -1; }
        static int once; if (!once++) LOG("[movie] AV1: dav1d %s decoding (%s, %d threads, max_frame_delay %d)", dav1d_version(), hw_av1() ? (PLAT_ANDROID ? "a stream the hardware decoder refused or failed" : "a stream VideoToolbox refused") : getenv("DM_AV1_DAV1D") ? "DM_AV1_DAV1D" : "no hardware AV1 decoder", st.n_threads, st.max_frame_delay);
    }
    if (!data || !n) {
        Dav1dPicture p = {0};
        if (!dav1d_get_picture(a->dav1d, &p)) {
            if (a->has_pic) dav1d_picture_unref(&a->pic);
            a->pic = p; a->has_pic = 1;
            if (!dav1d_nv12(a, &a->pic, out)) return -1;
            return 1;
        }
        return 0;
    }
    Dav1dData d = {0}; uint8_t *buf = dav1d_data_create(&d, n);
    if (!buf) return -1;
    memcpy(buf, data, n);
    Dav1dPicture p = {0}; int got = 0;
    for (int tries = 0; d.sz && tries < 64; tries++) {
        int r = dav1d_send_data(a->dav1d, &d);
        if (r && r != DAV1D_ERR(EAGAIN)) { dav1d_data_unref(&d); if (!a->red++) LOG("[RED] movie: dav1d refused a temporal unit (%d, first case)", r); return -1; }
        while (!dav1d_get_picture(a->dav1d, &p)) { if (a->has_pic) dav1d_picture_unref(&a->pic); a->pic = p; a->has_pic = 1; got = 1; break; }
    }
    if (d.sz) { dav1d_data_unref(&d); if (!a->red++) LOG("[RED] movie: dav1d took no more data, a temporal unit dropped (first case)"); return -1; }
    if (!got) {
        if (!dav1d_get_picture(a->dav1d, &p)) { if (a->has_pic) dav1d_picture_unref(&a->pic); a->pic = p; a->has_pic = 1; got = 1; }
    }
    if (!got) return 0;
    if (!dav1d_nv12(a, &a->pic, out)) { if (!a->red++) LOG("[RED] movie: no memory for a %dx%d AV1 picture", a->pic.p.w, a->pic.p.h); return -1; }
    return 1;
}

int mav1_decode(mav1 *a, const uint8_t *data, size_t n, mav1_picture *out) {
    unlock_picture(a);
    if (a->soft && a->nq) return soft_after_fail(a, data, n, out);   // the hardware decoder failed in this stream: its pictures and the replay's first
    if (a->soft) return decode_dav1d(a, data, n, out);
    size_t seqn = 0; const uint8_t *seq = data && n ? find_seq(data, n, &seqn) : NULL;
    if (seq && (seqn != a->nseq || memcmp(seq, a->seq, seqn) || !a->mc) && !mc_open(a, seq, seqn)) {   // no hardware decoder, or one that does not take the stream: dav1d from this temporal unit on
        LOG("[movie] AV1: dav1d decodes the stream"); av1_close(a); a->soft = 1;
        return decode_dav1d(a, data, n, out);
    }
    if (!a->mc) return 0;   // the stream's first sequence header has not come
    return decode_mc(a, data, n, out);
}
void mav1_set_time(mav1 *a, int64_t ts) {   // the next temporal unit's time, which a picture coming out later carries (MediaCodec); the other backends give a picture in its own call
    a->next_pts = ts;
}

// ---- Frame-parallel dav1d (DM_AV1_DAV1D=fp) ----
// Fire Emblem Fortune's Weave's movies are single-tile 2560x1440, so inside one frame dav1d can only overlap parsing, reconstruction and the post-filters; one frame in flight left a decode waiting for
// its whole picture. Frame-parallel decoding keeps up to max_frame_delay frames in flight: a picture leaves that many packets later, through the callback, with its packet's
// timestamp (Dav1dData.m.timestamp). DM_DAV1D_THREADS (task threads, 1-16) and DM_DAV1D_FRAME_DELAY (frames in flight, 1-8); defaults from the Pad 3 A/B (NR14_00 at 50-70 Mbit/s):
// 8 / 5 dropped 8-24 frames of 300 where 6 / 3 dropped 23-41 and 2 / 1 fell to 9-12 fps
int mav1_async(const mav1 *a) { return a->soft && fp_dav1d(); }
static int fp_env(const char *k, int def, int lo, int hi) { const char *e = getenv(k); if (!e || !*e) return def; int v = atoi(e); return v < lo ? lo : v > hi ? hi : v; }
static void fp_threads(int *threads, int *delay) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    *threads = fp_env("DM_DAV1D_THREADS", n >= 8 ? 8 : n >= 6 ? 6 : n >= 4 ? 4 : 2, 1, 16);
    *delay = fp_env("DM_DAV1D_FRAME_DELAY", *threads >= 8 ? 5 : *threads >= 4 ? 3 : 1, 1, 8);
}
static int fp_ready(mav1 *a) {
    if (a->dav1d) return 1;
    Dav1dSettings st; dav1d_default_settings(&st);
    int thr, delay; fp_threads(&thr, &delay);
    st.n_threads = thr; st.max_frame_delay = delay; st.logger.cookie = a; st.logger.callback = d_log;
    if (dav1d_open(&a->dav1d, &st)) { a->dav1d = NULL; if (!a->red++) LOG("[RED] movie: dav1d could not be opened"); return 0; }
    static int opens; if (opens++ < 64) LOG("[movie] AV1: dav1d %s decoding frame-parallel (DM_AV1_DAV1D=fp), %d task threads, up to %d frames in flight (DM_DAV1D_THREADS / DM_DAV1D_FRAME_DELAY)",
                                      dav1d_version(), thr, delay);
    return 1;
}
// A dav1d picture to the callback: 8-bit 4:2:0 as its three planes (no copy), anything else as NV12 in the decoder's memory; then dropped (the callback copies what it keeps)
static int fp_emit(mav1 *a, Dav1dPicture *p, mav1_emit emit, void *ctx) {
    mav1_picture out; int ok = 1;
    if (p->p.bpc == 8 && p->p.layout == DAV1D_PIXEL_LAYOUT_I420) {
        unsigned mc = p->seq_hdr->mtrx; if (mc == DAV1D_MC_UNKNOWN) mc = p->p.h < 720 ? DAV1D_MC_BT601 : DAV1D_MC_BT709;
        out = (mav1_picture){p->data[0], NULL, (size_t)p->stride[0], 0, p->p.w, p->p.h, mc == DAV1D_MC_BT709 ? 2 : mc == DAV1D_MC_BT2020_NCL || mc == DAV1D_MC_BT2020_CL ? 5 : 1,
                             p->seq_hdr->color_range, 0, 0, p->data[1], p->data[2], (size_t)p->stride[1]};
    } else if (!dav1d_nv12(a, p, &out)) { ok = 0; if (!a->red++) LOG("[RED] movie: no memory for a %dx%d AV1 picture", p->p.w, p->p.h); }
    if (ok) emit(ctx, &out, p->m.timestamp);
    dav1d_picture_unref(p);
    return ok;
}
// One temporal unit in; the pictures that come out go to emit. A send that finds a picture waiting (EAGAIN) takes it and sends again. One get after the send: a second one in a
// row would drain (wait for the next frame in flight), which only the end of the stream wants
int mav1_send(mav1 *a, const uint8_t *data, size_t n, int64_t ts, mav1_emit emit, void *ctx) {
    unlock_picture(a);
    if (!fp_ready(a)) return -1;
    Dav1dData d = {0}; uint8_t *buf = dav1d_data_create(&d, n);
    if (!buf) return -1;
    memcpy(buf, data, n); d.m.timestamp = ts;
    int got = 0; Dav1dPicture p;
    for (int tries = 0; d.sz && tries < 64; tries++) {
        int r = dav1d_send_data(a->dav1d, &d);
        if (!r) continue;
        if (r != DAV1D_ERR(EAGAIN)) { dav1d_data_unref(&d); if (!a->red++) LOG("[RED] movie: dav1d refused a temporal unit (%d, first case)", r); return -1; }
        memset(&p, 0, sizeof p); r = dav1d_get_picture(a->dav1d, &p);
        if (!r) got += fp_emit(a, &p, emit, ctx);
        else if (r != DAV1D_ERR(EAGAIN)) { dav1d_data_unref(&d); if (!a->red++) LOG("[RED] movie: dav1d decode error (%d, first case)", r); return -1; }
    }
    if (d.sz) { dav1d_data_unref(&d); if (!a->red++) LOG("[RED] movie: dav1d took no more data, a temporal unit dropped (first case)"); return -1; }
    memset(&p, 0, sizeof p); int r = dav1d_get_picture(a->dav1d, &p);
    if (!r) got += fp_emit(a, &p, emit, ctx);
    else if (r != DAV1D_ERR(EAGAIN)) { if (!a->red++) LOG("[RED] movie: dav1d decode error (%d, first case)", r); return -1; }
    return got;
}
int mav1_flush(mav1 *a, mav1_emit emit, void *ctx) {   // every picture still in flight, in order
    unlock_picture(a);
    if (!a->dav1d) return 0;
    int got = 0; Dav1dPicture p;
    for (int k = 0; k < 64; k++) {
        memset(&p, 0, sizeof p); int r = dav1d_get_picture(a->dav1d, &p);
        if (r == DAV1D_ERR(EAGAIN)) { if (k) break; continue; }   // the first get may not drain (a send came just before); the next one does
        if (r) { if (!a->red++) LOG("[RED] movie: dav1d error draining the stream (%d, first case)", r); break; }
        got += fp_emit(a, &p, emit, ctx);
    }
    return got;
}
