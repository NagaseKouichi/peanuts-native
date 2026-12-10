#include "raw_gamepads.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace {

constexpr USHORT desktop_page = 1, button_page = 9, simulation_page = 2;
constexpr USHORT joystick_usage = 4, gamepad_usage = 5;
constexpr USHORT x_axis = 0x30, y_axis = 0x31, z_axis = 0x32,
                 rx_axis = 0x33, ry_axis = 0x34, rz_axis = 0x35, hat_switch = 0x39;
constexpr LONG hid_success = 0x00110000;
constexpr LONG hid_null = std::bit_cast<LONG>(UINT32_C(0x80110001));
constexpr int input_report = 0;

// Public HID parser ABI. The ARM64 MinGW sysroot can omit hidpi.h and hid.lib.
struct HidCaps {
    USHORT usage, page, input_length, output_length, feature_length;
    USHORT reserved[17], link_nodes, input_buttons, input_values, input_indices;
    USHORT output_buttons, output_values, output_indices, feature_buttons, feature_values, feature_indices;
};
struct HidValueCaps {
    USHORT page;
    UCHAR report_id, alias;
    USHORT bit_field, link, link_usage, link_page;
    BOOLEAN range, string_range, designator_range, absolute, has_null;
    UCHAR reserved;
    USHORT bits, count, reserved2[5];
    ULONG unit_exponent, unit;
    LONG minimum, maximum, physical_minimum, physical_maximum;
    USHORT first_usage, last_usage, reserved3[6];
};
static_assert(sizeof(HidCaps) == 64 && sizeof(HidValueCaps) == 72 && offsetof(HidValueCaps, minimum) == 40);

struct HidParser {
    HMODULE module = LoadLibraryExW(L"hid.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    LONG (WINAPI *caps)(void *, HidCaps *) = load<decltype(caps)>("HidP_GetCaps");
    LONG (WINAPI *value_caps)(int, HidValueCaps *, USHORT *, void *) = load<decltype(value_caps)>("HidP_GetValueCaps");
    LONG (WINAPI *value)(int, USHORT, USHORT, USHORT, ULONG *, void *, char *, ULONG) = load<decltype(value)>("HidP_GetUsageValue");
    LONG (WINAPI *buttons)(int, USHORT, USHORT, USHORT *, ULONG *, void *, char *, ULONG) = load<decltype(buttons)>("HidP_GetUsages");
    ULONG (WINAPI *button_capacity)(int, USHORT, void *) = load<decltype(button_capacity)>("HidP_MaxUsageListLength");

    template<class Function> Function load(const char *name) const noexcept
    {
        return module ? reinterpret_cast<Function>(GetProcAddress(module, name)) : nullptr;
    }
    explicit operator bool() const noexcept { return caps && value_caps && value && buttons && button_capacity; }
    ~HidParser() { if (module) FreeLibrary(module); }
};

constexpr std::array<WORD, 12> generic_buttons{
    XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y,
    XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, 0, 0,
    XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB,
};
// The 8BitDo D-input descriptor uses sparse button numbers. Map the printed
// Nintendo face labels to the same Npad labels used by the keyboard and XInput.
constexpr std::array<WORD, 15> lite_buttons{
    XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, 0, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y, 0,
    XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, 0, 0,
    XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_START, 0, XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB,
};
constexpr std::array<WORD, 8> hat_buttons{
    XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_RIGHT,
    XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_DPAD_DOWN,
    XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT,
    XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_UP,
};
constexpr USHORT dpad_up_usage = 0x90;
constexpr std::array<WORD, 4> dpad_buttons{
    XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_LEFT,
};

struct Axis {
    USHORT page = 0, usage = 0, link = 0, bits = 0;
    UCHAR report_id = 0;
    LONG minimum = 0, maximum = 0;
    explicit operator bool() const noexcept { return usage != 0; }
};

int64_t decode_value(ULONG value, const Axis &axis) noexcept
{
    if (axis.minimum >= 0) return value;
    const auto sign = uint32_t{1} << (axis.bits - 1);
    return value & sign ? int64_t(value) - (int64_t{1} << axis.bits) : value;
}

SHORT stick_value(int64_t value, const Axis &axis, bool invert = false) noexcept
{
    value = std::clamp<int64_t>(value, axis.minimum, axis.maximum);
    // Split the range at its center so an unsigned 8-bit report with a center
    // of 128 maps to exactly zero and the shorter half still reaches full scale.
    const auto center = (int64_t(axis.minimum) + axis.maximum + 1) / 2;
    const auto span = value < center ? center - axis.minimum : axis.maximum - center;
    const auto normalized = span ? (value - center) * 32767 / span : 0;
    return static_cast<SHORT>(invert ? -normalized : normalized);
}

struct Device {
    HANDLE handle = nullptr;
    std::vector<std::byte> preparsed;
    std::vector<USHORT> usages;
    std::array<Axis, 4> sticks{};
    std::array<Axis, 2> triggers{};
    Axis hat{};
    struct Buttons { WORD mask = 0; bool left_trigger = false, right_trigger = false; };
    std::array<Buttons, 256> buttons_by_report{};
    std::array<WORD, 256> dpad_by_report{};
    ULONG button_capacity = 0, desktop_button_capacity = 0;
    std::array<BYTE, 2> trigger_value{};
    WORD hat_mask = 0;
    XINPUT_GAMEPAD controls{};
    bool lite = false, received_report = false;

