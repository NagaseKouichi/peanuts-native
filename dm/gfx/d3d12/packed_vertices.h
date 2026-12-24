#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace nvn_d3d12 {

// NVN I2F inputs preserve integer magnitudes, including -128. Reading
// through a normalized DXGI format would change the shader's inputs.
template<class Component>
inline void unpack_rgba8_float(std::byte *dst, const std::byte *src, size_t stride, size_t count)
{
    static_assert(sizeof(Component) == 1);
    for (size_t i = 0; i < count; ++i) {
        Component channels[4];
        std::memcpy(channels, src + i * stride, sizeof(channels));
        const float vertex[]{float(channels[0]), float(channels[1]), float(channels[2]), float(channels[3])};
        std::memcpy(dst + i * sizeof(vertex), vertex, sizeof(vertex));
    }
}

// The input can be unaligned. The output is write-combined upload memory.
inline void unpack_rgb10a2_snorm(std::byte *dst, const std::byte *src, size_t stride, size_t count)
{
#if defined(__aarch64__)
    // Sign-extend the four fields of one word into separate lanes. Keeping
    // them in vertex order avoids a transpose before the upload store.
    const int32x4_t left{22, 12, 2, 0};
    const int32x4_t right{-22, -22, -22, -30};
    // 1/511 = 513/2^18 + 1/(511*2^18). The high product is exact for all
    // 10-bit inputs. FMA adds the correction before rounding to float.
    constexpr float hi = 513.f / 262144.f, lo = 1.f / (511.f * 262144.f);
    const float32x4_t high{hi, hi, hi, 1.f}, low{lo, lo, lo, 0.f};
#if defined(__clang__)
#pragma clang loop unroll_count(4)
#endif
#endif
    for (size_t i = 0; i < count; ++i) {
        uint32_t word;
        std::memcpy(&word, src + i * stride, sizeof(word));
#if defined(__aarch64__)
        const auto packed = vreinterpretq_s32_u32(vdupq_n_u32(word));
        const auto f = vcvtq_f32_s32(vshlq_s32(vshlq_s32(packed, left), right));
        const auto vertex = vmaxq_f32(vdupq_n_f32(-1.f), vfmaq_f32(vmulq_f32(f, high), f, low));
#else
        const auto normalized = [](uint32_t value, unsigned width) {
            const unsigned sign = 1u << (width - 1);
            const int component = static_cast<int>((value & (sign * 2 - 1)) ^ sign) - static_cast<int>(sign);
            return std::max(-1.f, static_cast<float>(component) / static_cast<float>(sign - 1));
        };
        const float vertex[]{normalized(word, 10), normalized(word >> 10, 10),
                             normalized(word >> 20, 10), normalized(word >> 30, 2)};
#endif
        std::memcpy(dst + i * sizeof(vertex), &vertex, sizeof(vertex));
    }
}

} // namespace nvn_d3d12
