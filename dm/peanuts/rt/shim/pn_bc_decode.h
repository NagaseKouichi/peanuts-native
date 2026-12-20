// PNRT: BC1 to BC5 (unsigned) block decoding to R, G, B, A bytes, for a companion's texture readback that asks for blocks decoded
// (EDEN_DSMOD_TEXTURE_DECODE_BLOCKS, shim_readback.cpp). Pure, header only, no allocation but the output vector; dm/peanuts/rt/test/svc_test.cpp checks it.
// A texture's blocks are 4x4 texels, row-major, the top row of blocks first; inside a block the first row of texels first (the layout Vulkan copies out with
// vkCmdCopyImageToBuffer, the same as DXT files). Colours are the stored values (no sRGB curve). BC1 reads its colour block in the 3-colour mode (a one-bit alpha) when c0 <= c1;
// BC2 and BC3 always use the 4-colour mode for their colour block, as D3D does. BC4 comes out as grey (R = G = B = the value), BC5 as R and G with B = 0, both opaque.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace PnShim {

// kind: 1 BC1 (8 bytes a block), 2 BC2, 3 BC3, 4 BC4 (8), 5 BC5 (16). `src` holds ceil(h / 4) rows of `row_bytes`, at least ceil(w / 4) blocks each. False when it is too small.
inline bool DecodeBlocks(int kind, uint32_t w, uint32_t h, const uint8_t* src, size_t src_size, size_t row_bytes, std::vector<uint8_t>& out) {
    if (kind < 1 || kind > 5 || !w || !h) {
        return false;
    }
    const size_t bs = kind == 1 || kind == 4 ? 8 : 16;
    const uint32_t bw = (w + 3) / 4, bh = (h + 3) / 4;
    if (row_bytes < size_t{bw} * bs || src_size < row_bytes * (bh - 1) + size_t{bw} * bs) {
        return false;
    }
    out.assign(size_t{w} * h * 4, 255);
    const auto expand565 = [](uint16_t c, uint8_t* rgb) {
        const unsigned r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
        rgb[0] = static_cast<uint8_t>((r << 3) | (r >> 2));
        rgb[1] = static_cast<uint8_t>((g << 2) | (g >> 4));
        rgb[2] = static_cast<uint8_t>((b << 3) | (b >> 2));
    };
    // One 8-bit channel block (BC3's alpha, BC4, one of BC5's channels): two end values and 16 three-bit indices
    const auto channel = [](const uint8_t* p, uint8_t* v /*16*/) {
        unsigned pal[8];
        pal[0] = p[0];
        pal[1] = p[1];
        if (pal[0] > pal[1]) {
            for (unsigned i = 1; i < 7; ++i) {
                pal[1 + i] = ((7 - i) * pal[0] + i * pal[1] + 3) / 7;
            }
        } else {
            for (unsigned i = 1; i < 5; ++i) {
                pal[1 + i] = ((5 - i) * pal[0] + i * pal[1] + 2) / 5;
            }
            pal[6] = 0;
            pal[7] = 255;
        }
        uint64_t bits = 0;
        for (int i = 0; i < 6; ++i) {
            bits |= static_cast<uint64_t>(p[2 + i]) << (8 * i);
        }
        for (int i = 0; i < 16; ++i) {
            v[i] = static_cast<uint8_t>(pal[(bits >> (3 * i)) & 7]);
        }
    };
    for (uint32_t by = 0; by < bh; ++by) {
        for (uint32_t bx = 0; bx < bw; ++bx) {
            const uint8_t* b = src + by * row_bytes + size_t{bx} * bs;
            uint8_t px[16][4];
            for (auto& p : px) {
                p[0] = p[1] = p[2] = 0;
                p[3] = 255;
            }
            if (kind <= 3) {
                const uint8_t* cb = kind == 1 ? b : b + 8;
                uint16_t c0, c1;
                std::memcpy(&c0, cb, 2);
                std::memcpy(&c1, cb + 2, 2);
                uint8_t pal[4][4];
                expand565(c0, pal[0]);
                expand565(c1, pal[1]);
                pal[0][3] = pal[1][3] = pal[2][3] = pal[3][3] = 255;
                if (c0 > c1 || kind != 1) {
                    for (int k = 0; k < 3; ++k) {
                        pal[2][k] = static_cast<uint8_t>((2 * pal[0][k] + pal[1][k]) / 3);
                        pal[3][k] = static_cast<uint8_t>((pal[0][k] + 2 * pal[1][k]) / 3);
                    }
                } else {
                    for (int k = 0; k < 3; ++k) {
                        pal[2][k] = static_cast<uint8_t>((pal[0][k] + pal[1][k]) / 2);
                        pal[3][k] = 0;
                    }
                    pal[3][3] = 0;
                }
                uint32_t idx;
                std::memcpy(&idx, cb + 4, 4);
                for (int i = 0; i < 16; ++i) {
                    std::memcpy(px[i], pal[(idx >> (2 * i)) & 3], 4);
                }
                if (kind == 2) {
                    for (int i = 0; i < 16; ++i) {
                        const unsigned a = (b[i / 2] >> (4 * (i & 1))) & 15;
                        px[i][3] = static_cast<uint8_t>(a * 17);
                    }
                } else if (kind == 3) {
                    uint8_t a[16];
                    channel(b, a);
                    for (int i = 0; i < 16; ++i) {
                        px[i][3] = a[i];
                    }
                }
            } else if (kind == 4) {
                uint8_t r[16];
                channel(b, r);
                for (int i = 0; i < 16; ++i) {
                    px[i][0] = px[i][1] = px[i][2] = r[i];
                }
            } else {
                uint8_t r[16], g[16];
                channel(b, r);
                channel(b + 8, g);
                for (int i = 0; i < 16; ++i) {
                    px[i][0] = r[i];
                    px[i][1] = g[i];
                }
            }
            for (uint32_t ty = 0; ty < 4; ++ty) {
                const uint32_t y = by * 4 + ty;
                if (y >= h) {
                    break;
                }
                for (uint32_t tx = 0; tx < 4; ++tx) {
                    const uint32_t x = bx * 4 + tx;
                    if (x < w) {
                        std::memcpy(&out[(size_t{y} * w + x) * 4], px[ty * 4 + tx], 4);
                    }
                }
            }
        }
    }
    return true;
}

} // namespace PnShim
