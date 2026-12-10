#pragma once

#include <cstddef>

// Owns a Windows ARM64 code image. The caller sets up the guest ABI before entry.
class GuestCode {
public:
    GuestCode(const void *image, std::size_t size);
    ~GuestCode();
    GuestCode(const GuestCode &) = delete;
    GuestCode &operator=(const GuestCode &) = delete;

    void *entry(std::size_t offset) const;

private:
    void *base_ = nullptr;
    std::size_t size_;
};