    void neutral() noexcept
    {
        buttons_by_report = {};
        dpad_by_report = {};
        trigger_value = {};
        hat_mask = 0;
        controls = {};
    }

    bool read(const HidParser &parser, char *bytes, ULONG length) noexcept
    {
        const auto id = static_cast<unsigned char>(bytes[0]);
        bool decoded = false;
        ULONG count = button_capacity;
        if (count && parser.buttons(input_report, button_page, 0, usages.data(), &count,
                                    preparsed.data(), bytes, length) == hid_success) {
            auto &buttons = buttons_by_report[id];
            buttons = {};
            const std::span<const WORD> map = lite ? std::span<const WORD>(lite_buttons) : std::span<const WORD>(generic_buttons);
            for (ULONG i = 0; i < count; ++i) {
                const auto usage = usages[i];
                if (usage && usage <= map.size()) buttons.mask |= map[usage - 1];
                buttons.left_trigger |= usage == (lite ? 9 : 7);
                buttons.right_trigger |= usage == (lite ? 10 : 8);
            }
            decoded = true;
        }
        count = desktop_button_capacity;
        if (count && parser.buttons(input_report, desktop_page, 0, usages.data(), &count,
                                    preparsed.data(), bytes, length) == hid_success) {
            dpad_by_report[id] = 0;
            for (ULONG i = 0; i < count; ++i) {
                const auto direction = usages[i] - dpad_up_usage;
                if (direction >= 0 && direction < std::ssize(dpad_buttons)) dpad_by_report[id] |= dpad_buttons[direction];
            }
            decoded = true;
        }
        const auto read_axis = [&](const Axis &axis, auto update, int64_t null_value) {
            if (!axis || id != axis.report_id) return;
            ULONG value;
            const auto status = parser.value(input_report, axis.page, axis.link, axis.usage, &value,
                                             preparsed.data(), bytes, length);
            if (status == hid_success) {
                update(decode_value(value, axis));
                decoded = true;
            } else if (status == hid_null) {
                update(null_value);
                decoded = true;
            }
        };
        const std::array axes{&controls.sThumbLX, &controls.sThumbLY, &controls.sThumbRX, &controls.sThumbRY};
        for (size_t i = 0; i < axes.size(); ++i) {
            const auto &axis = sticks[i];
            read_axis(axis, [&](auto value) { *axes[i] = stick_value(value, axis, i % 2 != 0); },
                      (int64_t(axis.minimum) + axis.maximum + 1) / 2);
        }
        for (size_t i = 0; i < triggers.size(); ++i) {
            read_axis(triggers[i], [&](auto value) {
                const auto &axis = triggers[i];
                value = std::clamp<int64_t>(value, axis.minimum, axis.maximum);
                trigger_value[i] = static_cast<BYTE>((value - axis.minimum) * 255 / (int64_t(axis.maximum) - axis.minimum));
            }, triggers[i].minimum);
        }
        read_axis(hat, [&](auto value) {
            const auto direction = value - hat.minimum;
            hat_mask = direction >= 0 && direction < std::ssize(hat_buttons) && value <= hat.maximum ? hat_buttons[direction] : 0;
        }, int64_t(hat.maximum) + 1);
        controls.wButtons = hat_mask;
        for (const auto dpad : dpad_by_report) controls.wButtons |= dpad;
        controls.bLeftTrigger = trigger_value[0];
        controls.bRightTrigger = trigger_value[1];
        for (const auto &buttons : buttons_by_report) {
            controls.wButtons |= buttons.mask;
            if (buttons.left_trigger) controls.bLeftTrigger = 255;
            if (buttons.right_trigger) controls.bRightTrigger = 255;
        }
        return decoded;
    }
};

struct Backend {
    std::mutex lock;
    HidParser parser;
    std::array<Device, RawGamepads{}.size()> devices{};
    const bool trace = GetEnvironmentVariableW(L"DM_HORIZON_INPUT_TRACE", nullptr, 0) != 0;

