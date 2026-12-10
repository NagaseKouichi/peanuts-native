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
}
#include "nvn_obj.h"

#include <windows.h>
#include <nvn.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>

namespace {

std::unique_ptr<nvn_d3d12::Replay> renderer;
std::mutex graphics_lock;
std::map<uint64_t, std::span<const std::byte>> recordings;
struct TextureDescriptor {
    tex_t texture{};
    view_t view{};
};
std::map<uintptr_t, TextureDescriptor> texture_descriptors;
std::map<uintptr_t, samp_par> sampler_descriptors;
constexpr size_t descriptor_size = 32;
GuestShaders shader_cache;

class GameWindow {
public:
    ~GameWindow() { close(); }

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
        const DWORD style = WS_OVERLAPPEDWINDOW;
        RECT bounds{0, 0, width, height};
        HWND handle = nullptr;
        if (registered && AdjustWindowRect(&bounds, style, FALSE)) {
            handle = CreateWindowExW(0, class_name, L"Peanuts Native", style, CW_USEDEFAULT,
                                     CW_USEDEFAULT, bounds.right - bounds.left, bounds.bottom - bounds.top,
                                     nullptr, nullptr, instance, nullptr);
        }
        owner->window_.store(handle);
        SetEvent(ready);
        if (!handle) return 0;
        windows_raw_gamepads_register(handle);
        ShowWindow(handle, SW_SHOWNORMAL);
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (IsWindow(handle)) DestroyWindow(handle);
        owner->window_.store(nullptr);
        return 0;
    }

    static LRESULT CALLBACK dispatch(HWND handle, UINT message, WPARAM wparam, LPARAM lparam)
    {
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
            windows_raw_gamepads_register(nullptr);
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(handle, message, wparam, lparam);
    }

    std::atomic<HWND> window_ = nullptr;
    HANDLE worker_ = nullptr;
};

std::byte display_token;
struct DisplayLayer {
    int width = 1280, height = 720;
    GameWindow window;
} display_layer;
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

