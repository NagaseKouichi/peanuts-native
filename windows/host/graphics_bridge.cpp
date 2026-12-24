#include "graphics_bridge.h"
#include "guest_code.h"
#include "guest_shaders.h"
#include "hid_input.h"
#include "raw_gamepads.h"
#include "horizon.h"
#include "nvn_d3d12.h"
#include "nvn_device_info.h"
extern "C" {
#include "nvn_tex.h"
#include "nvn_deswizzle.h"
}
#include "nvn_obj.h"
#include "nvn_shader_control.h"
#include "nvn_timestamp.h"

#include <windows.h>
#include <nvn.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

// Resource registration can repeatedly reacquire an SRW lock ahead of a
// waiting submitter. Hand off directly to the oldest waiter on contention.
class GraphicsMutex {
    struct Waiter {
        CONDITION_VARIABLE ready = CONDITION_VARIABLE_INIT;
        Waiter *next = nullptr;
        bool granted = false;
        LARGE_INTEGER grant{};
    };
    SRWLOCK guard_ = SRWLOCK_INIT;
    bool held_ = false;
    Waiter *head_ = nullptr, *tail_ = nullptr;
    const bool trace_wait_ = std::getenv("DM_HORIZON_WAIT_WORK") != nullptr;
    LARGE_INTEGER wait_start_{}, wait_grant_{}, wait_end_{};
    const char *site_ = "unknown", *initial_owner_ = "unknown";
public:
    GraphicsMutex() = default;
    GraphicsMutex(const GraphicsMutex &) = delete;
    GraphicsMutex &operator=(const GraphicsMutex &) = delete;

    void lock(const char *site = "unknown") noexcept
    {
        AcquireSRWLockExclusive(&guard_);
        if (held_) {
            Waiter waiter;
            LARGE_INTEGER start{};
            // An earlier waiter may run before us. This site identifies only
            // the owner observed at enqueue, not the entire queue interval.
            const auto *owner = site_;
            if (trace_wait_) QueryPerformanceCounter(&start);
            if (tail_) tail_->next = &waiter;
            else head_ = &waiter;
            tail_ = &waiter;
            while (!waiter.granted)
                SleepConditionVariableSRW(&waiter.ready, &guard_, INFINITE, 0);
            if (trace_wait_) {
                initial_owner_ = owner;
                wait_grant_ = waiter.grant;
                wait_start_ = start;
                QueryPerformanceCounter(&wait_end_);
            }
        } else {
            held_ = true;
        }
        if (trace_wait_) site_ = site;
        ReleaseSRWLockExclusive(&guard_);
    }

    void unlock() noexcept
    {
        AcquireSRWLockExclusive(&guard_);
        const auto start = wait_start_, grant = wait_grant_, end = wait_end_;
        const auto *owner = initial_owner_, *caller = site_;
        wait_start_.QuadPart = 0;
        if (auto *waiter = head_) {
            head_ = waiter->next;
            if (!head_) tail_ = nullptr;
            if (trace_wait_) {
                site_ = "handoff";
                QueryPerformanceCounter(&waiter->grant);
            }
            waiter->granted = true;
            WakeConditionVariable(&waiter->ready);
        } else {
            held_ = false;
        }
        ReleaseSRWLockExclusive(&guard_);
        // Keep log I/O outside both the queue guard and the graphics lock.
        if (start.QuadPart) windows_guest_graphics_wait(start.QuadPart, grant.QuadPart, end.QuadPart, owner, caller);
    }
};
GraphicsMutex graphics_lock;
struct GraphicsGuard {
    explicit GraphicsGuard(const char *site) noexcept { graphics_lock.lock(site); }
    GraphicsGuard(const GraphicsGuard &) = delete;
    GraphicsGuard &operator=(const GraphicsGuard &) = delete;
    ~GraphicsGuard() { graphics_lock.unlock(); }
};
// Recording guest command memory does not touch renderer resources. When
// both locks are needed, take graphics_lock first. Copy the spans under
// recordings_lock. Their bytes are guest command memory, not map storage.
// graphics_lock excludes pool finalization through the entire submission.
// As with recording itself, the guest must not overwrite in-flight commands.
std::mutex recordings_lock;
// Crop and interval updates only change window state. Never take graphics_lock
// while holding window_parameters_lock.
std::mutex window_parameters_lock;
struct RecordedSegment {
    std::span<const std::byte> bytes;
    uint64_t handle, next;
    std::unique_ptr<uint8_t[]> storage{};
    bool readable() const
    {
        return storage || windows_guest_readable(reinterpret_cast<uint64_t>(bytes.data()), bytes.size());
    }
};
std::map<uint64_t, RecordedSegment> recordings;
std::map<uint8_t *, std::unique_ptr<uint8_t[]>> pending_segments;


void erase_recording(uint64_t handle)
{
    for (auto segment = handle; segment;) {
        const auto entry = recordings.find(segment);
        if (entry == recordings.end() || entry->second.handle != handle) break;
        segment = entry->second.next;
        recordings.erase(entry);
    }
}

void erase_recordings_in(uint64_t start, uint64_t end)
{
    for (;;) {
        auto entry = recordings.lower_bound(start);
        if (entry != recordings.begin()) {
            const auto earlier = std::prev(entry);
            if (earlier->second.bytes.size() > start - earlier->first) entry = earlier;
        }
        if (entry == recordings.end() || entry->first >= end) return;
        const auto address = entry->first;
        erase_recording(entry->second.handle);
        recordings.erase(address);
    }
}
struct TextureDescriptor {
    tex_t texture{};
    view_t view{};
};
std::map<uintptr_t, TextureDescriptor> texture_descriptors;
std::map<uintptr_t, samp_par> sampler_descriptors;
constexpr size_t descriptor_size = 32;
GuestShaders shader_cache;

// The launcher starts the host through a separate preparation process.
// Windows can leave foreground permission with the launcher, especially
// after the progress window closes. Ask it for a one-time handoff if needed.
void show_game_window(HWND window)
{
    ShowWindow(window, SW_SHOWNORMAL);
    SetWindowPos(window, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    if (GetForegroundWindow() != window && !SetForegroundWindow(window)) {
        std::printf("[window] activate %lu %llu\n", GetCurrentProcessId(),
                    static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(window)));
        std::fflush(stdout);
    }
}

class GameWindow {
public:
    ~GameWindow() { close(); }

    HWND handle() const noexcept { return window_.load(); }

    void frame_presented(const void *native, const nvn_d3d12::PresentInfo &info) noexcept
    {
        if (!show_fps_ || native != handle()) return;
        const std::lock_guard lock(fps_mutex_);
        fps_info_ = info;
        ++fps_frames_;
        fps_outputs_ += info.outputs;
    }

    void pipeline_creation(bool active) noexcept
    {
        if (active) {
            pipelines_.fetch_add(1);
        } else {
            notice_until_.store(GetTickCount64() + 600);
            pipelines_.fetch_sub(1);
        }
        // The render thread can be inside a driver call without presenting.
        // Coalesce wakeups and let the window thread own all overlay work.
        const auto window = handle();
        if (window && !notice_posted_.exchange(true) && !PostMessageW(window, pipeline_message, 0, 0))
            notice_posted_.store(false);
    }

    HWND open(int width, int height)
    {
        if (worker_) return window_.load();
        const HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!ready) return nullptr;
        Startup start{this, width, height, ready};
        worker_ = CreateThread(nullptr, 0, run, &start, 0, nullptr);
        if (worker_) WaitForSingleObject(ready, INFINITE);
        CloseHandle(ready);
        return window_.load();
    }

    void close()
    {
        if (!worker_) return;
        if (auto handle = window_.load()) PostMessageW(handle, WM_APP, 0, 0);
        WaitForSingleObject(worker_, INFINITE);
        CloseHandle(worker_);
        worker_ = nullptr;
    }

