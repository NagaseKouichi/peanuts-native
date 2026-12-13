#include "hid_input.h"
#include "horizon.h"
#include "nso_module.h"
#include "raw_gamepads.h"

#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <vector>

namespace {

// Horizon's ten Npad slots start at 0x9a00. Each slot starts with the style
// and color information followed by a ring for every controller style.
constexpr size_t npad_start = 0x9a00, slot_stride = 0x5000;
constexpr size_t npad_condition = 0x3e200;
constexpr size_t full_key_ring = 0x28, handheld_ring = 0x378, common_ring = 0x1408;
constexpr size_t device_type_offset = 0x4188;
constexpr uint32_t full_key_style = 1, handheld_style = 2, handheld_id = 0x20;
constexpr uint32_t full_key_device = 1, handheld_device = (1u << 2) | (1u << 3);
constexpr size_t handheld_slot = 8, npad_count = handheld_slot + 1;
constexpr DWORD controller_count = XUSER_MAX_COUNT + RawGamepads{}.size();
constexpr DWORD no_controller = controller_count;
static_assert(controller_count < 32);
constexpr uint64_t ring_capacity = 17;
constexpr uint32_t pad_connected = 1, pad_wired = 2, left_connected = 4, left_wired = 8,
                   right_connected = 16, right_wired = 32;
constexpr unsigned keyboard_keys[] = {'Z', 'X', 'A', 'S', 'C', 'V', 'Q', 'W', 'E', 'R', VK_RETURN,
                                      VK_BACK, VK_LEFT, VK_UP, VK_RIGHT, VK_DOWN, 'J', 'I', 'L', 'K'};
constexpr uint64_t keyboard_npad_buttons = 0xffff;
constexpr unsigned keyboard_stick_start = 16;
std::atomic<uint64_t> keyboard_buttons{0};
std::mutex keyboard_lock;
std::vector<HidInput *> keyboard_readers;

bool trace_latency() noexcept
{
    static const bool enabled = GetEnvironmentVariableW(L"DM_HORIZON_LATENCY_TRACE", nullptr, 0) != 0;
    return enabled;
}

long long input_counter() noexcept
{
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    return counter.QuadPart;
}

struct NpadState {
    uint64_t sampling, buttons;
    int32_t lx, ly, rx, ry;
    uint32_t attributes, reserved;
};

constexpr char handheld_states[] = "_ZN2nn3hid13GetNpadStatesEPNS0_17NpadHandheldStateEiRKj";
constexpr char full_key_states[] = "_ZN2nn3hid13GetNpadStatesEPNS0_16NpadFullKeyStateEiRKj";

template<const char *Name>
int trace_npad_states(NpadState *out, int capacity, const uint32_t *id)
{
    const auto original = reinterpret_cast<int (*)(NpadState *, int, const uint32_t *)>(windows_guest_symbol(Name));
    const int count = original ? original(out, capacity, id) : 0;
    thread_local int previous_count = -1;
    thread_local uint64_t previous_buttons = 0;
    const auto buttons = count > 0 ? out[0].buttons : 0;
    if (count != previous_count || buttons != previous_buttons) {
        previous_count = count;
        previous_buttons = buttons;
        std::printf("[hid] SDK %s id %#x count %d buttons %#llx attributes %#x",
                    Name == handheld_states ? "handheld" : "full key", *id, count,
                    static_cast<unsigned long long>(buttons), count > 0 ? out[0].attributes : 0);
        if (trace_latency()) std::printf(" qpc=%lld", input_counter());
        std::puts("");
        std::fflush(stdout);
    }
    return count;
}
struct Sample { uint64_t sequence; std::array<uint64_t, 5> words; };
struct Ring {
    uint64_t timestamp, capacity, tail, count;
    Sample samples[ring_capacity];
};
static_assert(sizeof(Sample) == 0x30 && sizeof(Ring) == 0x350);

constexpr HidInput::Vibration silent{0, 160, 0, 320};

size_t npad_slot(uint32_t id) noexcept
{
    return id == handheld_id ? handheld_slot : id < handheld_slot ? id : npad_count;
}

void apply_deadzone(SHORT x, SHORT y, int deadzone, int32_t &lx, int32_t &ly) noexcept
{
    const float length = std::sqrt(float(x) * x + float(y) * y);
    if (length <= deadzone) return;
    const float scale = (std::min(length, 32767.f) - deadzone) / (32767 - deadzone) * 32767 / length;
    lx = std::lround(x * scale);
    ly = std::lround(y * scale);
}

NpadState input_state(const XINPUT_GAMEPAD &controller, uint64_t keys) noexcept
{
    NpadState state{};
    constexpr WORD buttons[] = {
        XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y,
        XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB, XINPUT_GAMEPAD_LEFT_SHOULDER,
        XINPUT_GAMEPAD_RIGHT_SHOULDER, 0, 0, XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_BACK,
        XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_DOWN,
    };
    for (size_t i = 0; i < std::size(buttons); ++i)
        if (controller.wButtons & buttons[i]) state.buttons |= uint64_t{1} << i;
    if (controller.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) state.buttons |= 1u << 8;
    if (controller.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) state.buttons |= 1u << 9;
    apply_deadzone(controller.sThumbLX, controller.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE, state.lx, state.ly);
    apply_deadzone(controller.sThumbRX, controller.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE, state.rx, state.ry);
    state.buttons |= keys & keyboard_npad_buttons;
    const unsigned stick = static_cast<unsigned>(keys >> keyboard_stick_start);
    if (stick) {
        const int x = int((stick >> 2) & 1) - int(stick & 1);
        const int y = int((stick >> 1) & 1) - int((stick >> 3) & 1);
        const int amplitude = x && y ? 23170 : 32767;
        state.lx = x * amplitude;
        state.ly = y * amplitude;
    }
    const std::array directions{state.lx < -16384, state.ly > 16384, state.lx > 16384, state.ly < -16384,
                                state.rx < -16384, state.ry > 16384, state.rx > 16384, state.ry < -16384};
    for (size_t i = 0; i < directions.size(); ++i) if (directions[i]) state.buttons |= uint64_t{1} << (16 + i);
    return state;
}

void publish(Ring &ring, NpadState state)
{
    const auto tail = (ring.tail + 1) % ring_capacity;
    state.sampling = ring.samples[ring.tail].words[0] + 1;
    auto &sample = ring.samples[tail];
    // The SDK retries when the slot's sequence is odd or changes while it
    // reads. The payload's sampling number is independent and advances by one.
    std::atomic_ref sequence(sample.sequence);
    sequence.store(state.sampling * 2 - 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    const auto words = std::bit_cast<decltype(sample.words)>(state);
    for (size_t i = 0; i < words.size(); ++i)
        std::atomic_ref(sample.words[i]).store(words[i], std::memory_order_relaxed);
    sequence.store(state.sampling * 2, std::memory_order_release);
    std::atomic_ref(ring.capacity).store(ring_capacity, std::memory_order_relaxed);
    std::atomic_ref(ring.tail).store(tail, std::memory_order_release);
    std::atomic_ref(ring.count).store(std::min(ring.count + 1, ring_capacity - 1), std::memory_order_release);
}

} // namespace

std::span<const HostImport> windows_hid_trace_imports() noexcept
{
    static const std::array imports{
        HostImport{handheld_states, reinterpret_cast<uint64_t>(trace_npad_states<handheld_states>)},
        HostImport{full_key_states, reinterpret_cast<uint64_t>(trace_npad_states<full_key_states>)},
    };
    if (!trace_latency() && !GetEnvironmentVariableW(L"DM_HORIZON_INPUT_TRACE", nullptr, 0)) return {};
    return imports;
}

struct HidInput::State {
    std::mutex lock;
    std::array<std::byte *, 8> pages{};
    HMODULE xinput = nullptr;
    PollController poll = nullptr;
    SetControllerVibration set_vibration = nullptr;
    HANDLE timer = nullptr;
    uint32_t supported_styles = 0;
    uint32_t joy_hold_type = 0;
    uint32_t supported_slots = (1u << npad_count) - 1;
    std::array<uint32_t, npad_count> published_styles{};
    std::array<HANDLE, npad_count> style_events{};
    std::array<DWORD, npad_count> devices;
    std::array<uint64_t, npad_count> last_buttons{};
    bool trace_input = trace_latency() || GetEnvironmentVariableW(L"DM_HORIZON_INPUT_TRACE", nullptr, 0) != 0;
    bool active = false;
    bool docked = false;
    bool vibration_allowed = true;
    struct Controller {
        XINPUT_GAMEPAD controls{};
        std::array<Vibration, 2> motors{silent, silent};
        bool connected = false;
        bool awaiting_reconnect = false;
    };
    std::array<Controller, controller_count> controllers{};

