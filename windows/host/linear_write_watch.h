#pragma once

#include <windows.h>
#include <cstdint>
#include <vector>

// The caller serializes polling and mapping changes with the Horizon SVC lock.
// Resetting an overlapping range would consume another texture's dirty bits.
// Only the immediately preceding observer can therefore reuse its baseline.
class LinearWriteWatch {
public:
    void invalidate() noexcept { ++generation_; }

    bool unchanged(uint64_t address, uint64_t size, uint64_t &ticket) noexcept
    {
        const bool current = ticket && ticket == generation_ && address == address_ && size == size_;
        ticket = 0;
        invalidate();
        if (!size || size > (64u << 20)) return false;
        // Include both boundary pages even for unaligned guest storage.
        const auto capacity = (size + 4095) / 4096 + 1;
        try {
            if (pages_.size() < capacity) pages_.resize(capacity);
        } catch (const std::bad_alloc &) {
            return false;
        }
        ULONG_PTR count = pages_.size();
        DWORD granularity = 0;
        if (GetWriteWatch(WRITE_WATCH_FLAG_RESET, reinterpret_cast<void *>(address), size,
                          pages_.data(), &count, &granularity) != 0 || !granularity)
            return false;
        address_ = address;
        size_ = size;
        ticket = generation_;
        return current && !count;
    }

private:
    uint64_t address_ = 0, size_ = 0, generation_ = 0;
    std::vector<void *> pages_;
};
