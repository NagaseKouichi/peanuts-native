#pragma once

#include <windows.h>
#include <cstdint>
#include <memory>
#include <span>

class WasapiOutput {
public:
    WasapiOutput(unsigned rate, unsigned block_frames);
    ~WasapiOutput();
    explicit operator bool() const noexcept;
    HANDLE ready_event() const noexcept;
    bool start() noexcept;
    bool reset() noexcept;
    bool padding(unsigned &frames) noexcept;
    unsigned target() const noexcept;
    unsigned capacity() const noexcept;
    double period_ms() const noexcept;
    bool write(std::span<const int16_t> stereo) noexcept;

private:
    struct Stream;
    std::unique_ptr<Stream> stream_;
};