private:
    struct Startup { GameWindow *owner; int width, height; HANDLE ready; };
    static constexpr UINT pipeline_message = WM_APP + 1;
    static constexpr UINT_PTR pipeline_timer = 1;
    static constexpr UINT_PTR fps_timer = 2;
    static constexpr int fps_width = 440;
    static constexpr auto notice_class = L"PeanutsNativePipelineNotice";
    static constexpr auto notice_text = L"Creating graphics pipelines\u2026";
    static constexpr auto fps_class = L"PeanutsNativeFps";

    static bool setting_enabled(const char *name)
    {
        const auto *value = std::getenv(name);
        return value && std::strcmp(value, "1") == 0;
    }

    static LRESULT CALLBACK overlay_dispatch(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
    {
        if (message == WM_NCHITTEST) return HTTRANSPARENT;
        if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        return DefWindowProcW(window, message, wparam, lparam);
    }

    static bool draw_overlay(HWND window, const wchar_t *text, POINT position, SIZE size, UINT dpi)
    {
        const auto screen = GetDC(nullptr);
        if (!screen) return false;
        const auto dc = CreateCompatibleDC(screen);
        const auto bitmap = CreateCompatibleBitmap(screen, size.cx, size.cy);
        bool updated = false;
        if (dc && bitmap) {
            const auto previous_bitmap = SelectObject(dc, bitmap);
            RECT bounds{0, 0, size.cx, size.cy};
            FillRect(dc, &bounds, reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(255, 255, 255));
            const auto font = CreateFontW(-MulDiv(14, dpi, 96), 0, 0, 0, FW_NORMAL,
                                          FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                          CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
            const auto previous_font = font ? SelectObject(dc, font) : nullptr;
            DrawTextW(dc, text, -1, &bounds, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            if (previous_font) SelectObject(dc, previous_font);
            if (font) DeleteObject(font);
            POINT origin{};
            BLENDFUNCTION blend{AC_SRC_OVER, 0, 235, 0};
            updated = UpdateLayeredWindow(window, screen, &position, &size, dc, &origin, 0, &blend, ULW_ALPHA);
            SelectObject(dc, previous_bitmap);
        }
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
        ReleaseDC(nullptr, screen);
        return updated;
    }

    static HWND create_overlay(HWND owner, const wchar_t *name, const wchar_t *text)
    {
        const auto instance = GetModuleHandleW(nullptr);
        WNDCLASSW descriptor{};
        descriptor.lpfnWndProc = overlay_dispatch;
        descriptor.hInstance = instance;
        descriptor.lpszClassName = name;
        if (!RegisterClassW(&descriptor) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return nullptr;
        return CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT,
                               name, text, WS_POPUP, 0, 0, 0, 0, owner, nullptr, instance, nullptr);
    }

    void place_overlay(HWND owner, HWND &overlay, const wchar_t *name, const wchar_t *text,
                       bool visible, int width_dip, bool centered)
    {
        RECT client{};
        if (!visible || GetForegroundWindow() != owner || IsIconic(owner) ||
            !GetClientRect(owner, &client) || client.right <= 0 || client.bottom <= 0) {
            if (overlay && IsWindowVisible(overlay)) ShowWindow(overlay, SW_HIDE);
            return;
        }
        if (!overlay) overlay = create_overlay(owner, name, text);
        if (!overlay) return;
        const auto dpi = GetDpiForWindow(owner);
        const auto margin = MulDiv(16, dpi, 96);
        const auto width = std::min(MulDiv(width_dip, dpi, 96), int(client.right));
        const auto height = MulDiv(32, dpi, 96);
        const auto x = centered ? (client.right - width) / 2 : std::min<LONG>(margin, client.right - width);
        const bool stack = centered && show_fps_ && fps_text_[0] && x < MulDiv(fps_width + 20, dpi, 96);
        POINT position{x, margin + (stack ? height + MulDiv(4, dpi, 96) : 0)};
        ClientToScreen(owner, &position);
        RECT current{};
        GetWindowRect(overlay, &current);
        wchar_t old_text[96]{};
        GetWindowTextW(overlay, old_text, int(std::size(old_text)));
        if (current.right - current.left != width || current.bottom - current.top != height ||
            std::wcscmp(old_text, text) != 0) {
            if (!draw_overlay(overlay, text, position, SIZE{width, height}, dpi)) return;
            SetWindowTextW(overlay, text);
        }
        if (!IsWindowVisible(overlay) || current.left != position.x || current.top != position.y) {
            const DWORD flags = SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSIZE | SWP_SHOWWINDOW;
            SetWindowPos(overlay, HWND_TOP, position.x, position.y, 0, 0, flags);
        }
    }

    void update_notice(HWND owner)
    {
        const bool pending = pipelines_.load() || GetTickCount64() < notice_until_.load();
        if (pending) SetTimer(owner, pipeline_timer, 80, nullptr);
        else KillTimer(owner, pipeline_timer);
        place_overlay(owner, notice_, notice_class, notice_text, pending, 242, true);
    }

    void update_fps(HWND owner)
    {
        place_overlay(owner, fps_, fps_class, fps_text_, fps_text_[0] != L'\0', fps_width, false);
    }

    void sample_fps(HWND owner)
    {
        const auto now = GetTickCount64();
        const auto elapsed = now - fps_sample_time_;
        if (!elapsed) return;
        fps_sample_time_ = now;
        uint64_t frames, outputs;
        nvn_d3d12::PresentInfo info;
        {
            const std::lock_guard lock(fps_mutex_);
            frames = fps_frames_;
            outputs = fps_outputs_;
            fps_outputs_ = 0;
            fps_frames_ = 0;
            info = fps_info_;
        }
        if (!frames && !fps_text_[0]) return;
        using nvn_d3d12::Upscaler;
        const wchar_t *mode = L"OFF";
        switch (info.upscaler) {
        case Upscaler::fsr1: mode = L"FSR1"; break;
        case Upscaler::fsr31: mode = L"FSR3.1"; break;
        case Upscaler::hexagon: mode = L"NPU"; break;
        case Upscaler::sgsr: mode = L"SGSR"; break;
        case Upscaler::sgsr2: mode = L"SGSR2"; break;
        case Upscaler::off: break;
        }
        wchar_t generated[40]{};
        if (info.lsfg) std::swprintf(generated, std::size(generated), L" \u2192 %llu FPS %ls",
                                    static_cast<unsigned long long>((1000 * outputs + elapsed / 2) / elapsed), info.hvx_fg ? L"HVX-FG" : L"LSFG");
        std::swprintf(fps_text_, std::size(fps_text_),
                      L"%llu FPS%ls  |  %ls  |  %u\u00d7%u \u2192 %u\u00d7%u",
                      static_cast<unsigned long long>((1000 * frames + elapsed / 2) / elapsed), generated, mode,
                      info.render_width, info.render_height, info.output_width, info.output_height);
        update_fps(owner);
    }

    static DWORD WINAPI run(void *context)
    {
        const auto [owner, width, height, ready] = *static_cast<const Startup *>(context);
        const auto instance = GetModuleHandleW(nullptr);
        const wchar_t *class_name = L"PeanutsNativeGame";
        WNDCLASSW descriptor{};
        descriptor.lpfnWndProc = dispatch;
        descriptor.hInstance = instance;
        descriptor.lpszClassName = class_name;
        descriptor.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        const bool registered = RegisterClassW(&descriptor) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        DWORD style = WS_OVERLAPPEDWINDOW;
        RECT bounds{0, 0, width, height};
        int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (setting_enabled("DM_WINDOWS_BORDERLESS") &&
            GetMonitorInfoW(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &monitor)) {
            style = WS_POPUP;
            bounds = monitor.rcMonitor;
            x = bounds.left;
            y = bounds.top;
        }
        HWND handle = nullptr;
        if (registered && (style == WS_POPUP || AdjustWindowRect(&bounds, style, FALSE))) {
            handle = CreateWindowExW(0, class_name, L"Peanuts Native", style, x,
                                     y, bounds.right - bounds.left, bounds.bottom - bounds.top,
                                     nullptr, nullptr, instance, owner);
        }
        owner->window_.store(handle);
        SetEvent(ready);
        if (!handle) return 0;
        windows_raw_gamepads_register(handle);
        show_game_window(handle);
        if (owner->show_fps_) {
            owner->fps_sample_time_ = GetTickCount64();
            SetTimer(handle, fps_timer, 500, nullptr);
        }
        owner->update_notice(handle);
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (IsWindow(handle)) DestroyWindow(handle);
        owner->window_.store(nullptr);
        owner->notice_posted_.store(false);
        return 0;
    }

    static LRESULT CALLBACK dispatch(HWND handle, UINT message, WPARAM wparam, LPARAM lparam)
    {
        if (message == WM_NCCREATE) {
            const auto *create = reinterpret_cast<const CREATESTRUCTW *>(lparam);
            SetWindowLongPtrW(handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
            static_cast<GameWindow *>(create->lpCreateParams)->borderless_ = (create->style & WS_POPUP) != 0;
        }
        const auto owner = reinterpret_cast<GameWindow *>(GetWindowLongPtrW(handle, GWLP_USERDATA));
        if (owner && owner->borderless_) {
            // SetCursor affects this window's input queue without changing
            // the ShowCursor counter or confining the pointer to a monitor.
            if (message == WM_SETCURSOR && LOWORD(lparam) == HTCLIENT && GetForegroundWindow() == handle) {
                SetCursor(nullptr);
                return TRUE;
            }
            if (message == WM_SETFOCUS) {
                POINT point{};
                if (GetCursorPos(&point) && WindowFromPoint(point) == handle) SetCursor(nullptr);
            } else if (message == WM_KILLFOCUS || message == WM_DESTROY) {
                SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
            }
        }
        if (owner && message == pipeline_message) {
            owner->notice_posted_.store(false);
            owner->update_notice(handle);
            return 0;
        }
        if (owner && message == WM_TIMER && wparam == pipeline_timer) {
            owner->update_notice(handle);
            return 0;
        }
        if (owner && message == WM_TIMER && wparam == fps_timer) {
            owner->sample_fps(handle);
            return 0;
        }
        if (owner && (message == WM_WINDOWPOSCHANGED || message == WM_ACTIVATE || message == WM_DPICHANGED)) {
            owner->update_notice(handle);
            if (owner->show_fps_) owner->update_fps(handle);
        }
        if (message == WM_KEYDOWN || message == WM_KEYUP)
            windows_hid_key(static_cast<unsigned>(wparam), message == WM_KEYDOWN);
        if (message == WM_INPUT) windows_raw_gamepads_input(reinterpret_cast<HRAWINPUT>(lparam));
        if (message == WM_INPUT_DEVICE_CHANGE)
            windows_raw_gamepads_device_change(reinterpret_cast<HANDLE>(lparam), wparam == GIDC_ARRIVAL);
        if (message == WM_KILLFOCUS || message == WM_DESTROY) {
            windows_hid_clear_keys();
            windows_raw_gamepads_neutral(message == WM_DESTROY);
        }
        if (message == WM_CLOSE) std::_Exit(0);
        if (message == WM_APP) {
            DestroyWindow(handle);
            return 0;
        }
        if (message == WM_DESTROY) {
            if (owner) {
                // Win32 destroys the owned popups with this window.
                owner->notice_ = owner->fps_ = nullptr;
                const std::lock_guard lock(owner->fps_mutex_);
                owner->fps_frames_ = owner->fps_outputs_ = 0;
                owner->fps_info_ = {};
                owner->fps_text_[0] = L'\0';
            }
            windows_raw_gamepads_register(nullptr);
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(handle, message, wparam, lparam);
    }

    std::atomic<HWND> window_ = nullptr;
    bool borderless_ = false;
    std::atomic<unsigned> pipelines_ = 0;
    std::atomic<uint64_t> notice_until_ = 0;
    std::atomic<bool> notice_posted_ = false;
    const bool show_fps_ = setting_enabled("DM_WINDOWS_SHOW_FPS");
    std::mutex fps_mutex_;
    unsigned fps_frames_ = 0, fps_outputs_ = 0;
    nvn_d3d12::PresentInfo fps_info_{};
    uint64_t fps_sample_time_ = 0;
    wchar_t fps_text_[96]{};
    HWND notice_ = nullptr;
    HWND fps_ = nullptr;
    HANDLE worker_ = nullptr;
};

std::byte display_token;
struct DisplayLayer {
    int width = 1280, height = 720;
    nvn_d3d12::PresentCrop crop{};
    GameWindow window;
} display_layer;
// The renderer joins its pipeline workers before the window's state is destroyed.
std::unique_ptr<nvn_d3d12::Replay> renderer;

// While submit_batch holds graphics_lock, the current submission sees a
// stable descriptor table. Capture next-frame registrations by value and
// publish them before releasing graphics_lock. A finalized texture can
// leave its serial here after recording. Only the submitter retires its
// D3D12 resources, under graphics_lock and after draining pending work.
struct SubmissionUpdates {
    struct Target { uint64_t serial; uint32_t width, height; };
    std::vector<Target> targets;
    std::vector<std::pair<uintptr_t, TextureDescriptor>> descriptors;
    std::mutex mutex;
    std::atomic<bool> accepting{false};
    std::condition_variable recorded;
    bool commands_done = false;
    std::array<uint64_t, 64> retirements{};
    size_t retired = 0;

    void finish_recording()
    {
        {
            const std::lock_guard lock(mutex);
            commands_done = true;
        }
        recorded.notify_all();
    }

    bool retire(uint64_t serial)
    {
        std::unique_lock lock(mutex);
        recorded.wait(lock, [this] { return commands_done || !accepting; });
        if (!accepting || retired == retirements.size()) return false;
        retirements[retired++] = serial;
        return true;
    }

    void publish(nvn_d3d12::Replay &replay)
    {
        {
            const std::lock_guard lock(mutex);
            accepting = false;
            commands_done = false;
        }
        // Empty submissions can close without recording any commands.
        recorded.notify_all();
        // Only the submitter accesses the vectors while closed. As with
        // lazy targets, allocation failures surface as submission errors.
        for (const auto &target : targets)
            replay.add_color_target(target.serial, target.width, target.height);
        for (const auto &[address, descriptor] : descriptors)
            texture_descriptors[address] = descriptor;
        // A texture initialized and finalized during the same submit
        // must be removed after its lazy target has been registered.
        for (size_t i = 0; i < retired; ++i)
            replay.remove_color_target(retirements[i]);
        retired = 0;
        targets.clear();
        descriptors.clear();
    }
} submission_updates;

void drain_graphics() noexcept
{
    if (!renderer) return;
    try {
        renderer->drain();
    } catch (const std::exception &error) {
        std::fprintf(stderr, "[RED] Cannot complete NVN submission: %s\n", error.what());
        std::_Exit(42);
    }
}

constexpr uint32_t invalid_display = (1u << 9) | 114u;

void initialize_display() {}

uint32_t open_default_display(void **out)
{
    *out = &display_token;
    return 0;
}

uint32_t create_sized_layer(void **out, const void *display, int width, int height)
{
    if (display != &display_token || width <= 0 || height <= 0 || width > 16384 || height > 16384)
        return invalid_display;
    display_layer.width = width;
    display_layer.height = height;
    {
        const std::lock_guard lock(window_parameters_lock);
        display_layer.crop = {};
    }
    *out = &display_layer;
    return 0;
}

uint32_t create_layer(void **out, const void *display)
{
    const auto *mode = _wgetenv(L"DM_OPMODE");
    return mode && std::wstring_view(mode) == L"1" ? create_sized_layer(out, display, 1920, 1080)
                                                   : create_sized_layer(out, display, 1280, 720);
}

uint32_t create_layer_settings(void **out, const void *display, const int32_t *settings)
{
    return settings ? create_sized_layer(out, display, settings[0], settings[1]) : create_layer(out, display);
}

uint32_t get_native_window(void **out, const void *layer)
{
    if (layer != &display_layer) return invalid_display;
    try {
        *out = display_layer.window.open(display_layer.width, display_layer.height);
        return *out ? 0 : invalid_display;
    } catch (const std::exception &) {
        return invalid_display;
    }
}

uint32_t set_layer_crop(const void *layer, int x, int y, int width, int height)
{
    if (layer != &display_layer) return invalid_display;
    const std::lock_guard lock(window_parameters_lock);
    display_layer.crop = x >= 0 && y >= 0 && width > 0 && height > 0
        ? nvn_d3d12::PresentCrop{x, y, width, height} : nvn_d3d12::PresentCrop{};
    return 0;
}

void destroy_layer(void *layer)
{
    if (layer == &display_layer) display_layer.window.close();
}

void close_display(void *) {}
void finalize_display() { display_layer.window.close(); }

uint32_t get_panel_identifier(void *out)
{
    // The Win32 output is independent of any Switch built-in panel.
    std::memset(out, 0, 0x18);
    return 0;
}

[[noreturn]] void unsupported_nvn(const char *name) noexcept
{
    std::fprintf(stderr, "[RED] Windows D3D12 NVN entry not implemented: %s\n", name);
    windows_guest_location("NVN caller", reinterpret_cast<uint64_t>(__builtin_return_address(0)));
    std::fflush(stderr);
    std::_Exit(42);
}

bool guest_texture(uintptr_t address, void *texture, void *view)
{
    const auto entry = texture_descriptors.find(address);
    if (entry == texture_descriptors.end()) return false;
    *static_cast<tex_t *>(texture) = entry->second.texture;
    *static_cast<view_t *>(view) = entry->second.view;
    return true;
}

bool guest_sampler(uintptr_t address, void *sampler)
{
    const auto entry = sampler_descriptors.find(address);
    if (entry == sampler_descriptors.end()) return false;
    *static_cast<samp_par *>(sampler) = entry->second;
    return true;
}

nvn_d3d12::GraphicsShader translated_shader(const GuestDxil &shader, bool nvn2)
{
    return {shader.code, shader.bindings, shader.constants, shader.vertex_inputs, shader.lower_left_code,
            shader.key, shader.point_code, shader.point_lower_left_code, shader.point_geometry,
            shader.point_coord, shader.vertex_types, nvn2, shader.alpha_test,
            shader.read_only_storage, shader.read_only_storage_alpha, shader.ssbo_align, shader.unit_point_size,
            shader.dimensions_only, shader.projection_row, shader.feedback_tiles,
            shader.gather_code, shader.gather_extents};
}

// Lives only on the boot thread, before the game owns Raw Input.
class PipelineProgress {
    HWND window_ = nullptr;
    HMODULE xinput_ = nullptr;
    decltype(&XInputGetState) state_ = nullptr;
    ULONGLONG refresh_ = 0;
    size_t done_ = 0, total_ = 1, ready_ = 0;
    bool skip_ = false, held_ = true;

    void paint(HWND window)
    {
        PAINTSTRUCT paint{};
        auto dc = BeginPaint(window, &paint);
        RECT area{};
        GetClientRect(window, &area);
        auto fill = [&](RECT r, COLORREF color) {
            SetDCBrushColor(dc, color);
            FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        };
        fill(area, RGB(19, 26, 40));
        SetBkMode(dc, TRANSPARENT);
        auto label = [&](int y, int size, const wchar_t *text, COLORREF color) {
            auto font = CreateFontW(-size, 0, 0, 0, size > 20 ? 600 : 400, 0, 0, 0, DEFAULT_CHARSET,
                                    0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            auto old = SelectObject(dc, font);
            SetTextColor(dc, color);
            RECT rect{0, y, area.right, area.bottom};
            DrawTextW(dc, text, -1, &rect, DT_CENTER | DT_SINGLELINE);
            SelectObject(dc, old);
            DeleteObject(font);
        };
        wchar_t text[128];
        swprintf(text, std::size(text), L"Compiling graphics pipelines   %zu%%", done_ * 100 / total_);
        label(32, 26, text, RGB(245, 248, 255));
        RECT bar{42, 90, area.right - 42, 99};
        fill(bar, RGB(52, 65, 87));
        bar.right = bar.left + LONG((bar.right - bar.left) * done_ / total_);
        fill(bar, RGB(96, 221, 184));
        swprintf(text, std::size(text), L"%zu / %zu checked     %zu ready", done_, total_, ready_);
        label(115, 18, text, RGB(197, 211, 232));
        label(171, 17, L"Press START (+) or Esc to skip", RGB(96, 221, 184));
        EndPaint(window, &paint);
    }

    static LRESULT CALLBACK dispatch(HWND window, UINT msg, WPARAM w, LPARAM l)
    {
        if (msg == WM_NCCREATE)
            SetWindowLongPtrW(window, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams));
        auto *self = reinterpret_cast<PipelineProgress *>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (self && msg == WM_PAINT) { self->paint(window); return 0; }
        if (self && (msg == WM_CLOSE || (msg == WM_KEYDOWN && w == VK_ESCAPE))) {
            self->skip_ = true;
            return 0;
        }
        if (msg == WM_INPUT) windows_raw_gamepads_input(reinterpret_cast<HRAWINPUT>(l));
        if (msg == WM_INPUT_DEVICE_CHANGE)
            windows_raw_gamepads_device_change(reinterpret_cast<HANDLE>(l), w == GIDC_ARRIVAL);
        return DefWindowProcW(window, msg, w, l);
    }

public:
    bool update(size_t done, size_t total, size_t ready)
    {
        const auto now = GetTickCount64();
        if (now < refresh_ && done != total) return true;
        refresh_ = now + 16;
        done_ = done;
        total_ = total;
        ready_ = ready;
        if (!window_) {
            WNDCLASSW wc{};
            wc.lpfnWndProc = dispatch;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = L"PeanutsPipelineProgress";
            wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
            RegisterClassW(&wc);
            window_ = CreateWindowExW(0, wc.lpszClassName, L"Peanuts Native", WS_CAPTION | WS_SYSMENU,
                (GetSystemMetrics(SM_CXSCREEN) - 560) / 2, (GetSystemMetrics(SM_CYSCREEN) - 260) / 2,
                560, 260, nullptr, nullptr, wc.hInstance, this);
            if (!window_) return false;
            windows_raw_gamepads_register(window_);
            xinput_ = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (xinput_) state_ = reinterpret_cast<decltype(state_)>(GetProcAddress(xinput_, "XInputGetState"));
            show_game_window(window_);
        }
        MSG msg{};
        while (PeekMessageW(&msg, window_, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        WORD buttons = 0;
        for (DWORD i = 0; state_ && i < XUSER_MAX_COUNT; ++i) {
            XINPUT_STATE state{};
            if (!state_(i, &state)) buttons |= state.Gamepad.wButtons;
        }
        for (const auto &pad : windows_raw_gamepads_snapshot())
            if (pad.connected) buttons |= pad.controls.wButtons;
        const bool pressed = buttons & XINPUT_GAMEPAD_START;
        if (pressed && !held_ && GetForegroundWindow() == window_) skip_ = true;
        held_ = pressed;
        InvalidateRect(window_, nullptr, FALSE);
        UpdateWindow(window_);
        return !skip_;
    }

    ~PipelineProgress()
    {
        if (window_) {
            windows_raw_gamepads_register(nullptr);
            windows_raw_gamepads_neutral(true);
            DestroyWindow(window_);
        }
        if (xinput_) FreeLibrary(xinput_);
    }
};

thread_local PipelineProgress *boot_progress = nullptr;

void initialize_graphics(void *, uint64_t size) noexcept
{
    const GraphicsGuard lock(__func__);
    if (renderer) return;
    try {
        renderer = std::make_unique<nvn_d3d12::Replay>();
        renderer->set_guest_access({windows_guest_readable, guest_texture, guest_sampler, windows_guest_writable,
            [](uint64_t handle) -> std::span<const std::byte> {
                const std::lock_guard records(recordings_lock);
                const auto entry = recordings.find(handle);
                if (entry == recordings.end() || entry->second.handle != handle ||
                    !entry->second.readable()) return {};
                return entry->second.bytes;
            },
            [](std::string_view key, std::string_view partner, std::string_view suffix, std::string_view stage) {
                return shader_cache.linked_shader(key, partner, suffix, stage);
            },
            [](uint64_t segment, uint64_t next) -> std::span<const std::byte> {
                const std::lock_guard records(recordings_lock);
                const auto source = recordings.find(segment);
                const auto target = recordings.find(next);
                if (source == recordings.end() || target == recordings.end() || source->second.next != next ||
                    source->second.handle != target->second.handle ||
                    !target->second.readable()) return {};
                return target->second.bytes;
            }, windows_linear_unchanged,
            [](std::string_view key, std::string_view stage) {
                const auto &shader = shader_cache.load_key(std::string(key));
                if (shader.stage != stage) throw std::runtime_error("Unexpected pipeline history shader stage");
                return translated_shader(shader, false);
            }, [](bool active) noexcept { display_layer.window.pipeline_creation(active); },
            [] { if (submission_updates.accepting) submission_updates.finish_recording(); },
            [](size_t done, size_t total, size_t ready) {
                return !boot_progress || boot_progress->update(done, total, ready);
            }});
        std::printf("[nvn] Windows D3D12 device ready for guest graphics (%llu-byte guest pool)\n",
                    static_cast<unsigned long long>(size));
        std::fflush(stdout);
    } catch (const std::exception &error) {
        std::fprintf(stderr, "[RED] Cannot initialize guest D3D12 graphics: %s\n", error.what());
        std::_Exit(42);
    }
}

void finalize_graphics() noexcept
{
    const GraphicsGuard lock(__func__);
    drain_graphics();
    {
        const std::lock_guard records(recordings_lock);
        recordings.clear();
        pending_segments.clear();
    }
    texture_descriptors.clear();
    sampler_descriptors.clear();
    renderer.reset();
    shader_cache.clear();
}

void check_graphics() noexcept
{
    const GraphicsGuard lock(__func__);
    if (!renderer) unsupported_nvn("nv::InitCheck before nv::InitializeGraphics");
}

void device_defaults(NVNdeviceBuilder *builder)
{
    std::memset(builder, 0, sizeof(dev_builder_t));
}

void device_flags(NVNdeviceBuilder *builder, int flags)
{
    std::memcpy(builder, &flags, sizeof(flags));
}

struct DeviceState {
    int flags;
    NVNwindowOriginMode origin;
    NVNdepthMode depth;
};
static_assert(sizeof(DeviceState) <= sizeof(NVNdevice));

DeviceState device_state(const NVNdevice *device)
{
    DeviceState state{};
    std::memcpy(&state, device, sizeof(state));
    return state;
}

NVNboolean device_initialize(NVNdevice *device, const NVNdeviceBuilder *builder)
{
    check_graphics();
    DeviceState state{0, NVN_WINDOW_ORIGIN_MODE_LOWER_LEFT, NVN_DEPTH_MODE_NEAR_IS_MINUS_W};
    std::memcpy(&state.flags, builder, sizeof(state.flags));
    std::memcpy(device, &state, sizeof(state));
    return 1;
}

void device_finalize(NVNdevice *device) { std::memset(device, 0, sizeof(DeviceState)); }

void device_finalize_command_handle(NVNdevice *, NVNcommandHandle handle)
{
    const GraphicsGuard lock(__func__);
    // Queue submission has already waited for D3D12 to finish using the list.
    // The game's command memory remains owned by its pool.
    const std::lock_guard records(recordings_lock);
    erase_recording(handle);
}

void device_origin(NVNdevice *device, NVNwindowOriginMode value)
{
    auto state = device_state(device);
    state.origin = value;
    std::memcpy(device, &state, sizeof(state));
    std::printf("[nvn] Window origin %s\n", value == NVN_WINDOW_ORIGIN_MODE_LOWER_LEFT ? "lower left" : "upper left");
    std::fflush(stdout);
}

void device_depth(NVNdevice *device, NVNdepthMode value)
{
    auto state = device_state(device);
    state.depth = value;
    std::memcpy(device, &state, sizeof(state));
}

NVNwindowOriginMode get_origin(const NVNdevice *device) { return device_state(device).origin; }
NVNdepthMode get_depth(const NVNdevice *device) { return device_state(device).depth; }

void device_integer(const NVNdevice *, NVNdeviceInfo item, int *out)
{
    const auto index = static_cast<unsigned>(item);
    if (index == 0x67) *out = 256;
    else if (index == 0x30) *out = 16; // The shader chain supports GPU code through 1.16.
    else if (index < std::size(g_devinfo)) *out = g_devinfo[index];
    else unsupported_nvn("nvnDeviceGetInteger property");
}

// NVN registers values for its compression hardware. D3D12 clears use the
// value in the command directly, with fast clears managed by the driver.
template<class Color>
NVNboolean register_fast_clear_color(NVNdevice *, const Color *, NVNformat) { return 1; }

NVNboolean register_fast_clear_depth(NVNdevice *, float) { return 1; }

uint64_t device_timestamp_ns(const NVNdevice *, const NVNcounterData *data)
{
    return nvn_timestamp_to_ns(data->timestamp);
}

// NVN debug labels name guest objects, which can share D3D12 resources.
// They do not affect command recording or execution.
void set_debug_label(void *, const char *) {}

pool_builder_t &pool_builder(NVNmemoryPoolBuilder *builder)
{
    return *reinterpret_cast<pool_builder_t *>(builder);
}

void pool_defaults(NVNmemoryPoolBuilder *builder)
{
    auto &state = pool_builder(builder);
    auto *device = state.dev;
    state = {};
    state.dev = device;
}

void pool_device(NVNmemoryPoolBuilder *builder, NVNdevice *device) { pool_builder(builder).dev = device; }
void pool_flags(NVNmemoryPoolBuilder *builder, int flags) { pool_builder(builder).flags = flags; }

void pool_storage(NVNmemoryPoolBuilder *builder, void *memory, size_t size)
{
    auto &state = pool_builder(builder);
    state.mem = memory;
    state.size = size;
}

NVNboolean pool_initialize(NVNmemoryPool *pool, const NVNmemoryPoolBuilder *builder)
{
    const auto &source = *reinterpret_cast<const pool_builder_t *>(builder);
    const bool virtual_pool = source.flags & NVN_MEMORY_POOL_FLAGS_VIRTUAL;
    const bool has_expected_storage = virtual_pool ? !source.mem : source.mem != nullptr;
    if (!source.dev || !source.size || !has_expected_storage ||
        (virtual_pool && (source.flags & NVN_MEMORY_POOL_FLAGS_PHYSICAL))) {
        std::fprintf(stderr, "[RED] Unsupported NVN pool storage size 0x%llx flags 0x%x address %p\n",
                     static_cast<unsigned long long>(source.size), source.flags, source.mem);
        return 0;
    }
    *reinterpret_cast<pool_t *>(pool) = {
        MAGIC('P', 'O', 'O', 'L'), source.flags, static_cast<uint8_t *>(source.mem), source.size, nullptr, 0,
    };
    return 1;
}

void pool_finalize(NVNmemoryPool *pool)
{
    const GraphicsGuard lock(__func__);
    drain_graphics();
    auto &state = *reinterpret_cast<pool_t *>(pool);
    if (state.flags & NVN_MEMORY_POOL_FLAGS_VIRTUAL) {
        state = {};
        return;
    }
    const auto base = reinterpret_cast<uintptr_t>(state.mem);
    const auto end = base + state.size;
    {
        const std::lock_guard records(recordings_lock);
        erase_recordings_in(base, end);
    }
    texture_descriptors.erase(texture_descriptors.lower_bound(base), texture_descriptors.lower_bound(end));
    sampler_descriptors.erase(sampler_descriptors.lower_bound(base), sampler_descriptors.lower_bound(end));
    state = {};
}

struct PoolMapping {
    const pool_t *physical;
    int64_t physical_offset, virtual_offset;
    uint64_t size;
    int32_t storage_class, reserved;
};
static_assert(sizeof(PoolMapping) == 0x28);

NVNboolean pool_map_virtual(NVNmemoryPool *pool, int count, const NVNmappingRequest *requests)
{
    const GraphicsGuard lock(__func__);
    auto &state = *reinterpret_cast<pool_t *>(pool);
    if (state.magic != MAGIC('P', 'O', 'O', 'L') || !(state.flags & NVN_MEMORY_POOL_FLAGS_VIRTUAL))
        return 0;
    if (!count) return 1;
    drain_graphics();
    if (count != 1 || !windows_guest_readable(reinterpret_cast<uint64_t>(requests), sizeof(PoolMapping)))
        unsupported_nvn("nvnMemoryPoolMapVirtual requires a single contiguous mapping");
    PoolMapping mapping;
    std::memcpy(&mapping, requests, sizeof(mapping));
    if (mapping.virtual_offset || mapping.size != state.size)
        unsupported_nvn("nvnMemoryPoolMapVirtual partial mapping");
    const auto *physical = mapping.physical;
    if (!physical) unsupported_nvn("nvnMemoryPoolMapVirtual unmapping aliased storage");
    if (!windows_guest_readable(reinterpret_cast<uint64_t>(physical), sizeof(pool_t)) ||
        physical->magic != MAGIC('P', 'O', 'O', 'L') || !(physical->flags & NVN_MEMORY_POOL_FLAGS_PHYSICAL) ||
        !physical->mem || mapping.physical_offset < 0)
        return 0;
    const auto offset = static_cast<uint64_t>(mapping.physical_offset);
    if (offset > physical->size || mapping.size > physical->size - offset) return 0;
    auto *storage = physical->mem + offset;
    if (state.mem && state.mem != storage) unsupported_nvn("nvnMemoryPoolMapVirtual remapping live storage");
    state.mem = storage;
    state.vmode = 1;
    return 1;
}

void *pool_map(const NVNmemoryPool *pool)
{
    const auto &state = *reinterpret_cast<const pool_t *>(pool);
    return state.flags & NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS ? nullptr : state.mem;
}

NVNbufferAddress pool_buffer_address(const NVNmemoryPool *pool)
{
    return reinterpret_cast<NVNbufferAddress>(reinterpret_cast<const pool_t *>(pool)->mem);
}

size_t pool_size(const NVNmemoryPool *pool) { return reinterpret_cast<const pool_t *>(pool)->size; }

NVNmemoryPoolFlags get_pool_flags(const NVNmemoryPool *pool)
{
    if (!pool) {
        std::fputs("[RED] nvnMemoryPoolGetFlags received a null pool\n", stderr);
        windows_guest_location("NVN caller", reinterpret_cast<uint64_t>(__builtin_return_address(0)));
        std::fflush(stderr);
        std::_Exit(42);
    }
    return static_cast<NVNmemoryPoolFlags>(reinterpret_cast<const pool_t *>(pool)->flags);
}

buf_builder_t &buffer_builder(NVNbufferBuilder *builder) { return *reinterpret_cast<buf_builder_t *>(builder); }
const buf_t &buffer_state(const NVNbuffer *buffer) { return *reinterpret_cast<const buf_t *>(buffer); }

void buffer_defaults(NVNbufferBuilder *builder)
{
    auto &state = buffer_builder(builder);
    state = {state.dev, nullptr, 0, 0};
}

void buffer_device(NVNbufferBuilder *builder, NVNdevice *device) { buffer_builder(builder).dev = device; }

void buffer_storage(NVNbufferBuilder *builder, NVNmemoryPool *pool, ptrdiff_t offset, size_t size)
{
    auto &state = buffer_builder(builder);
    state.pool = reinterpret_cast<const pool_t *>(pool);
    state.off = offset;
    state.size = size;
}

NVNboolean buffer_initialize(NVNbuffer *buffer, const NVNbufferBuilder *builder)
{
    const auto &source = *reinterpret_cast<const buf_builder_t *>(builder);
    if (!source.dev || !source.pool || !source.pool->mem || source.pool->magic != MAGIC('P', 'O', 'O', 'L') ||
        source.off < 0 || static_cast<uint64_t>(source.off) > source.pool->size)
        return 0;
    *reinterpret_cast<buf_t *>(buffer) = {MAGIC('B', 'U', 'F', 0), source.pool, {}, source.off, source.size};
    return 1;
}

void buffer_finalize(NVNbuffer *buffer) { *reinterpret_cast<buf_t *>(buffer) = {}; }

NVNbufferAddress buffer_address(const NVNbuffer *buffer)
{
    const auto &state = buffer_state(buffer);
    return reinterpret_cast<NVNbufferAddress>(state.pool->mem + state.off);
}

void *buffer_map(const NVNbuffer *buffer)
{
    const auto &state = buffer_state(buffer);
    if (state.pool->flags & NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS) return nullptr;
    return state.pool->mem + state.off;
}

size_t buffer_size(const NVNbuffer *buffer) { return buffer_state(buffer).size; }
ptrdiff_t buffer_offset(const NVNbuffer *buffer) { return buffer_state(buffer).off; }

NVNmemoryPool *buffer_pool(const NVNbuffer *buffer)
{
    return reinterpret_cast<NVNmemoryPool *>(const_cast<pool_t *>(buffer_state(buffer).pool));
}

template<std::memory_order Order>
void pool_memory_barrier(const NVNmemoryPool *pool, ptrdiff_t offset, size_t size)
{
    const auto &state = *reinterpret_cast<const pool_t *>(pool);
    if (offset < 0 || static_cast<uint64_t>(offset) > state.size || size > state.size - offset)
        unsupported_nvn("NVN mapped pool memory range");
    // Replay stages guest bytes on submit and writes GPU results back before returning.
    std::atomic_thread_fence(Order);
}

template<std::memory_order Order>
void buffer_memory_barrier(const NVNbuffer *buffer, ptrdiff_t offset, size_t size)
{
    const auto &state = buffer_state(buffer);
    if (offset < 0 || static_cast<uint64_t>(offset) > state.size || size > state.size - offset ||
        offset > PTRDIFF_MAX - state.off)
        unsupported_nvn("NVN mapped buffer memory range");
    pool_memory_barrier<Order>(buffer_pool(buffer), state.off + offset, size);
}

samp_builder_t &sampler_builder(NVNsamplerBuilder *builder) { return *reinterpret_cast<samp_builder_t *>(builder); }

void sampler_defaults(NVNsamplerBuilder *builder)
{
    auto &state = sampler_builder(builder);
    state.p = {};
    state.p.minf = NVN_MIN_FILTER_NEAREST_MIPMAP_LINEAR;
    state.p.magf = NVN_MAG_FILTER_LINEAR;
    state.p.ws = state.p.wt = state.p.wr = NVN_WRAP_MODE_REPEAT;
    state.p.cmp_func = NVN_COMPARE_FUNC_LESS;
    state.p.lod_min = -1000.f;
    state.p.lod_max = 1000.f;
    state.p.aniso = 1.f;
}

void sampler_device(NVNsamplerBuilder *builder, NVNdevice *device) { sampler_builder(builder).dev = device; }

void sampler_filter(NVNsamplerBuilder *builder, NVNminFilter min, NVNmagFilter mag)
{
    auto &p = sampler_builder(builder).p;
    p.minf = min;
    p.magf = mag;
}

void sampler_wrap(NVNsamplerBuilder *builder, NVNwrapMode s, NVNwrapMode t, NVNwrapMode r)
{
    auto &p = sampler_builder(builder).p;
    p.ws = s; p.wt = t; p.wr = r;
}

void sampler_lod(NVNsamplerBuilder *builder, float min, float max)
{
    auto &p = sampler_builder(builder).p;
    p.lod_min = min;
    p.lod_max = max;
}

void sampler_compare(NVNsamplerBuilder *builder, NVNcompareMode mode, NVNcompareFunc function)
{
    auto &p = sampler_builder(builder).p;
    p.cmp_mode = mode;
    p.cmp_func = function;
}

template<auto Member, class Value>
void sampler_parameter(NVNsamplerBuilder *builder, Value value)
{
    sampler_builder(builder).p.*Member = value;
}

template<class Value>
void sampler_border(NVNsamplerBuilder *builder, const Value *rgba)
{
    auto &p = sampler_builder(builder).p;
    for (size_t i = 0; i < std::size(p.border); ++i) p.border[i] = static_cast<float>(rgba[i]);
}

NVNboolean sampler_initialize(NVNsampler *sampler, const NVNsamplerBuilder *builder)
{
    const auto &source = *reinterpret_cast<const samp_builder_t *>(builder);
    if (!source.dev) return 0;
    *reinterpret_cast<samp_t *>(sampler) = {MAGIC('S', 'M', 'P', 0), 0, source.p};
    return 1;
}

void sampler_finalize(NVNsampler *sampler) { *reinterpret_cast<samp_t *>(sampler) = {}; }

void sampler_get_filter(const NVNsampler *sampler, NVNminFilter *min, NVNmagFilter *mag)
{
    const auto &state = reinterpret_cast<const samp_t *>(sampler)->p;
    *min = static_cast<NVNminFilter>(state.minf);
    *mag = static_cast<NVNmagFilter>(state.magf);
}

void sampler_get_wrap(const NVNsampler *sampler, NVNwrapMode *s, NVNwrapMode *t, NVNwrapMode *r)
{
    const auto &state = reinterpret_cast<const samp_t *>(sampler)->p;
    *s = static_cast<NVNwrapMode>(state.ws);
    *t = static_cast<NVNwrapMode>(state.wt);
    *r = static_cast<NVNwrapMode>(state.wr);
}

void sampler_get_lod(const NVNsampler *sampler, float *min, float *max)
{
    const auto &state = reinterpret_cast<const samp_t *>(sampler)->p;
    *min = state.lod_min;
    *max = state.lod_max;
}

void sampler_get_compare(const NVNsampler *sampler, NVNcompareMode *mode, NVNcompareFunc *function)
{
    const auto &state = reinterpret_cast<const samp_t *>(sampler)->p;
    *mode = static_cast<NVNcompareMode>(state.cmp_mode);
    *function = static_cast<NVNcompareFunc>(state.cmp_func);
}

void sampler_get_border(const NVNsampler *sampler, float *rgba)
{
    const auto &state = reinterpret_cast<const samp_t *>(sampler)->p;
    std::copy_n(state.border, 4, rgba);
}

NVNsamplerReduction sampler_get_reduction(const NVNsampler *sampler)
{
    return static_cast<NVNsamplerReduction>(reinterpret_cast<const samp_t *>(sampler)->p.reduction);
}

template<auto Member>
float sampler_get_float(const NVNsampler *sampler)
{
    return reinterpret_cast<const samp_t *>(sampler)->p.*Member;
}

template<class Pool>
NVNboolean descriptor_pool_initialize(Pool *object, const NVNmemoryPool *storage, ptrdiff_t offset, int count)
{
    const auto *pool = reinterpret_cast<const pool_t *>(storage);
    if (!pool || pool->magic != MAGIC('P', 'O', 'O', 'L') || offset < 0 || count <= 0 ||
        static_cast<uint64_t>(offset) > pool->size || uint64_t(count) * descriptor_size > pool->size - offset)
        return 0;
    *reinterpret_cast<dpool_t *>(object) = {pool, offset, count};
    return 1;
}

template<class Pool>
void descriptor_pool_finalize(Pool *pool) { *reinterpret_cast<dpool_t *>(pool) = {}; }

template<class Pool>
uintptr_t descriptor_address(const Pool *object, int id)
{
    const auto &state = *reinterpret_cast<const dpool_t *>(object);
    if (!state.pool || id < 0 || id >= state.n) unsupported_nvn("NVN descriptor pool index");
    return reinterpret_cast<uintptr_t>(state.pool->mem) + state.off + id * descriptor_size;
}

void register_sampler(const NVNsamplerPool *pool, int id, const NVNsampler *sampler)
{
    const GraphicsGuard lock(__func__);
    sampler_descriptors[descriptor_address(pool, id)] = reinterpret_cast<const samp_t *>(sampler)->p;
}

void register_sampler_builder(const NVNsamplerPool *pool, int id, const NVNsamplerBuilder *builder)
{
    const GraphicsGuard lock(__func__);
    sampler_descriptors[descriptor_address(pool, id)] = reinterpret_cast<const samp_builder_t *>(builder)->p;
}

void register_texture(const NVNtexturePool *pool, int id, const NVNtexture *texture, const NVNtextureView *view)
{
    if (texture && submission_updates.accepting) {
        const std::lock_guard hold(submission_updates.mutex);
        if (submission_updates.accepting) {
            const TextureDescriptor descriptor{*reinterpret_cast<const tex_t *>(texture),
                                               view ? *reinterpret_cast<const view_t *>(view) : view_t{}};
            submission_updates.descriptors.emplace_back(descriptor_address(pool, id), descriptor);
            return;
        }
    }
    const GraphicsGuard lock(__func__);
    const auto address = descriptor_address(pool, id);
    if (!texture) {
        texture_descriptors.erase(address);
        return;
    }
    auto &descriptor = texture_descriptors[address];
    descriptor.texture = *reinterpret_cast<const tex_t *>(texture);
    static const bool prefetch = std::getenv("DM_D3D12_PREFETCH_ASTC") != nullptr;
    if (prefetch && renderer) {
        try {
            renderer->prefetch_texture(&descriptor.texture);
        } catch (const std::exception &) {
            // Optional staging can fail under memory pressure. Retry on demand.
        }
    }
    descriptor.view = view ? *reinterpret_cast<const view_t *>(view) : view_t{};
}

NVNtextureHandle texture_handle(const NVNdevice *, int texture, int sampler)
{
    return (static_cast<uint32_t>(texture) & 0xfffff) | (uint64_t(static_cast<uint32_t>(sampler)) << 20);
}

NVNimageHandle image_handle(const NVNdevice *, int texture)
{
    return static_cast<NVNimageHandle>(texture);
}

tex_builder_t &texture_builder(NVNtextureBuilder *builder)
{
    return *reinterpret_cast<tex_builder_t *>(builder);
}

void texture_defaults(NVNtextureBuilder *builder)
{
    auto &state = texture_builder(builder);
    auto *device = state.dev;
    state = {};
    state.dev = device;
    state.d.target = NVN_TEXTURE_TARGET_2D;
    state.d.width = state.d.height = state.d.depth = state.d.levels = 1;
}

void texture_device(NVNtextureBuilder *builder, NVNdevice *device) { texture_builder(builder).dev = device; }

template<auto Member, class Value>
void texture_parameter(NVNtextureBuilder *builder, Value value)
{
    texture_builder(builder).d.*Member = value;
}

NVNtextureFlags get_builder_flags(const NVNtextureBuilder *builder)
{
    return static_cast<NVNtextureFlags>(reinterpret_cast<const tex_builder_t *>(builder)->d.flags);
}

void texture_size_3d(NVNtextureBuilder *builder, int width, int height, int depth)
{
    auto &d = texture_builder(builder).d;
    d.width = width;
    d.height = height;
    d.depth = depth;
}

void texture_size_2d(NVNtextureBuilder *builder, int width, int height) { texture_size_3d(builder, width, height, 1); }
void texture_size_1d(NVNtextureBuilder *builder, int width) { texture_size_3d(builder, width, 1, 1); }

void texture_storage(NVNtextureBuilder *builder, NVNmemoryPool *pool, ptrdiff_t offset)
{
    auto &state = texture_builder(builder);
    state.pool = reinterpret_cast<pool_t *>(pool);
    state.off = offset;
}

void texture_packaged_layout(NVNtextureBuilder *builder, const NVNpackagedTextureLayout *layout)
{
    auto &state = texture_builder(builder);
    state.has_layout = layout != nullptr;
    state.d.pkg_block_h = 0;
    if (!layout) return;
    std::memcpy(state.layout, layout->layout, sizeof(state.layout));
    state.d.pkg_block_h = (layout->layout[0] + 1) | (layout->layout[1] << 16);
}

void texture_packaged_data(NVNtextureBuilder *builder, const void *data)
{
    texture_builder(builder).pkg_data = data;
}

void texture_swizzle(NVNtextureBuilder *builder, NVNtextureSwizzle r, NVNtextureSwizzle g,
                     NVNtextureSwizzle b, NVNtextureSwizzle a)
{
    auto &state = texture_builder(builder);
    state.set_swz = true;
    state.swz = r | (g << 3) | (b << 6) | (a << 9);
}

template<class State, class Object>
void get_texture_swizzle(const Object *texture, NVNtextureSwizzle *r, NVNtextureSwizzle *g,
                         NVNtextureSwizzle *b, NVNtextureSwizzle *a)
{
    const auto &state = *reinterpret_cast<const State *>(texture);
    const std::array outputs{r, g, b, a};
    for (unsigned i = 0; i < outputs.size(); ++i)
        if (outputs[i]) *outputs[i] = static_cast<NVNtextureSwizzle>(
            state.set_swz ? (state.swz >> (3 * i)) & 7 : NVN_TEXTURE_SWIZZLE_R + i);
}

void texture_depth_stencil(NVNtextureBuilder *builder, NVNtextureDepthStencilMode mode)
{
    texture_builder(builder).stencil = mode == NVN_TEXTURE_DEPTH_STENCIL_MODE_STENCIL;
}

template<auto Member>
size_t texture_layout_value(const NVNtextureBuilder *builder)
{
    const auto &d = reinterpret_cast<const tex_builder_t *>(builder)->d;
    nvn_texlayout layout{};
    nvn_tex_layout(&d, &layout);
    return layout.*Member;
}

NVNboolean texture_initialize(NVNtexture *texture, const NVNtextureBuilder *builder)
{
    const auto &source = *reinterpret_cast<const tex_builder_t *>(builder);
    constexpr uint32_t texture_magic = MAGIC('T', 'E', 'X', 0);
    if (!source.dev || !source.pool || !source.pool->mem || source.pool->magic != MAGIC('P', 'O', 'O', 'L') ||
        source.off < 0 || source.d.levels > 32 || source.gl_name)
        return 0;
    tex_t state{};
    state.magic = texture_magic;
    state.d = source.d;
    state.pool = source.pool;
    state.off = source.off;
    state.has_layout = source.has_layout;
    state.set_swz = source.set_swz;
    state.stencil = source.stencil;
    state.swz = source.swz;
    std::memcpy(state.layout, source.layout, sizeof(state.layout));
    nvn_tex_layout(&state.d, &state.L);
    const auto offset = static_cast<uint64_t>(source.off);
    if (!state.L.size || offset > source.pool->size || state.L.size > source.pool->size - offset) {
        std::fprintf(stderr, "[RED] NVN texture storage out of bounds: %ux%u format 0x%x, offset 0x%llx, size 0x%llx\n",
                     state.d.width, state.d.height, state.d.format, static_cast<unsigned long long>(offset),
                     static_cast<unsigned long long>(state.L.size));
        return 0;
    }
    state.mem = source.pool->mem + offset;
    if (source.pkg_data) std::memmove(state.mem, source.pkg_data, state.L.size);
    static std::atomic<uint64_t> serial = 1;
    state.serial = serial.fetch_add(1, std::memory_order_relaxed);
    const auto &old = *reinterpret_cast<const tex_t *>(texture);
    const bool color = state.d.format == NVN_FORMAT_RGBA8 && state.d.target == NVN_TEXTURE_TARGET_2D &&
                       state.d.samples <= 1 && state.d.levels == 1 &&
                       (state.d.flags & NVN_TEXTURE_FLAGS_COMPRESSIBLE) && !source.pkg_data;
    if (submission_updates.accepting && old.magic != texture_magic) {
        const std::lock_guard hold(submission_updates.mutex);
        if (submission_updates.accepting) {
            if (color)
                submission_updates.targets.push_back({state.serial, state.d.width, state.d.height});
            std::memcpy(texture, &state, sizeof(state));
            return 1;
        }
    }
    {
        const GraphicsGuard lock(__func__);
        if (!renderer) return 0;
        if (old.magic == texture_magic) renderer->remove_color_target(old.serial);
        if (color) {
            try {
                renderer->add_color_target(state.serial, state.d.width, state.d.height);
            } catch (const std::exception &error) {
                std::fprintf(stderr, "[RED] Cannot create NVN color target: %s\n", error.what());
                return 0;
            }
        }
    }
    std::memcpy(texture, &state, sizeof(state));
    if (state.serial <= 8) {
        std::printf("[nvn] Texture %ux%u format 0x%x flags 0x%x, pool flags 0x%x\n",
                    state.d.width, state.d.height, state.d.format, state.d.flags, state.pool->flags);
        std::fflush(stdout);
    }
    return 1;
}

void texture_finalize(NVNtexture *texture)
{
    auto &state = *reinterpret_cast<tex_t *>(texture);
    if (submission_updates.accepting && state.magic == MAGIC('T', 'E', 'X', 0) &&
        submission_updates.retire(state.serial)) {
        state = {};
        return;
    }
    const GraphicsGuard lock(__func__);
    if (renderer && state.magic == MAGIC('T', 'E', 'X', 0)) renderer->remove_color_target(state.serial);
    state = {};
}

template<auto Member, class Value>
Value get_texture_parameter(const NVNtexture *texture)
{
    return static_cast<Value>(reinterpret_cast<const tex_t *>(texture)->d.*Member);
}

int get_texture_storage_size(const NVNtexture *texture) { return reinterpret_cast<const tex_t *>(texture)->L.size; }
size_t get_texture_zcull_size(const NVNtexture *texture)
{
    return nvn_tex_zcull_size(&reinterpret_cast<const tex_t *>(texture)->d);
}

size_t get_builder_zcull_size(const NVNtextureBuilder *builder)
{
    return nvn_tex_zcull_size(&reinterpret_cast<const tex_builder_t *>(builder)->d);
}

// D3D12 has no NVIDIA page-table storage classes. Texture format and layout
// are tracked by the texture object and alias mappings use CPU addresses.
template<class T>
NVNstorageClass get_storage_class(const T *) { return static_cast<NVNstorageClass>(0); }

NVNtextureAddress get_texture_address(const NVNtexture *texture)
{
    return reinterpret_cast<NVNtextureAddress>(reinterpret_cast<const tex_t *>(texture)->mem);
}

view_t &texture_view(NVNtextureView *view) { return *reinterpret_cast<view_t *>(view); }
void view_defaults(NVNtextureView *view) { texture_view(view) = {}; }

void view_levels(NVNtextureView *view, int base, int count)
{
    auto &state = texture_view(view);
    state.set_levels = true;
    state.base_level = base;
    state.nlevels = count;
}

void view_layers(NVNtextureView *view, int minimum, int count)
{
    auto &state = texture_view(view);
    state.set_layers = true;
    state.min_layer = minimum;
    state.nlayers = count;
}

void view_format(NVNtextureView *view, NVNformat format)
{
    auto &state = texture_view(view);
    state.set_format = true;
    state.format = format;
}

void view_target(NVNtextureView *view, NVNtextureTarget target)
{
    auto &state = texture_view(view);
    state.set_target = true;
    state.target = target;
}

void view_depth_stencil(NVNtextureView *view, NVNtextureDepthStencilMode mode)
{
    auto &state = texture_view(view);
    state.set_dsmode = true;
    state.dsmode = mode;
}

void view_swizzle(NVNtextureView *view, NVNtextureSwizzle r, NVNtextureSwizzle g,
                  NVNtextureSwizzle b, NVNtextureSwizzle a)
{
    auto &state = texture_view(view);
    state.set_swizzle = true;
    state.swz[0] = r; state.swz[1] = g; state.swz[2] = b; state.swz[3] = a;
}

const view_t &texture_view(const NVNtextureView *view) { return *reinterpret_cast<const view_t *>(view); }

struct TexelBlockRegion {
    uint32_t x, y;
    uint64_t bytes, rows;
};

// NVN CPU transfers use complete encoded blocks even when the requested
// extent ends inside a block in the middle of a mip. As in write_region_bl,
// round the extent up independently of the origin, then check storage below.
static bool texel_blocks(const NVNcopyRegion &r, uint32_t width, uint32_t height,
                         int bw, int bh, int bpb, TexelBlockRegion &out)
{
    if (!bpb || !bw || !bh || r.xoffset < 0 || r.yoffset < 0 || r.width <= 0 || r.height <= 0 ||
        r.xoffset % bw || r.yoffset % bh ||
        uint64_t(r.xoffset) + r.width > width || uint64_t(r.yoffset) + r.height > height)
        return false;
    const uint64_t x = uint64_t(r.xoffset / bw) * bpb;
    if (x > UINT32_MAX) return false;
    out = {uint32_t(x), uint32_t(r.yoffset / bh),
           (uint64_t(r.width) + bw - 1) / bw * bpb, (uint64_t(r.height) + bh - 1) / bh};
    return true;
}

template<bool Read>
void transfer_texels(const NVNtexture *texture, const NVNtextureView *view, const NVNcopyRegion *region,
                     std::conditional_t<Read, void *, const void *> data, ptrdiff_t row_stride,
                     ptrdiff_t image_stride, bool host_source = false)
{
    const auto &image = *reinterpret_cast<const tex_t *>(texture);
    const unsigned level = view && texture_view(view).set_levels ? texture_view(view).base_level : 0;
    const unsigned first_layer = view && texture_view(view).set_layers ? texture_view(view).min_layer : 0;
    const auto &r = *region;
    if (!image.mem || !data || level >= image.d.levels || r.xoffset < 0 || r.yoffset < 0 || r.zoffset < 0 ||
        r.width < 0 || r.height < 0 || r.depth < 0 || row_stride < 0 || image_stride < 0)
        unsupported_nvn("NVN texel transfer storage or region");
    if (!r.width || !r.height) return;
    const int depth = std::max(r.depth, 1);

    int bw, bh;
    const auto bpb = nvn_fmt_bpb(image.d.format, &bw, &bh);
    const auto width = std::max(1u, image.d.width >> level), height = std::max(1u, image.d.height >> level);
    TexelBlockRegion blocks{};
    if (!texel_blocks(r, width, height, bw, bh, bpb, blocks)) {
        std::fprintf(stderr, "[RED] NVN %s%s format=%d target=%d flags=%#x level=%u size=%ux%u block=%dx%d bpb=%d offset=%d,%d extent=%dx%d pitch=%lld\n",
                     host_source ? "host " : "", Read ? "read" : "write", int(image.d.format),
                     int(image.d.target), unsigned(image.d.flags), level, width, height, bw, bh, int(bpb),
                     r.xoffset, r.yoffset, r.width, r.height, static_cast<long long>(row_stride));
        unsupported_nvn("NVN texel transfer block region");
    }
    const auto [x, y, bytes, rows] = blocks;
    const auto pitch = row_stride ? uint64_t(row_stride) : bytes;
    if (pitch < bytes || pitch > UINT64_MAX / rows)
        unsupported_nvn("NVN texel transfer row stride");
    const auto slice_size = (rows - 1) * pitch + bytes;
    const auto slice_pitch = image_stride ? uint64_t(image_stride) : pitch * rows;
    if (slice_pitch < slice_size || uint64_t(depth - 1) > (UINT64_MAX - slice_size) / slice_pitch ||
        (!host_source && !(Read ? windows_guest_writable : windows_guest_readable)(
            reinterpret_cast<uint64_t>(data), (depth - 1) * slice_pitch + slice_size)) ||
        !(Read ? windows_guest_readable : windows_guest_writable)(reinterpret_cast<uint64_t>(image.mem), image.L.size))
        unsupported_nvn("NVN texel transfer inaccessible storage");

    const GraphicsGuard lock(__func__);
    drain_graphics();
    if (renderer && renderer->has_color_target(image.serial))
        unsupported_nvn("NVN texel transfer for a D3D12 attachment");
    const bool linear = image.d.flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET);
    const bool volume = image.d.target == NVN_TEXTURE_TARGET_3D;
    // CPU-filled textures can be read before the first GPU upload. Both
    // directions address the same pool bytes, including compressed blocks.
    const auto transfer = [&](uint64_t storage, uint64_t offset, uint64_t count) {
        if (storage > image.L.size || count > image.L.size - storage)
            unsupported_nvn("NVN texel transfer pool offset");
        if constexpr (Read) std::memcpy(static_cast<uint8_t *>(data) + offset, image.mem + storage, count);
        else std::memcpy(image.mem + storage, static_cast<const uint8_t *>(data) + offset, count);
    };
    for (int z = 0; z < depth; ++z) {
        const uint64_t layer = volume ? 0 : uint64_t(first_layer) + r.zoffset + z;
        const uint32_t slice = volume ? uint32_t(uint64_t(r.zoffset) + z) : 0;
        if (layer >= image.L.layers)
            unsupported_nvn("NVN texel transfer array layer");
        if (linear) {
            const auto stride = nvn_tex_linear_stride(&image.d, &image.L, 0);
            if (level || volume || x + bytes > stride || (y + rows - 1) * stride + x + bytes > image.L.layer_size)
                unsupported_nvn("NVN texel transfer linear layout");
            for (uint64_t row = 0; row < rows; ++row)
                transfer(layer * image.L.layer_size + (y + row) * stride + x, z * slice_pitch + row * pitch, bytes);
        } else {
            uint32_t row_bytes, block_rows, slices, block_bytes;
            uint64_t base;
            unsigned tile_height, tile_depth;
            if (nvn_deswizzle_geom(&image.d, level, static_cast<unsigned>(layer), &row_bytes, &block_rows,
                                   &slices, &base, &tile_height, &tile_depth, &block_bytes) ||
                slice >= slices || x + bytes > row_bytes || y + rows > block_rows)
                unsupported_nvn("NVN texel transfer block-linear layout");
            // Whole levels can use the shared GOB walk. Partial regions
            // and volume slices still need the checked byte-offset path.
            if (!volume && !x && !y && bytes == row_bytes && rows == block_rows &&
                base <= image.L.size && image.L.layer_size &&
                uint64_t(layer + 1) <= image.L.size / image.L.layer_size) {
                int result;
                if constexpr (Read)
                    result = nvn_deswizzle(&image.d, level, unsigned(layer), image.mem,
                                           static_cast<uint8_t *>(data) + z * slice_pitch, pitch);
                else
                    result = nvn_swizzle(&image.d, level, unsigned(layer),
                                         static_cast<const uint8_t *>(data) + z * slice_pitch, pitch, image.mem);
                if (result) unsupported_nvn("NVN full level transfer");
                continue;
            }
            const auto storage_row = std::max(row_bytes, nvn_tex_level_gobs(&image.d, level) * 64);
            for (uint32_t row = 0; row < rows; ++row) {
                for (uint32_t offset = 0; offset < bytes;) {
                    const auto column = x + offset;
                    const auto count = std::min<uint64_t>(16 - column % 16, bytes - offset);
                    const auto dst = base + nvn_bl_offset(column, y + row, slice, storage_row, block_rows,
                                                          tile_height, tile_depth);
                    transfer(dst, z * slice_pitch + row * pitch + offset, count);
                    offset += count;
                }
            }
        }
    }
    if (!Read && renderer) renderer->flush_cpu_texture(image.serial);
}

void read_texels_strided(const NVNtexture *texture, const NVNtextureView *view, const NVNcopyRegion *region,
                         void *data, ptrdiff_t row_stride, ptrdiff_t image_stride)
{
    transfer_texels<true>(texture, view, region, data, row_stride, image_stride);
}

void read_texels(const NVNtexture *texture, const NVNtextureView *view, const NVNcopyRegion *region, void *data)
{
    read_texels_strided(texture, view, region, data, 0, 0);
}

void write_texels_strided(const NVNtexture *texture, const NVNtextureView *view, const NVNcopyRegion *region,
                          const void *data, ptrdiff_t row_stride, ptrdiff_t image_stride)
{
    transfer_texels<false>(texture, view, region, data, row_stride, image_stride);
}

void write_texels(const NVNtexture *texture, const NVNtextureView *view, const NVNcopyRegion *region, const void *data)
{
    write_texels_strided(texture, view, region, data, 0, 0);
}

void flush_texels(const NVNtexture *texture, const NVNtextureView *, const NVNcopyRegion *)
{
    const auto &image = *reinterpret_cast<const tex_t *>(texture);
    const GraphicsGuard lock(__func__);
    if (!renderer) return;
    if (renderer->has_color_target(image.serial))
        unsupported_nvn("nvnTextureFlushTexels for a D3D12 attachment");
    renderer->flush_cpu_texture(image.serial);
}

NVNboolean view_get_levels(const NVNtextureView *view, int *base, int *count)
{
    const auto &state = texture_view(view);
    if (base) *base = state.base_level;
    if (count) *count = state.nlevels;
    return state.set_levels;
}

NVNboolean view_get_layers(const NVNtextureView *view, int *minimum, int *count)
{
    const auto &state = texture_view(view);
    if (minimum) *minimum = state.min_layer;
    if (count) *count = state.nlayers;
    return state.set_layers;
}

NVNboolean view_get_format(const NVNtextureView *view, NVNformat *format)
{
    const auto &state = texture_view(view);
    if (format) *format = static_cast<NVNformat>(state.format);
    return state.set_format;
}

NVNboolean view_get_target(const NVNtextureView *view, NVNtextureTarget *target)
{
    const auto &state = texture_view(view);
    if (target) *target = static_cast<NVNtextureTarget>(state.target);
    return state.set_target;
}

NVNboolean view_get_depth_stencil(const NVNtextureView *view, NVNtextureDepthStencilMode *mode)
{
    const auto &state = texture_view(view);
    if (mode) *mode = static_cast<NVNtextureDepthStencilMode>(state.dsmode);
    return state.set_dsmode;
}

NVNboolean view_get_swizzle(const NVNtextureView *view, NVNtextureSwizzle *r, NVNtextureSwizzle *g,
                            NVNtextureSwizzle *b, NVNtextureSwizzle *a)
{
    const auto &state = texture_view(view);
    NVNtextureSwizzle *channels[] = {r, g, b, a};
    for (size_t i = 0; i < std::size(channels); ++i)
        if (channels[i]) *channels[i] = static_cast<NVNtextureSwizzle>(state.swz[i]);
    return state.set_swizzle;
}

ptrdiff_t get_view_offset(const NVNtexture *texture, const NVNtextureView *view)
{
    if (!view) return 0;
    const auto &state = *reinterpret_cast<const view_t *>(view);
    const auto &image = *reinterpret_cast<const tex_t *>(texture);
    const auto mip = state.set_levels ? nvn_tex_level_offset(&image.d, state.base_level) : 0;
    return mip + (state.set_layers ? state.min_layer * image.L.layer_size : 0);
}

struct WindowBuilderState : win_builder_t { int active; };
struct WindowState : win_t { int active; };
static_assert(sizeof(WindowBuilderState) <= sizeof(NVNwindowBuilder));
static_assert(sizeof(WindowState) <= sizeof(NVNwindow));

WindowBuilderState &window_builder(NVNwindowBuilder *builder) { return *reinterpret_cast<WindowBuilderState *>(builder); }
WindowState &nvn_window(NVNwindow *window) { return *reinterpret_cast<WindowState *>(window); }

void window_defaults(NVNwindowBuilder *builder)
{
    auto &state = window_builder(builder);
    auto *device = state.dev;
    state = {};
    state.dev = device;
    state.interval = 1;
}

void window_device(NVNwindowBuilder *builder, NVNdevice *device) { window_builder(builder).dev = device; }
void window_native(NVNwindowBuilder *builder, NVNnativeWindow native) { window_builder(builder).native = native; }
void window_interval(NVNwindowBuilder *builder, int interval) { window_builder(builder).interval = interval; }
void window_active_textures(NVNwindowBuilder *builder, int count) { window_builder(builder).active = count; }

void window_textures(NVNwindowBuilder *builder, int count, NVNtexture *const *textures)
{
    auto &state = window_builder(builder);
    state.ntex = count;
    if (count < 2 || count > static_cast<int>(std::size(state.tex))) return;
    for (int i = 0; i < count; ++i) state.tex[i] = textures[i];
}

NVNboolean window_initialize(NVNwindow *window, const NVNwindowBuilder *builder)
{
    constexpr uint32_t texture_magic = MAGIC('T', 'E', 'X', 0);
    const auto &source = *reinterpret_cast<const WindowBuilderState *>(builder);
    const GraphicsGuard lock(__func__);
    if (!source.dev || !source.native || !renderer || source.ntex < 2 ||
        source.ntex > static_cast<int>(std::size(source.tex)) || source.interval < 0 || source.interval > 4)
        return 0;
    const auto *first = reinterpret_cast<const tex_t *>(source.tex[0]);
    if (!first || first->magic != texture_magic ||
        (first->d.format != NVN_FORMAT_RGBA8 && first->d.format != NVN_FORMAT_RGBA8_SRGB))
        return 0;
    if (source.active && (source.active < 2 || source.active > source.ntex)) return 0;
    WindowState state{};
    state.magic = MAGIC('W', 'I', 'N', 0);
    state.native = source.native;
    state.ntex = source.ntex;
    state.active = source.active ? source.active : source.ntex;
    state.interval = source.interval;
    state.origin_ll = get_origin(source.dev) == NVN_WINDOW_ORIGIN_MODE_LOWER_LEFT;
    for (int i = 0; i < source.ntex; ++i) {
        const auto *image = reinterpret_cast<const tex_t *>(source.tex[i]);
        if (!image || image->magic != texture_magic || image->d.width != first->d.width ||
            image->d.height != first->d.height || image->d.format != first->d.format ||
            image->d.target != NVN_TEXTURE_TARGET_2D || image->d.samples > 1 || image->d.levels != 1)
            return 0;
        state.tex[i] = source.tex[i];
    }
    try {
        // Scanout textures can use NVN_TEXTURE_FLAGS_DISPLAY without COMPRESSIBLE.
        // The window binding establishes their use as render targets.
        for (int i = 0; i < state.ntex; ++i) {
            const auto &image = *reinterpret_cast<const tex_t *>(state.tex[i]);
            if (!renderer->has_color_target(image.serial))
                renderer->add_color_target(image.serial, image.d.width, image.d.height);
        }
        renderer->attach_window(state.native, first->d.width, first->d.height);
        {
            const std::lock_guard parameters(window_parameters_lock);
            nvn_window(window) = state;
        }
        std::printf("[nvn] DXGI swap chain ready for %d game textures (%ux%u, %s origin)\n",
                    state.ntex, first->d.width, first->d.height, state.origin_ll ? "lower-left" : "upper-left");
        std::fflush(stdout);
        return 1;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "[RED] Cannot initialize NVN presentation window: %s\n", error.what());
        return 0;
    }
}

void window_finalize(NVNwindow *window)
{
    auto &state = nvn_window(window);
    const GraphicsGuard lock(__func__);
    drain_graphics();
    const std::lock_guard parameters(window_parameters_lock);
    if (renderer && state.magic == MAGIC('W', 'I', 'N', 0)) renderer->detach_window();
    state = {};
}

int get_present_interval(const NVNwindow *window)
{
    const std::lock_guard lock(window_parameters_lock);
    return reinterpret_cast<const WindowState *>(window)->interval;
}

void set_present_interval(NVNwindow *window, int interval)
{
    if (interval < 0 || interval > 4) unsupported_nvn("NVN present interval outside 0–4");
    const std::lock_guard lock(window_parameters_lock);
    nvn_window(window).interval = interval;
}

void set_active_textures(NVNwindow *window, int count)
{
    const GraphicsGuard lock(__func__);
    auto &state = nvn_window(window);
    if (count < 2 || count > state.ntex) unsupported_nvn("NVN window active texture count");
    state.active = count;
    state.next %= count;
}

void set_window_crop(NVNwindow *window, int x, int y, int width, int height)
{
    const std::lock_guard lock(window_parameters_lock);
    auto &state = nvn_window(window);
    state.crop[0] = x;
    state.crop[1] = y;
    state.crop[2] = width;
    state.crop[3] = height;
}

void get_window_crop(const NVNwindow *window, NVNrectangle *rectangle)
{
    const GraphicsGuard lock(__func__);
    const std::lock_guard parameters(window_parameters_lock);
    const auto &state = *reinterpret_cast<const WindowState *>(window);
    *rectangle = {state.crop[0], state.crop[1], state.crop[2], state.crop[3]};
    if (!rectangle->width && !rectangle->height && state.ntex && state.tex[0]) {
        const auto &texture = *reinterpret_cast<const tex_t *>(state.tex[0]);
        *rectangle = {0, 0, static_cast<int>(texture.d.width), static_cast<int>(texture.d.height)};
    }
}

int get_active_textures(const NVNwindow *window)
{
    const GraphicsGuard lock(__func__);
    return reinterpret_cast<const WindowState *>(window)->active;
}

NVNqueueAcquireTextureResult queue_acquire_texture(NVNqueue *, NVNwindow *window, int *index)
{
    const GraphicsGuard lock(__func__);
    auto &state = nvn_window(window);
    if (!renderer || state.magic != MAGIC('W', 'I', 'N', 0)) return NVN_QUEUE_ACQUIRE_TEXTURE_RESULT_NATIVE_ERROR;
    *index = state.next;
    state.next = (state.next + 1) % state.active;
    return NVN_QUEUE_ACQUIRE_TEXTURE_RESULT_SUCCESS;
}

void capture_presented_frame(const tex_t &texture, uint64_t frame, bool lower_left)
{
    const auto *path = _wgetenv(L"DM_HORIZON_SCREENSHOT");
    if (!path || !*path) return;
    const auto *requested = _wgetenv(L"DM_HORIZON_SCREENSHOT_FRAME");
    if (!requested || !*requested) requested = L"120";
    const bool numbered = std::wcschr(requested, L',') != nullptr;
    while (true) {
        wchar_t *end = nullptr;
        const auto capture = std::wcstoull(requested, &end, 10);
        if (end == requested) return;
        if (frame == capture) break;
        if (*end != L',') return;
        requested = end + 1;
    }
    std::wstring filename(path);
    if (numbered) {
        const auto suffix = filename.size() >= 4 && filename.ends_with(L".bmp") ? filename.size() - 4 : filename.size();
        filename.replace(suffix, std::wstring::npos, L"." + std::to_wstring(frame) + L".bmp");
    }
    auto pixels = renderer->read_color_target(texture.serial);
    if (lower_left) {
        const size_t row = size_t(texture.d.width) * 4;
        for (unsigned y = 0; y < texture.d.height / 2; ++y) {
            const auto top = pixels.begin() + y * row;
            const auto bottom = pixels.begin() + (texture.d.height - 1 - y) * row;
            std::swap_ranges(top, top + row, bottom);
        }
    }
    for (size_t i = 0; i < pixels.size(); i += 4) std::swap(pixels[i], pixels[i + 2]);
    BITMAPINFOHEADER image{};
    image.biSize = sizeof(image);
    image.biWidth = static_cast<LONG>(texture.d.width);
    image.biHeight = -static_cast<LONG>(texture.d.height);
    image.biPlanes = 1;
    image.biBitCount = 32;
    image.biCompression = BI_RGB;
    image.biSizeImage = static_cast<DWORD>(pixels.size());
    BITMAPFILEHEADER header{};
    header.bfType = 0x4d42;
    header.bfOffBits = sizeof(header) + sizeof(image);
    header.bfSize = header.bfOffBits + image.biSizeImage;
    auto *file = _wfopen(filename.c_str(), L"wb");
    if (!file) throw std::runtime_error("Cannot open NVN screenshot file");
    const bool written = std::fwrite(&header, sizeof(header), 1, file) == 1 &&
        std::fwrite(&image, sizeof(image), 1, file) == 1 &&
        std::fwrite(pixels.data(), pixels.size(), 1, file) == 1;
    if (std::fclose(file) != 0 || !written) throw std::runtime_error("Cannot write NVN screenshot");
    std::printf("[nvn] Captured guest NVN frame %llu\n", static_cast<unsigned long long>(frame));
    std::fflush(stdout);
}

void queue_present_texture(NVNqueue *, NVNwindow *window, int index)
{
    const GraphicsGuard lock(__func__);
    const std::lock_guard parameters(window_parameters_lock);
    auto &state = nvn_window(window);
    if (!renderer || state.magic != MAGIC('W', 'I', 'N', 0) || index < 0 || index >= state.ntex)
        unsupported_nvn("nvnQueuePresentTexture with invalid window or texture index");
    try {
        const auto &texture = *reinterpret_cast<const tex_t *>(state.tex[index]);
        auto crop = nvn_d3d12::PresentCrop{state.crop[0], state.crop[1], state.crop[2], state.crop[3]};
        if (!crop.width && !crop.height && state.native == display_layer.window.handle()) {
            const auto &layer = display_layer.crop;
            // Both crop APIs name the source texture rectangle. The
            // presentation blit applies the lower-left origin to that rectangle.
            if (layer.width && int64_t(layer.x) + layer.width <= texture.d.width &&
                int64_t(layer.y) + layer.height <= texture.d.height)
                crop = layer;
        }
        const auto info = renderer->present(texture.serial, windows_guest_present_interval(state.interval),
                                            state.origin_ll != 0, crop);
        display_layer.window.frame_presented(state.native, info);
        windows_guest_frame_timing();
        if (state.presents++ == 0) {
            std::puts("[nvn] Presented first guest NVN frame");
            std::fflush(stdout);
        }
        if (state.presents % 120 == 0 && std::getenv("DM_HORIZON_FRAME_TRACE")) {
            std::printf("[nvn] Guest presents %llu\n", static_cast<unsigned long long>(state.presents));
            std::fflush(stdout);
        }
    } catch (const std::exception &error) {
        std::fprintf(stderr, "[RED] Cannot present guest NVN texture: %s\n", error.what());
        std::_Exit(42);
    }
    try {
        capture_presented_frame(*reinterpret_cast<const tex_t *>(state.tex[index]), state.presents, state.origin_ll != 0);
    } catch (const std::exception &error) {
        std::fprintf(stderr, "[RED] Cannot capture guest NVN frame: %s\n", error.what());
    }
}

queue_builder_t &queue_builder(NVNqueueBuilder *builder) { return *reinterpret_cast<queue_builder_t *>(builder); }

void queue_defaults(NVNqueueBuilder *builder)
{
    auto &state = queue_builder(builder);
    state = {state.dev, 0, 65536, 262144, 16384, 4096, nullptr, 0};
}

template<auto Member, class Value>
void queue_parameter(NVNqueueBuilder *builder, Value value)
{
    queue_builder(builder).*Member = value;
}

size_t queue_memory_size(const NVNqueueBuilder *builder)
{
    const auto &state = *reinterpret_cast<const queue_builder_t *>(builder);
    size_t size = 4095;
    for (const size_t part : {state.cmd_sz, state.comp_sz, state.ctl_sz}) {
        if (part > SIZE_MAX - size) return 0;
        size += part;
    }
    return size & ~size_t{4095};
}

void queue_memory(NVNqueueBuilder *builder, void *memory, size_t size)
{
    auto &state = queue_builder(builder);
    state.mem = memory;
    state.mem_sz = size;
}

NVNboolean queue_initialize(NVNqueue *queue, const NVNqueueBuilder *builder)
{
    const auto &source = *reinterpret_cast<const queue_builder_t *>(builder);
    const auto size = queue_memory_size(builder);
    const GraphicsGuard lock(__func__);
    if (!renderer || !source.dev || !size || (source.mem && source.mem_sz < size)) return 0;
    static uint64_t serial = 1;
    *reinterpret_cast<queue_t *>(queue) = {
        MAGIC('Q', 'U', 'E', 'U'), source.dev, 0,
        get_origin(source.dev) == NVN_WINDOW_ORIGIN_MODE_LOWER_LEFT, serial++,
    };
    return 1;
}

void queue_finalize(NVNqueue *queue)
{
    const GraphicsGuard lock(__func__);
    drain_graphics();
    if (renderer) renderer->forget_queue(reinterpret_cast<uintptr_t>(queue));
    *reinterpret_cast<queue_t *>(queue) = {};
}

NVNqueueGetErrorResult queue_error(NVNqueue *, NVNqueueErrorInfo *info)
{
    // A failed D3D12 submission terminates the invocation at the failing call.
    if (info) *info = {};
    return NVN_QUEUE_GET_ERROR_RESULT_GPU_NO_ERROR;
}

void queue_finish(NVNqueue *)
{
    const GraphicsGuard lock(__func__);
    drain_graphics();
}

// At this point the D3D12 command lists have already been submitted.
void queue_flush(NVNqueue *) {}

constexpr uint32_t sync_magic = MAGIC('S', 'Y', 'N', 'C');
constexpr uint32_t event_magic = MAGIC('E', 'V', 'N', 'T');

void event_defaults(NVNeventBuilder *builder) { *reinterpret_cast<ev_builder_t *>(builder) = {}; }

void event_storage(NVNeventBuilder *builder, const NVNmemoryPool *pool, int64_t offset)
{
    *reinterpret_cast<ev_builder_t *>(builder) = {reinterpret_cast<const pool_t *>(pool), offset};
}

NVNboolean event_initialize(NVNevent *event, const NVNeventBuilder *builder)
{
    const auto [pool, offset] = *reinterpret_cast<const ev_builder_t *>(builder);
    if (!pool || pool->magic != MAGIC('P', 'O', 'O', 'L') || !pool->mem || offset < 0 ||
        pool->size < 4 || uint64_t(offset) > pool->size - 4 ||
        reinterpret_cast<uintptr_t>(pool->mem + offset) % std::atomic_ref<uint32_t>::required_alignment)
        return 0;
    *reinterpret_cast<ev_t *>(event) = {event_magic, reinterpret_cast<uint32_t *>(pool->mem + offset), pool, offset};
    return 1;
}

const NVNmemoryPool *event_pool(const NVNevent *event)
{
    return reinterpret_cast<const NVNmemoryPool *>(reinterpret_cast<const ev_t *>(event)->pool);
}
int64_t event_offset(const NVNevent *event) { return reinterpret_cast<const ev_t *>(event)->off; }

void event_finalize(NVNevent *event) { *reinterpret_cast<ev_t *>(event) = {}; }

uint32_t *event_word(const NVNevent *event)
{
    const auto &state = *reinterpret_cast<const ev_t *>(event);
    if (state.magic != event_magic) unsupported_nvn("Invalid NVN event");
    return const_cast<uint32_t *>(state.val);
}

uint32_t event_value(const NVNevent *event)
{
    return std::atomic_ref(*event_word(event)).load(std::memory_order_acquire);
}

void event_signal(NVNevent *event, NVNeventSignalMode mode, uint32_t value)
{
    const std::atomic_ref word(*event_word(event));
    if (mode == NVN_EVENT_SIGNAL_MODE_ADD) word.fetch_add(value, std::memory_order_release);
    else if (mode == NVN_EVENT_SIGNAL_MODE_WRITE) word.store(value, std::memory_order_release);
    else unsupported_nvn("Invalid NVN event signal mode");
}

NVNboolean sync_initialize(NVNsync *sync, NVNdevice *device)
{
    if (!device) return 0;
    *reinterpret_cast<sync_t *>(sync) = {sync_magic, 0, 0};
    return 1;
}

void sync_finalize(NVNsync *sync) { *reinterpret_cast<sync_t *>(sync) = {}; }

void queue_fence_sync(NVNqueue *queue, NVNsync *sync, NVNsyncCondition, int)
{
    const GraphicsGuard lock(__func__);
    auto &state = *reinterpret_cast<sync_t *>(sync);
    if (state.magic != sync_magic) unsupported_nvn("nvnQueueFenceSync with invalid sync");
    state.fence = renderer ? renderer->pending_fence(reinterpret_cast<uintptr_t>(queue)) : 0;
    state.fenced = 1;
}

NVNsyncWaitResult sync_wait(const NVNsync *sync, uint64_t timeout)
{
    const GraphicsGuard lock(__func__);
    const auto &state = *reinterpret_cast<const sync_t *>(sync);
    if (state.magic != sync_magic) return NVN_SYNC_WAIT_RESULT_FAILED;
    if (!renderer || !state.fence) return NVN_SYNC_WAIT_RESULT_ALREADY_SIGNALED;
    try {
        switch (renderer->wait_fence(state.fence, timeout)) {
        case nvn_d3d12::Replay::FenceWait::signaled: return NVN_SYNC_WAIT_RESULT_ALREADY_SIGNALED;
        case nvn_d3d12::Replay::FenceWait::waited: return NVN_SYNC_WAIT_RESULT_CONDITION_SATISFIED;
        case nvn_d3d12::Replay::FenceWait::timeout: return NVN_SYNC_WAIT_RESULT_TIMEOUT_EXPIRED;
        }
    } catch (const std::exception &error) {
        std::fprintf(stderr, "[RED] Cannot wait for NVN sync: %s\n", error.what());
        std::_Exit(42);
    }
    return NVN_SYNC_WAIT_RESULT_FAILED;
}

NVNboolean queue_wait_sync(NVNqueue *, const NVNsync *sync)
{
    return sync_wait(sync, UINT64_MAX) != NVN_SYNC_WAIT_RESULT_FAILED;
}

NVNwindowAcquireTextureResult window_acquire_texture(NVNwindow *window, NVNsync *sync, int *index)
{
    if (queue_acquire_texture(nullptr, window, index) != NVN_QUEUE_ACQUIRE_TEXTURE_RESULT_SUCCESS)
        return NVN_WINDOW_ACQUIRE_TEXTURE_RESULT_NATIVE_ERROR;
    queue_fence_sync(nullptr, sync, NVN_SYNC_CONDITION_ALL_GPU_COMMANDS_COMPLETE, 0);
    return NVN_WINDOW_ACQUIRE_TEXTURE_RESULT_SUCCESS;
}

NVNboolean program_initialize(NVNprogram *program, NVNdevice *device)
{
    if (!device) return 0;
    auto &state = *reinterpret_cast<prog_t *>(program);
    state = {};
    state.magic = MAGIC('P', 'R', 'O', 'G');
    return 1;
}

void program_finalize(NVNprogram *program)
{
    const GraphicsGuard lock(__func__);
    auto &state = *reinterpret_cast<prog_t *>(program);
    if (renderer && state.magic == MAGIC('P', 'R', 'O', 'G')) renderer->remove_guest_graphics(state.serial);
    state = {};
}

NVNboolean program_shaders(NVNprogram *program, int count, const NVNshaderData *source)
{
    const GraphicsGuard lock(__func__);
    auto &state = *reinterpret_cast<prog_t *>(program);
    if (!renderer || state.magic != MAGIC('P', 'R', 'O', 'G') || count < 0 || count > static_cast<int>(std::size(state.sd)) ||
        (count && !source))
        return 0;
    try {
        nvn_d3d12::GraphicsShader vertex{}, fragment{}, compute{};
        for (int i = 0; i < count; ++i) {
            const auto &shader = shader_cache.load(source[i]);
            const auto translated = translated_shader(shader,
                nvn2_ctl(static_cast<const uint8_t *>(source[i].control)) != 0);
            if (shader.stage == "vs") vertex = translated;
            if (shader.stage == "ps") fragment = translated;
            if (shader.stage == "cs") compute = translated;
        }
        static uint64_t serial = 1;
        renderer->add_guest_graphics(serial, vertex, fragment, compute);
        renderer->remove_guest_graphics(state.serial);
        state.serial = serial++;
        state.nstage = count;
        if (count) std::memcpy(state.sd, source, count * sizeof(*source));
        return 1;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "[RED] Cannot resolve guest NVN program: %s\n", error.what());
        if (std::getenv("DM_HORIZON_WATCH")) {
            std::fputs("[nvn] Program shader keys:", stderr);
            for (int i = 0; i < count; ++i) {
                try {
                    std::fprintf(stderr, " %s", GuestShaders::identify(source[i]).c_str());
                } catch (const std::exception &) {
                    std::fputs(" unreadable", stderr);
                }
            }
            std::fputc('\n', stderr);
        }
        return 0;
    }
}

struct ShaderDataExt { NVNshaderData shader; uint64_t extension; };

NVNboolean program_shaders_ext(NVNprogram *program, int count, const ShaderDataExt *source)
{
    std::array<NVNshaderData, 6> shaders{};
    if (count < 0 || count > static_cast<int>(shaders.size()) || (count && !source)) return 0;
    for (int i = 0; i < count; ++i) shaders[i] = source[i].shader;
    return program_shaders(program, count, shaders.data());
}

constexpr uint32_t command_magic = MAGIC('C', 'M', 'D', 'B');
struct CommandState : cmd_t {
    uint8_t *segment = nullptr;
    bool memory_callback_enabled = true;
    bool borrowed = false;
};
static_assert(sizeof(CommandState) <= sizeof(NVNcommandBuffer));
CommandState &commands(NVNcommandBuffer *command) { return *reinterpret_cast<CommandState *>(command); }
const CommandState &commands(const NVNcommandBuffer *command)
{
    return *reinterpret_cast<const CommandState *>(command);
}

NVNboolean command_initialize(NVNcommandBuffer *command, NVNdevice *device)
{
    if (!device) return 0;
    auto &state = commands(command);
    state = {};
    state.magic = command_magic;
    state.dev = device;
    return 1;
}

void command_finalize(NVNcommandBuffer *command)
{
    auto &state = commands(command);
    if (state.recording) {
        const std::lock_guard lock(recordings_lock);
        if (state.borrowed) pending_segments.erase(state.segment);
        if (state.begin) erase_recording(reinterpret_cast<uint64_t>(state.begin));
    }
    state = {};
}

void command_callback(NVNcommandBuffer *command, PFNNVNCOMMANDBUFFERMEMORYCALLBACKPROC callback)
{
    commands(command).cb = callback;
}

void command_callback_data(NVNcommandBuffer *command, void *data) { commands(command).cb_data = data; }

void command_memory_callback_enabled(NVNcommandBuffer *command, NVNboolean enabled)
{
    commands(command).memory_callback_enabled = enabled != 0;
}

// As in the other hosts, point-sprite draws use the active vertex shader's exported size.
void command_point_size(NVNcommandBuffer *, float) {}

void register_command_segment(const CommandState &state, const uint8_t *next)
{
    const auto start = reinterpret_cast<uint64_t>(state.segment);
    const auto end = reinterpret_cast<uint64_t>(state.cur);
    const auto handle = reinterpret_cast<uint64_t>(state.begin);
    const std::lock_guard lock(recordings_lock);
    erase_recordings_in(start, end);
    std::unique_ptr<uint8_t[]> storage;
    if (state.borrowed) {
        auto entry = pending_segments.extract(state.segment);
        if (entry.empty()) unsupported_nvn("Invalid borrowed command memory");
        storage = std::move(entry.mapped());
    }
    recordings.emplace(start, RecordedSegment{
        {reinterpret_cast<const std::byte *>(state.segment), end - start}, handle,
        reinterpret_cast<uint64_t>(next), std::move(storage),
    });
}

void switch_segment(CommandState &state, uint8_t *next, size_t size, bool borrowed)
{
    if (state.recording == 1) {
        const op_hdr jump{OP_JUMP, sizeof(op_hdr) + sizeof(uint64_t)};
        if (state.end - state.cur < jump.size) unsupported_nvn("NVN command segment has no space for a jump");
        std::memcpy(state.cur, &jump, sizeof(jump));
        std::memcpy(state.cur + sizeof(jump), &next, sizeof(next));
        state.cur += jump.size;
        state.used += jump.size;
        register_command_segment(state, next);
        state.segment = next;
    }
    state.cur = next;
    state.end = next + size;
    state.borrowed = borrowed;
    if (!borrowed) state.used = 0;
    // Publish a single snapshot for other threads querying capacity during recording.
    std::atomic_ref(state.mem_size).store(state.used + size, std::memory_order_relaxed);
}

void command_memory(NVNcommandBuffer *command, const NVNmemoryPool *pool, ptrdiff_t offset, size_t size)
{
    auto &state = commands(command);
    const auto *source = reinterpret_cast<const pool_t *>(pool);
    if (!source || !source->mem || source->magic != MAGIC('P', 'O', 'O', 'L') || offset < 0 ||
        static_cast<uint64_t>(offset) > source->size || offset % alignof(uint64_t)) {
        if (source && windows_guest_readable(reinterpret_cast<uint64_t>(source), sizeof(*source)))
            std::fprintf(stderr, "[nvn] Invalid command memory grant: pool %p magic %#x backing %p capacity %zu offset %lld size %zu recording %u\n",
                         static_cast<const void *>(pool), source->magic, static_cast<void *>(source->mem),
                         source->size, static_cast<long long>(offset), size, state.recording);
        else
            std::fprintf(stderr, "[nvn] Invalid command memory grant: pool %p offset %lld size %zu recording %u\n",
                         static_cast<const void *>(pool), static_cast<long long>(offset), size, state.recording);
        unsupported_nvn("nvnCommandBufferAddCommandMemory with invalid storage");
    }
    // A model can round a prerecorded slot up to its preferred command grant.
    // Limit the write cursor to the actual bytes left in the backing pool.
    size = std::min(size, source->size - static_cast<uint64_t>(offset));
    if (size < sizeof(op_hdr)) unsupported_nvn("nvnCommandBufferAddCommandMemory storage is empty");
    switch_segment(state, source->mem + offset, size, false);
}

void command_control_memory(NVNcommandBuffer *command, void *, size_t size) { commands(command).ctl_size = size; }
size_t command_memory_used(const NVNcommandBuffer *command) { return commands(command).used; }
size_t command_control_size(const NVNcommandBuffer *command) { return commands(command).ctl_size; }
size_t command_control_used(const NVNcommandBuffer *) { return 0; } // Records use command memory.

size_t command_memory_free(const NVNcommandBuffer *command)
{
    const auto &state = commands(command);
    return state.cur ? state.end - state.cur : 0;
}

size_t command_memory_size(const NVNcommandBuffer *command)
{
    // The MinGW library cannot instantiate atomic_ref<const uint64_t>::load.
    auto &size = const_cast<uint64_t &>(commands(command).mem_size);
    return std::atomic_ref(size).load(std::memory_order_relaxed);
}

void command_begin(NVNcommandBuffer *command)
{
    auto &state = commands(command);
    if (state.magic != command_magic || state.recording) unsupported_nvn("nvnCommandBufferBeginRecording state");
    state.begin = nullptr;
    state.segment = nullptr;
    state.recording = 2;
}

NVNboolean command_is_recording(const NVNcommandBuffer *command) { return commands(command).recording != 0; }

uint8_t *command_record(NVNcommandBuffer *command, uint32_t opcode, size_t bytes)
{
    auto &state = commands(command);
    if (!state.recording) unsupported_nvn("NVN command outside a recording");
    const size_t size = sizeof(op_hdr) + ((bytes + 7) & ~size_t{7});
    const size_t needed = size + (opcode == OP_END ? 0 : sizeof(op_hdr) + sizeof(uint64_t));
    if (command_memory_free(command) < needed && state.cb && state.memory_callback_enabled)
        state.cb(command, NVN_COMMAND_BUFFER_MEMORY_EVENT_OUT_OF_COMMAND_MEMORY, needed, state.cb_data);
    if (command_memory_free(command) < needed) {
        // Host records include snapshots that exceed the hardware command budget.
        // Keep continuations alive until the original handle is retired or reused.
        if (state.recording == 2 && command_memory_free(command) >= 16) {
            state.begin = state.segment = state.cur;
            state.recording = 1;
        }
        const auto capacity = std::max<size_t>(needed, 256 * 1024);
        auto storage = std::make_unique_for_overwrite<uint8_t[]>(capacity);
        auto *next = storage.get();
        {
            const std::lock_guard lock(recordings_lock);
            pending_segments.emplace(next, std::move(storage));
        }
        switch_segment(state, next, capacity, true);
    }
    auto *record = state.cur;
    if (!state.begin) state.begin = state.segment = record;
    state.recording = 1;
    state.cur += size;
    state.used += size;
    const op_hdr header{opcode, static_cast<uint32_t>(size)};
    std::memcpy(record, &header, sizeof(header));
    std::memset(record + sizeof(header), 0, size - sizeof(header));
    return record + sizeof(header);
}

template<class Payload>
void record_value(NVNcommandBuffer *command, uint32_t opcode, const Payload &payload)
{
    std::memcpy(command_record(command, opcode, sizeof(payload)), &payload, sizeof(payload));
}

NVNcommandHandle command_end(NVNcommandBuffer *command)
{
    command_record(command, OP_END, 0);
    auto &state = commands(command);
    const auto handle = reinterpret_cast<NVNcommandHandle>(state.begin);
    register_command_segment(state, nullptr);
    if (state.borrowed) {
        state.cur = state.end = nullptr;
        std::atomic_ref(state.mem_size).store(state.used, std::memory_order_relaxed);
        state.borrowed = false;
    }
    state.recording = 0;
    state.begin = state.segment = nullptr;
    return handle;
}

void command_call(NVNcommandBuffer *command, int count, const NVNcommandHandle *handles)
{
    if (count < 0 || (count && !handles)) unsupported_nvn("nvnCommandBufferCallCommands arguments");
    for (int i = 0; i < count; ++i) record_value(command, OP_CALL, handles[i]);
}

void command_targets(NVNcommandBuffer *command, int count, const NVNtexture *const *colors,
                     const NVNtextureView *const *views, const NVNtexture *depth, const NVNtextureView *depth_view)
{
    if (count < 0 || count > 8 || (count && !colors)) {
        if (std::getenv("DM_HORIZON_WATCH")) {
            std::fprintf(stderr, "[nvn] Render target layout: %d slots", count);
            for (int i = 0; colors && i < std::clamp(count, 0, 8); ++i) {
                const auto *image = reinterpret_cast<const tex_t *>(colors[i]);
                if (image) std::fprintf(stderr, " color%u=(%u,%ux%u,%u samples)", unsigned(i),
                                        unsigned(image->d.format), image->d.width, image->d.height, image->d.samples);
            }
            if (depth) {
                const auto &image = *reinterpret_cast<const tex_t *>(depth);
                std::fprintf(stderr, " depth=(%u,%ux%u,%u samples)", unsigned(image.d.format),
                             image.d.width, image.d.height, image.d.samples);
            }
            std::fputc('\n', stderr);
        }
        unsupported_nvn("nvnCommandBufferSetRenderTargets attachment layout");
    }
    for (int i = 0; i < count; ++i) {
        if (!colors[i] || !views || !views[i]) continue;
        const auto &texture = *reinterpret_cast<const tex_t *>(colors[i]);
        const auto &view = *reinterpret_cast<const view_t *>(views[i]);
        const unsigned level = view.set_levels ? view.base_level : 0;
        const auto layers = texture.d.target == NVN_TEXTURE_TARGET_3D
            ? std::max(1u, texture.d.depth >> std::min(level, 31u)) : texture.L.layers;
        if ((view.set_levels && (view.base_level >= texture.d.levels || view.nlevels > 1)) ||
            (view.set_layers && (view.min_layer >= layers || view.nlayers != 1)) ||
            (view.set_format && view.format != texture.d.format &&
             !nvn_d3d12::block_target_view(texture.d.format, view.format) &&
             !(texture.d.format == NVN_FORMAT_RGBA8 && view.format == NVN_FORMAT_RGBA8_SRGB)) ||
            (view.set_target && view.target != texture.d.target) || view.set_swizzle || view.set_dsmode) {
            if (std::getenv("DM_HORIZON_WATCH"))
                std::fprintf(stderr, "[nvn] Render target view: levels %d/%u/%u layers %d/%u/%u "
                             "format %d/%#x texture %#x target %d/%u texture %u swizzle %d depth mode %d\n",
                             view.set_levels, view.base_level, view.nlevels, view.set_layers, view.min_layer,
                             view.nlayers, view.set_format, unsigned(view.format), unsigned(texture.d.format),
                             view.set_target, unsigned(view.target), unsigned(texture.d.target),
                             view.set_swizzle, view.set_dsmode);
            unsupported_nvn("nvnCommandBufferSetRenderTargets view");
        }
    }
    constexpr size_t offset = (sizeof(p_set_rt) + 7) & ~size_t{7};
    const auto snapshots = (count ? std::count_if(colors, colors + count, [](auto *color) { return color != nullptr; }) : 0)
                         + (depth ? 1 : 0);
    auto *payload = command_record(command, OP_SET_RT, offset + snapshots * sizeof(tex_t));
    auto *snapshot = payload + offset;
    p_set_rt target{};
    target.n = count;
    for (int i = 0; i < count; ++i) {
        if (!colors[i]) continue;
        target.color[i] = reinterpret_cast<const tex_t *>(snapshot);
        std::memcpy(snapshot, colors[i], sizeof(tex_t));
        snapshot += sizeof(tex_t);
        if (views && views[i]) {
            target.has_cview[i] = 1;
            target.cview[i] = *reinterpret_cast<const view_t *>(views[i]);
        }
    }
    if (depth) {
        target.depth = reinterpret_cast<const tex_t *>(snapshot);
        std::memcpy(snapshot, depth, sizeof(tex_t));
        if (depth_view) {
            target.has_dview = 1;
            target.dview = *reinterpret_cast<const view_t *>(depth_view);
        }
    }
    std::memcpy(payload, &target, sizeof(target));
}

void command_clear_color(NVNcommandBuffer *command, int index, const float *rgba, int mask)
{
    p_clear_color value{index, mask, {rgba[0], rgba[1], rgba[2], rgba[3]}};
    record_value(command, OP_CLEAR_COLOR, value);
}

void command_clear_depth_stencil(NVNcommandBuffer *command, float depth, NVNboolean depth_mask,
                                 int stencil, int stencil_mask)
{
    record_value(command, OP_CLEAR_DS, p_clear_ds{depth, depth_mask != 0, stencil, stencil_mask});
}

void command_render_conditional(NVNcommandBuffer *command, NVNconditionalRenderMode mode, NVNbufferAddress address)
{
    record_value(command, OP_RENDER_COND, p_render_cond{static_cast<int>(mode), 0, address});
}

void command_report_counter(NVNcommandBuffer *command, NVNcounterType type, NVNbufferAddress address)
{
    record_value(command, OP_REPORT_COUNTER, std::array<uint64_t, 2>{static_cast<uint64_t>(type), address});
}

void command_reset_counter(NVNcommandBuffer *command, NVNcounterType type)
{
    record_value(command, OP_RESET_COUNTER, uint64_t(type));
}

void command_signal_event(NVNcommandBuffer *command, const NVNevent *event, NVNeventSignalMode mode,
                          NVNeventSignalLocation, int, uint32_t value)
{
    record_value(command, OP_SIGNAL_EVENT, p_wait_event{event_word(event), uint32_t(mode), value});
}

// Tiled caching and tile dimensions are Tegra performance hints. D3D12
// drivers select their own tile layout for the active attachments.
void tiled_cache_action(NVNcommandBuffer *, NVNtiledCacheAction) {}
void tiled_cache_size(NVNcommandBuffer *, int, int) {}

void command_clear_texture(NVNcommandBuffer *command, const NVNtexture *texture, const NVNtextureView *view,
                           const NVNcopyRegion *region, const float *rgba, int mask)
{
    const auto &object = *reinterpret_cast<const tex_t *>(texture);
    constexpr size_t offset = (sizeof(p_clear_tex) + 7) & ~size_t{7};
    auto *payload = command_record(command, OP_CLEAR_TEX, offset + sizeof(tex_t));
    p_clear_tex clear{};
    clear.tex = reinterpret_cast<const tex_t *>(payload + offset);
    if (view) {
        clear.view = *reinterpret_cast<const view_t *>(view);
        clear.has_view = 1;
    }
    clear.r = *region;
    clear.mask = mask;
    std::memcpy(clear.c.f, rgba, sizeof(clear.c.f));
    std::memcpy(payload, &clear, sizeof(clear));
    std::memcpy(payload + offset, &object, sizeof(object));
}

void record_texture_buffer_copy(NVNcommandBuffer *command, int opcode, NVNbufferAddress buffer,
                                const NVNtexture *texture, const NVNtextureView *view,
                                const NVNcopyRegion *region, int flags)
{
    constexpr size_t offset = (sizeof(p_copy_b2t) + 7) & ~size_t{7};
    auto *payload = command_record(command, opcode, offset + sizeof(tex_t));
    p_copy_b2t copy{};
    copy.src = buffer;
    copy.tex = reinterpret_cast<const tex_t *>(payload + offset);
    if (view) {
        copy.view = *reinterpret_cast<const view_t *>(view);
        copy.has_view = 1;
    }
    copy.r = *region;
    copy.flags = flags;
    std::memcpy(payload, &copy, sizeof(copy));
    std::memcpy(payload + offset, texture, sizeof(tex_t));
}

void command_read_texture(NVNcommandBuffer *command, const NVNtexture *texture,
                          const NVNtextureView *view, const NVNcopyRegion *region,
                          NVNbufferAddress destination, int flags)
{
    record_texture_buffer_copy(command, OP_COPY_T2B, destination, texture, view, region, flags);
}

void command_upload_texture(NVNcommandBuffer *command, NVNbufferAddress source, const NVNtexture *texture,
                            const NVNtextureView *view, const NVNcopyRegion *region, int flags)
{
    record_texture_buffer_copy(command, OP_COPY_B2T, source, texture, view, region, flags);
}

struct DlssNetwork {
    int width = 0, height = 0, method = 0;
    unsigned flags = 0;
    uint64_t serial = 0;
};

struct DlssParameters {
    const NVNtexture *textures[DLSS_TEXTURES]{};
    int width = 0, height = 0, base[DLSS_TEXTURES][2]{};
    float motion[2]{1, 1}, jitter[2]{}, pre_exposure = 1;
    unsigned reset = 0;
};

void dlss_builder_defaults(DlssNetwork *b) { *b = {}; }
void dlss_builder_device(DlssNetwork *, NVNdevice *) {}
void dlss_builder_output(DlssNetwork *b, int w, int h) { b->width = w; b->height = h; }
void dlss_builder_method(DlssNetwork *b, int method) { b->method = method; }
void dlss_builder_hint(DlssNetwork *, int) {}
void dlss_builder_flags(DlssNetwork *b, unsigned flags) { b->flags = flags; }
void dlss_builder_ids(DlssNetwork *, const void *, const int *, int) {}
void dlss_builder_storage(DlssNetwork *, void *, size_t) {}
size_t dlss_builder_storage_size(const DlssNetwork *) { return 0x1000; }

NVNboolean dlss_optimal_settings(const DlssNetwork *b, int *w, int *h, int *max_w, int *max_h,
                                 int *min_w, int *min_h, float *sharp)
{
    if (b->width <= 0 || b->height <= 0 || b->width > 16384 || b->height > 16384) return 0;
    int numerator = 1;
    int denominator = b->method == 1 ? 3 : b->method == 2 ? 1 : 2;
    const auto *mode = std::getenv("DM_WINDOWS_UPSCALER");
    if (mode && std::string_view(mode) == "fsr3") {
        const GraphicsGuard lock(__func__);
        if (renderer && !renderer->fsr3_unavailable()) {
            const auto *quality = std::getenv("DM_WINDOWS_UPSCALE_QUALITY");
            const std::string_view preset = quality ? quality : "quality";
            numerator = 10;
            denominator = preset == "performance" ? 20 : preset == "balanced" ? 17 : 15;
        }
    }
    const int width = (b->width * numerator + denominator - 1) / denominator;
    const int height = (b->height * numerator + denominator - 1) / denominator;
    for (auto *value : {w, max_w, min_w}) if (value) *value = width;
    for (auto *value : {h, max_h, min_h}) if (value) *value = height;
    if (sharp) *sharp = 0;
    return 1;
}

NVNboolean dlss_initialize(DlssNetwork *n, const DlssNetwork *b)
{
    static std::atomic<uint64_t> serial{1};
    if (b->width <= 0 || b->height <= 0 || b->width > 16384 || b->height > 16384) return 0;
    *n = *b;
    n->serial = serial.fetch_add(1, std::memory_order_relaxed);
    return 1;
}
void dlss_finalize(DlssNetwork *) {}
// The network resize describes the input size. Each evaluation supplies its
// own input subrectangle, and the builder retains the output resolution.
NVNboolean dlss_resize(DlssNetwork *, int, int) { return 1; }
void dlss_params_defaults(DlssParameters *p) { *p = {}; }

template<unsigned Index>
void dlss_texture(DlssParameters *p, const NVNtexture *texture, const NVNtextureView *view)
{
    if (view) {
        const auto &v = *reinterpret_cast<const view_t *>(view);
        if ((v.set_levels && v.base_level) || (v.set_layers && v.min_layer) || v.set_format)
            unsupported_nvn("NVN DLSS evaluation with a non-default texture view");
    }
    p->textures[Index] = texture;
}

template<unsigned Index>
void dlss_texture_offset(DlssParameters *p, int x, int y)
{
    p->base[Index][0] = x;
    p->base[Index][1] = y;
}

void dlss_input_size(DlssParameters *p, int w, int h) { p->width = w; p->height = h; }
void dlss_motion_scale(DlssParameters *p, float x, float y) { p->motion[0] = x; p->motion[1] = y; }
void dlss_jitter(DlssParameters *p, float x, float y) { p->jitter[0] = x; p->jitter[1] = y; }
void dlss_pre_exposure(DlssParameters *p, float value) { p->pre_exposure = value; }
void dlss_history_reset(DlssParameters *p, unsigned reset) { p->reset = reset & 0xffu; }
void dlss_evaluation_index(DlssParameters *, int) {}

void command_evaluate_dlss(NVNcommandBuffer *command, const DlssNetwork *network, const DlssParameters *parameters)
{
    constexpr size_t offset = (sizeof(p_dlss) + 7) & ~size_t{7};
    auto *payload = command_record(command, OP_DLSS, offset + DLSS_TEXTURES * sizeof(tex_t));
    p_dlss record{};
    for (unsigned i = 0; i < DLSS_TEXTURES; ++i) {
        if (parameters->textures[i]) {
            auto *snapshot = payload + offset + i * sizeof(tex_t);
            std::memcpy(snapshot, parameters->textures[i], sizeof(tex_t));
            record.tex[i] = reinterpret_cast<const tex_t *>(snapshot);
        }
    }
    record.net = network->serial;
    record.flags = network->flags;
    record.iw = parameters->width;
    record.ih = parameters->height;
    record.ow = network->width;
    record.oh = network->height;
    record.pre_exposure = parameters->pre_exposure;
    record.reset = parameters->reset;
    std::memcpy(record.base, parameters->base, sizeof(record.base));
    std::memcpy(record.mv, parameters->motion, sizeof(record.mv));
    std::memcpy(record.jitter, parameters->jitter, sizeof(record.jitter));
    std::memcpy(payload, &record, sizeof(record));
}

void command_copy_textures(NVNcommandBuffer *command,
                           const NVNtexture *source, const NVNtextureView *source_view, const NVNcopyRegion *source_region,
                           const NVNtexture *destination, const NVNtextureView *destination_view,
                           const NVNcopyRegion *destination_region, int flags)
{
    constexpr size_t offset = (sizeof(p_copy_t2t) + 7) & ~size_t{7};
    auto *payload = command_record(command, OP_COPY_T2T, offset + 2 * sizeof(tex_t));
    p_copy_t2t copy{};
    copy.src = reinterpret_cast<const tex_t *>(payload + offset);
    copy.dst = reinterpret_cast<const tex_t *>(payload + offset + sizeof(tex_t));
    if (source_view) {
        copy.sv = *reinterpret_cast<const view_t *>(source_view);
        copy.has_sv = 1;
    }
    if (destination_view) {
        copy.dv = *reinterpret_cast<const view_t *>(destination_view);
        copy.has_dv = 1;
    }
    copy.sr = *source_region;
    copy.dr = *destination_region;
    copy.flags = flags;
    std::memcpy(payload, &copy, sizeof(copy));
    std::memcpy(payload + offset, source, sizeof(tex_t));
    std::memcpy(payload + offset + sizeof(tex_t), destination, sizeof(tex_t));
}

void command_vertex_buffer(NVNcommandBuffer *command, int index, NVNbufferAddress address, size_t size)
{
    if (index < 0 || index >= 16 || size > UINT32_MAX) unsupported_nvn("nvnCommandBufferBindVertexBuffer range");
    record_value(command, OP_BIND_VBUF1, p_bind_vbuf1{static_cast<uint32_t>(index), static_cast<uint32_t>(size), address});
}

void command_vertex_buffers(NVNcommandBuffer *command, int first, int count, const NVNbufferRange *buffers)
{
    if (first < 0 || first > 16 || count < 0 || count > 16 - first)
        unsupported_nvn("nvnCommandBufferBindVertexBuffers range");
    for (int i = 0; i < count; ++i)
        command_vertex_buffer(command, first + i, buffers[i].address, buffers[i].size);
}

void command_vertex_attributes(NVNcommandBuffer *command, int count, const NVNvertexAttribState *attributes)
{
    if (count < 0 || count > 16) unsupported_nvn("nvnCommandBufferBindVertexAttribState count");
    p_bind_vattr state{};
    state.n = count;
    for (int i = 0; i < count; ++i) std::memcpy(&state.st[i], attributes + i, sizeof(state.st[i]));
    const auto bytes = offsetof(p_bind_vattr, st) + count * sizeof(state.st[0]);
    std::memcpy(command_record(command, OP_BIND_VATTR, bytes), &state, bytes);
}

void command_vertex_streams(NVNcommandBuffer *command, int count, const NVNvertexStreamState *streams)
{
    if (count < 0 || count > 16) unsupported_nvn("nvnCommandBufferBindVertexStreamState count");
    p_bind_vstream state{};
    state.n = count;
    for (int i = 0; i < count; ++i) std::memcpy(&state.st[i], streams + i, sizeof(state.st[i]));
    const auto bytes = offsetof(p_bind_vstream, st) + count * sizeof(state.st[0]);
    std::memcpy(command_record(command, OP_BIND_VSTREAM, bytes), &state, bytes);
}

void command_uniform(NVNcommandBuffer *command, NVNshaderStage stage, int index, NVNbufferAddress address, size_t size)
{
    if (static_cast<unsigned>(stage) < 6 && static_cast<unsigned>(index) < 16 && size <= UINT32_MAX) {
        record_value(command, OP_BIND_UBO_SMALL, p_bind_ubo_small{static_cast<uint16_t>(stage),
            static_cast<uint16_t>(index), static_cast<uint32_t>(size), address});
    } else {
        record_value(command, OP_BIND_UBO, p_bind_buf{stage, index, address, size});
    }
}

void command_storage(NVNcommandBuffer *command, NVNshaderStage stage, int index, NVNbufferAddress address, size_t size)
{
    record_value(command, OP_BIND_SSBO, p_bind_buf{stage, index, address, size});
}

void command_storage_buffers(NVNcommandBuffer *command, NVNshaderStage stage, int first, int count,
                             const NVNbufferRange *ranges)
{
    if (first < 0 || count < 0 || first > DMSH_C0_SSBO_SLOTS || count > DMSH_C0_SSBO_SLOTS - first ||
        (count && !ranges))
        unsupported_nvn("nvnCommandBufferBindStorageBuffers with invalid range");
    for (int i = 0; i < count; ++i)
        command_storage(command, stage, first + i, ranges[i].address, ranges[i].size);
}

void command_update_uniform(NVNcommandBuffer *command, NVNbufferAddress address, size_t capacity,
                            ptrdiff_t offset, size_t bytes, const void *data)
{
    if (!bytes) return;
    if (offset < 0 || static_cast<size_t>(offset) > capacity || bytes > capacity - static_cast<size_t>(offset) ||
        bytes > UINT32_MAX - 32 || address > UINT64_MAX - static_cast<uint64_t>(offset) || !data)
        unsupported_nvn("nvnCommandBufferUpdateUniformBuffer range");
    const uint64_t range[2]{address + static_cast<uint64_t>(offset), bytes};
    auto *record = command_record(command, OP_UPDATE_UB, sizeof(range) + bytes);
    std::memcpy(record, range, sizeof(range));
    std::memcpy(record + sizeof(range), data, bytes);
}

void command_program(NVNcommandBuffer *command, const NVNprogram *program, int stages)
{
    const p_bind_program value{reinterpret_cast<const prog_t *>(program), stages};
    record_value(command, OP_BIND_PROGRAM, value);
}

template<class Pool, uint32_t Opcode>
void command_bind_pool(NVNcommandBuffer *command, const Pool *pool)
{
    record_value(command, Opcode, p_set_pool{reinterpret_cast<const dpool_t *>(pool)});
}

void command_texture(NVNcommandBuffer *command, NVNshaderStage stage, int index, NVNtextureHandle handle)
{
    const p_bind_tex1 value{stage | BIND_TEX1_NOBASE, index, handle, 0, 0};
    constexpr auto size = offsetof(p_bind_tex1, tbase);
    std::memcpy(command_record(command, OP_BIND_TEX1, size), &value, size);
}

template<bool Deferred>
void command_textures(NVNcommandBuffer *command, NVNshaderStage stage, int first, int count,
                      const NVNtextureHandle *handles)
{
    if (first < 0 || first > DMSH_SEPTEX_SLOT0 || count < 0 || count > 32 ||
        count > DMSH_SEPTEX_SLOT0 - first || (count && !handles))
        unsupported_nvn("nvnCommandBufferBindTextures range");
    if (!count) return;
    constexpr auto header = offsetof(p_bind_handles, h);
    const auto bytes = count * sizeof(NVNtextureHandle);
    auto *record = command_record(command, OP_BIND_TEX, header + (Deferred ? 0 : bytes));
    const p_bind_handles info{stage, first, count, Deferred, Deferred ? reinterpret_cast<uint64_t>(handles) : 0, {}};
    std::memcpy(record, &info, header);
    if (!Deferred) std::memcpy(record + header, handles, bytes);
}

void command_images(NVNcommandBuffer *command, NVNshaderStage stage, int first, int count,
                    const NVNimageHandle *handles)
{
    if (first < 0 || first > 32 || count < 0 || count > 32 - first || (count && !handles))
        unsupported_nvn("nvnCommandBufferBindImages range");
    if (!count) return;
    constexpr auto header = offsetof(p_bind_handles, h);
    const auto bytes = count * sizeof(NVNimageHandle);
    auto *record = command_record(command, OP_BIND_IMG, header + bytes);
    const p_bind_handles info{stage, first, count, 0, 0, {}};
    std::memcpy(record, &info, header);
    std::memcpy(record + header, handles, bytes);
}

void command_image(NVNcommandBuffer *command, NVNshaderStage stage, int slot, NVNimageHandle handle)
{
    command_images(command, stage, slot, 1, &handle);
}

void command_viewports(NVNcommandBuffer *command, int first, int count, const float *areas)
{
    if (first < 0 || first > 16 || count < 0 || count > 16 - first || (count && !areas))
        unsupported_nvn("nvnCommandBufferSetViewports range");
    p_viewports value{};
    value.first = first;
    value.n = count;
    for (int i = 0; i < count; ++i) std::copy_n(areas + i * 4, 4, value.v[i]);
    record_value(command, OP_VIEWPORTS, value);
}

void command_viewport(NVNcommandBuffer *command, int x, int y, int width, int height)
{
    const float area[] = {static_cast<float>(x), static_cast<float>(y),
                          static_cast<float>(width), static_cast<float>(height)};
    command_viewports(command, 0, 1, area);
}

void command_scissor(NVNcommandBuffer *command, int x, int y, int width, int height)
{
    record_value(command, OP_SCISSOR, p_scissor{x, y, width, height});
}

void command_scissors(NVNcommandBuffer *command, int first, int count, const int *areas)
{
    if (first < 0 || first > 16 || count < 0 || count > 16 - first || (count && !areas))
        unsupported_nvn("nvnCommandBufferSetScissors range");
    // The vertex/fragment path uses viewport and scissor zero.
    if (first == 0 && count) command_scissor(command, areas[0], areas[1], areas[2], areas[3]);
}

void command_depth_ranges(NVNcommandBuffer *command, int first, int count, const float *depth)
{
    if (first < 0 || first > 16 || count < 0 || count > 16 - first || (count && !depth))
        unsupported_nvn("nvnCommandBufferSetDepthRanges range");
    if (first == 0 && count) record_value(command, OP_DEPTH_RANGE, p_depth_range{depth[0], depth[1]});
}

void command_depth_range(NVNcommandBuffer *command, float minimum, float maximum)
{
    record_value(command, OP_DEPTH_RANGE, p_depth_range{minimum, maximum});
}

void command_barrier(NVNcommandBuffer *command, int bits) { record_value(command, OP_BARRIER, uint64_t(bits)); }

// Guest debug groups are annotations and do not affect NVN command order.
void command_push_debug_group(NVNcommandBuffer *, uint32_t, const char *) {}
void command_pop_debug_group(NVNcommandBuffer *) {}
void command_pop_debug_group_id(NVNcommandBuffer *, uint32_t) {}

// D3D12 manages hierarchical depth metadata with the depth resource.
// There is no NVN hardware metadata to save to or restore from guest memory.
void command_zcull_data(NVNcommandBuffer *, NVNbufferAddress, size_t) {}

void command_dispatch(NVNcommandBuffer *command, int x, int y, int z)
{
    record_value(command, OP_DISPATCH, p_dispatch{x, y, z, 0, 0});
}

void command_shader_scratch(NVNcommandBuffer *, const NVNmemoryPool *memory, ptrdiff_t offset, size_t size)
{
    // D3D12 pipeline compilation owns shader spills. Check the supplied NVN
    // descriptor without allocating a second copy of the console's scratch heap.
    if (!size && !memory && !offset) return;
    const auto *pool = reinterpret_cast<const pool_t *>(memory);
    if (!pool || pool->magic != MAGIC('P', 'O', 'O', 'L') || offset < 0 ||
        uint64_t(offset) > pool->size || size > pool->size - offset)
        unsupported_nvn("nvnCommandBufferSetShaderScratchMemory range");
}

void command_polygon_offset(NVNcommandBuffer *command, float factor, float units, float clamp)
{
    record_value(command, OP_POLY_OFFSET, p_poly_offset{factor, units, clamp});
}

template<unsigned Which>
void command_stencil(NVNcommandBuffer *command, NVNface face, int value)
{
    record_value(command, OP_STENCIL,
                 p_stencil{face, Which == 0 ? value : 0, Which == 1 ? value : 0, Which == 2 ? value : 0, Which});
}

void command_alpha_reference(NVNcommandBuffer *command, float reference)
{
    record_value(command, OP_ALPHA_REF, p_alpha_ref{reference});
}

void command_depth_clamp(NVNcommandBuffer *command, uint32_t enable)
{
    record_value(command, OP_DEPTH_CLAMP, p_depth_clamp{int((enable & 0xff) != 0)});
}

void command_conservative_raster(NVNcommandBuffer *, uint32_t enable)
{
    if (enable & 0xff) unsupported_nvn("nvnCommandBufferSetConservativeRasterEnable(true)");
    // Replay's pipeline uses standard rasterization.
}

void command_depth_bounds(NVNcommandBuffer *, NVNboolean enable, float, float)
{
    if (enable) unsupported_nvn("nvnCommandBufferSetDepthBounds(true)");
    // The D3D12 pipelines leave depth bounds disabled.
}

void command_sample_mask(NVNcommandBuffer *, int mask)
{
    if (!(mask & 1)) unsupported_nvn("nvnCommandBufferSetSampleMask disables the only sample");
}

void command_line_width(NVNcommandBuffer *, float width)
{
    // Match Android replay's fixed line rasterization. Setting this state
    // can also precede draws that never use a line primitive.
    static std::atomic_flag warned{};
    if (width != 1.f && !warned.test_and_set(std::memory_order_relaxed))
        std::printf("[nvn] SetLineWidth requested %g, using 1 pixel on D3D12\n", width);
}

void command_viewport_swizzles(NVNcommandBuffer *, int first, int count, const NVNviewportSwizzle *swizzles)
{
    if (first < 0 || first > 16 || count < 0 || count > 16 - first)
        unsupported_nvn("nvnCommandBufferSetViewportSwizzles range");
    for (int i = 0; i < count; ++i)
        for (int component = 0; component < 4; ++component)
            if (swizzles[i * 4 + component] != 2 * component)
                unsupported_nvn("nvnCommandBufferSetViewportSwizzles nonidentity mapping");
}

void command_render_enable(NVNcommandBuffer *command, uint32_t enable)
{
    record_value(command, OP_RENDER_COND, p_render_cond{(enable & 0xff) ? 2 : 3, 0, 0});
}

void command_rasterizer_discard(NVNcommandBuffer *command, uint32_t enable)
{
    record_value(command, OP_RAST_DISCARD, p_rast_discard{int((enable & 0xff) != 0)});
}

void command_primitive_restart(NVNcommandBuffer *command, uint32_t enable, uint32_t index)
{
    record_value(command, OP_PRIM_RESTART, p_prim_restart{enable & 0xff, index});
}

void command_blend_color(NVNcommandBuffer *command, const float *color)
{
    record_value(command, OP_BLEND_COLOR, p_blend_color{{color[0], color[1], color[2], color[3]}});
}

void command_clear_depth(NVNcommandBuffer *command, float depth, uint32_t depth_mask, int stencil, int stencil_mask)
{
    record_value(command, OP_CLEAR_DS, p_clear_ds{depth, int((depth_mask & 0xff) != 0), stencil, stencil_mask});
}

template<int Image>
void command_copy_stride(NVNcommandBuffer *command, ptrdiff_t stride)
{
    record_value(command, OP_COPY_STRIDE, p_copy_stride{stride, Image});
}

void command_clear_buffer(NVNcommandBuffer *command, NVNbufferAddress address, size_t size, uint32_t value)
{
    record_value(command, OP_CLEAR_BUF, p_clear_buf{address, size, value, 0});
}

void command_copy_buffer(NVNcommandBuffer *command, NVNbufferAddress source, NVNbufferAddress dest, size_t size, int flags)
{
    if (flags) unsupported_nvn("nvnCommandBufferCopyBufferToBuffer flags");
    record_value(command, OP_COPY_B2B, p_copy_b2b{source, dest, size});
}

void command_draw_instanced(NVNcommandBuffer *command, NVNdrawPrimitive primitive, int first, int count,
                            int base_instance, int instances)
{
    p_draw value{};
    value.prim = primitive;
    value.first = first;
    value.count = count;
    value.instances = instances;
    value.base_instance = base_instance;
    std::memcpy(command_record(command, OP_DRAW, offsetof(p_draw, ind)), &value, offsetof(p_draw, ind));
}

void command_draw(NVNcommandBuffer *command, NVNdrawPrimitive primitive, int first, int count)
{
    command_draw_instanced(command, primitive, first, count, 0, 1);
}

void command_draw_indexed_instanced(NVNcommandBuffer *command, NVNdrawPrimitive primitive, NVNindexType type,
                                    int count, NVNbufferAddress address, int base_vertex,
                                    int base_instance, int instances)
{
    p_draw_idx value{};
    value.prim = primitive;
    value.itype = type;
    value.count = count;
    value.ibuf = address;
    value.instances = instances;
    value.base_vertex = base_vertex;
    value.base_instance = base_instance;
    std::memcpy(command_record(command, OP_DRAW_IDX, offsetof(p_draw_idx, ind)), &value, offsetof(p_draw_idx, ind));
}

void command_draw_indexed_indirect(NVNcommandBuffer *command, NVNdrawPrimitive primitive, NVNindexType type,
                                   NVNbufferAddress indices, NVNbufferAddress arguments)
{
    // The producer can run between recording this command and replaying it.
    if (!arguments || arguments % 4) unsupported_nvn("Invalid NVN indexed indirect address");
    record_value(command, OP_DRAW_IDX, p_draw_idx{primitive, type, 0, 0, 0, 1, indices, arguments, 0, 0, 0, 0});
}

void command_draw_indexed_base(NVNcommandBuffer *command, NVNdrawPrimitive primitive, NVNindexType type,
                               int count, NVNbufferAddress address, int base_vertex)
{
    command_draw_indexed_instanced(command, primitive, type, count, address, base_vertex, 0, 1);
}

void command_draw_indexed(NVNcommandBuffer *command, NVNdrawPrimitive primitive, NVNindexType type,
                          int count, NVNbufferAddress address)
{
    command_draw_indexed_base(command, primitive, type, count, address, 0);
}

template<class State, class Packed, uint32_t Kind>
void command_state(NVNcommandBuffer *command, const State *source)
{
    auto *payload = command_record(command, OP_BIND_STATE, sizeof(Kind) + sizeof(Packed));
    constexpr uint32_t kind = Kind;
    std::memcpy(payload, &kind, sizeof(kind));
    std::memcpy(payload + sizeof(kind), source, sizeof(Packed));
}

void queue_submit(NVNqueue *queue, int count, const NVNcommandHandle *handles)
{
    auto &state = *reinterpret_cast<queue_t *>(queue);
    const GraphicsGuard lock(__func__);
    if (!renderer || state.magic != MAGIC('Q', 'U', 'E', 'U') || count < 0 || (count && !handles))
        unsupported_nvn("nvnQueueSubmitCommands arguments");
    size_t list_index = 0;
    std::vector<std::span<const std::byte>> batch;
    try {
        batch.reserve(count);
        {
            const std::lock_guard records(recordings_lock);
            for (int i = 0; i < count; ++i) {
                const auto &recording = recordings.at(handles[i]);
                if (recording.handle != handles[i] || !recording.readable())
                    throw std::runtime_error("Expired NVN command handle");
                batch.push_back(recording.bytes);
            }
        }
        // ASTC prefetch accesses the live renderer at registration time.
        static const bool overlap = [] {
            const auto *value = std::getenv("DM_D3D12_OVERLAP_REGISTRATION");
            return value && std::strcmp(value, "1") == 0 && !std::getenv("DM_D3D12_PREFETCH_ASTC");
        }();
        if (overlap) submission_updates.accepting = true;
        renderer->submit_batch(batch, state.origin_ll != 0, reinterpret_cast<uintptr_t>(queue), list_index,
                               get_depth(state.dev) == NVN_DEPTH_MODE_NEAR_IS_MINUS_W);
        if (overlap) submission_updates.publish(*renderer);
        if (count && state.submits++ == 0) {
            std::puts("[nvn] Submitted first guest NVN command list to D3D12");
            std::fflush(stdout);
        }
    } catch (const std::exception &error) {
        std::fprintf(stderr, "[RED] Guest NVN submission failed: %s\n", error.what());
        if (list_index < batch.size() && std::getenv("DM_HORIZON_WATCH")) {
            auto current = batch[list_index];
            std::fputs("[nvn] Failed list opcodes:", stderr);
            for (int shown = 0; shown < 96 && current.size() >= sizeof(op_hdr); ++shown) {
                op_hdr header{};
                std::memcpy(&header, current.data(), sizeof(header));
                std::fprintf(stderr, " %u/%u", header.op, header.size);
                if (header.size < sizeof(header) || header.size > current.size()) break;
                current = current.subspan(header.size);
            }
            std::fputc('\n', stderr);
        }
        std::_Exit(42);
    }
}

#define ST(T, value) reinterpret_cast<T *>(value)
#define B(value) ((value) & 0xff)
#define LOG(...) do { std::fprintf(stderr, __VA_ARGS__); std::fputc('\n', stderr); } while (false)
#define NVN_STATE(name, result, ...) result state_##name(__VA_ARGS__)
#define NVN_BODY(...) __VA_ARGS__
#include "nvn_state.inc"
#undef NVN_BODY
#undef NVN_STATE
#undef LOG
#undef B
#undef ST

// The same definitions enumerate the entry names without duplicating a table.
#define NVN_STATE(name, result, ...) HostImport{#name, reinterpret_cast<uint64_t>(state_##name)},
#define NVN_BODY(...)
const HostImport state_entries[] = {
#include "nvn_state.inc"
};
#undef NVN_BODY
#undef NVN_STATE

PFNNVNGENERICFUNCPTRPROC lookup_nvn(const NVNdevice *, const char *name) noexcept;

PFNNVNGENERICFUNCPTRPROC bootstrap_nvn(const char *name) noexcept
{
    return lookup_nvn(nullptr, name);
}

PFNNVNGENERICFUNCPTRPROC lookup_nvn(const NVNdevice *, const char *name) noexcept
{
    const std::array implemented{
        HostImport{"nvnDeviceGetProcAddress", reinterpret_cast<uint64_t>(lookup_nvn)},
        HostImport{"nvnDeviceBuilderSetDefaults", reinterpret_cast<uint64_t>(device_defaults)},
        HostImport{"nvnDeviceBuilderSetFlags", reinterpret_cast<uint64_t>(device_flags)},
        HostImport{"nvnDeviceInitialize", reinterpret_cast<uint64_t>(device_initialize)},
        HostImport{"nvnDeviceFinalize", reinterpret_cast<uint64_t>(device_finalize)},
        HostImport{"nvnDeviceFinalizeCommandHandle", reinterpret_cast<uint64_t>(device_finalize_command_handle)},
        HostImport{"nvnDeviceGetInteger", reinterpret_cast<uint64_t>(device_integer)},
        HostImport{"nvnDeviceRegisterFastClearColor", reinterpret_cast<uint64_t>(register_fast_clear_color<float>)},
        HostImport{"nvnDeviceRegisterFastClearColori", reinterpret_cast<uint64_t>(register_fast_clear_color<int>)},
        HostImport{"nvnDeviceRegisterFastClearColorui", reinterpret_cast<uint64_t>(register_fast_clear_color<uint32_t>)},
        HostImport{"nvnDeviceRegisterFastClearDepth", reinterpret_cast<uint64_t>(register_fast_clear_depth)},
        HostImport{"nvnDeviceGetTimestampInNanoseconds", reinterpret_cast<uint64_t>(device_timestamp_ns)},
        HostImport{"nvnDeviceSetDebugLabel", reinterpret_cast<uint64_t>(set_debug_label)},
        HostImport{"nvnMemoryPoolSetDebugLabel", reinterpret_cast<uint64_t>(set_debug_label)},
        HostImport{"nvnBufferSetDebugLabel", reinterpret_cast<uint64_t>(set_debug_label)},
        HostImport{"nvnTexturePoolSetDebugLabel", reinterpret_cast<uint64_t>(set_debug_label)},
        HostImport{"nvnSamplerPoolSetDebugLabel", reinterpret_cast<uint64_t>(set_debug_label)},
        HostImport{"nvnTextureSetDebugLabel", reinterpret_cast<uint64_t>(set_debug_label)},
        HostImport{"nvnSamplerSetDebugLabel", reinterpret_cast<uint64_t>(set_debug_label)},
        HostImport{"nvnWindowSetDebugLabel", reinterpret_cast<uint64_t>(set_debug_label)},
        HostImport{"nvnQueueSetDebugLabel", reinterpret_cast<uint64_t>(set_debug_label)},
        HostImport{"nvnSyncSetDebugLabel", reinterpret_cast<uint64_t>(set_debug_label)},
        HostImport{"nvnCommandBufferSetDebugLabel", reinterpret_cast<uint64_t>(set_debug_label)},
        HostImport{"nvnProgramSetDebugLabel", reinterpret_cast<uint64_t>(set_debug_label)},
        HostImport{"nvnDeviceSetWindowOriginMode", reinterpret_cast<uint64_t>(device_origin)},
        HostImport{"nvnDeviceSetDepthMode", reinterpret_cast<uint64_t>(device_depth)},
        HostImport{"nvnDeviceGetWindowOriginMode", reinterpret_cast<uint64_t>(get_origin)},
        HostImport{"nvnDeviceGetDepthMode", reinterpret_cast<uint64_t>(get_depth)},
        HostImport{"nvnMemoryPoolBuilderSetDevice", reinterpret_cast<uint64_t>(pool_device)},
        HostImport{"nvnMemoryPoolBuilderSetDefaults", reinterpret_cast<uint64_t>(pool_defaults)},
        HostImport{"nvnMemoryPoolBuilderSetFlags", reinterpret_cast<uint64_t>(pool_flags)},
        HostImport{"nvnMemoryPoolBuilderSetStorage", reinterpret_cast<uint64_t>(pool_storage)},
        HostImport{"nvnMemoryPoolInitialize", reinterpret_cast<uint64_t>(pool_initialize)},
        HostImport{"nvnMemoryPoolFinalize", reinterpret_cast<uint64_t>(pool_finalize)},
        HostImport{"nvnMemoryPoolMap", reinterpret_cast<uint64_t>(pool_map)},
        HostImport{"nvnMemoryPoolMapVirtual", reinterpret_cast<uint64_t>(pool_map_virtual)},
        HostImport{"nvnMemoryPoolGetBufferAddress", reinterpret_cast<uint64_t>(pool_buffer_address)},
        HostImport{"nvnMemoryPoolGetSize", reinterpret_cast<uint64_t>(pool_size)},
        HostImport{"nvnMemoryPoolGetFlags", reinterpret_cast<uint64_t>(get_pool_flags)},
        HostImport{"nvnMemoryPoolFlushMappedRange", reinterpret_cast<uint64_t>(pool_memory_barrier<std::memory_order_release>)},
        HostImport{"nvnMemoryPoolInvalidateMappedRange", reinterpret_cast<uint64_t>(pool_memory_barrier<std::memory_order_acquire>)},
        HostImport{"nvnBufferBuilderSetDefaults", reinterpret_cast<uint64_t>(buffer_defaults)},
        HostImport{"nvnBufferBuilderSetDevice", reinterpret_cast<uint64_t>(buffer_device)},
        HostImport{"nvnBufferBuilderSetStorage", reinterpret_cast<uint64_t>(buffer_storage)},
        HostImport{"nvnBufferInitialize", reinterpret_cast<uint64_t>(buffer_initialize)},
        HostImport{"nvnBufferFinalize", reinterpret_cast<uint64_t>(buffer_finalize)},
        HostImport{"nvnBufferGetAddress", reinterpret_cast<uint64_t>(buffer_address)},
        HostImport{"nvnBufferMap", reinterpret_cast<uint64_t>(buffer_map)},
        HostImport{"nvnBufferGetSize", reinterpret_cast<uint64_t>(buffer_size)},
        HostImport{"nvnBufferGetMemoryOffset", reinterpret_cast<uint64_t>(buffer_offset)},
        HostImport{"nvnBufferGetMemoryPool", reinterpret_cast<uint64_t>(buffer_pool)},
        HostImport{"nvnBufferFlushMappedRange", reinterpret_cast<uint64_t>(buffer_memory_barrier<std::memory_order_release>)},
        HostImport{"nvnBufferInvalidateMappedRange", reinterpret_cast<uint64_t>(buffer_memory_barrier<std::memory_order_acquire>)},
        HostImport{"nvnSamplerBuilderSetDevice", reinterpret_cast<uint64_t>(sampler_device)},
        HostImport{"nvnSamplerBuilderSetDefaults", reinterpret_cast<uint64_t>(sampler_defaults)},
        HostImport{"nvnSamplerBuilderSetMinMagFilter", reinterpret_cast<uint64_t>(sampler_filter)},
        HostImport{"nvnSamplerBuilderSetWrapMode", reinterpret_cast<uint64_t>(sampler_wrap)},
        HostImport{"nvnSamplerBuilderSetLodClamp", reinterpret_cast<uint64_t>(sampler_lod)},
        HostImport{"nvnSamplerBuilderSetCompare", reinterpret_cast<uint64_t>(sampler_compare)},
        HostImport{"nvnSamplerBuilderSetLodBias", reinterpret_cast<uint64_t>(sampler_parameter<&samp_par::lod_bias, float>)},
        HostImport{"nvnSamplerBuilderSetMaxAnisotropy", reinterpret_cast<uint64_t>(sampler_parameter<&samp_par::aniso, float>)},
        HostImport{"nvnSamplerBuilderSetReductionFilter", reinterpret_cast<uint64_t>(sampler_parameter<&samp_par::reduction, NVNsamplerReduction>)},
        HostImport{"nvnSamplerBuilderSetBorderColor", reinterpret_cast<uint64_t>(sampler_border<float>)},
        HostImport{"nvnSamplerBuilderSetBorderColori", reinterpret_cast<uint64_t>(sampler_border<int>)},
        HostImport{"nvnSamplerBuilderSetBorderColorui", reinterpret_cast<uint64_t>(sampler_border<uint32_t>)},
        HostImport{"nvnSamplerInitialize", reinterpret_cast<uint64_t>(sampler_initialize)},
        HostImport{"nvnSamplerFinalize", reinterpret_cast<uint64_t>(sampler_finalize)},
        HostImport{"nvnSamplerGetMinMagFilter", reinterpret_cast<uint64_t>(sampler_get_filter)},
        HostImport{"nvnSamplerGetWrapMode", reinterpret_cast<uint64_t>(sampler_get_wrap)},
        HostImport{"nvnSamplerGetLodClamp", reinterpret_cast<uint64_t>(sampler_get_lod)},
        HostImport{"nvnSamplerGetCompare", reinterpret_cast<uint64_t>(sampler_get_compare)},
        HostImport{"nvnSamplerGetBorderColor", reinterpret_cast<uint64_t>(sampler_get_border)},
        HostImport{"nvnSamplerGetReductionFilter", reinterpret_cast<uint64_t>(sampler_get_reduction)},
        HostImport{"nvnSamplerGetLodBias", reinterpret_cast<uint64_t>(sampler_get_float<&samp_par::lod_bias>)},
        HostImport{"nvnSamplerGetMaxAnisotropy", reinterpret_cast<uint64_t>(sampler_get_float<&samp_par::aniso>)},
        HostImport{"nvnSamplerPoolInitialize", reinterpret_cast<uint64_t>(descriptor_pool_initialize<NVNsamplerPool>)},
        HostImport{"nvnSamplerPoolFinalize", reinterpret_cast<uint64_t>(descriptor_pool_finalize<NVNsamplerPool>)},
        HostImport{"nvnSamplerPoolRegisterSampler", reinterpret_cast<uint64_t>(register_sampler)},
        HostImport{"nvnSamplerPoolRegisterSamplerBuilder", reinterpret_cast<uint64_t>(register_sampler_builder)},
        HostImport{"nvnTexturePoolInitialize", reinterpret_cast<uint64_t>(descriptor_pool_initialize<NVNtexturePool>)},
        HostImport{"nvnTexturePoolFinalize", reinterpret_cast<uint64_t>(descriptor_pool_finalize<NVNtexturePool>)},
        HostImport{"nvnTexturePoolRegisterTexture", reinterpret_cast<uint64_t>(register_texture)},
        HostImport{"nvnTexturePoolRegisterImage", reinterpret_cast<uint64_t>(register_texture)},
        HostImport{"nvnDeviceGetTextureHandle", reinterpret_cast<uint64_t>(texture_handle)},
        HostImport{"nvnDeviceGetImageHandle", reinterpret_cast<uint64_t>(image_handle)},
        HostImport{"nvnTextureBuilderSetDevice", reinterpret_cast<uint64_t>(texture_device)},
        HostImport{"nvnTextureBuilderSetDefaults", reinterpret_cast<uint64_t>(texture_defaults)},
        HostImport{"nvnTextureBuilderSetFlags", reinterpret_cast<uint64_t>(texture_parameter<&nvn_texdesc::flags, int>)},
        HostImport{"nvnTextureBuilderSetTarget", reinterpret_cast<uint64_t>(texture_parameter<&nvn_texdesc::target, NVNtextureTarget>)},
        HostImport{"nvnTextureBuilderSetFormat", reinterpret_cast<uint64_t>(texture_parameter<&nvn_texdesc::format, NVNformat>)},
        HostImport{"nvnTextureBuilderSetSamples", reinterpret_cast<uint64_t>(texture_parameter<&nvn_texdesc::samples, int>)},
        HostImport{"nvnTextureBuilderSetWidth", reinterpret_cast<uint64_t>(texture_parameter<&nvn_texdesc::width, int>)},
        HostImport{"nvnTextureBuilderSetHeight", reinterpret_cast<uint64_t>(texture_parameter<&nvn_texdesc::height, int>)},
        HostImport{"nvnTextureBuilderSetDepth", reinterpret_cast<uint64_t>(texture_parameter<&nvn_texdesc::depth, int>)},
        HostImport{"nvnTextureBuilderSetLevels", reinterpret_cast<uint64_t>(texture_parameter<&nvn_texdesc::levels, int>)},
        HostImport{"nvnTextureBuilderSetStride", reinterpret_cast<uint64_t>(texture_parameter<&nvn_texdesc::stride, ptrdiff_t>)},
        HostImport{"nvnTextureBuilderSetSize1D", reinterpret_cast<uint64_t>(texture_size_1d)},
        HostImport{"nvnTextureBuilderSetSize2D", reinterpret_cast<uint64_t>(texture_size_2d)},
        HostImport{"nvnTextureBuilderSetSize3D", reinterpret_cast<uint64_t>(texture_size_3d)},
        HostImport{"nvnTextureBuilderGetZCullStorageSize", reinterpret_cast<uint64_t>(get_builder_zcull_size)},
        HostImport{"nvnTextureBuilderGetFlags", reinterpret_cast<uint64_t>(get_builder_flags)},
        HostImport{"nvnTextureBuilderSetStorage", reinterpret_cast<uint64_t>(texture_storage)},
        HostImport{"nvnTextureBuilderSetPackagedTextureLayout", reinterpret_cast<uint64_t>(texture_packaged_layout)},
        HostImport{"nvnTextureBuilderSetPackagedTextureData", reinterpret_cast<uint64_t>(texture_packaged_data)},
        HostImport{"nvnTextureBuilderSetSwizzle", reinterpret_cast<uint64_t>(texture_swizzle)},
        HostImport{"nvnTextureBuilderSetDepthStencilMode", reinterpret_cast<uint64_t>(texture_depth_stencil)},
        HostImport{"nvnTextureBuilderGetStorageSize", reinterpret_cast<uint64_t>(texture_layout_value<&nvn_texlayout::size>)},
        HostImport{"nvnTextureBuilderGetStorageAlignment", reinterpret_cast<uint64_t>(texture_layout_value<&nvn_texlayout::align>)},
        HostImport{"nvnTextureInitialize", reinterpret_cast<uint64_t>(texture_initialize)},
        HostImport{"nvnTextureFinalize", reinterpret_cast<uint64_t>(texture_finalize)},
        HostImport{"nvnTextureGetFlags", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::flags, NVNtextureFlags>)},
        HostImport{"nvnTextureGetFormat", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::format, NVNformat>)},
        HostImport{"nvnTextureGetSwizzle", reinterpret_cast<uint64_t>(get_texture_swizzle<tex_t, NVNtexture>)},
        HostImport{"nvnTextureBuilderGetSwizzle", reinterpret_cast<uint64_t>(get_texture_swizzle<tex_builder_t, NVNtextureBuilder>)},
        HostImport{"nvnTextureGetTarget", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::target, NVNtextureTarget>)},
        HostImport{"nvnTextureGetWidth", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::width, int>)},
        HostImport{"nvnTextureGetHeight", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::height, int>)},
        HostImport{"nvnTextureGetDepth", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::depth, int>)},
        HostImport{"nvnTextureGetLevels", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::levels, int>)},
        HostImport{"nvnTextureGetSamples", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::samples, int>)},
        HostImport{"nvnTextureGetStride", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::stride, ptrdiff_t>)},
        HostImport{"nvnTextureGetStorageSize", reinterpret_cast<uint64_t>(get_texture_storage_size)},
        HostImport{"nvnTextureGetZCullStorageSize", reinterpret_cast<uint64_t>(get_texture_zcull_size)},
        HostImport{"nvnTextureWriteTexels", reinterpret_cast<uint64_t>(write_texels)},
        HostImport{"nvnTextureReadTexels", reinterpret_cast<uint64_t>(read_texels)},
        HostImport{"nvnTextureReadTexelsStrided", reinterpret_cast<uint64_t>(read_texels_strided)},
        HostImport{"nvnTextureWriteTexelsStrided", reinterpret_cast<uint64_t>(write_texels_strided)},
        HostImport{"nvnTextureFlushTexels", reinterpret_cast<uint64_t>(flush_texels)},
        HostImport{"nvnTextureBuilderGetStorageClass", reinterpret_cast<uint64_t>(get_storage_class<NVNtextureBuilder>)},
        HostImport{"nvnTextureGetStorageClass", reinterpret_cast<uint64_t>(get_storage_class<NVNtexture>)},
        HostImport{"nvnTextureGetTextureAddress", reinterpret_cast<uint64_t>(get_texture_address)},
        HostImport{"nvnTextureViewSetDefaults", reinterpret_cast<uint64_t>(view_defaults)},
        HostImport{"nvnTextureViewSetLevels", reinterpret_cast<uint64_t>(view_levels)},
        HostImport{"nvnTextureViewSetLayers", reinterpret_cast<uint64_t>(view_layers)},
        HostImport{"nvnTextureViewSetFormat", reinterpret_cast<uint64_t>(view_format)},
        HostImport{"nvnTextureViewSetTarget", reinterpret_cast<uint64_t>(view_target)},
        HostImport{"nvnTextureViewSetDepthStencilMode", reinterpret_cast<uint64_t>(view_depth_stencil)},
        HostImport{"nvnTextureViewSetSwizzle", reinterpret_cast<uint64_t>(view_swizzle)},
        HostImport{"nvnTextureViewGetLevels", reinterpret_cast<uint64_t>(view_get_levels)},
        HostImport{"nvnTextureViewGetLayers", reinterpret_cast<uint64_t>(view_get_layers)},
        HostImport{"nvnTextureViewGetFormat", reinterpret_cast<uint64_t>(view_get_format)},
        HostImport{"nvnTextureViewGetTarget", reinterpret_cast<uint64_t>(view_get_target)},
        HostImport{"nvnTextureViewGetDepthStencilMode", reinterpret_cast<uint64_t>(view_get_depth_stencil)},
        HostImport{"nvnTextureViewGetSwizzle", reinterpret_cast<uint64_t>(view_get_swizzle)},
        HostImport{"nvnTextureGetViewOffset", reinterpret_cast<uint64_t>(get_view_offset)},
        HostImport{"nvnWindowBuilderSetDevice", reinterpret_cast<uint64_t>(window_device)},
        HostImport{"nvnWindowBuilderSetDefaults", reinterpret_cast<uint64_t>(window_defaults)},
        HostImport{"nvnWindowBuilderSetNativeWindow", reinterpret_cast<uint64_t>(window_native)},
        HostImport{"nvnWindowBuilderSetTextures", reinterpret_cast<uint64_t>(window_textures)},
        HostImport{"nvnWindowBuilderSetNumActiveTextures", reinterpret_cast<uint64_t>(window_active_textures)},
        HostImport{"nvnWindowBuilderSetPresentInterval", reinterpret_cast<uint64_t>(window_interval)},
        HostImport{"nvnWindowInitialize", reinterpret_cast<uint64_t>(window_initialize)},
        HostImport{"nvnWindowFinalize", reinterpret_cast<uint64_t>(window_finalize)},
        HostImport{"nvnWindowGetPresentInterval", reinterpret_cast<uint64_t>(get_present_interval)},
        HostImport{"nvnWindowSetPresentInterval", reinterpret_cast<uint64_t>(set_present_interval)},
        HostImport{"nvnWindowSetCrop", reinterpret_cast<uint64_t>(set_window_crop)},
        HostImport{"nvnWindowGetCrop", reinterpret_cast<uint64_t>(get_window_crop)},
        HostImport{"nvnWindowSetNumActiveTextures", reinterpret_cast<uint64_t>(set_active_textures)},
        HostImport{"nvnWindowGetNumActiveTextures", reinterpret_cast<uint64_t>(get_active_textures)},
        HostImport{"nvnWindowAcquireTexture", reinterpret_cast<uint64_t>(window_acquire_texture)},
        HostImport{"nvnQueueAcquireTexture", reinterpret_cast<uint64_t>(queue_acquire_texture)},
        HostImport{"nvnQueuePresentTexture", reinterpret_cast<uint64_t>(queue_present_texture)},
        HostImport{"nvnQueueBuilderSetDevice", reinterpret_cast<uint64_t>(queue_parameter<&queue_builder_t::dev, NVNdevice *>)},
        HostImport{"nvnQueueBuilderSetDefaults", reinterpret_cast<uint64_t>(queue_defaults)},
        HostImport{"nvnQueueBuilderSetFlags", reinterpret_cast<uint64_t>(queue_parameter<&queue_builder_t::flags, int>)},
        HostImport{"nvnQueueBuilderSetCommandMemorySize", reinterpret_cast<uint64_t>(queue_parameter<&queue_builder_t::cmd_sz, size_t>)},
        HostImport{"nvnQueueBuilderSetComputeMemorySize", reinterpret_cast<uint64_t>(queue_parameter<&queue_builder_t::comp_sz, size_t>)},
        HostImport{"nvnQueueBuilderSetControlMemorySize", reinterpret_cast<uint64_t>(queue_parameter<&queue_builder_t::ctl_sz, size_t>)},
        HostImport{"nvnQueueBuilderSetCommandFlushThreshold", reinterpret_cast<uint64_t>(queue_parameter<&queue_builder_t::flush, size_t>)},
        HostImport{"nvnQueueBuilderGetQueueMemorySize", reinterpret_cast<uint64_t>(queue_memory_size)},
        HostImport{"nvnQueueBuilderSetQueueMemory", reinterpret_cast<uint64_t>(queue_memory)},
        HostImport{"nvnQueueInitialize", reinterpret_cast<uint64_t>(queue_initialize)},
        HostImport{"nvnQueueFinalize", reinterpret_cast<uint64_t>(queue_finalize)},
        HostImport{"nvnQueueGetError", reinterpret_cast<uint64_t>(queue_error)},
        HostImport{"nvnQueueFinish", reinterpret_cast<uint64_t>(queue_finish)},
        HostImport{"nvnQueueFlush", reinterpret_cast<uint64_t>(queue_flush)},
        HostImport{"nvnQueueSubmitCommands", reinterpret_cast<uint64_t>(queue_submit)},
        HostImport{"nvnQueueFenceSync", reinterpret_cast<uint64_t>(queue_fence_sync)},
        HostImport{"nvnQueueWaitSync", reinterpret_cast<uint64_t>(queue_wait_sync)},
        HostImport{"nvnSyncInitialize", reinterpret_cast<uint64_t>(sync_initialize)},
        HostImport{"nvnEventBuilderSetDefaults", reinterpret_cast<uint64_t>(event_defaults)},
        HostImport{"nvnEventBuilderSetStorage", reinterpret_cast<uint64_t>(event_storage)},
        HostImport{"nvnEventInitialize", reinterpret_cast<uint64_t>(event_initialize)},
        HostImport{"nvnEventFinalize", reinterpret_cast<uint64_t>(event_finalize)},
        HostImport{"nvnEventGetMemoryPool", reinterpret_cast<uint64_t>(event_pool)},
        HostImport{"nvnEventGetMemoryOffset", reinterpret_cast<uint64_t>(event_offset)},
        HostImport{"nvnEventGetValue", reinterpret_cast<uint64_t>(event_value)},
        HostImport{"nvnEventSignal", reinterpret_cast<uint64_t>(event_signal)},
        HostImport{"nvnSyncFinalize", reinterpret_cast<uint64_t>(sync_finalize)},
        HostImport{"nvnSyncWait", reinterpret_cast<uint64_t>(sync_wait)},
        HostImport{"nvnProgramInitialize", reinterpret_cast<uint64_t>(program_initialize)},
        HostImport{"nvnProgramFinalize", reinterpret_cast<uint64_t>(program_finalize)},
        HostImport{"nvnProgramSetShaders", reinterpret_cast<uint64_t>(program_shaders)},
        HostImport{"nvnProgramSetShadersExt", reinterpret_cast<uint64_t>(program_shaders_ext)},
        HostImport{"nvnCommandBufferInitialize", reinterpret_cast<uint64_t>(command_initialize)},
        HostImport{"nvnCommandBufferFinalize", reinterpret_cast<uint64_t>(command_finalize)},
        HostImport{"nvnCommandBufferSetMemoryCallback", reinterpret_cast<uint64_t>(command_callback)},
        HostImport{"nvnCommandBufferSetMemoryCallbackData", reinterpret_cast<uint64_t>(command_callback_data)},
        HostImport{"nvnCommandBufferSetCommandMemoryCallbackEnabled",
                   reinterpret_cast<uint64_t>(command_memory_callback_enabled)},
        HostImport{"nvnCommandBufferSetPointSize", reinterpret_cast<uint64_t>(command_point_size)},
        HostImport{"nvnCommandBufferAddCommandMemory", reinterpret_cast<uint64_t>(command_memory)},
        HostImport{"nvnCommandBufferAddControlMemory", reinterpret_cast<uint64_t>(command_control_memory)},
        HostImport{"nvnCommandBufferGetCommandMemoryUsed", reinterpret_cast<uint64_t>(command_memory_used)},
        HostImport{"nvnCommandBufferGetCommandMemoryFree", reinterpret_cast<uint64_t>(command_memory_free)},
        HostImport{"nvnCommandBufferGetCommandMemorySize", reinterpret_cast<uint64_t>(command_memory_size)},
        HostImport{"nvnCommandBufferGetControlMemoryUsed", reinterpret_cast<uint64_t>(command_control_used)},
        HostImport{"nvnCommandBufferGetControlMemoryFree", reinterpret_cast<uint64_t>(command_control_size)},
        HostImport{"nvnCommandBufferGetControlMemorySize", reinterpret_cast<uint64_t>(command_control_size)},
        HostImport{"nvnCommandBufferBeginRecording", reinterpret_cast<uint64_t>(command_begin)},
        HostImport{"nvnCommandBufferEndRecording", reinterpret_cast<uint64_t>(command_end)},
        HostImport{"nvnCommandBufferIsRecording", reinterpret_cast<uint64_t>(command_is_recording)},
        HostImport{"nvnCommandBufferCallCommands", reinterpret_cast<uint64_t>(command_call)},
        HostImport{"nvnCommandBufferSetRenderTargets", reinterpret_cast<uint64_t>(command_targets)},
        HostImport{"nvnCommandBufferClearColor", reinterpret_cast<uint64_t>(command_clear_color)},
        HostImport{"nvnCommandBufferClearDepthStencil", reinterpret_cast<uint64_t>(command_clear_depth_stencil)},
        HostImport{"nvnCommandBufferSetRenderEnableConditional", reinterpret_cast<uint64_t>(command_render_conditional)},
        HostImport{"nvnCommandBufferReportCounter", reinterpret_cast<uint64_t>(command_report_counter)},
        HostImport{"nvnCommandBufferResetCounter", reinterpret_cast<uint64_t>(command_reset_counter)},
        HostImport{"nvnCommandBufferSignalEvent", reinterpret_cast<uint64_t>(command_signal_event)},
        HostImport{"nvnCommandBufferSetTiledCacheAction", reinterpret_cast<uint64_t>(tiled_cache_action)},
        HostImport{"nvnCommandBufferSetTiledCacheTileSize", reinterpret_cast<uint64_t>(tiled_cache_size)},
        HostImport{"nvnCommandBufferClearTexture", reinterpret_cast<uint64_t>(command_clear_texture)},
        HostImport{"nvnCommandBufferCopyTextureToTexture", reinterpret_cast<uint64_t>(command_copy_textures)},
        HostImport{"nvnDlssNetworkBuilderSetDefaults", reinterpret_cast<uint64_t>(dlss_builder_defaults)},
        HostImport{"nvnDlssNetworkBuilderSetDevice", reinterpret_cast<uint64_t>(dlss_builder_device)},
        HostImport{"nvnDlssNetworkBuilderSetOutputResolution", reinterpret_cast<uint64_t>(dlss_builder_output)},
        HostImport{"nvnDlssNetworkBuilderSetMethod", reinterpret_cast<uint64_t>(dlss_builder_method)},
        HostImport{"nvnDlssNetworkBuilderSetPreset", reinterpret_cast<uint64_t>(dlss_builder_hint)},
        HostImport{"nvnDlssNetworkBuilderSetMaxEvaluationEntries", reinterpret_cast<uint64_t>(dlss_builder_hint)},
        HostImport{"nvnDlssNetworkBuilderSetFlags", reinterpret_cast<uint64_t>(dlss_builder_flags)},
        HostImport{"nvnDlssNetworkBuilderSetTextureIDs", reinterpret_cast<uint64_t>(dlss_builder_ids)},
        HostImport{"nvnDlssNetworkBuilderSetStorage", reinterpret_cast<uint64_t>(dlss_builder_storage)},
        HostImport{"nvnDlssNetworkBuilderGetStorageSize", reinterpret_cast<uint64_t>(dlss_builder_storage_size)},
        HostImport{"nvnDlssNetworkBuilderGetOptimalSettings", reinterpret_cast<uint64_t>(dlss_optimal_settings)},
        HostImport{"nvnDlssNetworkInitialize", reinterpret_cast<uint64_t>(dlss_initialize)},
        HostImport{"nvnDlssNetworkFinalize", reinterpret_cast<uint64_t>(dlss_finalize)},
        HostImport{"nvnDlssNetworkResize", reinterpret_cast<uint64_t>(dlss_resize)},
        HostImport{"nvnDlssParametersSetDefaults", reinterpret_cast<uint64_t>(dlss_params_defaults)},
        HostImport{"nvnDlssParametersSetInputColor", reinterpret_cast<uint64_t>(dlss_texture<DLSS_COLOR>)},
        HostImport{"nvnDlssParametersSetDepth", reinterpret_cast<uint64_t>(dlss_texture<DLSS_DEPTH>)},
        HostImport{"nvnDlssParametersSetMotionVectors", reinterpret_cast<uint64_t>(dlss_texture<DLSS_MOTION>)},
        HostImport{"nvnDlssParametersSetOutputColor", reinterpret_cast<uint64_t>(dlss_texture<DLSS_OUTPUT>)},
        HostImport{"nvnDlssParametersSetBiasCurrentColorMask", reinterpret_cast<uint64_t>(dlss_texture<DLSS_BIAS>)},
        HostImport{"nvnDlssParametersSetExposureTexture", reinterpret_cast<uint64_t>(dlss_texture<DLSS_EXPOSURE>)},
        HostImport{"nvnDlssParametersSetInputSubrectangleSize", reinterpret_cast<uint64_t>(dlss_input_size)},
        HostImport{"nvnDlssParametersSetInputColorSubrectangleBase", reinterpret_cast<uint64_t>(dlss_texture_offset<DLSS_COLOR>)},
        HostImport{"nvnDlssParametersSetDepthSubrectangleBase", reinterpret_cast<uint64_t>(dlss_texture_offset<DLSS_DEPTH>)},
        HostImport{"nvnDlssParametersSetMotionVectorSubrectangleBase", reinterpret_cast<uint64_t>(dlss_texture_offset<DLSS_MOTION>)},
        HostImport{"nvnDlssParametersSetOutputSubrectangleBase", reinterpret_cast<uint64_t>(dlss_texture_offset<DLSS_OUTPUT>)},
        HostImport{"nvnDlssParametersSetBiasCurrentColorSubrectangleBase", reinterpret_cast<uint64_t>(dlss_texture_offset<DLSS_BIAS>)},
        HostImport{"nvnDlssParametersSetMotionVectorScale", reinterpret_cast<uint64_t>(dlss_motion_scale)},
        HostImport{"nvnDlssParametersSetJitterOffset", reinterpret_cast<uint64_t>(dlss_jitter)},
        HostImport{"nvnDlssParametersSetPreExposure", reinterpret_cast<uint64_t>(dlss_pre_exposure)},
        HostImport{"nvnDlssParametersSetHistoryReset", reinterpret_cast<uint64_t>(dlss_history_reset)},
        HostImport{"nvnDlssParametersSetEvaluationIndex", reinterpret_cast<uint64_t>(dlss_evaluation_index)},
        HostImport{"nvnCommandBufferEvaluateDlss", reinterpret_cast<uint64_t>(command_evaluate_dlss)},
        HostImport{"nvnCommandBufferCopyTextureToBuffer", reinterpret_cast<uint64_t>(command_read_texture)},
        HostImport{"nvnCommandBufferCopyBufferToTexture", reinterpret_cast<uint64_t>(command_upload_texture)},
        HostImport{"nvnCommandBufferBindVertexBuffer", reinterpret_cast<uint64_t>(command_vertex_buffer)},
        HostImport{"nvnCommandBufferBindVertexBuffers", reinterpret_cast<uint64_t>(command_vertex_buffers)},
        HostImport{"nvnCommandBufferBindVertexAttribState", reinterpret_cast<uint64_t>(command_vertex_attributes)},
        HostImport{"nvnCommandBufferBindVertexStreamState", reinterpret_cast<uint64_t>(command_vertex_streams)},
        HostImport{"nvnCommandBufferBindUniformBuffer", reinterpret_cast<uint64_t>(command_uniform)},
        HostImport{"nvnCommandBufferBindStorageBuffer", reinterpret_cast<uint64_t>(command_storage)},
        HostImport{"nvnCommandBufferBindStorageBuffers", reinterpret_cast<uint64_t>(command_storage_buffers)},
        HostImport{"nvnCommandBufferUpdateUniformBuffer", reinterpret_cast<uint64_t>(command_update_uniform)},
        HostImport{"nvnCommandBufferBindProgram", reinterpret_cast<uint64_t>(command_program)},
        HostImport{"nvnCommandBufferSetTexturePool", reinterpret_cast<uint64_t>(command_bind_pool<NVNtexturePool, OP_SET_TEX_POOL>)},
        HostImport{"nvnCommandBufferSetSamplerPool", reinterpret_cast<uint64_t>(command_bind_pool<NVNsamplerPool, OP_SET_SAMP_POOL>)},
        HostImport{"nvnCommandBufferBindTexture", reinterpret_cast<uint64_t>(command_texture)},
        HostImport{"nvnCommandBufferBindTextures", reinterpret_cast<uint64_t>(command_textures<false>)},
        HostImport{"nvnCommandBufferBindTexturesDeferred", reinterpret_cast<uint64_t>(command_textures<true>)},
        HostImport{"nvnCommandBufferBindImage", reinterpret_cast<uint64_t>(command_image)},
        HostImport{"nvnCommandBufferBindImages", reinterpret_cast<uint64_t>(command_images)},
        HostImport{"nvnCommandBufferSetViewport", reinterpret_cast<uint64_t>(command_viewport)},
        HostImport{"nvnCommandBufferSetViewports", reinterpret_cast<uint64_t>(command_viewports)},
        HostImport{"nvnCommandBufferSetScissor", reinterpret_cast<uint64_t>(command_scissor)},
        HostImport{"nvnCommandBufferSetScissors", reinterpret_cast<uint64_t>(command_scissors)},
        HostImport{"nvnCommandBufferSetDepthRange", reinterpret_cast<uint64_t>(command_depth_range)},
        HostImport{"nvnCommandBufferSetDepthRanges", reinterpret_cast<uint64_t>(command_depth_ranges)},
        HostImport{"nvnCommandBufferBarrier", reinterpret_cast<uint64_t>(command_barrier)},
        HostImport{"nvnCommandBufferPushDebugGroupDynamic", reinterpret_cast<uint64_t>(command_push_debug_group)},
        HostImport{"nvnCommandBufferPushDebugGroupStatic", reinterpret_cast<uint64_t>(command_push_debug_group)},
        HostImport{"nvnCommandBufferPushDebugGroup", reinterpret_cast<uint64_t>(command_push_debug_group)},
        HostImport{"nvnCommandBufferPopDebugGroup", reinterpret_cast<uint64_t>(command_pop_debug_group)},
        HostImport{"nvnCommandBufferPopDebugGroupId", reinterpret_cast<uint64_t>(command_pop_debug_group_id)},
        HostImport{"nvnCommandBufferSaveZCullData", reinterpret_cast<uint64_t>(command_zcull_data)},
        HostImport{"nvnCommandBufferRestoreZCullData", reinterpret_cast<uint64_t>(command_zcull_data)},
        HostImport{"nvnCommandBufferDispatchCompute", reinterpret_cast<uint64_t>(command_dispatch)},
        HostImport{"nvnCommandBufferSetShaderScratchMemory", reinterpret_cast<uint64_t>(command_shader_scratch)},
        HostImport{"nvnCommandBufferSetPolygonOffsetClamp", reinterpret_cast<uint64_t>(command_polygon_offset)},
        HostImport{"nvnCommandBufferSetStencilValueMask", reinterpret_cast<uint64_t>(command_stencil<0>)},
        HostImport{"nvnCommandBufferSetStencilMask", reinterpret_cast<uint64_t>(command_stencil<1>)},
        HostImport{"nvnCommandBufferSetStencilRef", reinterpret_cast<uint64_t>(command_stencil<2>)},
        HostImport{"nvnCommandBufferSetAlphaRef", reinterpret_cast<uint64_t>(command_alpha_reference)},
        HostImport{"nvnCommandBufferSetDepthClamp", reinterpret_cast<uint64_t>(command_depth_clamp)},
        HostImport{"nvnCommandBufferSetConservativeRasterEnable", reinterpret_cast<uint64_t>(command_conservative_raster)},
        HostImport{"nvnCommandBufferSetDepthBounds", reinterpret_cast<uint64_t>(command_depth_bounds)},
        HostImport{"nvnCommandBufferSetSampleMask", reinterpret_cast<uint64_t>(command_sample_mask)},
        HostImport{"nvnCommandBufferSetLineWidth", reinterpret_cast<uint64_t>(command_line_width)},
        HostImport{"nvnCommandBufferSetViewportSwizzles", reinterpret_cast<uint64_t>(command_viewport_swizzles)},
        HostImport{"nvnCommandBufferSetRenderEnable", reinterpret_cast<uint64_t>(command_render_enable)},
        HostImport{"nvnCommandBufferSetRasterizerDiscard", reinterpret_cast<uint64_t>(command_rasterizer_discard)},
        HostImport{"nvnCommandBufferSetPrimitiveRestart", reinterpret_cast<uint64_t>(command_primitive_restart)},
        HostImport{"nvnCommandBufferSetBlendColor", reinterpret_cast<uint64_t>(command_blend_color)},
        HostImport{"nvnCommandBufferClearDepthStencil", reinterpret_cast<uint64_t>(command_clear_depth)},
        HostImport{"nvnCommandBufferSetCopyRowStride", reinterpret_cast<uint64_t>(command_copy_stride<0>)},
        HostImport{"nvnCommandBufferSetCopyImageStride", reinterpret_cast<uint64_t>(command_copy_stride<1>)},
        HostImport{"nvnCommandBufferClearBuffer", reinterpret_cast<uint64_t>(command_clear_buffer)},
        HostImport{"nvnCommandBufferCopyBufferToBuffer", reinterpret_cast<uint64_t>(command_copy_buffer)},
        HostImport{"nvnCommandBufferDrawArrays", reinterpret_cast<uint64_t>(command_draw)},
        HostImport{"nvnCommandBufferDrawArraysInstanced", reinterpret_cast<uint64_t>(command_draw_instanced)},
        HostImport{"nvnCommandBufferDrawElements", reinterpret_cast<uint64_t>(command_draw_indexed)},
        HostImport{"nvnCommandBufferDrawElementsBaseVertex", reinterpret_cast<uint64_t>(command_draw_indexed_base)},
        HostImport{"nvnCommandBufferDrawElementsInstanced", reinterpret_cast<uint64_t>(command_draw_indexed_instanced)},
        HostImport{"nvnCommandBufferDrawElementsIndirect", reinterpret_cast<uint64_t>(command_draw_indexed_indirect)},
        HostImport{"nvnCommandBufferBindBlendState", reinterpret_cast<uint64_t>(command_state<NVNblendState, blend_st, 0>)},
        HostImport{"nvnCommandBufferBindColorState", reinterpret_cast<uint64_t>(command_state<NVNcolorState, color_st, 1>)},
        HostImport{"nvnCommandBufferBindChannelMaskState", reinterpret_cast<uint64_t>(command_state<NVNchannelMaskState, chmask_st, 2>)},
        HostImport{"nvnCommandBufferBindMultisampleState", reinterpret_cast<uint64_t>(command_state<NVNmultisampleState, ms_st, 3>)},
        HostImport{"nvnCommandBufferBindPolygonState", reinterpret_cast<uint64_t>(command_state<NVNpolygonState, poly_st, 4>)},
        HostImport{"nvnCommandBufferBindDepthStencilState", reinterpret_cast<uint64_t>(command_state<NVNdepthStencilState, ds_st, 5>)},
    };
    for (const auto &entry : implemented)
        if (entry.name == name) return reinterpret_cast<PFNNVNGENERICFUNCPTRPROC>(entry.address);
    for (const auto &entry : state_entries)
        if (entry.name == name) return reinterpret_cast<PFNNVNGENERICFUNCPTRPROC>(entry.address);

    // The SDK queries its whole function table eagerly. An unresolved entry
    // must report when invoked, with its own name and no guessed return ABI.
    static std::map<std::string, std::unique_ptr<GuestCode>, std::less<>> unresolved;
    const GraphicsGuard lock(__func__);
    try {
        auto [entry, inserted] = unresolved.try_emplace(name);
        if (inserted) {
            struct Thunk {
                uint32_t code[4];
                const char *function;
                void (*abort)(const char *);
            } thunk{{0x58000080, 0x580000b0, 0xd61f0200, 0xd503201f}, entry->first.c_str(), unsupported_nvn};
            entry->second = std::make_unique<GuestCode>(&thunk, sizeof(thunk));
        }
        return reinterpret_cast<PFNNVNGENERICFUNCPTRPROC>(entry->second->entry(0));
    } catch (const std::exception &) {
        unsupported_nvn(name);
    }
}

} // namespace

