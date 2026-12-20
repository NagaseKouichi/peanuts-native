#include "peanuts_sr.h"
#include <stdint.h>
#include <hexagon_protos.h>
#include <hexagon_types.h>
#include "weights.h"

// Two subpixel layers on 128 luma samples at once. With Q6 weights,
// the largest positive or negative first-layer coefficient sum is
// below 128. Shared center subtraction keeps signed halfwords in range.
// Shift 7 after ReLU, then shift 5 to restore the luma scale.
typedef HVX_Vector V;
typedef HVX_VectorPair W;
#define ADD Q6_Vh_vadd_VhVh
#define SUB Q6_Vh_vsub_VhVh
#define SHIFT Q6_Vh_vasr_VhR
#define SPLAT Q6_Vh_vsplat_R
#define LOW Q6_V_lo_W
#define HIGH Q6_V_hi_W
static inline V mac(V sum, V x, int weight) {
    return Q6_Vh_vmpyiacc_VhVhRb(sum, x, (unsigned char)weight * 0x01010101u);
}
static inline void infer(V *x, V mid, V *result) {
    V h[8];
#pragma clang loop unroll(full)
    for (int i = 0; i < 8; i++) {
        V sum = SPLAT(64);
#pragma clang loop unroll(full)
        for (int j = 0; j < 8; j++)
            sum = mac(sum, x[j], features[i][j]);
        h[i] = SHIFT(Q6_Vh_vmax_VhVh(sum, Q6_V_vzero()), 7);
    }
#pragma clang loop unroll(full)
    for (int q = 0; q < 4; q++) {
        V sum = SPLAT(16);
#pragma clang loop unroll(full)
        for (int j = 0; j < 8; j++)
            sum = mac(sum, h[j], reconstruct[q][j]);
        result[q] = ADD(mid, SHIFT(sum, 5));
    }
}
static inline void neighbors(const unsigned char *p, int x, int width, W *r) {
    V center = *(const HVX_UVector *)p;
    V left = x ? *(const HVX_UVector *)(p - 1) : Q6_V_vlalign_VVI(center, Q6_Vb_vsplat_R(p[0]), 1);
    V right =
        x + 128 < width ? *(const HVX_UVector *)(p + 1) : Q6_V_valign_VVI(Q6_Vb_vsplat_R(p[127]), center, 1);
    r[0] = Q6_Wuh_vunpack_Vub(left);
    r[1] = Q6_Wuh_vunpack_Vub(center);
    r[2] = Q6_Wuh_vunpack_Vub(right);
}

// Bidirectional block matching for a pair of 256x144 luma frames.
// Each HVX word holds one 4x8 SAD. A small displacement penalty
// resolves ties in flat areas without preferring the search origin.
static V displacement(const unsigned char *a, const unsigned char *b, int x, int y) {
    V best=Q6_V_vsplat_R(32767), vector=Q6_V_vzero();
    V rows[8];
    for (int i=0;i<8;++i) rows[i]=*(const HVX_UVector *)(a+(y+i)*256+x);
    for (int dy=-4;dy<=4;++dy) {
        if (y+dy<0 || y+dy+8>144) continue;
        for (int dx=-4;dx<=4;++dx) {
            int off=(y+dy)*256+x+dx;
            if (off<0 || off+7*256+128>256*144) continue;
            V cost=Q6_V_vsplat_R(2*(dx*dx+dy*dy));
#pragma clang loop unroll(full)
            for (int i=0;i<8;++i) {
                V ref=*(const HVX_UVector *)(b+off+i*256);
                V diff=Q6_Vub_vabsdiff_VubVub(rows[i],ref);
                cost=Q6_Vuw_vrmpyacc_VuwVubRub(cost,diff,0x01010101);
            }
            V code=Q6_V_vsplat_R((dx+128)|((dy+128)<<8));
            vector=Q6_V_vmux_QVV(Q6_Q_vcmp_gt_VwVw(best,cost),code,vector);
            best=Q6_Vw_vmin_VwVw(best,cost);
        }
    }
    return vector;
}

int peanuts_sr_flow(remote_handle64 h, const unsigned char *in, int n, int w, int rows,
                    unsigned char *out, int m, unsigned int *architecture) {
    if (!in || !out || !architecture || w!=256 || rows!=144 || n!=2*256*144+256 || m!=256*18) return 2;
    const unsigned char *b=in+256*144;
    for (int y=0;y<144;y+=8) {
        for (int x=0;x<256;x+=128) {
            V f=displacement(in,b,x,y), r=displacement(b,in,x,y);
            *(HVX_UVector *)(out+y/8*256+x)=Q6_V_vor_VV(f,Q6_Vw_vasl_VwR(r,16));
        }
        // Never use a displacement from a vector lane spanning adjacent rows.
        for (int i=0;i<4;i++) {
            out[y/8*256+i]=128;
            out[y/8*256+252+i]=128;
        }
    }
    *architecture=__HEXAGON_ARCH__;
    return 0;
}

int peanuts_sr_open(const char *uri, remote_handle64 *h) {
    *h = 1;
    return 0;
}
int peanuts_sr_close(remote_handle64 h) { return 0; }
int peanuts_sr_upscale(remote_handle64 h, const unsigned char *in, int n, int w, int rows, unsigned char *out,
                       int m, unsigned int *architecture) {
    if (!in || !out || !architecture || w < 128 || w > 4096 || rows < 1 || rows > 2160 || n != w * rows ||
        m != 4 * n)
        return 2;

    if (w % 128)
        return 3;
    for (int y = 0; y < rows; y++)
        for (int x = 0; x < w; x += 128) {
            W r[9];
            const unsigned char *p = in + y * w + x;
            neighbors(y ? p - w : p, x, w, r);
            neighbors(p, x, w, r + 3);
            neighbors(y + 1 < rows ? p + w : p, x, w, r + 6);
            V lo[8], hi[8], a[4], b[4];
#pragma clang loop unroll(full)
            for (int j = 0; j < 8; j++) {
                int k = j + (j >= 4);
                lo[j] = SUB(LOW(r[k]), LOW(r[4]));
                hi[j] = SUB(HIGH(r[k]), HIGH(r[4]));
            }
            infer(lo, LOW(r[4]), a);
            infer(hi, HIGH(r[4]), b);
            for (int t = 0; t < 2; t++) {
                V even = Q6_Vub_vpack_VhVh_sat(b[2 * t], a[2 * t]);
                V odd = Q6_Vub_vpack_VhVh_sat(b[2 * t + 1], a[2 * t + 1]);
                W pixels = Q6_W_vshuff_VVR(odd, even, -1);
                unsigned char *dest = out + (2 * y + t) * 2 * w + 2 * x;
                *(HVX_UVector *)dest = LOW(pixels);
                *(HVX_UVector *)(dest + 128) = HIGH(pixels);
            }
        }
    *architecture = __HEXAGON_ARCH__;
    return 0;
}