    Device *find(HANDLE handle) noexcept
    {
        auto device = std::ranges::find(devices, handle, &Device::handle);
        return device == devices.end() ? nullptr : &*device;
    }

    void connect(HANDLE handle)
    {
        auto *slot = find(nullptr);
        if (!parser || !slot || find(handle)) return;
        RID_DEVICE_INFO info{};
        info.cbSize = sizeof(info);
        UINT size = sizeof(info);
        if (GetRawInputDeviceInfoW(handle, RIDI_DEVICEINFO, &info, &size) == UINT(-1) ||
            info.dwType != RIM_TYPEHID || info.hid.usUsagePage != desktop_page ||
            (info.hid.usUsage != joystick_usage && info.hid.usUsage != gamepad_usage)) return;
        size = 0;
        if (GetRawInputDeviceInfoW(handle, RIDI_DEVICENAME, nullptr, &size) == UINT(-1) || !size) return;
        std::wstring path(size, L'\0');
        if (GetRawInputDeviceInfoW(handle, RIDI_DEVICENAME, path.data(), &size) == UINT(-1)) return;
        // XUSB devices expose a duplicate legacy HID collection marked IG_.
        if (path.find(L"IG_") != std::wstring::npos || path.find(L"ig_") != std::wstring::npos) return;
        size = 0;
        if (GetRawInputDeviceInfoW(handle, RIDI_PREPARSEDDATA, nullptr, &size) == UINT(-1) || !size) return;
        Device device;
        device.preparsed.resize(size);
        if (GetRawInputDeviceInfoW(handle, RIDI_PREPARSEDDATA, device.preparsed.data(), &size) == UINT(-1)) return;
        HidCaps caps{};
        if (parser.caps(device.preparsed.data(), &caps) != hid_success) return;
        device.button_capacity = parser.button_capacity(input_report, button_page, device.preparsed.data());
        device.desktop_button_capacity = parser.button_capacity(input_report, desktop_page, device.preparsed.data());
        device.usages.resize(std::max(device.button_capacity, device.desktop_button_capacity));
        device.lite = info.hid.dwVendorId == 0x2dc8 && (info.hid.dwProductId == 0x5112 || info.hid.dwProductId == 0x5111);
        std::vector<HidValueCaps> values(caps.input_values);
        USHORT count = caps.input_values;
        if (count && parser.value_caps(input_report, values.data(), &count, device.preparsed.data()) != hid_success) count = 0;
        const auto axis = [&](USHORT page, USHORT usage) -> Axis {
            for (size_t i = 0; i < count; ++i) {
                const auto &cap = values[i];
                if (cap.page != page || cap.alias || !cap.absolute || !cap.bits || cap.bits > 32 || cap.maximum <= cap.minimum ||
                    usage < cap.first_usage || usage > (cap.range ? cap.last_usage : cap.first_usage)) continue;
                return {page, usage, cap.link, cap.bits, cap.report_id, cap.minimum, cap.maximum};
            }
            return {};
        };
        const auto rx = axis(desktop_page, rx_axis), ry = axis(desktop_page, ry_axis);
        const auto z = axis(desktop_page, z_axis), rz = axis(desktop_page, rz_axis);
        const bool use_rotations = rx && ry;
        device.sticks = {axis(desktop_page, x_axis), axis(desktop_page, y_axis), use_rotations ? rx : z, use_rotations ? ry : rz};
        device.hat = axis(desktop_page, hat_switch);
        if (!device.lite) {
            device.triggers = {axis(simulation_page, 0xc5), axis(simulation_page, 0xc4)}; // Brake, accelerator.
        }
        device.handle = handle;
        if (trace) {
            std::printf("[hid] Raw Input gamepad %04lx:%04lx, %u button usages, axes %02x/%02x %02x/%02x, hat %02x\n",
                info.hid.dwVendorId, info.hid.dwProductId, static_cast<unsigned>(device.button_capacity),
                device.sticks[0].usage, device.sticks[1].usage, device.sticks[2].usage, device.sticks[3].usage, device.hat.usage);
            std::fflush(stdout);
        }
        *slot = std::move(device);
    }
};

Backend &backend() noexcept
{
    // Process-wide registration can still receive WM_DESTROY from the game
    // window while static objects in other translation units are torn down.
    // The window frees its device state and Windows owns the final DLL unload.
    static Backend *const state = new Backend;
    return *state;
}

} // namespace