extern "C" int nvn_host_write_texture(const void *texture, const void *source, int width, int height,
                                      size_t row, int *texture_width, int *texture_height)
{
    if (!windows_guest_readable(reinterpret_cast<uintptr_t>(texture), sizeof(tex_t))) return -1;
    const auto &image = *static_cast<const tex_t *>(texture);
    if (image.magic != MAGIC('T', 'E', 'X', 0)) return -1;
    if (texture_width) *texture_width = image.d.width;
    if (texture_height) *texture_height = image.d.height;
    if (source) {
        const NVNcopyRegion region{0, 0, 0, width, height, 1};
        transfer_texels<false>(static_cast<const NVNtexture *>(texture), nullptr, &region, source, row, 0, true);
    }
    return image.d.format;
}

extern "C" int nvn_host_signal_sync(void *sync)
{
    if (!windows_guest_writable(reinterpret_cast<uintptr_t>(sync), sizeof(sync_t))) return -1;
    const GraphicsGuard lock(__func__);
    auto &state = *static_cast<sync_t *>(sync);
    if (state.magic != sync_magic) return -1;
    state.fence = 0;
    state.fenced = 1;
    return 0;
}

void test_windows_graphics_locks()
{
    {
        SubmissionUpdates updates;
        nvn_d3d12::Replay replay;
        replay.add_color_target(1, 4, 4);
        updates.accepting = true;
        updates.targets.push_back({2, 4, 4});
        updates.targets.push_back({3, 4, 4});
        bool queued = false;
        std::jthread caller([&] { queued = updates.retire(1); });
        updates.finish_recording();
        caller.join();
        if (!queued || !updates.retire(2) || !replay.has_color_target(1))
            throw std::runtime_error("NVN texture released before submission finished");
        updates.publish(replay);
        if (replay.has_color_target(1) || replay.has_color_target(2) || !replay.has_color_target(3) ||
            updates.retire(3))
            throw std::runtime_error("Incorrect NVN texture retirement order");
        updates.accepting = true;
        std::jthread empty([&] { queued = updates.retire(3); });
        updates.publish(replay);
        empty.join();
        if (queued || !replay.has_color_target(3))
            throw std::runtime_error("Empty NVN submission accepted a retirement");
        std::puts("NVN texture retirement after recording passed");
    }
    constexpr unsigned workers = 4, rounds = 128;
    alignas(8) std::array<std::array<uint8_t, 64>, workers> memory{};
    unsigned submissions = 0;
    std::atomic<bool> failed = false;
    {
        std::array<std::jthread, workers> threads;
        for (unsigned i = 0; i < workers; ++i) {
            threads[i] = std::jthread([&, i] {
                auto *first = memory[i].data();
                auto *second = first + 32;
                const auto handle = reinterpret_cast<uint64_t>(first);
                const auto next = reinterpret_cast<uint64_t>(second);
                for (unsigned round = 0; round < rounds; ++round) {
                    CommandState state{};
                    state.begin = state.segment = first;
                    state.cur = first + 16;
                    register_command_segment(state, second);
                    state.segment = second;
                    state.cur = second + 8;
                    register_command_segment(state, nullptr);
                    if (round % 2 == 0)
                        device_finalize_command_handle(nullptr, handle);
                    const std::lock_guard rendering(graphics_lock);
                    ++submissions;
                    const std::lock_guard records(recordings_lock);
                    const auto a = recordings.find(handle), b = recordings.find(next);
                    if (round % 2 == 0) {
                        if (a != recordings.end() || b != recordings.end()) failed = true;
                        continue;
                    }
                    if (a == recordings.end() || b == recordings.end() ||
                        a->second.next != next || b->second.handle != handle ||
                        b->second.bytes.size() != 8 || b->second.next)
                        failed = true;
                }
            });
        }
    }
    pool_t pool{};
    pool.mem = memory[0].data();
    pool.size = sizeof(memory);
    pool_finalize(reinterpret_cast<NVNmemoryPool *>(&pool));
    if (failed || submissions != workers * rounds || !recordings.empty())
        throw std::runtime_error("Concurrent NVN recording or pool retirement failed");
    std::puts("Concurrent NVN recordings, graphics handoff and pool retirement passed");
    NVNcommandBuffer command{};
    NVNdevice device{};
    command_initialize(&command, &device);
    pool.magic = MAGIC('P', 'O', 'O', 'L');
    pool.mem = memory[0].data();
    pool.size = memory[0].size();
    NVNeventBuilder builder{};
    NVNevent event{};
    auto *storage = reinterpret_cast<NVNmemoryPool *>(&pool);
    event_storage(&builder, storage, 4);
    if (!event_initialize(&event, &builder) || event_pool(&event) != storage || event_offset(&event) != 4)
        throw std::runtime_error("NVN event storage query failed");
    event_finalize(&event);
    TexelBlockRegion blocks{};
    int bw, bh;
    const int bpb = nvn_fmt_bpb(NVN_FORMAT_RGTC1_UNORM, &bw, &bh);
    if (!texel_blocks({0, 384, 0, 512, 126, 1}, 2560, 2560, bw, bh, bpb, blocks) ||
        blocks.x || blocks.y != 96 || blocks.bytes != 1024 || blocks.rows != 32 ||
        !texel_blocks({4, 0, 0, 5, 1, 1}, 16, 16, bw, bh, bpb, blocks) ||
        blocks.x != 8 || blocks.bytes != 16 || blocks.rows != 1 ||
        texel_blocks({4, 0, 0, 13, 1, 1}, 16, 16, bw, bh, bpb, blocks))
        throw std::runtime_error("NVN compressed texel region accounting failed");
    std::puts("NVN partial compressed block extents passed");
    NVNtextureBuilder tex{};
    texture_swizzle(&tex, NVN_TEXTURE_SWIZZLE_B, NVN_TEXTURE_SWIZZLE_G, NVN_TEXTURE_SWIZZLE_R, NVN_TEXTURE_SWIZZLE_A);
    NVNtextureSwizzle red{}, blue{};
    get_texture_swizzle<tex_builder_t>(&tex, &red, nullptr, &blue, nullptr);
    if (red != NVN_TEXTURE_SWIZZLE_B || blue != NVN_TEXTURE_SWIZZLE_R)
        throw std::runtime_error("NVN builder swizzle query failed");
    const auto set_width = reinterpret_cast<decltype(&command_line_width)>(
        lookup_nvn(&device, "nvnCommandBufferSetLineWidth"));
    for (unsigned round = 0; round < 2; ++round) {
        command_memory(&command, reinterpret_cast<NVNmemoryPool *>(&pool), 0, 32);
        if (command_memory_size(&command) != 32) throw std::runtime_error("NVN command capacity changed");
        command_begin(&command);
        set_width(&command, 1.f);
        set_width(&command, 2.f);
        set_width(&command, 0.5f);
        set_width(&command, 1.f);
        command_record(&command, OP_CLEAR_BUF, sizeof(p_clear_buf));
        const auto handle = command_end(&command);
        const auto &first = recordings.at(handle);
        if (handle != reinterpret_cast<uint64_t>(pool.mem) || first.bytes.size() != 16 ||
            recordings.size() != 2 || !recordings.at(first.next).storage || !pending_segments.empty() ||
            command_memory_used(&command) != 56 || command_memory_size(&command) != 56)
            throw std::runtime_error("Borrowed command segment did not follow its guest handle");
        if (round) device_finalize_command_handle(nullptr, handle);
    }
    command_finalize(&command);
    if (!recordings.empty()) throw std::runtime_error("Borrowed command memory leaked after retirement");
    std::puts("NVN command overflow, guest address reuse and handle retirement passed");
}

