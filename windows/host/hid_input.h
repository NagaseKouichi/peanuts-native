#pragma once

#include "xinput_api.h"
#include <cstddef>
#include <cstdint>
#include <array>
#include <memory>
#include <span>

struct HostImport;
std::span<const HostImport> windows_hid_trace_imports() noexcept;
void windows_hid_key(unsigned key, bool pressed) noexcept;
void windows_hid_clear_keys() noexcept;

class HidInput {
public:
    static constexpr uint64_t shared_size = 0x40000;
    using PollController = decltype(&XInputGetState);
    using SetControllerVibration = decltype(&XInputSetState);

    HidInput();
    HidInput(PollController poll, SetControllerVibration vibrate);
    ~HidInput();
    bool map(std::byte *page) noexcept;
    void unmap(const std::byte *page) noexcept;
    void activate(bool enabled) noexcept;
    void set_docked(bool docked) noexcept;
    void set_styles(uint32_t styles) noexcept;
    uint32_t styles() const noexcept;
    void set_joy_hold_type(uint32_t type) noexcept;
    uint32_t joy_hold_type() const noexcept;
    void set_ids(std::span<const uint32_t> ids) noexcept;
    bool disconnect(uint32_t id) noexcept;
    bool swap_assignments(uint32_t first, uint32_t second) noexcept;
    uint32_t controller_support(int minimum, int maximum, bool single,
                                uint32_t &count, uint32_t &selected) const noexcept;
    HANDLE style_event(uint32_t id) noexcept;
    using Vibration = std::array<float, 4>;
    bool has_vibration(uint32_t id) const noexcept;
    void permit_vibration(bool permit) noexcept;
    bool vibration_permitted() const noexcept;
    void vibrate(uint32_t id, size_t side, const Vibration &value) noexcept;
    Vibration vibration(uint32_t id, size_t side) const noexcept;

private:
    friend void windows_hid_key(unsigned key, bool pressed) noexcept;
    friend void windows_hid_clear_keys() noexcept;
    void publish_keyboard() noexcept;
    struct State;
    std::unique_ptr<State> state_;
};
