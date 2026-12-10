#pragma once

#include <windows.h>

// XInput 1.4 is loaded from System32 at runtime. Some LLVM MinGW
// distributions omit the XInput header from the ARM64 sysroot.
#if __has_include(<xinput.h>)
#include <xinput.h>
#else
struct XINPUT_GAMEPAD {
    WORD wButtons;
    BYTE bLeftTrigger, bRightTrigger;
    SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY;
};
struct XINPUT_STATE {
    DWORD dwPacketNumber;
    XINPUT_GAMEPAD Gamepad;
};
struct XINPUT_VIBRATION {
    WORD wLeftMotorSpeed, wRightMotorSpeed;
};
static_assert(sizeof(XINPUT_GAMEPAD) == 12 && sizeof(XINPUT_STATE) == 16 && sizeof(XINPUT_VIBRATION) == 4);

extern "C" DWORD WINAPI XInputGetState(DWORD, XINPUT_STATE *);
extern "C" DWORD WINAPI XInputSetState(DWORD, XINPUT_VIBRATION *);

inline constexpr DWORD XUSER_MAX_COUNT = 4;
inline constexpr auto XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE = 7849;
inline constexpr auto XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE = 8689;
inline constexpr auto XINPUT_GAMEPAD_TRIGGER_THRESHOLD = 30;
inline constexpr WORD XINPUT_GAMEPAD_DPAD_UP = 0x0001, XINPUT_GAMEPAD_DPAD_DOWN = 0x0002,
                      XINPUT_GAMEPAD_DPAD_LEFT = 0x0004, XINPUT_GAMEPAD_DPAD_RIGHT = 0x0008,
                      XINPUT_GAMEPAD_START = 0x0010, XINPUT_GAMEPAD_BACK = 0x0020,
                      XINPUT_GAMEPAD_LEFT_THUMB = 0x0040, XINPUT_GAMEPAD_RIGHT_THUMB = 0x0080,
                      XINPUT_GAMEPAD_LEFT_SHOULDER = 0x0100, XINPUT_GAMEPAD_RIGHT_SHOULDER = 0x0200,
                      XINPUT_GAMEPAD_A = 0x1000, XINPUT_GAMEPAD_B = 0x2000,
                      XINPUT_GAMEPAD_X = 0x4000, XINPUT_GAMEPAD_Y = 0x8000;
#endif
