#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace nvn_d3d12 {

// Keys begin with guest address and byte length. The remaining fields
// distinguish different conversions of the same source bytes.
template<class Key, class Value>
class UploadCache {
    // The exact-key chain handles lookups. A second chain groups ranges
    // by their first page so writes can find overlapping and nested views.
    // Both chains use one-based indices that survive vector reallocation.
    struct Entry {
        Key key;
        Value value;
        unsigned next, page_next;
        bool valid;
    };
    std::vector<Entry> entries_;
    std::array<unsigned, 2048> heads_{};
    std::array<unsigned, 512> pages_{};
    unsigned large_ = 0;
    uint64_t longest_ = 0;
    static constexpr uint64_t limit = 65536;

    unsigned &head(const Key &key) {
        const auto address = std::get<0>(key);
        return heads_[((address >> 4) ^ (address >> 12) ^ (address >> 23) ^ std::get<1>(key)) % heads_.size()];
    }
    unsigned &page(uint64_t number) {
        return pages_[(number ^ (number >> 9)) % pages_.size()];
    }
public:
    // A returned view is valid until the next insertion or invalidation.
    Value *lookup(const Key &key) {
        for (auto i = head(key); i; i = entries_[i - 1].next) {
            auto &e = entries_[i - 1];
            if (e.key == key) return e.valid ? &e.value : nullptr;
        }
        return nullptr;
    }

    Value &emplace(const Key &key, const Value &value) {
        auto &bucket = head(key);
        for (auto i = bucket; i; i = entries_[i - 1].next) {
            auto &e = entries_[i - 1];
            if (e.key == key) {
                if (!e.valid) {
                    e.value = value;
                    e.valid = true;
                }
                return e.value;
            }
        }
        auto &p = std::get<1>(key) > limit ? large_ : page(std::get<0>(key) >> 12);
        if (std::get<1>(key) <= limit) longest_ = std::max(longest_, std::get<1>(key));
        if (entries_.size() == UINT32_MAX) throw std::length_error("NVN upload cache exhausted");
        entries_.push_back({key, value, bucket, p, true});
        bucket = p = static_cast<unsigned>(entries_.size());
        return entries_.back().value;
    }

    void invalidate(uint64_t address, uint64_t bytes) {
        if (!bytes || entries_.empty()) return;
        const auto visit = [&](unsigned index) {
            for (auto i = index; i; i = entries_[i - 1].page_next) {
                auto &e = entries_[i - 1];
                const auto start = std::get<0>(e.key);
                if (start >= address ? start - address < bytes : address - start < std::get<1>(e.key))
                    e.valid = false;
            }
        };
        // Keep ranges above 64 KiB separate so a single large mesh cannot
        // expand every uniform write's search window.
        visit(large_);
        const auto first = (address > longest_ ? address - longest_ : 0) >> 12;
        const auto last = (address + std::min(bytes - 1, UINT64_MAX - address)) >> 12;
        // For broad writes, visit each bucket once. Hash collisions only
        // add checks since visit compares the actual byte ranges.
        if (last - first >= pages_.size()) {
            for (auto index : pages_) visit(index);
        } else {
            for (auto i = first; i <= last; ++i) visit(page(i));
        }
    }

    void clear() {
        entries_.clear();
        heads_.fill(0);
        pages_.fill(0);
        large_ = 0;
        longest_ = 0;
    }
};

} // namespace nvn_d3d12