    State(PollController read, SetControllerVibration write) : poll(read), set_vibration(write)
    {
        devices.fill(no_controller);
    }

    ~State()
    {
        if (timer) DeleteTimerQueueTimer(nullptr, timer, INVALID_HANDLE_VALUE);
        for (DWORD index : devices)
            if (index != no_controller) stop_vibration(index);
        for (HANDLE event : style_events)
            if (event) CloseHandle(event);
        if (xinput) FreeLibrary(xinput);
    }

    void publish_condition(std::byte *page) const noexcept
    {
        // The SDK reads the hold orientation directly from NpadCondition.
        auto *condition = page + npad_condition;
        std::atomic_ref(*reinterpret_cast<uint32_t *>(condition + 8)).store(joy_hold_type, std::memory_order_release);
        std::atomic_ref(*reinterpret_cast<uint8_t *>(condition + 12)).store(active, std::memory_order_release);
    }

    void stop_vibration(DWORD index) noexcept
    {
        if (index >= XUSER_MAX_COUNT) return;
        controllers[index].motors = {silent, silent};
        apply_vibration(index);
    }

    void apply_vibration(DWORD index) const noexcept
    {
        if (!set_vibration || index >= XUSER_MAX_COUNT) return;
        const auto &motors = controllers[index].motors;
        const auto speed = [&](size_t field) {
            const auto amplitude = std::max(motors[0][field], motors[1][field]);
            return static_cast<WORD>(std::clamp(amplitude, 0.f, 1.f) * 65535.f);
        };
        XINPUT_VIBRATION value{};
        if (vibration_allowed) value = {speed(0), speed(2)};
        set_vibration(index, &value);
    }

