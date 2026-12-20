#pragma once

#include <windows.h>
#include <cstdint>
#include <vector>

// The caller serializes polling and mapping changes with the Horizon SVC lock.
// A reset consumes writes for every observer of a page. Record when those
// writes were seen, so an overlapping observer cannot reuse an older copy.
class LinearWriteWatch {
public:
    void invalidate() noexcept { invalidated_ = ++generation_; }

    bool unchanged(uint64_t address, uint64_t size, uint64_t &ticket) noexcept
    {
        const auto previous = ticket;
        ticket = 0;
        if (!size || size > (64u << 20) || address > UINT64_MAX - size) return false;
        // Include both boundary pages even for unaligned guest storage.
        const auto capacity = (size + 4095) / 4096 + 1;
        try {
            if (pages_.size() < capacity) pages_.resize(capacity);
            if (history_.empty()) history_.resize(history_size);
            if (writes_.empty()) writes_.resize(page_slots);
        } catch (const std::bad_alloc &) {
            return false;
        }
        ULONG_PTR count = pages_.size();
        DWORD granularity = 0;
        if (GetWriteWatch(WRITE_WATCH_FLAG_RESET, reinterpret_cast<void *>(address), size,
                          pages_.data(), &count, &granularity) != 0 || granularity != 4096) {
            invalidate();
            return false;
        }
        const auto &prior = history_[previous % history_size];
        bool clean = !count && previous > invalidated_ && prior.id == previous &&
                     prior.address == address && prior.size == size;
        ticket = ++generation_;
        history_[ticket % history_size] = {ticket, address, size};
        // Hash collisions can only force an extra upload.
        for (ULONG_PTR i = 0; i < count; ++i)
            writes_[(reinterpret_cast<uintptr_t>(pages_[i]) >> 12) % page_slots] = ticket;
        if (clean) {
            const auto last = (address + size - 1) >> 12;
            for (auto page = address >> 12; page <= last; ++page)
                if (writes_[page % page_slots] > previous) return false;
        }
        return clean;
    }

private:
    static constexpr size_t history_size = 4096, page_slots = 65536;
    struct Observation { uint64_t id, address, size; };
    uint64_t generation_ = 0, invalidated_ = 0;
    std::vector<Observation> history_;
    std::vector<uint64_t> writes_;
    std::vector<void *> pages_;
};