void test_windows_fsr3()
{
    if (_putenv_s("DM_WINDOWS_UPSCALER", "fsr3"))
        throw std::runtime_error("Could not select FSR 3.1 for the NVN test");
    initialize_graphics(nullptr, 0);
    if (const auto *missing = renderer->fsr3_unavailable()) throw std::runtime_error(missing);
    static unsigned pipeline_builds;
    pipeline_builds = 0;
    nvn_d3d12::GuestAccess access{};
    access.pipeline_creation = [](bool active) noexcept { if (active) ++pipeline_builds; };
    renderer->set_guest_access(access);

    NVNdeviceBuilder device_builder{};
    NVNdevice device{};
    device_defaults(&device_builder);
    device_initialize(&device, &device_builder);
    NVNqueueBuilder queue_config{};
    NVNqueue queue{};
    queue_defaults(&queue_config);
    queue_parameter<&queue_builder_t::dev>(&queue_config, &device);
    if (!queue_initialize(&queue, &queue_config)) throw std::runtime_error("Could not create the NVN test queue");
    NVNcommandBuffer command{};
    command_initialize(&command, &device);

    const auto settings = reinterpret_cast<decltype(&dlss_optimal_settings)>(
        lookup_nvn(&device, "nvnDlssNetworkBuilderGetOptimalSettings"));
    const auto evaluate = reinterpret_cast<decltype(&command_evaluate_dlss)>(
        lookup_nvn(&device, "nvnCommandBufferEvaluateDlss"));
    const auto make_texture = [](uint64_t serial, int format, int size) {
        tex_t result{};
        result.magic = MAGIC('T', 'E', 'X', 0);
        result.serial = serial;
        result.d.target = NVN_TEXTURE_TARGET_2D;
        result.d.format = format;
        result.d.width = result.d.height = size;
        result.d.depth = result.d.levels = 1;
        nvn_tex_layout(&result.d, &result.L);
        return result;
    };
    const auto nvn_texture = [](const tex_t &object) { return reinterpret_cast<const NVNtexture *>(&object); };

    constexpr int output = 192;
    DlssNetwork builder{}, network{};
    dlss_builder_defaults(&builder);
    dlss_builder_output(&builder, output, output);
    dlss_builder_flags(&builder, 0x4a); // Render-size motion, reversed depth and automatic exposure.
    struct Preset { const char *name; int input; };
    const Preset presets[]{{"quality", 128}, {"balanced", 113}, {"performance", 96}};
    uint64_t serial = 1;
    for (const auto &preset : presets) {
        int width, height, max_w, max_h, min_w, min_h;
        if (_putenv_s("DM_WINDOWS_UPSCALE_QUALITY", preset.name) ||
            !settings(&builder, &width, &height, &max_w, &max_h, &min_w, &min_h, nullptr) ||
            width != preset.input || height != width || max_w != width || max_h != height ||
            min_w != width || min_h != height || !dlss_initialize(&network, &builder))
            throw std::runtime_error("FSR 3.1 NVN builder returned an incorrect render resolution");

        const auto color = make_texture(serial++, NVN_FORMAT_RGBA8, width);
        const auto depth = make_texture(serial++, NVN_FORMAT_DEPTH32F, width);
        const auto motion = make_texture(serial++, NVN_FORMAT_RG16F, width);
        const auto destination = make_texture(serial++, NVN_FORMAT_RGBA8_SRGB, output);
        DlssParameters parameters{};
        dlss_params_defaults(&parameters);
        dlss_texture<DLSS_COLOR>(&parameters, nvn_texture(color), nullptr);
        dlss_texture<DLSS_DEPTH>(&parameters, nvn_texture(depth), nullptr);
        dlss_texture<DLSS_MOTION>(&parameters, nvn_texture(motion), nullptr);
        dlss_texture<DLSS_OUTPUT>(&parameters, nvn_texture(destination), nullptr);
        dlss_input_size(&parameters, width, height);
        const NVNcopyRegion region{0, 0, 0, width, height, 1};
        const float rgba[]{0.5f, 0.625f, 0.25f, 1};
        const float changed[]{0.25f, 0.5f, 0.625f, 1};
        const float stationary[4]{};
        const auto before = pipeline_builds;
        for (unsigned frame = 0; frame < 3; ++frame) {
            // This fixture has no mapped guest pool. Use the recorder's
            // normal borrowed command storage.
            command_begin(&command);
            command_clear_texture(&command, nvn_texture(color), nullptr, &region, frame == 2 ? changed : rgba, 15);
            command_clear_texture(&command, nvn_texture(motion), nullptr, &region, stationary, 15);
            command_targets(&command, 0, nullptr, nullptr, nvn_texture(depth), nullptr);
            command_clear_depth_stencil(&command, 0.5f, 1, 0, 0);
            dlss_history_reset(&parameters, frame != 1);
            dlss_jitter(&parameters, frame == 1 ? 0.25f : -0.25f, 0.25f);
            evaluate(&command, &network, &parameters);
            const auto handle = command_end(&command);
            queue_submit(&queue, 1, &handle);
            device_finalize_command_handle(&device, handle);
            const auto pixels = renderer->read_color_target(destination.serial);
            constexpr size_t center = (output / 2 * output + output / 2) * 4;
            const std::array expected = frame == 2 ? std::array{137, 188, 207} : std::array{188, 207, 137};
            if (pixels.size() != output * output * 4 ||
                std::abs(std::to_integer<int>(pixels[center]) - expected[0]) > 3 ||
                std::abs(std::to_integer<int>(pixels[center + 1]) - expected[1]) > 3 ||
                std::abs(std::to_integer<int>(pixels[center + 2]) - expected[2]) > 3)
                throw std::runtime_error("FSR 3.1 NVN evaluation returned incorrect sRGB pixels");
        }
        if (preset.input == presets[0].input && pipeline_builds == before)
            throw std::runtime_error("NVN evaluation skipped the FSR 3.1 pipeline");
        std::printf("FSR 3.1 NVN %s preset %dx%d -> %dx%d, sRGB output and history reset passed\n",
                    preset.name, width, height, output, output);
    }
    queue_finalize(&queue);
    command_finalize(&command);
    finalize_graphics();
}

