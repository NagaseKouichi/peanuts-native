#pragma once

#include "xinput_api.h"

#include <array>

struct RawGamepad {
    XINPUT_GAMEPAD controls{};
    bool connected = false;
};

using RawGamepads = std::array<RawGamepad, 8>;

void windows_raw_gamepads_register(HWND window, bool background = false) noexcept;
void windows_raw_gamepads_device_change(HANDLE device, bool arrived) noexcept;
void windows_raw_gamepads_input(HRAWINPUT input) noexcept;
void windows_raw_gamepads_neutral(bool remove_devices) noexcept;
RawGamepads windows_raw_gamepads_snapshot() noexcept;
