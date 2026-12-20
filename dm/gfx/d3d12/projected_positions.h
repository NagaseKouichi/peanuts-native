#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <vector>

namespace nvn_d3d12 {

// Two affine transforms and the X, Y, W rows of a projective transform.
// Only use with a matching vertex program and single-sample triangle lists.
struct PositionTransform {
    using Row = std::array<float, 4>;
    using Matrix = std::array<Row, 3>;
    Matrix model{}, view{}, clip{};
};

class ProjectedPositions {
public:
    using Point = std::array<float, 3>;

private:
    using Row = std::array<double, 4>;
    using Matrix = std::array<Row, 3>;
    using Triple = std::array<double, 3>;
    Matrix reference_{};
    Triple extent_{};
    double min_w_ = 0;
    unsigned width_ = 0, height_ = 0;
    std::vector<uint32_t> kept_;

    // Bound the absolute error of the original float multiply, two MADs
    // and translation at each stage. Use the sum of absolute terms so
    // cancellation does not hide error. Include flush-to-zero at inputs.
    static bool compose(const PositionTransform &t, Triple magnitude, Matrix &out, Triple &error)
    {
        Matrix rows{};
        for (int i = 0; i < 3; ++i) rows[i][i] = 1;
        error = {};
        for (auto *stage : {&t.model, &t.view, &t.clip}) {
            Matrix next{};
            Triple bounds{}, errors{};
            for (int i = 0; i < 3; ++i) {
                const auto &row = (*stage)[i];
                next[i][3] = row[3];
                double sum = std::abs(row[3]), e = 0;
                for (int j = 0; j < 3; ++j) {
                    const double a = row[j];
                    sum += std::abs(a) * magnitude[j];
                    e += std::abs(a) * error[j];
                    for (int k = 0; k < 4; ++k) next[i][k] += a * rows[j][k];
                }
                if (!(sum < 1e30 && e < 1e30)) return false;
                bounds[i] = sum;
                errors[i] = e + (sum + e) * 0x1p-20 + 1e-6;
            }
            rows = next;
            magnitude = bounds;
            error = errors;
        }
        out = rows;
        return true;
    }

    static double apply(const Row &row, const Point &v)
    {
        return row[0] * v[0] + row[1] * v[1] + row[2] * v[2] + row[3];
    }

public:
    std::span<const uint32_t> indices() const { return kept_; }

    // Decode guest index bytes only when preparing a stable projection.
    // Both paths emit R32_UINT so the retained subset has one representation.
    static std::vector<uint32_t> decode(std::span<const std::byte> bytes, unsigned stride)
    {
        if ((stride != 2 && stride != 4) || bytes.empty() || bytes.size() % stride) return {};
        std::vector<uint32_t> elements(bytes.size() / stride);
        if (stride == 4) {
            std::memcpy(elements.data(), bytes.data(), bytes.size());
        } else {
            for (size_t n = 0; n < elements.size(); ++n) {
                uint16_t index;
                std::memcpy(&index, bytes.data() + n * 2, 2);
                elements[n] = index;
            }
        }
        return elements;
    }

    // A reference triangle is omitted only inside the viewport, with at
    // least 1/8 pixel to the nearest possible sample on one axis. Reserve
    // 0.05 pixel for rasterizer rounding. For |x/w| <= 1 the projected
    // displacement is at most (|dx| + |dw|) / (w - |dw|), likewise for Y.
    bool reusable(const PositionTransform &t, unsigned width, unsigned height) const
    {
        if (kept_.empty() || width != width_ || height != height_) return false;
        Matrix rows;
        Triple delta;
        if (!compose(t, extent_, rows, delta)) return false;
        for (int i = 0; i < 3; ++i) {
            delta[i] += std::abs(rows[i][3] - reference_[i][3]);
            for (int j = 0; j < 3; ++j)
                delta[i] += std::abs(rows[i][j] - reference_[i][j]) * extent_[j];
        }
        return min_w_ > delta[2] &&
            std::max(width * (delta[0] + delta[2]), height * (delta[1] + delta[2])) <
                (min_w_ - delta[2]) * (2 * (0.125 - 0.05));
    }

    bool build(std::span<const Point> vertices, std::span<const uint32_t> elements,
               const PositionTransform &t, unsigned width, unsigned height)
    {
        kept_.clear();
        if (elements.empty() || elements.size() % 3 || !width || !height) return false;
        extent_ = {};
        for (const auto &p : vertices) {
            for (int i = 0; i < 3; ++i) {
                const double a = std::abs(p[i]);
                if (!(a < 1e30)) return false;
                extent_[i] = std::max(extent_[i], a);
            }
        }
        Triple error;
        if (!compose(t, extent_, reference_, error)) return false;
        width_ = width;
        height_ = height;
        struct Screen { double x, y, w; };
        std::vector<Screen> screen(vertices.size());
        for (size_t i = 0; i < vertices.size(); ++i) {
            const auto &p = vertices[i];
            const double w = apply(reference_[2], p);
            if (w <= 0) continue;
            screen[i] = {(1 + apply(reference_[0], p) / w) * (width * 0.5),
                         (1 - apply(reference_[1], p) / w) * (height * 0.5), w};
        }
        const auto gap = [](double a, double b, double c) {
            return std::ceil(std::min({a, b, c}) - 0.625) > std::floor(std::max({a, b, c}) - 0.375);
        };
        const auto inside = [&](Screen p) {
            return p.w > 0 && p.x >= 0 && p.x <= width && p.y >= 0 && p.y <= height;
        };
        min_w_ = std::numeric_limits<double>::max();
        std::vector<uint32_t> result;
        result.reserve(elements.size());
        for (size_t i = 0; i < elements.size(); i += 3) {
            const auto tri = elements.subspan(i, 3);
            if (std::max({tri[0], tri[1], tri[2]}) >= screen.size()) return false;
            const auto a = screen[tri[0]], b = screen[tri[1]], c = screen[tri[2]];
            if (inside(a) && inside(b) && inside(c) && (gap(a.x, b.x, c.x) || gap(a.y, b.y, c.y))) {
                min_w_ = std::min({min_w_, a.w, b.w, c.w});
            } else {
                result.insert(result.end(), tri.begin(), tri.end());
            }
        }
        if (result.empty() || result.size() == elements.size()) return false;
        kept_.swap(result);
        if (reusable(t, width, height)) return true;
        kept_.clear();
        return false;
    }
};

} // namespace nvn_d3d12