void windows_prewarm_graphics()
{
    const auto *mode = std::getenv("DM_D3D12_STARTUP_PIPELINES");
    if (!mode || (std::string_view(mode) != "full" && std::string_view(mode) != "history") ||
        !_wgetenv(L"DM_D3D12_PIPELINE_CACHE_FILE")) return;
    PipelineProgress progress;
    boot_progress = &progress;
    initialize_graphics(nullptr, 0);
    boot_progress = nullptr;
}

std::span<const HostImport> windows_graphics_imports() noexcept
{
    static const std::array imports{
        HostImport{"_ZN2nv18InitializeGraphicsEPvm", reinterpret_cast<uint64_t>(initialize_graphics)},
        HostImport{"_ZN2nv16FinalizeGraphicsEv", reinterpret_cast<uint64_t>(finalize_graphics)},
        HostImport{"_ZN2nv9InitCheckEv", reinterpret_cast<uint64_t>(check_graphics)},
        HostImport{"nvnBootstrapLoader", reinterpret_cast<uint64_t>(bootstrap_nvn)},
        HostImport{"_ZN2nn2vi10InitializeEv", reinterpret_cast<uint64_t>(initialize_display)},
        HostImport{"_ZN2nn2vi18OpenDefaultDisplayEPPNS0_7DisplayE", reinterpret_cast<uint64_t>(open_default_display)},
        HostImport{"_ZN2nn2vi11CreateLayerEPPNS0_5LayerEPNS0_7DisplayE", reinterpret_cast<uint64_t>(create_layer)},
        HostImport{"_ZN2nn2vi11CreateLayerEPPNS0_5LayerEPNS0_7DisplayEii", reinterpret_cast<uint64_t>(create_sized_layer)},
        HostImport{"_ZN2nn2vi11CreateLayerEPPNS0_5LayerEPNS0_7DisplayEPKNS0_21LayerCreationSettingsE", reinterpret_cast<uint64_t>(create_layer_settings)},
        HostImport{"_ZN2nn2vi15GetNativeWindowEPPvPNS0_5LayerE", reinterpret_cast<uint64_t>(get_native_window)},
        HostImport{"_ZN2nn2vi12SetLayerCropEPNS0_5LayerEiiii", reinterpret_cast<uint64_t>(set_layer_crop)},
        HostImport{"_ZN2nn2vi12DestroyLayerEPNS0_5LayerE", reinterpret_cast<uint64_t>(destroy_layer)},
        HostImport{"_ZN2nn2vi12CloseDisplayEPNS0_7DisplayE", reinterpret_cast<uint64_t>(close_display)},
        HostImport{"_ZN2nn2vi8FinalizeEv", reinterpret_cast<uint64_t>(finalize_display)},
        HostImport{"_ZN2nn2vi32GetDefaultDisplayPanelIdentifierEPNS0_15PanelIdentifierE", reinterpret_cast<uint64_t>(get_panel_identifier)},
    };
    return imports;
}
