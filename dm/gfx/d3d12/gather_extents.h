#pragma once

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace nvn_d3d12 {

struct GatherExtent {
    unsigned slot, width, height;
};

inline std::vector<GatherExtent> parse_gather_extents(std::string_view text)
{
    std::vector<GatherExtent> result;
    auto number = [&](unsigned &value) {
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
        if (parsed.ec != std::errc{}) return false;
        text.remove_prefix(parsed.ptr - text.data());
        return true;
    };
    auto take = [&](char c) {
        if (!text.starts_with(c)) return false;
        text.remove_prefix(1);
        return true;
    };
    do {
        GatherExtent e{};
        if (result.size() == 32 || !number(e.slot) || !take('x') || !number(e.width) ||
            !take('x') || !number(e.height) || !e.width || !e.height ||
            e.width > 16384 || e.height > 16384 ||
            std::ranges::find(result, e.slot, &GatherExtent::slot) != result.end()) return {};
        result.push_back(e);
    } while (take(','));
    if (!text.empty()) return {};
    return result;
}

// Each required view must be observed in this draw. Missing or null views
// leave bits unset, including when a previous draw used the same pipeline.
struct GatherMatch {
    std::span<const GatherExtent> required;
    uint32_t seen = 0;
    void observe(unsigned slot, uint64_t width, unsigned height)
    {
        for (size_t i = 0; i < required.size() && i < 32; ++i) {
            const auto &e = required[i];
            if (e.slot == slot && e.width == width && e.height == height) seen |= uint32_t{1} << i;
        }
    }
    bool complete() const
    {
        return !required.empty() && required.size() <= 32 && seen == (UINT32_MAX >> (32 - required.size()));
    }
};

} // namespace nvn_d3d12