    static void CALLBACK tick(void *context, BOOLEAN) noexcept
    {
        auto &self = *static_cast<State *>(context);
        const std::lock_guard lock(self.lock);
        self.publish_sample();
    }

    bool handheld_active() const noexcept
    {
        return active && !docked && (supported_slots & (1u << handheld_slot)) &&
               (supported_styles & handheld_style);
    }

    bool eligible(size_t slot, bool handheld) const noexcept
    {
        if (slot == handheld_slot) return handheld;
        return active && (slot != 0 || !handheld) && (supported_slots & (1u << slot)) &&
               (supported_styles & full_key_style);
    }

    void publish_sample() noexcept
    {
        const bool use_handheld = handheld_active();
        const auto primary = use_handheld ? handheld_slot : 0;
        const auto previous = devices;
        unsigned assigned = 0;
        const auto sample_controller = [](Controller &controller, bool connected, const XINPUT_GAMEPAD &sample) {
            if (!connected || (sample.wButtons & ~controller.controls.wButtons))
                controller.awaiting_reconnect = false;
            controller.connected = connected;
            controller.controls = sample;
        };
        for (DWORD index = 0; index < XUSER_MAX_COUNT; ++index) {
            XINPUT_STATE sample{};
            const bool connected = active && poll && poll(index, &sample) == ERROR_SUCCESS;
            sample_controller(controllers[index], connected, sample.Gamepad);
        }
        const auto raw = active ? windows_raw_gamepads_snapshot() : RawGamepads{};
        for (size_t i = 0; i < raw.size(); ++i) {
            sample_controller(controllers[XUSER_MAX_COUNT + i], raw[i].connected, raw[i].controls);
        }
        // Keep existing assignments on hot-plug. Fill new slots in player
        // order even if Windows gives the first controller a nonzero index.
        for (size_t slot = 0; slot < devices.size(); ++slot) {
            auto &index = devices[slot];
            if (!eligible(slot, use_handheld) || index == no_controller || !controllers[index].connected) index = no_controller;
            else assigned |= 1u << index;
        }
        const auto assign = [&](size_t slot) {
            if (!eligible(slot, use_handheld) || devices[slot] != no_controller) return;
            for (DWORD index = 0; index < controllers.size(); ++index) {
                if (!controllers[index].connected || controllers[index].awaiting_reconnect ||
                    (assigned & (1u << index))) continue;
                devices[slot] = index;
                assigned |= 1u << index;
                break;
            }
        };
        assign(primary);
        for (size_t slot = 0; slot < handheld_slot; ++slot) assign(slot);
        for (DWORD index : previous)
            if (index != no_controller && !(assigned & (1u << index))) stop_vibration(index);

        const auto keys = keyboard_buttons.load(std::memory_order_acquire);
        for (size_t slot = 0; slot < devices.size(); ++slot) {
            const bool connected = eligible(slot, use_handheld) && (slot == primary || devices[slot] != no_controller);
            const auto style = connected ? (slot == handheld_slot ? handheld_style : full_key_style) : 0;
            publish_slot(slot, style, slot == primary ? keys : 0);
        }
    }

