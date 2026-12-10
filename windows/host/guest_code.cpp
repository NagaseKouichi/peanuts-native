#include "guest_code.h"

#include <windows.h>
#include <cstring>
#include <stdexcept>
#include <system_error>

#if !defined(_M_ARM64) && !defined(__aarch64__)
#error The Windows guest host must be built for native ARM64.
#endif

GuestCode::GuestCode(const void *image, std::size_t size) : size_(size)
{
    if (!image || size == 0 || size % 4)
        throw std::invalid_argument("Invalid ARM64 code image");
    base_ = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!base_)
        throw std::system_error(GetLastError(), std::system_category(), "VirtualAlloc");
    std::memcpy(base_, image, size);
    DWORD previous;
    if (!VirtualProtect(base_, size, PAGE_EXECUTE_READ, &previous) ||
        !FlushInstructionCache(GetCurrentProcess(), base_, size)) {
        auto error = GetLastError();
        VirtualFree(base_, 0, MEM_RELEASE);
        throw std::system_error(error, std::system_category(), "Publishing ARM64 code");
    }
}

GuestCode::~GuestCode()
{
    VirtualFree(base_, 0, MEM_RELEASE);
}

void *GuestCode::entry(std::size_t offset) const
{
    if (offset >= size_ || offset % 4)
        throw std::out_of_range("Invalid ARM64 entry point");
    return static_cast<unsigned char *>(base_) + offset;
}
