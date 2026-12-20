// The Android host's pure audio / picture helpers (android/av_android.h), on the Mac: the AAudio fallback resampler, AAC channel mapping, the SPS size MediaCodec is configured
// with, MediaCodec output layouts into NV12 / RGBA, and what a stream keeps for a hardware decoder that fails inside it
#include "android/av_android.h"
#include <stdio.h>
#include <stdlib.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static size_t unhex(const char *h, uint8_t *o) { size_t n = 0; while (h[0] && h[1]) { unsigned v; sscanf(h, "%2x", &v); o[n++] = (uint8_t)v; h += 2; } return n; }

static void t_resample(void) {
    // equal rates: the output is the input two frames late, exactly
    nx_rs r; rs_init(&r, 48000, 48000, 2);
    int16_t src[2 * 300], dst[2 * 300]; for (int i = 0; i < 600; i++) src[i] = (int16_t)(i * 7 - 1000);
    uint32_t need = rs_need(&r, 100); CHECK(need == 100, "48→48 needs %u for 100", need);
    rs_run(&r, src, need, dst, 100);
    CHECK(dst[0] == 0 && dst[3] == 0, "primed with silence");
    int ok = 1; for (int j = 2; j < 100; j++) ok &= dst[2 * j] == src[2 * (j - 2)] && dst[2 * j + 1] == src[2 * (j - 2) + 1];
    CHECK(ok, "48→48 is a two-frame delay");
    need = rs_need(&r, 50); rs_run(&r, src + 200, need, dst, 50);
    CHECK(dst[0] == src[196] && dst[2] == src[198] && dst[4] == src[200], "the delay carries across calls (%d %d %d)", dst[0], dst[2], dst[4]);
    // 48 → 44.1 kHz over many calls of odd sizes: exactly as many source frames consumed as the ratio says, and a ramp stays a ramp
    rs_init(&r, 48000, 44100, 1);
    int16_t ramp[48000], out[44100]; for (int i = 0; i < 48000; i++) ramp[i] = (int16_t)(i / 2);
    uint32_t used = 0, made = 0, sizes[] = {1, 7, 96, 441, 1000, 3};
    for (int k = 0; made < 44000; k++) { uint32_t n = sizes[k % 6]; if (made + n > 44000) n = 44000 - made; uint32_t s = rs_need(&r, n); rs_run(&r, ramp + used, s, out + made, n); used += s; made += n; }
    double want = 44000.0 * 48000 / 44100;
    CHECK(used >= want - 2 && used <= want + 2, "48→44.1: %u source frames for 44000, want about %.1f", used, want);
    int mono = 1; for (uint32_t i = 3; i < made; i++) mono &= out[i] >= out[i - 1];
    CHECK(mono, "48→44.1 keeps a rising ramp rising");
    // 48 → 96 kHz: every other output is a midpoint
    rs_init(&r, 48000, 96000, 1);
    int16_t s2[8] = {0, 100, 200, 300, 400, 500, 600, 700}, o2[12];
    need = rs_need(&r, 12); CHECK(need == 6, "48→96 needs %u for 12", need);
    rs_run(&r, s2, need, o2, 12);
    CHECK(o2[4] == 0 && o2[5] == 50 && o2[6] == 100 && o2[7] == 150, "48→96 interpolates: %d %d %d %d", o2[4], o2[5], o2[6], o2[7]);
}
static void t_chmap(void) {
    int16_t m[4] = {1, 2, 3, 4}, s[8];
    ch_map(m, 1, s, 2, 4); CHECK(s[0] == 1 && s[1] == 1 && s[6] == 4 && s[7] == 4, "mono → stereo");
    int16_t st[6] = {10, 20, -10, -30, 7, 9}, mo[3];
    ch_map(st, 2, mo, 1, 3); CHECK(mo[0] == 15 && mo[1] == -20 && mo[2] == 8, "stereo → mono: %d %d %d", mo[0], mo[1], mo[2]);
    int16_t buf[12] = {1, 2, 3, 4, 5, 6};   // in place, growing: mono 6 frames would need 12; stereo 3 frames → 4 channels
    ch_map(buf, 2, buf, 4, 3);
    CHECK(buf[0] == 1 && buf[1] == 2 && buf[2] == 0 && buf[3] == 0 && buf[4] == 3 && buf[5] == 4 && buf[8] == 5 && buf[9] == 6 && buf[11] == 0, "2 → 4 in place");
    int16_t g[8] = {5, 6, 7, 0, 0, 0, 0, 0};
    ch_map(g, 1, g, 2, 3); CHECK(g[0] == 5 && g[1] == 5 && g[2] == 6 && g[3] == 6 && g[4] == 7 && g[5] == 7, "1 → 2 in place");
    int16_t six[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    ch_map(six, 6, six, 2, 2); CHECK(six[0] == 1 && six[1] == 2 && six[2] == 7 && six[3] == 8, "6 → 2 keeps the front pair");
}
static void t_sps(void) {
    // from libx264 (ffmpeg testsrc): High 1080p (cropped from 1088), Main 720p, Baseline with odd crop, High interlaced (frame_mbs_only 0)
    static const struct { const char *hex; int w, h; } k[] = {
        {"67640028acd940780227e5c044000003000400000300f03c60c658", 1920, 1080},
        {"674d401feca02802dd8088000003000800000301e078c18cb0", 1280, 720},
        {"6742c00dd90150878888c044000003000400000300f03c50a920", 322, 242},
        {"6764001eacd940b47b6022000003000200000300783e28532c", 720, 480},
    };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) {
        uint8_t b[64]; size_t n = unhex(k[i].hex, b); int w = 0, h = 0;
        int ok = avc_sps_size(b, n, &w, &h);
        CHECK(ok && w == k[i].w && h == k[i].h, "SPS %zu: %d → %d×%d, want %d×%d", i, ok, w, h, k[i].w, k[i].h);
    }
    uint8_t pps[4] = {0x68, 0xee, 0x3c, 0x80}; int w, h;
    CHECK(!avc_sps_size(pps, 4, &w, &h), "a PPS is not an SPS");
    CHECK(!avc_sps_size((const uint8_t *)"\x67\x64", 2, &w, &h), "a truncated SPS");
    // PEANUTS(upstream-candidate): decode order = output order (avc_sps_in_order): the libx264 High and Main streams use POC type 0 (B-frames possible), the Baseline one is in order;
    // Donkey Kong Country Returns HD's GI.mp4 is Main profile with POC type 2
    static const struct { const char *hex; int in_order; } o[] = {
        {"67640028acd940780227e5c044000003000400000300f03c60c658", 0},
        {"674d401feca02802dd8088000003000800000301e078c18cb0", 0},
        {"6742c00dd90150878888c044000003000400000300f03c50a920", 1},
        {"6764001eacd940b47b6022000003000200000300783e28532c", 0},
        {"674d402995900780227e5c04400000fa00003a9821", 1},
    };
    for (size_t i = 0; i < sizeof o / sizeof *o; i++) {
        uint8_t b[64]; size_t n = unhex(o[i].hex, b);
        CHECK(avc_sps_in_order(b, n) == o[i].in_order, "SPS %zu: in order %d, want %d", i, avc_sps_in_order(b, n), o[i].in_order);
    }
    CHECK(!avc_sps_in_order(pps, 4), "a PPS is not an SPS (in order)");
    // PEANUTS(upstream-candidate): the reorder bound (avc_sps_with_bound, decbuf 0). Synthetic SPS pairs written by an independent bit writer: the stream's SPS without
    // bitstream_restriction, and the same SPS with it (max_num_reorder_frames r, max_dec_frame_buffering max(r, max_num_ref_frames), the other fields inferred)
    static const struct { const char *in; unsigned r; const char *want; int w, h; } rr[] = {
        {"674d001f965200a00b7602d40404050000030001000003007884", 1, "674d001f965200a00b7602d4040405000003000100000300788da0884512", 1280, 720},   // Main 720p, VUI with timing, 3 refs
        {"674d001f965200a00b7602d40404050000030001000003007884", 4, "674d001f965200a00b7602d4040405000003000100000300788da08844a580", 1280, 720},  // the bound over the refs
        {"67640028ac2ca501e0089f95", 2, "67640028ac2ca501e0089f9601b41108b2c0", 1920, 1080},   // High 1080p (cropped), no VUI: one is added
    };
    for (size_t i = 0; i < sizeof rr / sizeof *rr; i++) {
        uint8_t b[64], want[64], out[96], again[96]; size_t n = unhex(rr[i].in, b), nw = unhex(rr[i].want, want); int w = 0, h = 0;
        size_t m = avc_sps_with_bound(b, n, rr[i].r, 0, out, sizeof out);
        CHECK(m == nw && !memcmp(out, want, nw), "SPS %zu: reorder %u gave %zu bytes, want %zu", i, rr[i].r, m, nw);
        CHECK(avc_sps_size(out, m, &w, &h) && w == rr[i].w && h == rr[i].h, "SPS %zu with its bound: %d×%d, want %d×%d", i, w, h, rr[i].w, rr[i].h);
        CHECK(!avc_sps_with_bound(out, m, rr[i].r, 0, again, sizeof again), "SPS %zu: a bound already there is left alone", i);
    }
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) {   // libx264 writes bitstream_restriction: left alone
        uint8_t b[64], out[96]; size_t n = unhex(k[i].hex, b);
        CHECK(!avc_sps_with_bound(b, n, 1, 0, out, sizeof out), "libx264 SPS %zu has its own bound", i);
    }
    uint8_t hrd[64], out[96], small[8]; size_t nh = unhex("674d001f965200a00b7602d404040500000300010000030078e8c00fa401f4af7be020", hrd);
    CHECK(!avc_sps_with_bound(hrd, nh, 1, 0, out, sizeof out), "an SPS with HRD parameters is left alone");
    uint8_t b0[64]; size_t n0 = unhex(rr[0].in, b0);
    CHECK(!avc_sps_with_bound(b0, n0, 17, 0, out, sizeof out), "a bound over 16");
    CHECK(!avc_sps_with_bound(b0, n0, 1, 0, small, sizeof small), "an output buffer too small");
    CHECK(!avc_sps_with_bound(pps, 4, 1, 0, out, sizeof out), "a PPS is not an SPS (reorder)");
    CHECK(!avc_sps_with_bound(b0, 6, 1, 0, out, sizeof out), "a truncated SPS (reorder)");
}
static void t_yuv(void) {
    CHECK(nx_yuv_kind(21) == NXYUV_NV12 && nx_yuv_kind(19) == NXYUV_I420 && nx_yuv_kind(0x7fa30c04) == NXYUV_NV12 && nx_yuv_kind(0x7f000789) == NXYUV_NONE, "colour formats");
    // a 6×4 picture cropped at (2, 2) from an 8-stride, 6-row buffer: Y = row * 10 + col, U = 100 + ..., V = 200 + ...
    enum { S = 8, SL = 6 };
    uint8_t nv12[S * SL + S * SL / 2], i420[S * SL + 2 * (S / 2) * (SL / 2)], out[6 * 4 * 3 / 2];
    for (int r = 0; r < SL; r++) for (int c = 0; c < S; c++) nv12[r * S + c] = i420[r * S + c] = (uint8_t)(r * 10 + c);
    for (int r = 0; r < SL / 2; r++) for (int c = 0; c < S / 2; c++) {
        nv12[S * SL + r * S + 2 * c] = (uint8_t)(100 + r * 10 + c); nv12[S * SL + r * S + 2 * c + 1] = (uint8_t)(200 + r * 10 + c);
        i420[S * SL + r * (S / 2) + c] = (uint8_t)(100 + r * 10 + c); i420[S * SL + (S / 2) * (SL / 2) + r * (S / 2) + c] = (uint8_t)(200 + r * 10 + c);
    }
    nx_yuv_layout L = {NXYUV_NV12, S, SL, 2, 2, 6, 4};
    CHECK(!nx_yuv_to_nv12(nv12, sizeof nv12, &L, out), "NV12 copy");
    CHECK(out[0] == 22 && out[5] == 27 && out[6] == 32 && out[23] == 57, "NV12 luma crop: %d %d %d %d", out[0], out[5], out[6], out[23]);
    CHECK(out[24] == 111 && out[25] == 211 && out[28] == 113 && out[30] == 121 && out[31] == 221, "NV12 chroma crop: %d %d %d %d %d", out[24], out[25], out[28], out[30], out[31]);
    uint8_t out2[sizeof out]; L.kind = NXYUV_I420;
    CHECK(!nx_yuv_to_nv12(i420, sizeof i420, &L, out2) && !memcmp(out, out2, sizeof out), "I420 gives the same NV12");
    L.kind = NXYUV_NV12;
    CHECK(nx_yuv_to_nv12(nv12, sizeof nv12 - 5, &L, out) == -1, "a short buffer is refused");
    // odd crop width 5: padded to 6 by repeating the last column
    nx_yuv_layout O = {NXYUV_NV12, S, SL, 0, 0, 5, 4}; uint8_t o3[6 * 4 * 3 / 2];
    CHECK(!nx_yuv_to_nv12(nv12, sizeof nv12, &O, o3) && o3[4] == 4 && o3[5] == 4, "odd width padded: %d %d", o3[4], o3[5]);
    // Qualcomm's AV1 first picture: a 4x4 picture whose luma is padded to a slice height of 6 (two zero rows), then only the 2 chroma rows the picture has (4 * 6 + 4 * 2 bytes,
    // not 4 * 6 + 4 * 3): taken at slice height 6, its chroma read after the padding (at 4 rows the chroma would come from the zero padding: green)
    {   uint8_t q[4 * 6 + 4 * 2], qo[4 * 4 * 3 / 2]; memset(q, 0, sizeof q);
        for (int i = 0; i < 16; i++) q[i] = 80;
        for (int i = 24; i < 32; i++) q[i] = (uint8_t)(120 + i - 24);
        nx_yuv_layout Q = {NXYUV_NV12, 4, 6, 0, 0, 4, 4};
        CHECK(nx_yuv_bytes(&Q) == sizeof q, "the bytes the crop reads: %zu", nx_yuv_bytes(&Q));
        CHECK(!nx_yuv_to_nv12(q, sizeof q, &Q, qo) && qo[0] == 80 && qo[16] == 120 && qo[23] == 127, "chroma after the padding: %d %d", qo[16], qo[23]);
        CHECK(nx_yuv_to_nv12(q, sizeof q - 1, &Q, qo) == -1, "one byte short is refused");
    }
}
static void t_rgba(void) {
    // limited-range white, black, and BT.601 / BT.709 red
    uint8_t y[4] = {235, 16, 81, 63}, uv[4] = {128, 128, 90, 240};   // pixels 0-1 share grey chroma, 2-3 share red-ish chroma
    uint8_t o[16];
    nx_nv12_to_rgba(y, uv, 4, 1, 4, o, 16, 0, 0);
    CHECK(o[0] == 255 && o[1] == 255 && o[2] == 255 && o[3] == 255, "white: %d %d %d", o[0], o[1], o[2]);
    CHECK(o[4] == 0 && o[5] == 0 && o[6] == 0, "black: %d %d %d", o[4], o[5], o[6]);
    CHECK(o[8] >= 250 && o[9] <= 4 && o[10] <= 4, "BT.601 red (81, 90, 240): %d %d %d", o[8], o[9], o[10]);
    uint8_t y7[2] = {63, 63}, uv7[2] = {102, 240};   // BT.709 red
    nx_nv12_to_rgba(y7, uv7, 2, 1, 2, o, 8, 1, 0);
    CHECK(o[0] >= 250 && o[1] <= 4 && o[2] <= 4, "BT.709 red: %d %d %d", o[0], o[1], o[2]);
    uint8_t fy[2] = {255, 0}, fuv[2] = {128, 128};
    nx_nv12_to_rgba(fy, fuv, 2, 1, 2, o, 8, 1, 1);
    CHECK(o[0] == 255 && o[4] == 0, "full range: %d %d", o[0], o[4]);
}
static void t_mck(void) {
    CHECK(!nx_mc_failed(0) && !nx_mc_failed(5) && !nx_mc_failed(-1) && !nx_mc_failed(-2) && !nx_mc_failed(-3), "indices and the three AMEDIACODEC_INFO_* codes are not failures");
    CHECK(nx_mc_failed(-10000) && nx_mc_failed(-4), "AMEDIA_ERROR_UNKNOWN and other codes below -3 are failures");
    nx_mck k; memset(&k, 0, sizeof k);
    uint8_t a[3] = {1, 2, 3}, b[2] = {4, 5};
    nx_mck_packet(&k, a, 3, 10, 1); nx_mck_packet(&k, b, 2, 20, 0); nx_mck_picture(&k);
    CHECK(k.n == 2 && k.bytes == 5 && k.given == 1 && k.p[1].pts == 20 && k.p[1].d[1] == 5, "two packets since the key frame, one picture given: n %d bytes %zu given %llu", k.n, k.bytes, (unsigned long long)k.given);
    nx_mck_packet(&k, b, 2, 30, 1);
    CHECK(k.n == 1 && k.given == 0 && k.p[0].pts == 30, "a key frame starts over: n %d given %llu", k.n, (unsigned long long)k.given);
    for (int i = 0; i < NX_MCK_PACKETS; i++) nx_mck_packet(&k, b, 2, i, 0);
    CHECK(k.lost && k.n == 0 && k.bytes == 0, "past the cap the packets are given up: lost %d n %d", k.lost, k.n);
    nx_mck_packet(&k, a, 3, 1, 0);
    CHECK(k.lost && k.n == 0, "and stay given up until the next key frame");
    nx_mck_packet(&k, a, 3, 2, 1);
    CHECK(!k.lost && k.n == 1, "the next key frame keeps packets again");
    nx_mck_packet(&k, NULL, 0, 3, 0);
    CHECK(k.n == 2 && k.p[1].n == 0, "an empty packet is kept as one");
    nx_mck_free(&k);
    CHECK(!k.p && !k.n && !k.cap, "freed");
}
// The measured reorder bound (avc_rm_*): SPS / PPS / slice headers from the test's own bit writer (not av_android.h's), emulation prevention added as an encoder does
typedef struct { uint8_t b[256]; size_t bit; } tw;
static void tw_u(tw *w, unsigned v, unsigned n) { while (n--) { if ((v >> n) & 1) w->b[w->bit / 8] |= (uint8_t)(0x80 >> (w->bit % 8)); w->bit++; } }
static void tw_ue(tw *w, unsigned v) { unsigned x = v + 1, z = 0; while ((x >> z) > 1) z++; tw_u(w, 0, z); tw_u(w, x, z + 1); }
static void tw_se(tw *w, int v) { tw_ue(w, v > 0 ? (unsigned)(2 * v - 1) : (unsigned)(-2 * v)); }
static size_t tw_nal(tw *w, uint8_t head, uint8_t *o) {   // rbsp_trailing_bits, then the NAL unit with emulation_prevention_three_byte
    tw_u(w, 1, 1); while (w->bit % 8) tw_u(w, 0, 1);
    size_t n = 0; int zeros = 0; o[n++] = head;
    for (size_t i = 0; i < w->bit / 8; i++) { if (zeros >= 2 && w->b[i] <= 3) { o[n++] = 3; zeros = 0; } o[n++] = w->b[i]; zeros = w->b[i] ? 0 : zeros + 1; }
    return n;
}
enum { VUI_NONE, VUI_TIMING, VUI_RESTRICT, VUI_HRD };
typedef struct { unsigned profile, level, poc, log2_fn, log2_lsb, refs, wmb, hmu, frame_mbs_only, vui, own_reorder, sps_id; } sps_t;
static size_t mk_sps(const sps_t *s, uint8_t *o) {
    tw w; memset(&w, 0, sizeof w);
    tw_u(&w, s->profile, 8); tw_u(&w, 0, 8); tw_u(&w, s->level, 8); tw_ue(&w, s->sps_id);
    if (s->profile == 100) { tw_ue(&w, 1); tw_ue(&w, 0); tw_ue(&w, 0); tw_u(&w, 0, 1); tw_u(&w, 0, 1); }   // 4:2:0, 8 bit, no scaling matrices
    tw_ue(&w, s->log2_fn - 4); tw_ue(&w, s->poc);
    if (s->poc == 0) tw_ue(&w, s->log2_lsb - 4);
    else if (s->poc == 1) { tw_u(&w, 0, 1); tw_se(&w, 0); tw_se(&w, 0); tw_ue(&w, 2); tw_se(&w, 2); tw_se(&w, 2); }
    tw_ue(&w, s->refs); tw_u(&w, 0, 1); tw_ue(&w, s->wmb - 1); tw_ue(&w, s->hmu - 1); tw_u(&w, s->frame_mbs_only, 1);
    if (!s->frame_mbs_only) tw_u(&w, 0, 1);
    tw_u(&w, 1, 1); tw_u(&w, 0, 1);   // direct_8x8_inference, no cropping
    tw_u(&w, s->vui != VUI_NONE, 1);
    if (s->vui != VUI_NONE) {
        tw_u(&w, 0, 4);   // aspect, overscan, video signal, chroma location absent
        tw_u(&w, 1, 1); tw_u(&w, 1001, 32); tw_u(&w, 60000, 32); tw_u(&w, 1, 1);   // timing
        if (s->vui == VUI_HRD) { tw_u(&w, 1, 1); tw_ue(&w, 0); tw_u(&w, 4, 4); tw_u(&w, 6, 4); tw_ue(&w, 1000); tw_ue(&w, 1000); tw_u(&w, 0, 1); tw_u(&w, 23, 5); tw_u(&w, 23, 5); tw_u(&w, 23, 5); tw_u(&w, 24, 5); }
        else tw_u(&w, 0, 1);
        tw_u(&w, 0, 1);   // vcl_hrd
        if (s->vui == VUI_HRD) tw_u(&w, 0, 1);   // low_delay_hrd_flag
        tw_u(&w, 0, 1);   // pic_struct_present
        tw_u(&w, s->vui == VUI_RESTRICT, 1);
        if (s->vui == VUI_RESTRICT) { tw_u(&w, 1, 1); tw_ue(&w, 2); tw_ue(&w, 1); tw_ue(&w, 16); tw_ue(&w, 16); tw_ue(&w, s->own_reorder); tw_ue(&w, s->refs > s->own_reorder ? s->refs : s->own_reorder); }
    }
    return tw_nal(&w, 0x67, o);
}
static size_t mk_pps(unsigned pps_id, unsigned sps_id, int bottom, uint8_t *o) {
    tw w; memset(&w, 0, sizeof w);
    tw_ue(&w, pps_id); tw_ue(&w, sps_id); tw_u(&w, 1, 1); tw_u(&w, (unsigned)bottom, 1); tw_ue(&w, 0); tw_ue(&w, 0); tw_ue(&w, 0); tw_u(&w, 0, 3); tw_se(&w, 0); tw_se(&w, 0); tw_se(&w, 0); tw_u(&w, 1, 1); tw_u(&w, 0, 2);
    return tw_nal(&w, 0x68, o);
}
// a slice header (the fields through pic_order_cnt_lsb / delta_pic_order_cnt_bottom) and a few slice data bytes
static size_t mk_slice(const sps_t *s, int idr, int ref, unsigned pps_id, unsigned frame_num, unsigned lsb, int bottom, int delta, uint8_t *o) {
    tw w; memset(&w, 0, sizeof w);
    tw_ue(&w, 0); tw_ue(&w, idr ? 7 : ref ? 5 : 6); tw_ue(&w, pps_id); tw_u(&w, frame_num, s->log2_fn);
    if (!s->frame_mbs_only) tw_u(&w, 0, 1);
    if (idr) tw_ue(&w, 0);
    tw_u(&w, lsb, s->log2_lsb);
    if (bottom) tw_se(&w, delta);
    tw_u(&w, 0, 24);   // stands for the rest of the slice: zero bytes, so emulation prevention is exercised
    return tw_nal(&w, (uint8_t)((idr ? 3 : ref ? 2 : 0) << 5 | (idr ? 5 : 1)), o);
}
// Feeds a stream: each picture's POC as written (lsb = poc mod 2^log2_lsb), its reference flag, its packet time (-1: none). Returns the bound
typedef struct { int poc, ref; int64_t pts; } pic_t;
static int run(avc_rmeter *m, const sps_t *s, int bottom, const pic_t *p, int n) {
    unsigned fn = 0;
    for (int i = 0; i < n; i++) {
        uint8_t sl[128]; int idr = p[i].poc == 0 && i == 0;
        size_t k = mk_slice(s, idr, p[i].ref || idr, 0, fn & ((1u << s->log2_fn) - 1), (unsigned)p[i].poc & ((1u << s->log2_lsb) - 1), bottom, 0, sl);
        if (p[i].ref || idr) fn++;
        avc_rm_picture(m, sl, k, p[i].pts);
    }
    return avc_rm_bound(m);
}
static void t_reorder_measure(void) {
    const sps_t main720 = {77, 31, 0, 4, 6, 3, 80, 45, 1, VUI_NONE, 0, 0}, mp1600 = {77, 42, 0, 4, 8, 4, 100, 57, 1, VUI_NONE, 0, 0};
    uint8_t sps[128], pps[64]; size_t ns, np = mk_pps(0, 0, 0, pps); avc_rmeter m;
    // which streams are measured: every other kind keeps what it has today
    static const struct { sps_t s; int want; const char *what; } k[] = {
        {{66, 30, 0, 4, 6, 1, 40, 30, 1, VUI_NONE, 0, 0}, AVC_RM_DECODE_ORDER, "Baseline (POC type 0): decode order, the low latency path"},
        {{77, 40, 2, 4, 0, 1, 120, 68, 1, VUI_NONE, 0, 0}, AVC_RM_DECODE_ORDER, "Main, POC type 2 (Donkey Kong Country Returns HD's GI.mp4)"},
        {{100, 40, 2, 4, 0, 1, 120, 68, 1, VUI_TIMING, 0, 0}, AVC_RM_DECODE_ORDER, "High, POC type 2, VUI"},
        {{77, 31, 0, 4, 6, 3, 80, 45, 1, VUI_NONE, 0, 0}, AVC_RM_MEASURE, "Main, POC type 0, no VUI"},
        {{100, 40, 0, 4, 6, 4, 120, 68, 1, VUI_TIMING, 0, 0}, AVC_RM_MEASURE, "High, POC type 0, VUI without bitstream_restriction"},
        {{100, 40, 0, 4, 6, 4, 120, 68, 1, VUI_RESTRICT, 2, 0}, AVC_RM_OWN_BOUND, "High, POC type 0, its own bitstream_restriction"},
        {{77, 40, 0, 4, 6, 4, 120, 68, 1, VUI_HRD, 0, 0}, AVC_RM_HRD, "Main, HRD parameters"},
        {{77, 40, 1, 4, 0, 4, 120, 68, 1, VUI_NONE, 0, 0}, AVC_RM_POC1, "Main, POC type 1"},
        {{100, 40, 0, 4, 6, 4, 120, 34, 0, VUI_NONE, 0, 0}, AVC_RM_FIELDS, "High, interlaced (frame_mbs_only 0)"},
        {{77, 7, 0, 4, 6, 3, 80, 45, 1, VUI_NONE, 0, 0}, AVC_RM_UNREADABLE, "an unknown level"},
    };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) {
        ns = mk_sps(&k[i].s, sps); int r = avc_rm_start(&m, sps, ns, pps, np);
        CHECK(r == k[i].want, "%s: %d, want %d", k[i].what, r, k[i].want);
        if (k[i].want == AVC_RM_DECODE_ORDER) CHECK(avc_sps_in_order(sps, ns), "%s: in order for the low latency path too", k[i].what);
        if (k[i].want == AVC_RM_OWN_BOUND) CHECK(m.s.own_reorder == 2, "the stream's own bound is read: %u", m.s.own_reorder);
        int w = 0, h = 0; CHECK(avc_sps_size(sps, ns, &w, &h) && w == (int)k[i].s.wmb * 16 && h == (int)(k[i].s.hmu * 16 * (2 - k[i].s.frame_mbs_only)), "%s: the test SPS reads back %dx%d", k[i].what, w, h);
    }
    static const char *x264[] = {"67640028acd940780227e5c044000003000400000300f03c60c658", "674d401feca02802dd8088000003000800000301e078c18cb0", "6764001eacd940b47b6022000003000200000300783e28532c"};
    for (int i = 0; i < 3; i++) { uint8_t b[64]; size_t n = unhex(x264[i], b); int r = avc_rm_start(&m, b, n, pps, np); CHECK(r == AVC_RM_OWN_BOUND || r == AVC_RM_FIELDS, "libx264 SPS %d keeps its own bound: %d", i, r); }
    uint8_t hrd[64]; size_t nh = unhex("674d001f965200a00b7602d404040500000300010000030078e8c00fa401f4af7be020", hrd);
    CHECK(avc_rm_start(&m, hrd, nh, pps, np) == AVC_RM_HRD, "the HRD SPS of the reorder tests");
    ns = mk_sps(&main720, sps);
    uint8_t pps1[64]; size_t np1 = mk_pps(0, 1, 0, pps1);
    CHECK(avc_rm_start(&m, sps, ns, pps1, np1) == AVC_RM_UNREADABLE, "a PPS of another SPS");
    CHECK(avc_rm_start(&m, sps, ns, sps, ns) == AVC_RM_UNREADABLE, "no PPS");
    CHECK(avc_rm_start(&m, sps, 5, pps, np) == AVC_RM_UNREADABLE || avc_rm_start(&m, sps, 5, pps, np) == AVC_RM_DECODE_ORDER, "a truncated SPS is not measured");
    CHECK(avc_rm_start(&m, sps, 5, pps, np) != AVC_RM_MEASURE, "a truncated SPS is not measured");
    // the level's DPB and the window: Metroid Prime Remastered's 1600x900 level 4.2 menu movie (6, as c2.qti.avc.decoder kept), 1080p at 4.0 and 4.2, 720p at 3.1, a small picture capped at 16
    static const struct { unsigned level, wmb, hmu, want; } d[] = {{42, 100, 57, 6}, {40, 120, 68, 4}, {42, 120, 68, 4}, {31, 80, 45, 5}, {31, 40, 23, 16}, {51, 240, 135, 5}};
    for (size_t i = 0; i < sizeof d / sizeof *d; i++) { sps_t s = main720; s.level = d[i].level; s.wmb = d[i].wmb; s.hmu = d[i].hmu; ns = mk_sps(&s, sps); avc_rm_start(&m, sps, ns, pps, np);
        CHECK(m.dpb == d[i].want && avc_rm_window(&m) == (int)d[i].want, "level %u %ux%u MBs: DPB %u, want %u", d[i].level, d[i].wmb, d[i].hmu, m.dpb, d[i].want); }
    // I and P only: no reordering, bound 0
    { pic_t p[] = {{0, 1, 0}, {2, 1, 16}, {4, 1, 33}, {6, 1, 50}, {8, 1, 66}, {10, 1, 83}};
      ns = mk_sps(&mp1600, sps); CHECK(avc_rm_start(&m, sps, ns, pps, np) == AVC_RM_MEASURE, "1600x900 Main measured");
      CHECK(run(&m, &mp1600, 0, p, 6) == 0 && m.depth_poc == 0, "I / P: bound %d", avc_rm_bound(&m)); }
    // Metroid Prime Remastered's menu movie: one P then three B pictures (non-reference B): reordered by one picture
    { pic_t p[] = {{0, 1, 0}, {8, 1, 66}, {2, 0, 16}, {4, 0, 33}, {6, 0, 50}, {16, 1, 133}, {10, 0, 83}, {12, 0, 100}, {14, 0, 116}};
      avc_rm_start(&m, sps, ns, pps, np);
      CHECK(run(&m, &mp1600, 0, p, avc_rm_window(&m)) == 1 && m.pictures == 6, "P B B B: bound %d over %d pictures (window 6), want 1", avc_rm_bound(&m), m.pictures);
      CHECK(avc_rm_decbuf(&m, 1) == 5, "max_dec_frame_buffering: 4 refs + 1 waiting, %u", avc_rm_decbuf(&m, 1)); }
    // a B pyramid (reference B in the middle): reordered by two
    { pic_t p[] = {{0, 1, 0}, {8, 1, 0}, {4, 1, 0}, {2, 0, 0}, {6, 0, 0}, {16, 1, 0}, {12, 1, 0}, {10, 0, 0}, {14, 0, 0}};
      ns = mk_sps(&main720, sps); avc_rm_start(&m, sps, ns, pps, np);
      CHECK(run(&m, &main720, 0, p, 9) == 2 && m.depth_pts == 0, "pyramid: bound %d (POC %d), want 2", avc_rm_bound(&m), m.depth_poc); }
    // packet times: the larger count wins either way (a POC order with no reordering but times that reorder by one; times in decode order with a POC reorder)
    { pic_t p[] = {{0, 1, 0}, {2, 1, 33}, {4, 1, 16}, {6, 1, 50}};
      avc_rm_start(&m, sps, ns, pps, np); CHECK(run(&m, &main720, 0, p, 4) == 1 && m.depth_poc == 0 && m.depth_pts == 1, "times reorder by one: bound %d", avc_rm_bound(&m)); }
    { pic_t p[] = {{0, 1, 0}, {6, 1, 16}, {2, 0, 33}, {4, 0, 50}, {12, 1, 66}};
      avc_rm_start(&m, sps, ns, pps, np); CHECK(run(&m, &main720, 0, p, 5) == 1 && m.depth_pts == 0, "decode-order times: the POC count, bound %d", avc_rm_bound(&m)); }
    { pic_t p[] = {{0, 1, -1}, {6, 1, -1}, {2, 0, -1}, {4, 0, -1}};
      avc_rm_start(&m, sps, ns, pps, np); CHECK(run(&m, &main720, 0, p, 4) == 1, "no packet times: bound %d", avc_rm_bound(&m)); }
    // pic_order_cnt_lsb wrapping (log2_max_pic_order_cnt_lsb 4: 16 values), P B B through three wraps: stays one; non-reference B leave prevPicOrderCnt alone
    { sps_t s = main720; s.log2_lsb = 4; ns = mk_sps(&s, sps); avc_rm_start(&m, sps, ns, pps, np);
      pic_t p[40]; int n = 0; p[n++] = (pic_t){0, 1, -1};
      for (int g = 0; g < 13; g++) { int base = g * 6; p[n++] = (pic_t){base + 6, 1, -1}; p[n++] = (pic_t){base + 2, 0, -1}; p[n++] = (pic_t){base + 4, 0, -1}; }
      CHECK(run(&m, &s, 0, p, n) == 1 && m.depth_poc == 1, "lsb wrap: bound %d (POC %d), want 1", avc_rm_bound(&m), m.depth_poc); }
    // an IDR in the middle: the pictures before it do not count against it
    { avc_rm_start(&m, sps, ns = mk_sps(&main720, sps), pps, np); pic_t p[] = {{0, 1, -1}, {2, 1, -1}, {20, 1, -1}};
      run(&m, &main720, 0, p, 3); uint8_t sl[128]; size_t kk = mk_slice(&main720, 1, 1, 0, 0, 0, 0, 0, sl);
      CHECK(avc_rm_picture(&m, sl, kk, -1) == 0 && avc_rm_bound(&m) == 0, "a second IDR: depth 0"); }
    // delta_pic_order_cnt_bottom present (the PPS's flag): read past, the order unchanged
    { uint8_t pb[64]; size_t npb = mk_pps(0, 0, 1, pb); avc_rm_start(&m, sps, ns, pb, npb); CHECK(m.bottom == 1, "bottom_field_pic_order_in_frame_present read");
      pic_t p[] = {{0, 1, -1}, {6, 1, -1}, {2, 0, -1}, {4, 0, -1}}; CHECK(run(&m, &main720, 1, p, 4) == 1, "with delta_pic_order_cnt_bottom: bound %d", avc_rm_bound(&m)); }
    // emulation prevention inside the header (frame_num and lsb of zeros over 12 + 12 bits): the zero runs are read through it
    { sps_t s = main720; s.log2_fn = 16; s.log2_lsb = 16; ns = mk_sps(&s, sps); avc_rm_start(&m, sps, ns, pps, np);
      uint8_t sl[128]; size_t kk = mk_slice(&s, 0, 1, 0, 0, 0, 0, 0, sl); int three = 0; for (size_t i = 2; i < kk; i++) three |= sl[i] == 3 && !sl[i - 1] && !sl[i - 2];
      CHECK(three, "the test slice has an emulation_prevention_three_byte");
      kk = mk_slice(&s, 1, 1, 0, 0, 0, 0, 0, sl); avc_rm_picture(&m, sl, kk, -1);
      kk = mk_slice(&s, 0, 1, 0, 1, 256, 0, 0, sl); avc_rm_picture(&m, sl, kk, -1);
      kk = mk_slice(&s, 0, 0, 0, 2, 0, 0, 0, sl); avc_rm_picture(&m, sl, kk, -1);   // lsb 0 after 256, within half the range: POC 0, before the P
      CHECK(!m.bad && m.depth_poc == 1, "16-bit fields through emulation prevention: POC depth %d", m.depth_poc); }
    // what is not measured: another PPS id, a non-slice NAL unit, a truncated slice; a depth not below the DPB
    { avc_rm_start(&m, sps, ns = mk_sps(&main720, sps), pps, np); uint8_t sl[128]; size_t kk = mk_slice(&main720, 1, 1, 1, 0, 0, 0, 0, sl);
      CHECK(avc_rm_picture(&m, sl, kk, -1) == -1 && avc_rm_bound(&m) == -1, "a slice of PPS 1");
      avc_rm_start(&m, sps, ns, pps, np); CHECK(avc_rm_picture(&m, pps, np, -1) == -1 && m.bad, "a PPS is no slice");
      avc_rm_start(&m, sps, ns, pps, np); kk = mk_slice(&main720, 1, 1, 0, 0, 0, 0, 0, sl); CHECK(avc_rm_picture(&m, sl, 2, -1) == -1, "a truncated slice");
      sps_t s = main720; s.level = 51; s.wmb = 240; s.hmu = 135; ns = mk_sps(&s, sps); avc_rm_start(&m, sps, ns, pps, np);   // 4K level 5.1: DPB 5
      pic_t p[] = {{0, 1, -1}, {12, 1, -1}, {10, 1, -1}, {8, 1, -1}, {6, 1, -1}, {4, 1, -1}, {2, 1, -1}};
      CHECK(run(&m, &s, 0, p, 7) == -1 && avc_rm_depth(&m) == 5, "depth 5 with a DPB of 5: not bounded (%d)", avc_rm_depth(&m));
      avc_rm_start(&m, sps, ns, pps, np); CHECK(avc_rm_bound(&m) == -1, "no picture measured: no bound"); }
    // a seek: the history goes, the depth found stays
    { avc_rm_start(&m, sps, ns = mk_sps(&main720, sps), pps, np); pic_t p[] = {{0, 1, -1}, {6, 1, -1}, {2, 0, -1}};
      run(&m, &main720, 0, p, 3); avc_rm_restart(&m); CHECK(m.nh == 0 && avc_rm_depth(&m) == 1, "after a seek: history %d, depth %d", m.nh, avc_rm_depth(&m)); }
    // the decoder's SPS with the measured bound: read back as the stream's own bound, max_dec_frame_buffering refs + bound; decbuf 0 keeps max(bound, refs)
    { sps_t s = mp1600; ns = mk_sps(&s, sps); avc_rm_start(&m, sps, ns, pps, np);
      uint8_t out[600], leg[600], out2[600]; size_t no = avc_sps_with_bound(sps, ns, 1, avc_rm_decbuf(&m, 1), out, sizeof out), nl = avc_sps_with_bound(sps, ns, 1, 0, leg, sizeof leg);
      avc_sps_facts f; CHECK(no && avc_sps_facts_read(out, no, &f) && f.restriction && f.own_reorder == 1 && f.own_decbuf == 5, "bound 1: restriction %d reorder %u decbuf %u", f.restriction, f.own_reorder, f.own_decbuf);
      CHECK(nl && avc_sps_facts_read(leg, nl, &f) && f.own_reorder == 1 && f.own_decbuf == 4, "decbuf 0 keeps max(bound, refs): %u", f.own_decbuf);
      CHECK(avc_sps_with_bound(sps, ns, 1, 2, out2, sizeof out2) == nl && !memcmp(out2, leg, nl), "decbuf below max(bound, refs) is raised to it");
      CHECK(avc_rm_start(&m, out, no, pps, np) == AVC_RM_OWN_BOUND, "the rewritten SPS is not measured again");
      int w = 0, h = 0; CHECK(avc_sps_size(out, no, &w, &h) && w == 1600 && h == 912, "the rewritten SPS keeps its size: %dx%d", w, h); }
}
int main(void) {
    t_resample(); t_chmap(); t_sps(); t_yuv(); t_rgba(); t_mck(); t_reorder_measure();
    if (fails) { printf("t_android_av: %d failures\n", fails); return 1; }
    printf("t_android_av: ok\n");
    return 0;
}