    void publish_slot(size_t slot, uint32_t style, uint64_t keys) noexcept
    {
        NpadState sample{};
        if (style) {
            const auto index = devices[slot];
            sample = input_state(index == no_controller ? XINPUT_GAMEPAD{} : controllers[index].controls, keys);
            sample.attributes = pad_connected | left_connected | right_connected;
            if (slot == handheld_slot) sample.attributes |= pad_wired | left_wired | right_wired;
        }
        const auto old_style = published_styles[slot];
        const auto id = slot == handheld_slot ? handheld_id : static_cast<uint32_t>(slot);
        for (auto *page : pages) {
            if (!page) continue;
            auto *base = page + npad_start + slot * slot_stride;
            if (style || old_style) {
                const auto ring = slot == handheld_slot ? handheld_ring : full_key_ring;
                publish(*reinterpret_cast<Ring *>(base + ring), sample);
                publish(*reinterpret_cast<Ring *>(base + common_ring), sample);
            }
            const auto type = style ? (slot == handheld_slot ? handheld_device : full_key_device) : 0;
            std::atomic_ref(*reinterpret_cast<uint32_t *>(base + device_type_offset)).store(type, std::memory_order_release);
            std::atomic_ref(*reinterpret_cast<uint32_t *>(base)).store(style, std::memory_order_release);
        }
        published_styles[slot] = style;
        if (trace_input && (style != old_style || sample.buttons != last_buttons[slot])) {
            last_buttons[slot] = sample.buttons;
            std::printf("[hid] Npad id %#x style %#x buttons %#llx", id, style,
                        static_cast<unsigned long long>(sample.buttons));
            if (trace_latency()) std::printf(" qpc=%lld", input_counter());
            std::puts("");
            std::fflush(stdout);
        }
        if (style != old_style && style_events[slot]) SetEvent(style_events[slot]);
    }
};

HidInput::HidInput() : HidInput(nullptr, nullptr) {}
HidInput::HidInput(PollController poll, SetControllerVibration vibrate) : state_(std::make_unique<State>(poll, vibrate))
{
    const std::lock_guard lock(keyboard_lock);
    keyboard_readers.push_back(this);
}

HidInput::~HidInput()
{
    const std::lock_guard lock(keyboard_lock);
    std::erase(keyboard_readers, this);
}

void HidInput::publish_keyboard() noexcept
{
    const std::lock_guard lock(state_->lock);
    const auto primary = state_->published_styles[handheld_slot] ? handheld_slot : 0;
    if (const auto style = state_->published_styles[primary])
        state_->publish_slot(primary, style, keyboard_buttons.load(std::memory_order_acquire));
}

void windows_hid_key(unsigned key, bool pressed) noexcept
{
    const auto *mapping = std::ranges::find(keyboard_keys, key);
    if (mapping == std::end(keyboard_keys)) return;
    const uint64_t bit = uint64_t{1} << (mapping - keyboard_keys);
    const auto counter = trace_latency() ? input_counter() : 0;
    const std::lock_guard lock(keyboard_lock);
    const auto previous = pressed ? keyboard_buttons.fetch_or(bit, std::memory_order_release)
                                  : keyboard_buttons.fetch_and(~bit, std::memory_order_release);
    if (pressed == ((previous & bit) != 0)) return;
    if (counter) {
        std::printf("[latency] key=%#x down=%d bit=%#llx qpc=%lld\n", key, pressed,
                    static_cast<unsigned long long>(bit), counter);
        std::fflush(stdout);
    }
    for (auto *input : keyboard_readers) input->publish_keyboard();
}

void windows_hid_clear_keys() noexcept
{
    const std::lock_guard lock(keyboard_lock);
    if (keyboard_buttons.exchange(0, std::memory_order_acq_rel))
        for (auto *input : keyboard_readers) input->publish_keyboard();
}

bool HidInput::map(std::byte *page) noexcept
{
    const std::lock_guard lock(state_->lock);
    auto slot = std::ranges::find(state_->pages, nullptr);
    if (slot == state_->pages.end()) return false;
    if (!state_->timer) {
        if (!state_->poll) {
            state_->xinput = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (state_->xinput) {
                state_->poll = reinterpret_cast<PollController>(GetProcAddress(state_->xinput, "XInputGetState"));
                state_->set_vibration = reinterpret_cast<SetControllerVibration>(GetProcAddress(state_->xinput, "XInputSetState"));
            }
        }
        if (!CreateTimerQueueTimer(&state_->timer, nullptr, State::tick, state_.get(), 0, 16, WT_EXECUTEDEFAULT)) {
            if (state_->xinput) {
                FreeLibrary(state_->xinput);
                state_->xinput = nullptr;
                state_->poll = nullptr;
                state_->set_vibration = nullptr;
            }
            return false;
        }
    }
    *slot = page;
    state_->publish_condition(page);
    state_->publish_sample();
    return true;
}

void HidInput::unmap(const std::byte *page) noexcept
{
    const std::lock_guard lock(state_->lock);
    if (auto slot = std::ranges::find(state_->pages, page); slot != state_->pages.end()) *slot = nullptr;
}

void HidInput::activate(bool enabled) noexcept
{
    const std::lock_guard lock(state_->lock);
    state_->active = enabled;
    for (auto *page : state_->pages)
        if (page) state_->publish_condition(page);
    state_->publish_sample();
}

void HidInput::set_docked(bool docked) noexcept
{
    const std::lock_guard lock(state_->lock);
    state_->docked = docked;
    state_->publish_sample();
}

void HidInput::set_styles(uint32_t styles) noexcept
{
    const std::lock_guard lock(state_->lock);
    state_->supported_styles = styles;
    state_->publish_sample();
}

uint32_t HidInput::styles() const noexcept
{
    const std::lock_guard lock(state_->lock);
    return state_->supported_styles;
}

void HidInput::set_joy_hold_type(uint32_t type) noexcept
{
    const std::lock_guard lock(state_->lock);
    state_->joy_hold_type = type;
    for (auto *page : state_->pages)
        if (page) state_->publish_condition(page);
}

uint32_t HidInput::joy_hold_type() const noexcept
{
    const std::lock_guard lock(state_->lock);
    return state_->joy_hold_type;
}

void HidInput::set_ids(std::span<const uint32_t> ids) noexcept
{
    const std::lock_guard lock(state_->lock);
    state_->supported_slots = 0;
    for (const auto id : ids) {
        const auto slot = npad_slot(id);
        if (slot < npad_count) state_->supported_slots |= 1u << slot;
    }
    state_->publish_sample();
}

bool HidInput::disconnect(uint32_t id) noexcept
{
    const auto slot = npad_slot(id);
    if (slot >= npad_count) return false;
    // The console's attached Joy-Con stay connected on the Handheld npad.
    if (slot == handheld_slot) return true;
    const std::lock_guard lock(state_->lock);
    auto &index = state_->devices[slot];
    if (index != no_controller) {
        state_->controllers[index].awaiting_reconnect = true;
        state_->stop_vibration(index);
        index = no_controller;
        state_->publish_sample();
    }
    return true;
}

bool HidInput::swap_assignments(uint32_t first, uint32_t second) noexcept
{
    const auto a = npad_slot(first), b = npad_slot(second);
    if (a >= npad_count || b >= npad_count) return false;
    const std::lock_guard lock(state_->lock);
    if (a == b) return true;
    const bool handheld = state_->handheld_active();
    if (!state_->eligible(a, handheld) || !state_->eligible(b, handheld)) return false;
    if (state_->devices[a] != state_->devices[b]) {
        std::swap(state_->devices[a], state_->devices[b]);
        state_->publish_sample();
        if (state_->style_events[a]) SetEvent(state_->style_events[a]);
        if (state_->style_events[b]) SetEvent(state_->style_events[b]);
    }
    return true;
}

HANDLE HidInput::style_event(uint32_t id) noexcept
{
    const auto slot = npad_slot(id);
    if (slot >= npad_count) return nullptr;
    const std::lock_guard lock(state_->lock);
    auto &event = state_->style_events[slot];
    if (!event) event = CreateEventW(nullptr, TRUE, state_->published_styles[slot] != 0, nullptr);
    return event;
}

uint32_t HidInput::controller_support(int minimum, int maximum, bool single,
                                      uint32_t &count, uint32_t &selected) const noexcept
{
    constexpr uint32_t canceled = 202u | 3101u << 9;
    const std::lock_guard lock(state_->lock);
    maximum = single ? 1 : std::clamp(maximum, 1, static_cast<int>(handheld_slot));
    minimum = std::clamp(minimum, 1, maximum);
    const auto &styles = state_->published_styles;
    const auto available = std::ranges::count_if(styles, [](uint32_t style) { return style != 0; });
    count = 0;
    selected = UINT32_MAX;
    if (available < minimum) return canceled;

    count = static_cast<uint32_t>(std::min<ptrdiff_t>(available, maximum));
    if (styles[handheld_slot]) selected = handheld_id;
    else {
        const auto first = std::ranges::find_if(styles, [](uint32_t style) { return style != 0; });
        selected = static_cast<uint32_t>(first - styles.begin());
    }
    return 0;
}

bool HidInput::has_vibration(uint32_t id) const noexcept
{
    const auto slot = npad_slot(id);
    if (slot >= npad_count) return false;
    const std::lock_guard lock(state_->lock);
    return state_->set_vibration && state_->devices[slot] < XUSER_MAX_COUNT;
}

void HidInput::permit_vibration(bool permit) noexcept
{
    const std::lock_guard lock(state_->lock);
    state_->vibration_allowed = permit;
    if (!permit) for (DWORD index : state_->devices)
        if (index != no_controller) state_->stop_vibration(index);
}

bool HidInput::vibration_permitted() const noexcept
{
    const std::lock_guard lock(state_->lock);
    return state_->vibration_allowed;
}

void HidInput::vibrate(uint32_t id, size_t side, const Vibration &value) noexcept
{
    const auto slot = npad_slot(id);
    if (slot >= npad_count || side >= 2 || !std::ranges::all_of(value, [](float v) { return std::isfinite(v); })) return;
    const std::lock_guard lock(state_->lock);
    const auto index = state_->devices[slot];
    if (index >= XUSER_MAX_COUNT || !state_->vibration_allowed) return;
    state_->controllers[index].motors[side] = value;
    state_->apply_vibration(index);
}

HidInput::Vibration HidInput::vibration(uint32_t id, size_t side) const noexcept
{
    const auto slot = npad_slot(id);
    if (slot >= npad_count || side >= 2) return silent;
    const std::lock_guard lock(state_->lock);
    const auto index = state_->devices[slot];
    if (index >= XUSER_MAX_COUNT || !state_->vibration_allowed || !state_->set_vibration) return silent;
    return state_->controllers[index].motors[side];
}
