#include "raw_gamepads.h"

#include <cstdio>

namespace {

WORD menu_buttons(const XINPUT_GAMEPAD &pad) noexcept
{
    auto buttons = pad.wButtons;
    if (pad.sThumbLX < -16000) buttons |= XINPUT_GAMEPAD_DPAD_LEFT;
    if (pad.sThumbLX > 16000) buttons |= XINPUT_GAMEPAD_DPAD_RIGHT;
    if (pad.sThumbLY < -16000) buttons |= XINPUT_GAMEPAD_DPAD_DOWN;
    if (pad.sThumbLY > 16000) buttons |= XINPUT_GAMEPAD_DPAD_UP;
    return buttons;
}

LRESULT CALLBACK dispatch(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_INPUT) windows_raw_gamepads_input(reinterpret_cast<HRAWINPUT>(lparam));
    if (message == WM_INPUT_DEVICE_CHANGE)
        windows_raw_gamepads_device_change(reinterpret_cast<HANDLE>(lparam), wparam == GIDC_ARRIVAL);
    return DefWindowProcW(window, message, wparam, lparam);
}

} // namespace

int windows_launcher_input(DWORD launcher_pid)
{
    const HANDLE launcher = OpenProcess(SYNCHRONIZE, FALSE, launcher_pid);
    if (!launcher) return 1;
    WNDCLASSW desc{};
    desc.lpfnWndProc = dispatch;
    desc.hInstance = GetModuleHandleW(nullptr);
    desc.lpszClassName = L"PeanutsLauncherInput";
    if (!RegisterClassW(&desc)) { CloseHandle(launcher); return 1; }
    const auto window = CreateWindowExW(0, desc.lpszClassName, L"", 0, 0, 0, 0, 0,
                                        HWND_MESSAGE, nullptr, desc.hInstance, nullptr);
    if (!window) { CloseHandle(launcher); return 1; }
    windows_raw_gamepads_register(window, true);
    const auto xinput = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto get_state = xinput ? reinterpret_cast<decltype(&XInputGetState)>(GetProcAddress(xinput, "XInputGetState")) : nullptr;
    WORD previous = 0;
    while (MsgWaitForMultipleObjects(1, &launcher, FALSE, 16, QS_ALLINPUT) != WAIT_OBJECT_0) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        DWORD foreground = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &foreground);
        WORD buttons = 0;
        if (foreground == launcher_pid) {
            for (DWORD i = 0; get_state && i < XUSER_MAX_COUNT; ++i) {
                XINPUT_STATE state{};
                if (get_state(i, &state) == ERROR_SUCCESS) buttons |= menu_buttons(state.Gamepad);
            }
            for (const auto &pad : windows_raw_gamepads_snapshot())
                if (pad.connected) buttons |= menu_buttons(pad.controls);
        }
        if (previous != buttons) {
            previous = buttons;
            if (std::printf("%u\n", static_cast<unsigned>(buttons)) < 0 || std::fflush(stdout) == EOF) break;
        }
    }
    if (xinput) FreeLibrary(xinput);
    windows_raw_gamepads_register(nullptr);
    DestroyWindow(window);
    CloseHandle(launcher);
    return 0;
}