void initialize_graphics(void *, uint64_t size) noexcept
{
    const std::lock_guard lock(graphics_lock);
    if (renderer) return;
    try {
        renderer = std::make_unique<nvn_d3d12::Replay>();
        renderer->set_guest_access({windows_guest_readable, guest_texture, guest_sampler, windows_guest_writable});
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
    const std::lock_guard lock(graphics_lock);
    recordings.clear();
    texture_descriptors.clear();
    sampler_descriptors.clear();
    renderer.reset();
    shader_cache.clear();
}

void check_graphics() noexcept
{
    const std::lock_guard lock(graphics_lock);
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
    const std::lock_guard lock(graphics_lock);
    // Queue submission has already waited for D3D12 to finish using the list.
    // The game's command memory remains owned by its pool.
    recordings.erase(handle);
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
    if (!source.dev || !source.size || !source.mem ||
        (source.flags & (NVN_MEMORY_POOL_FLAGS_PHYSICAL | NVN_MEMORY_POOL_FLAGS_VIRTUAL))) {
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
    const std::lock_guard lock(graphics_lock);
    auto &state = *reinterpret_cast<pool_t *>(pool);
    const auto base = reinterpret_cast<uintptr_t>(state.mem);
    const auto end = base + state.size;
    recordings.erase(recordings.lower_bound(base), recordings.lower_bound(end));
    texture_descriptors.erase(texture_descriptors.lower_bound(base), texture_descriptors.lower_bound(end));
    sampler_descriptors.erase(sampler_descriptors.lower_bound(base), sampler_descriptors.lower_bound(end));
    state = {};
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
    if (!source.dev || !source.pool || source.pool->magic != MAGIC('P', 'O', 'O', 'L') ||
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
    const std::lock_guard lock(graphics_lock);
    sampler_descriptors[descriptor_address(pool, id)] = reinterpret_cast<const samp_t *>(sampler)->p;
}

void register_sampler_builder(const NVNsamplerPool *pool, int id, const NVNsamplerBuilder *builder)
{
    const std::lock_guard lock(graphics_lock);
    sampler_descriptors[descriptor_address(pool, id)] = reinterpret_cast<const samp_builder_t *>(builder)->p;
}

void register_texture(const NVNtexturePool *pool, int id, const NVNtexture *texture, const NVNtextureView *view)
{
    const std::lock_guard lock(graphics_lock);
    const auto address = descriptor_address(pool, id);
    if (!texture) {
        texture_descriptors.erase(address);
        return;
    }
    auto &descriptor = texture_descriptors[address];
    descriptor.texture = *reinterpret_cast<const tex_t *>(texture);
    descriptor.view = view ? *reinterpret_cast<const view_t *>(view) : view_t{};
}

NVNtextureHandle texture_handle(const NVNdevice *, int texture, int sampler)
{
    return (static_cast<uint32_t>(texture) & 0xfffff) | (uint64_t(static_cast<uint32_t>(sampler)) << 20);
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
    if (!source.dev || !source.pool || source.pool->magic != MAGIC('P', 'O', 'O', 'L') ||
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
    {
        const std::lock_guard lock(graphics_lock);
        if (!renderer) return 0;
        const auto &old = *reinterpret_cast<const tex_t *>(texture);
        if (old.magic == texture_magic) renderer->remove_color_target(old.serial);
        if (state.d.format == NVN_FORMAT_RGBA8 && state.d.target == NVN_TEXTURE_TARGET_2D &&
            state.d.samples <= 1 && state.d.levels == 1 &&
            (state.d.flags & NVN_TEXTURE_FLAGS_COMPRESSIBLE) && !source.pkg_data) {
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
    const std::lock_guard lock(graphics_lock);
    if (renderer && state.magic == MAGIC('T', 'E', 'X', 0)) renderer->remove_color_target(state.serial);
    state = {};
}

template<auto Member, class Value>
Value get_texture_parameter(const NVNtexture *texture)
{
    return static_cast<Value>(reinterpret_cast<const tex_t *>(texture)->d.*Member);
}

int get_texture_storage_size(const NVNtexture *texture) { return reinterpret_cast<const tex_t *>(texture)->L.size; }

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

win_builder_t &window_builder(NVNwindowBuilder *builder) { return *reinterpret_cast<win_builder_t *>(builder); }
win_t &nvn_window(NVNwindow *window) { return *reinterpret_cast<win_t *>(window); }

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
    const auto &source = *reinterpret_cast<const win_builder_t *>(builder);
    const std::lock_guard lock(graphics_lock);
    if (!source.dev || !source.native || !renderer || source.ntex < 2 ||
        source.ntex > static_cast<int>(std::size(source.tex)) || source.interval < 0 || source.interval > 4)
        return 0;
    const auto *first = reinterpret_cast<const tex_t *>(source.tex[0]);
    if (!first || first->magic != texture_magic) return 0;
    win_t state{};
    state.magic = MAGIC('W', 'I', 'N', 0);
    state.native = source.native;
    state.ntex = source.ntex;
    state.interval = source.interval;
    state.crop[2] = static_cast<int32_t>(first->d.width);
    state.crop[3] = static_cast<int32_t>(first->d.height);
    state.origin_ll = get_origin(source.dev) == NVN_WINDOW_ORIGIN_MODE_LOWER_LEFT;
    for (int i = 0; i < source.ntex; ++i) {
        const auto *image = reinterpret_cast<const tex_t *>(source.tex[i]);
        if (!image || image->magic != texture_magic || image->d.width != first->d.width ||
            image->d.height != first->d.height || !renderer->has_color_target(image->serial))
            return 0;
        state.tex[i] = source.tex[i];
    }
    try {
        renderer->attach_window(state.native, first->d.width, first->d.height);
        nvn_window(window) = state;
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
    const std::lock_guard lock(graphics_lock);
    if (renderer && state.magic == MAGIC('W', 'I', 'N', 0)) renderer->detach_window();
    state = {};
}

int get_present_interval(const NVNwindow *window)
{
    const std::lock_guard lock(graphics_lock);
    return reinterpret_cast<const win_t *>(window)->interval;
}

void set_present_interval(NVNwindow *window, int interval)
{
    if (interval < 0 || interval > 4) unsupported_nvn("NVN present interval outside 0–4");
    const std::lock_guard lock(graphics_lock);
    nvn_window(window).interval = interval;
}

NVNqueueAcquireTextureResult queue_acquire_texture(NVNqueue *, NVNwindow *window, int *index)
{
    const std::lock_guard lock(graphics_lock);
    auto &state = nvn_window(window);
    if (!renderer || state.magic != MAGIC('W', 'I', 'N', 0)) return NVN_QUEUE_ACQUIRE_TEXTURE_RESULT_NATIVE_ERROR;
    *index = state.next;
    state.next = (state.next + 1) % state.ntex;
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
    const std::lock_guard lock(graphics_lock);
    auto &state = nvn_window(window);
    if (!renderer || state.magic != MAGIC('W', 'I', 'N', 0) || index < 0 || index >= state.ntex)
        unsupported_nvn("nvnQueuePresentTexture with invalid window or texture index");
    try {
        const auto &texture = *reinterpret_cast<const tex_t *>(state.tex[index]);
        renderer->present(texture.serial, state.interval, state.origin_ll != 0);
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
    const std::lock_guard lock(graphics_lock);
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
    const std::lock_guard lock(graphics_lock);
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
    // All submissions hold this lock until the D3D12 fence has signalled.
    const std::lock_guard lock(graphics_lock);
}

constexpr uint32_t sync_magic = MAGIC('S', 'Y', 'N', 'C');

NVNboolean sync_initialize(NVNsync *sync, NVNdevice *device)
{
    if (!device) return 0;
    *reinterpret_cast<sync_t *>(sync) = {sync_magic, 0, 0};
    return 1;
}

void sync_finalize(NVNsync *sync) { *reinterpret_cast<sync_t *>(sync) = {}; }

void queue_fence_sync(NVNqueue *, NVNsync *sync, NVNsyncCondition, int)
{
    const std::lock_guard lock(graphics_lock);
    auto &state = *reinterpret_cast<sync_t *>(sync);
    if (state.magic != sync_magic) unsupported_nvn("nvnQueueFenceSync with invalid sync");
    // The synchronous Replay has already waited for the last D3D12 fence.
    state.fenced = 1;
}

NVNsyncWaitResult sync_wait(const NVNsync *sync, uint64_t)
{
    const auto &state = *reinterpret_cast<const sync_t *>(sync);
    return state.magic == sync_magic ? NVN_SYNC_WAIT_RESULT_ALREADY_SIGNALED : NVN_SYNC_WAIT_RESULT_FAILED;
}

NVNboolean queue_wait_sync(NVNqueue *, const NVNsync *sync)
{
    return sync_wait(sync, 0) != NVN_SYNC_WAIT_RESULT_FAILED;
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
    const std::lock_guard lock(graphics_lock);
    auto &state = *reinterpret_cast<prog_t *>(program);
    if (renderer && state.magic == MAGIC('P', 'R', 'O', 'G')) renderer->remove_guest_graphics(state.serial);
    state = {};
}

NVNboolean program_shaders(NVNprogram *program, int count, const NVNshaderData *source)
{
    const std::lock_guard lock(graphics_lock);
    auto &state = *reinterpret_cast<prog_t *>(program);
    if (!renderer || state.magic != MAGIC('P', 'R', 'O', 'G') || count < 0 || count > static_cast<int>(std::size(state.sd)) ||
        (count && !source))
        return 0;
    try {
        nvn_d3d12::GraphicsShader vertex{}, fragment{};
        for (int i = 0; i < count; ++i) {
            const auto &shader = shader_cache.load(source[i]);
            const nvn_d3d12::GraphicsShader translated{shader.code, shader.bindings, shader.constants,
                                                       shader.vertex_inputs, shader.lower_left_code};
            if (shader.stage == "vs") vertex = translated;
            if (shader.stage == "ps") fragment = translated;
        }
        static uint64_t serial = 1;
        renderer->add_guest_graphics(serial, vertex, fragment);
        renderer->remove_guest_graphics(state.serial);
        state.serial = serial++;
        state.nstage = count;
        if (count) std::memcpy(state.sd, source, count * sizeof(*source));
        return 1;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "[RED] Cannot resolve guest NVN program: %s\n", error.what());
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
cmd_t &commands(NVNcommandBuffer *command) { return *reinterpret_cast<cmd_t *>(command); }
const cmd_t &commands(const NVNcommandBuffer *command) { return *reinterpret_cast<const cmd_t *>(command); }

NVNboolean command_initialize(NVNcommandBuffer *command, NVNdevice *device)
{
    if (!device) return 0;
    auto &state = commands(command);
    state = {};
    state.magic = command_magic;
    state.dev = device;
    return 1;
}

void command_finalize(NVNcommandBuffer *command) { commands(command) = {}; }

void command_callback(NVNcommandBuffer *command, PFNNVNCOMMANDBUFFERMEMORYCALLBACKPROC callback)
{
    commands(command).cb = callback;
}

void command_callback_data(NVNcommandBuffer *command, void *data) { commands(command).cb_data = data; }

void command_memory(NVNcommandBuffer *command, const NVNmemoryPool *pool, ptrdiff_t offset, size_t size)
{
    auto &state = commands(command);
    const auto *source = reinterpret_cast<const pool_t *>(pool);
    if (!source || source->magic != MAGIC('P', 'O', 'O', 'L') || offset < 0 ||
        static_cast<uint64_t>(offset) > source->size || size > source->size - offset ||
        size < sizeof(op_hdr) || offset % alignof(uint64_t) || state.recording == 1)
        unsupported_nvn("nvnCommandBufferAddCommandMemory with invalid or fragmented storage");
    state.cur = source->mem + offset;
    state.end = state.cur + size;
    state.used = 0;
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
    return command_memory_free(command) + command_memory_used(command);
}

void command_begin(NVNcommandBuffer *command)
{
    auto &state = commands(command);
    if (state.magic != command_magic || state.recording) unsupported_nvn("nvnCommandBufferBeginRecording state");
    state.begin = nullptr;
    state.recording = 2;
}

NVNboolean command_is_recording(const NVNcommandBuffer *command) { return commands(command).recording != 0; }

uint8_t *command_record(NVNcommandBuffer *command, uint32_t opcode, size_t bytes)
{
    auto &state = commands(command);
    if (!state.recording) unsupported_nvn("NVN command outside a recording");
    const size_t size = sizeof(op_hdr) + ((bytes + 7) & ~size_t{7});
    const size_t needed = size + (opcode == OP_END ? 0 : sizeof(op_hdr));
    if (command_memory_free(command) < needed && state.recording == 2 && state.cb)
        state.cb(command, NVN_COMMAND_BUFFER_MEMORY_EVENT_OUT_OF_COMMAND_MEMORY, needed, state.cb_data);
    if (command_memory_free(command) < needed) unsupported_nvn("NVN command memory exhausted");
    auto *record = state.cur;
    if (!state.begin) state.begin = record;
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
    {
        const std::lock_guard lock(graphics_lock);
        const auto stop = reinterpret_cast<uintptr_t>(state.cur);
        recordings.erase(recordings.lower_bound(handle), recordings.lower_bound(stop));
        recordings.emplace(handle, std::span(reinterpret_cast<const std::byte *>(state.begin), stop - handle));
    }
    state.recording = 0;
    state.begin = nullptr;
    return handle;
}

void command_targets(NVNcommandBuffer *command, int count, const NVNtexture *const *colors,
                     const NVNtextureView *const *views, const NVNtexture *depth, const NVNtextureView *)
{
    if (count != 1 || !colors || !colors[0] || depth)
        unsupported_nvn("nvnCommandBufferSetRenderTargets attachment layout");
    const auto &texture = *reinterpret_cast<const tex_t *>(colors[0]);
    if (views && views[0]) {
        const auto &view = *reinterpret_cast<const view_t *>(views[0]);
        if ((view.set_levels && (view.base_level || view.nlevels != 1)) ||
            (view.set_layers && (view.min_layer || view.nlayers != 1)) ||
            (view.set_format && view.format != texture.d.format) ||
            (view.set_target && view.target != texture.d.target) || view.set_swizzle || view.set_dsmode)
            unsupported_nvn("nvnCommandBufferSetRenderTargets view");
    }
    constexpr size_t offset = (sizeof(p_set_rt) + 7) & ~size_t{7};
    auto *payload = command_record(command, OP_SET_RT, offset + sizeof(tex_t));
    p_set_rt target{};
    target.n = 1;
    target.color[0] = reinterpret_cast<const tex_t *>(payload + offset);
    std::memcpy(payload, &target, sizeof(target));
    std::memcpy(payload + offset, &texture, sizeof(texture));
}

void command_clear_color(NVNcommandBuffer *command, int index, const float *rgba, int mask)
{
    p_clear_color value{index, mask, {rgba[0], rgba[1], rgba[2], rgba[3]}};
    record_value(command, OP_CLEAR_COLOR, value);
}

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
    record_value(command, OP_BIND_VATTR, state);
}

void command_vertex_streams(NVNcommandBuffer *command, int count, const NVNvertexStreamState *streams)
{
    if (count < 0 || count > 16) unsupported_nvn("nvnCommandBufferBindVertexStreamState count");
    p_bind_vstream state{};
    state.n = count;
    for (int i = 0; i < count; ++i) std::memcpy(&state.st[i], streams + i, sizeof(state.st[i]));
    record_value(command, OP_BIND_VSTREAM, state);
}

void command_uniform(NVNcommandBuffer *command, NVNshaderStage stage, int index, NVNbufferAddress address, size_t size)
{
    const p_bind_buf value{stage, index, address, size};
    record_value(command, OP_BIND_UBO, value);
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
    const p_bind_tex1 value{stage, index, handle, 0, 0};
    record_value(command, OP_BIND_TEX1, value);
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
    if (width != 1.f) unsupported_nvn("nvnCommandBufferSetLineWidth non-unit width");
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
    const std::lock_guard lock(graphics_lock);
    if (!renderer || state.magic != MAGIC('Q', 'U', 'E', 'U') || count < 0 || (count && !handles))
        unsupported_nvn("nvnQueueSubmitCommands arguments");
    size_t list_index = 0;
    std::vector<std::span<const std::byte>> batch;
    try {
        batch.reserve(count);
        for (int i = 0; i < count; ++i) batch.push_back(recordings.at(handles[i]));
        renderer->submit_batch(batch, state.origin_ll != 0, reinterpret_cast<uintptr_t>(queue), list_index);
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
        HostImport{"nvnSamplerPoolInitialize", reinterpret_cast<uint64_t>(descriptor_pool_initialize<NVNsamplerPool>)},
        HostImport{"nvnSamplerPoolFinalize", reinterpret_cast<uint64_t>(descriptor_pool_finalize<NVNsamplerPool>)},
        HostImport{"nvnSamplerPoolRegisterSampler", reinterpret_cast<uint64_t>(register_sampler)},
        HostImport{"nvnSamplerPoolRegisterSamplerBuilder", reinterpret_cast<uint64_t>(register_sampler_builder)},
        HostImport{"nvnTexturePoolInitialize", reinterpret_cast<uint64_t>(descriptor_pool_initialize<NVNtexturePool>)},
        HostImport{"nvnTexturePoolFinalize", reinterpret_cast<uint64_t>(descriptor_pool_finalize<NVNtexturePool>)},
        HostImport{"nvnTexturePoolRegisterTexture", reinterpret_cast<uint64_t>(register_texture)},
        HostImport{"nvnDeviceGetTextureHandle", reinterpret_cast<uint64_t>(texture_handle)},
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
        HostImport{"nvnTextureGetTarget", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::target, NVNtextureTarget>)},
        HostImport{"nvnTextureGetWidth", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::width, int>)},
        HostImport{"nvnTextureGetHeight", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::height, int>)},
        HostImport{"nvnTextureGetDepth", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::depth, int>)},
        HostImport{"nvnTextureGetLevels", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::levels, int>)},
        HostImport{"nvnTextureGetSamples", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::samples, int>)},
        HostImport{"nvnTextureGetStride", reinterpret_cast<uint64_t>(get_texture_parameter<&nvn_texdesc::stride, ptrdiff_t>)},
        HostImport{"nvnTextureGetStorageSize", reinterpret_cast<uint64_t>(get_texture_storage_size)},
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
        HostImport{"nvnWindowBuilderSetPresentInterval", reinterpret_cast<uint64_t>(window_interval)},
        HostImport{"nvnWindowInitialize", reinterpret_cast<uint64_t>(window_initialize)},
        HostImport{"nvnWindowFinalize", reinterpret_cast<uint64_t>(window_finalize)},
        HostImport{"nvnWindowGetPresentInterval", reinterpret_cast<uint64_t>(get_present_interval)},
        HostImport{"nvnWindowSetPresentInterval", reinterpret_cast<uint64_t>(set_present_interval)},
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
        HostImport{"nvnQueueFlush", reinterpret_cast<uint64_t>(queue_finish)},
        HostImport{"nvnQueueSubmitCommands", reinterpret_cast<uint64_t>(queue_submit)},
        HostImport{"nvnQueueFenceSync", reinterpret_cast<uint64_t>(queue_fence_sync)},
        HostImport{"nvnQueueWaitSync", reinterpret_cast<uint64_t>(queue_wait_sync)},
        HostImport{"nvnSyncInitialize", reinterpret_cast<uint64_t>(sync_initialize)},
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
        HostImport{"nvnCommandBufferSetRenderTargets", reinterpret_cast<uint64_t>(command_targets)},
        HostImport{"nvnCommandBufferClearColor", reinterpret_cast<uint64_t>(command_clear_color)},
        HostImport{"nvnCommandBufferClearTexture", reinterpret_cast<uint64_t>(command_clear_texture)},
        HostImport{"nvnCommandBufferCopyTextureToTexture", reinterpret_cast<uint64_t>(command_copy_textures)},
        HostImport{"nvnCommandBufferBindVertexBuffer", reinterpret_cast<uint64_t>(command_vertex_buffer)},
        HostImport{"nvnCommandBufferBindVertexBuffers", reinterpret_cast<uint64_t>(command_vertex_buffers)},
        HostImport{"nvnCommandBufferBindVertexAttribState", reinterpret_cast<uint64_t>(command_vertex_attributes)},
        HostImport{"nvnCommandBufferBindVertexStreamState", reinterpret_cast<uint64_t>(command_vertex_streams)},
        HostImport{"nvnCommandBufferBindUniformBuffer", reinterpret_cast<uint64_t>(command_uniform)},
        HostImport{"nvnCommandBufferUpdateUniformBuffer", reinterpret_cast<uint64_t>(command_update_uniform)},
        HostImport{"nvnCommandBufferBindProgram", reinterpret_cast<uint64_t>(command_program)},
        HostImport{"nvnCommandBufferSetTexturePool", reinterpret_cast<uint64_t>(command_bind_pool<NVNtexturePool, OP_SET_TEX_POOL>)},
        HostImport{"nvnCommandBufferSetSamplerPool", reinterpret_cast<uint64_t>(command_bind_pool<NVNsamplerPool, OP_SET_SAMP_POOL>)},
        HostImport{"nvnCommandBufferBindTexture", reinterpret_cast<uint64_t>(command_texture)},
        HostImport{"nvnCommandBufferSetViewport", reinterpret_cast<uint64_t>(command_viewport)},
        HostImport{"nvnCommandBufferSetViewports", reinterpret_cast<uint64_t>(command_viewports)},
        HostImport{"nvnCommandBufferSetScissor", reinterpret_cast<uint64_t>(command_scissor)},
        HostImport{"nvnCommandBufferSetScissors", reinterpret_cast<uint64_t>(command_scissors)},
        HostImport{"nvnCommandBufferSetDepthRange", reinterpret_cast<uint64_t>(command_depth_range)},
        HostImport{"nvnCommandBufferSetDepthRanges", reinterpret_cast<uint64_t>(command_depth_ranges)},
        HostImport{"nvnCommandBufferBarrier", reinterpret_cast<uint64_t>(command_barrier)},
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
    const std::lock_guard lock(graphics_lock);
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
        HostImport{"_ZN2nn2vi12DestroyLayerEPNS0_5LayerE", reinterpret_cast<uint64_t>(destroy_layer)},
        HostImport{"_ZN2nn2vi12CloseDisplayEPNS0_7DisplayE", reinterpret_cast<uint64_t>(close_display)},
        HostImport{"_ZN2nn2vi8FinalizeEv", reinterpret_cast<uint64_t>(finalize_display)},
        HostImport{"_ZN2nn2vi32GetDefaultDisplayPanelIdentifierEPNS0_15PanelIdentifierE", reinterpret_cast<uint64_t>(get_panel_identifier)},
    };
    return imports;
}
