#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>

namespace nvn_d3d12 {

inline std::array<float, 2> scene_jitter(uint64_t frame, unsigned width, unsigned output) {
    const auto phases = std::max(1u, unsigned(8.0 * output * output / (double(width) * width)));
    const auto halton = [phase = unsigned(frame % phases) + 1](unsigned base) {
        float offset = -.5f, weight = 1;
        for (unsigned n = phase; n; n /= base) {
            weight /= base;
            offset += (n % base) * weight;
        }
        return offset;
    };
    return {halton(2), halton(3)};
}

// Recognize a rigid view followed by view-projection and symmetric projection.
// Check their product before interpreting arbitrary guest constants as a camera.
struct SceneCamera {
    using Matrix = std::array<float, 16>;
    Matrix vp{};
    float tangent{}, near_plane{};

    bool read(std::span<const std::byte> bytes) {
        float rows[44];
        if (bytes.size() < sizeof(rows)) return false;
        std::memcpy(rows, bytes.data(), sizeof(rows));
        const auto *p = rows + 28;
        if (p[14] != -1 || p[15] != 0 || !(p[0] > 0 && p[5] > 0 && p[11] < 0) ||
            std::abs(p[10] + 1) > 0.01f || p[2] != 0 || p[6] != 0) return false;
        for (float v : rows) if (!std::isfinite(v)) return false;
        for (int i = 0; i < 16; ++i) {
            double value = i % 4 == 3 ? p[i / 4 * 4 + 3] : 0;
            for (int k = 0; k < 3; ++k) value += double(p[i / 4 * 4 + k]) * rows[k * 4 + i % 4];
            if (std::abs(value - rows[12 + i]) > 0.0001 * (1 + std::abs(value))) return false;
        }
        std::copy_n(rows + 12, 16, vp.begin());
        tangent = 1 / p[5];
        near_plane = p[11] / (p[10] - 1);
        return true;
    }

    // Solve current^T * X^T = previous^T in double precision. World-space
    // translations can be large compared with one pixel at the near plane.
    bool transform(const SceneCamera &previous, Matrix &result) const {
        double a[4][8]{};
        for (int i = 0; i < 16; ++i) {
            a[i % 4][i / 4] = vp[i];
            a[i % 4][4 + i / 4] = previous.vp[i];
        }
        for (int i = 0; i < 4; ++i) {
            int pivot = i;
            for (int j = i + 1; j < 4; ++j)
                if (std::abs(a[j][i]) > std::abs(a[pivot][i])) pivot = j;
            if (std::abs(a[pivot][i]) < 1e-9) return false;
            if (pivot != i) std::swap(a[i], a[pivot]);
            const double divisor = a[i][i];
            for (double &v : a[i]) v /= divisor;
            for (int j = 0; j < 4; ++j) if (j != i) {
                const double factor = a[j][i];
                for (int k = 0; k < 8; ++k) a[j][k] -= factor * a[i][k];
            }
        }
        for (int i = 0; i < 16; ++i) {
            result[i] = float(a[i % 4][4 + i / 4]);
            if (!std::isfinite(result[i])) return false;
        }
        return true;
    }
};

} // namespace nvn_d3d12
