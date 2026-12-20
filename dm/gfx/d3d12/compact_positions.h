#pragma once

#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace nvn_d3d12 {

struct PositionReuse {
    uint64_t first = 0, last = 0;

    // Depth slices can repeat a draw in one present. Count consecutive
    // presents with the same input versions, not the number of calls.
    bool observe(uint64_t frame, bool unchanged)
    {
        if (!unchanged || frame > last + 1) first = frame;
        last = frame;
        return frame - first >= 79;
    }
};

struct PositionBits {
    uint32_t x, y, z;
    bool operator==(const PositionBits &) const = default;
};

static_assert(sizeof(PositionBits) == 12);

struct CompactPositions {
    std::vector<PositionBits> vertices;
    std::vector<uint16_t> indices;

    // Keep primitive order and the exact bits of every fetched attribute,
    // including signed zero and NaN payloads. Only valid without VertexID.
    bool build(std::span<const std::byte> source, std::span<const std::byte> elements)
    {
        vertices.clear();
        indices.clear();
        if (elements.empty() || elements.size() % sizeof(uint32_t)) return false;
        constexpr size_t limit = 1u << 16;
        std::vector<uint32_t> table(2 * limit);
        vertices.reserve(limit);
        indices.reserve(elements.size() / sizeof(uint32_t));
        for (size_t i = 0; i < elements.size(); i += sizeof(uint32_t)) {
            uint32_t index;
            std::memcpy(&index, elements.data() + i, sizeof(index));
            if (index >= source.size() / sizeof(PositionBits)) return false;
            PositionBits p;
            std::memcpy(&p, source.data() + index * sizeof(p), sizeof(p));
            auto h = (p.x * 0x9e3779b1u ^ p.y * 0x85ebca6bu ^ p.z * 0xc2b2ae35u) >> 15;
            unsigned probes = 0;
            while (table[h] && vertices[table[h] - 1] != p) {
                if (++probes == 128) return false;
                h = (h + 1) & (2 * limit - 1);
            }
            if (!table[h]) {
                if (vertices.size() == limit) return false;
                vertices.push_back(p);
                table[h] = uint32_t(vertices.size());
            }
            indices.push_back(uint16_t(table[h] - 1));
        }
        return true;
    }
};

} // namespace nvn_d3d12