void windows_raw_gamepads_register(HWND window, bool background) noexcept
{
    const DWORD flags = window ? RIDEV_DEVNOTIFY | (background ? RIDEV_INPUTSINK : 0) : RIDEV_REMOVE;
    const RAWINPUTDEVICE registrations[]{{desktop_page, joystick_usage, flags, window}, {desktop_page, gamepad_usage, flags, window}};
    if (!RegisterRawInputDevices(registrations, static_cast<UINT>(std::size(registrations)), sizeof(RAWINPUTDEVICE)) || !window) return;
    try {
        UINT count = 0;
        if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) == UINT(-1)) return;
        std::vector<RAWINPUTDEVICELIST> devices(count);
        const auto listed = GetRawInputDeviceList(devices.data(), &count, sizeof(RAWINPUTDEVICELIST));
        if (listed == UINT(-1) || listed > devices.size()) return;
        auto &state = backend();
        const std::lock_guard lock(state.lock);
        for (UINT i = 0; i < listed; ++i)
            if (devices[i].dwType == RIM_TYPEHID) state.connect(devices[i].hDevice);
    } catch (const std::bad_alloc &) {
        // A device arrival notification or input report can retry discovery.
    }
}

void windows_raw_gamepads_device_change(HANDLE device, bool arrived) noexcept
{
    if (!device) return;
    auto &state = backend();
    const std::lock_guard lock(state.lock);
    try {
        if (arrived) state.connect(device);
        else if (auto *entry = state.find(device)) *entry = {};
    } catch (const std::bad_alloc &) {
        // Leave the device unassigned if its descriptor cannot be allocated.
    }
}

void windows_raw_gamepads_input(HRAWINPUT input) noexcept
{
    constexpr size_t report_offset = offsetof(RAWINPUT, data) + offsetof(RAWHID, bRawData);
    UINT size = 0;
    if (GetRawInputData(input, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) == UINT(-1) || size < report_offset) return;
    try {
        std::vector<std::byte> message(size);
        const auto read = GetRawInputData(input, RID_INPUT, message.data(), &size, sizeof(RAWINPUTHEADER));
        if (read < report_offset || read > message.size()) return;
        const auto &raw = *reinterpret_cast<const RAWINPUT *>(message.data());
        if (raw.header.dwType != RIM_TYPEHID || !raw.header.hDevice) return;
        const auto &hid = raw.data.hid;
        if (!hid.dwSizeHid || hid.dwCount > (read - report_offset) / hid.dwSizeHid) return;
        auto &state = backend();
        const std::lock_guard lock(state.lock);
        auto *device = state.find(raw.header.hDevice);
        if (!device) {
            state.connect(raw.header.hDevice);
            device = state.find(raw.header.hDevice);
        }
        if (!device) return;
        auto *report = reinterpret_cast<char *>(message.data() + report_offset);
        for (UINT i = 0; i < hid.dwCount; ++i, report += hid.dwSizeHid) {
            if (!device->read(state.parser, report, hid.dwSizeHid) || device->received_report) continue;
            device->received_report = true;
            if (state.trace) {
                std::printf("[hid] Raw Input decoded first gamepad report (%lu bytes)\n", hid.dwSizeHid);
                std::fflush(stdout);
            }
        }
    } catch (const std::bad_alloc &) {
        // Keep the previous sample if this report cannot be buffered.
    }
}

void windows_raw_gamepads_neutral(bool remove_devices) noexcept
{
    auto &state = backend();
    const std::lock_guard lock(state.lock);
    for (auto &device : state.devices) {
        if (remove_devices) device = {};
        else device.neutral();
    }
}

RawGamepads windows_raw_gamepads_snapshot() noexcept
{
    auto &state = backend();
    const std::lock_guard lock(state.lock);
    RawGamepads result;
    for (size_t i = 0; i < result.size(); ++i)
        result[i] = {state.devices[i].controls, state.devices[i].handle != nullptr};
    return result;
}
