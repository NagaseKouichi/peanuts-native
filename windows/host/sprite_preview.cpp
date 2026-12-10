#include "sprite_preview.h"
#include "nvn_d3d12.h"
#include "nvn_obj.h"
#include "sprite_fragment_dxil.h"
#include "sprite_vertex_dxil.h"

#include <windows.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace {

constexpr uint32_t width = 512, height = 288;
constexpr uint64_t color_serial = 1, r8_serial = 2, bc7_serial = 3;
constexpr uint64_t r8_handle = 1u << 20 | 2u, bc7_handle = 1u << 20 | 3u;

struct TextureUpload {
    op_hdr header;
    p_copy_b2t copy;
    tex_t snapshot;

    void set(uint64_t serial, int format, uint64_t source)
    {
        header = {OP_COPY_B2T, sizeof(*this)};
        copy.src = source;
        copy.tex = &snapshot;
        copy.r = {0, 0, 0, 4, 4, 1};
        snapshot.magic = MAGIC('T', 'E', 'X', 0);
        snapshot.d.target = NVN_TEXTURE_TARGET_2D;
        snapshot.d.format = format;
        snapshot.d.width = snapshot.d.height = 4;
        snapshot.d.levels = snapshot.d.depth = 1;
        snapshot.serial = serial;
    }
};
static_assert(offsetof(TextureUpload, snapshot) == sizeof(op_hdr) + sizeof(p_copy_b2t));

struct TextureBind {
    op_hdr header{OP_BIND_TEX1, sizeof(TextureBind)};
    int32_t stage = NVN_SHADER_STAGE_FRAGMENT | BIND_TEX1_NOBASE;
    int32_t slot = 0;
    uint64_t handle;
};
static_assert(sizeof(TextureBind) == 24);

struct IndexedDraw {
    op_hdr header{OP_DRAW_IDX, sizeof(IndexedDraw)};
    std::array<std::byte, offsetof(p_draw_idx, ind)> bytes{};

    void set(const uint16_t *indices)
    {
        const p_draw_idx draw{NVN_DRAW_PRIMITIVE_TRIANGLES, NVN_INDEX_TYPE_UNSIGNED_SHORT,
            6, 0, 0, 1, reinterpret_cast<uint64_t>(indices), 0, 0, 0, 0, 0};
        std::memcpy(bytes.data(), &draw, bytes.size());
    }
};

struct Frame {
    op_hdr target{OP_SET_RT, sizeof(op_hdr) + sizeof(p_set_rt) + 2 * sizeof(tex_t)};
    p_set_rt attachments{};
    tex_t snapshots[2]{};
    op_hdr clear{OP_CLEAR_COLOR, sizeof(op_hdr) + sizeof(p_clear_color)};
    p_clear_color background{0, 0xF, {0, 0, 1, 1}};
    op_hdr bind_program{OP_BIND_PROGRAM, sizeof(op_hdr) + sizeof(p_bind_program)};
    p_bind_program program{};
    op_hdr blend_header{OP_BIND_STATE, 24};
    int32_t blend_kind = 0;
    std::array<std::byte, 12> blend{};
    op_hdr color_header{OP_BIND_STATE, 16};
    int32_t color_kind = 1;
    color_st color{1, NVN_LOGIC_OP_COPY, NVN_ALPHA_FUNC_ALWAYS};
    TextureBind left{.handle = r8_handle};
    IndexedDraw left_draw;
    TextureBind right{.handle = bc7_handle};
    IndexedDraw right_draw;
    op_hdr end{OP_END, sizeof(op_hdr)};

    void set(const prog_t *shader, const uint16_t *indices)
    {
        attachments.n = 1;
        attachments.color[0] = &snapshots[0];
        snapshots[0].magic = MAGIC('T', 'E', 'X', 0);
        snapshots[0].serial = color_serial;
        snapshots[0].d.format = NVN_FORMAT_RGBA8;
        snapshots[0].d.width = width;
        snapshots[0].d.height = height;
        program = {shader, NVN_SHADER_STAGE_VERTEX_BIT | NVN_SHADER_STAGE_FRAGMENT_BIT};
        blend_st state{};
        state.src_rgb = NVN_BLEND_FUNC_SRC_ALPHA;
        state.src_a = NVN_BLEND_FUNC_ONE;
        state.dst_rgb = state.dst_a = NVN_BLEND_FUNC_ONE_MINUS_SRC_ALPHA;
        state.eq_rgb = state.eq_a = NVN_BLEND_EQUATION_ADD;
        std::memcpy(blend.data(), &state, sizeof(state));
        left_draw.set(indices);
        right_draw.set(indices + 6);
    }
};
static_assert(offsetof(Frame, clear) == sizeof(op_hdr) + sizeof(p_set_rt) + 2 * sizeof(tex_t));
static_assert(offsetof(Frame, color_header) == offsetof(Frame, blend_header) + 24);

std::array<uint8_t, 16> green_bc7()
{
    // One BC7 mode 6 block. Both endpoints are (0, 254, 0, 254).
    std::array<uint8_t, 16> block{};
    size_t bit = 0;
    const auto append = [&](uint8_t value, size_t count) {
        for (size_t i = 0; i < count; ++i, ++bit)
            block[bit / 8] |= ((value >> i) & 1) << (bit % 8);
    };
    append(64, 7);
    for (uint8_t component : {0, 0, 127, 127, 0, 0, 127, 127}) append(component, 7);
    return block;
}

class Scene {
public:
    explicit Scene(bool readback, std::span<const std::byte> vertex = std::as_bytes(std::span(sprite_vertex_dxil)),
                   std::span<const std::byte> fragment = std::as_bytes(std::span(sprite_fragment_dxil)));
    void render(bool alternate = false);
    void check_pixels() const;
    void attach(HWND window) { replay_.attach_window(window, width, height); }
    void present() { replay_.present(color_serial); }

private:
    std::array<uint8_t, 16> r8_{0, 0, 0, 0, 64, 64, 64, 64, 255, 255, 255, 255, 32, 32, 32, 32};
    std::array<uint8_t, 16> bc7_ = green_bc7();
    std::array<uint16_t, 12> indices_{0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7};
    std::vector<uint8_t> pixels_;
    prog_t program_{};
    Frame frame_;
    nvn_d3d12::Replay replay_;
};

Scene::Scene(bool readback, std::span<const std::byte> vertex, std::span<const std::byte> fragment)
    : pixels_(readback ? width * height * 4 : 0)
{
    replay_.add_color_target(color_serial, width, height, std::as_writable_bytes(std::span(pixels_)));
    replay_.add_texture(r8_serial, r8_handle, NVN_FORMAT_R8, 4, 4);
    replay_.add_texture(bc7_serial, bc7_handle, NVN_FORMAT_BPTC_UNORM, 4, 4);
    replay_.add_buffer(std::as_writable_bytes(std::span(r8_)));
    replay_.add_buffer(std::as_writable_bytes(std::span(bc7_)));
    replay_.add_buffer(std::as_writable_bytes(std::span(indices_)));
    replay_.add_graphics_program(&program_, vertex, fragment, true);
    struct {
        TextureUpload r8, bc7;
        op_hdr end{OP_END, sizeof(op_hdr)};
    } uploads{};
    uploads.r8.set(r8_serial, NVN_FORMAT_R8, reinterpret_cast<uint64_t>(r8_.data()));
    uploads.bc7.set(bc7_serial, NVN_FORMAT_BPTC_UNORM, reinterpret_cast<uint64_t>(bc7_.data()));
    replay_.submit(std::as_bytes(std::span(&uploads, 1)));
    frame_.set(&program_, indices_.data());
}

void Scene::render(bool alternate)
{
    frame_.background.rgba[0] = alternate ? 0.2f : 0;
    frame_.background.rgba[2] = alternate ? 0.25f : 1;
    replay_.submit(std::as_bytes(std::span(&frame_, 1)));
}

void Scene::check_pixels() const
{
    const auto near_pixel = [&](size_t x, size_t y, const char *name, std::array<int, 4> expected) {
        const auto *p = pixels_.data() + (y * width + x) * 4;
        for (size_t c = 0; c < 4; ++c) {
            if (std::abs(p[c] - expected[c]) <= 1) continue;
            char message[128];
            std::snprintf(message, sizeof(message), "%s pixel was (%u, %u, %u, %u)",
                          name, unsigned(p[0]), unsigned(p[1]), unsigned(p[2]), unsigned(p[3]));
            throw std::runtime_error(message);
        }
    };
    near_pixel(0, 0, "background", {0, 0, 255, 255});
    near_pixel(width / 4, height / 2 + 12, "R8 sprite", {128, 0, 128, 255});
    near_pixel(width * 3 / 4, height / 2 + 12, "BC7 sprite", {0, 127, 128, 255});
}

LRESULT CALLBACK preview_proc(HWND window, UINT message, WPARAM key, LPARAM value)
{
    if (message == WM_KEYDOWN && key == VK_ESCAPE) {
        DestroyWindow(window);
        return 0;
    }
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, key, value);
}

class PreviewWindow {
public:
    explicit PreviewWindow(bool visible)
    {
        HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSW info{};
        info.lpfnWndProc = preview_proc;
        info.hInstance = instance;
        info.lpszClassName = L"PeanutsNativeD3D12Preview";
        info.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        if (!RegisterClassW(&info)) fail("Register preview window");
        constexpr DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        RECT bounds{0, 0, width, height};
        if (!AdjustWindowRect(&bounds, style, FALSE)) fail("Size preview window");
        window = CreateWindowExW(0, info.lpszClassName, L"Peanuts Native D3D12 Preview",
                                 style, CW_USEDEFAULT, CW_USEDEFAULT, bounds.right - bounds.left,
                                 bounds.bottom - bounds.top, nullptr, nullptr, instance, nullptr);
        if (!window) fail("Create preview window");
        if (visible) ShowWindow(window, SW_SHOWNORMAL);
    }

    ~PreviewWindow() { if (IsWindow(window)) DestroyWindow(window); }
    HWND window = nullptr;

private:
    [[noreturn]] static void fail(const char *operation)
    {
        throw std::system_error(GetLastError(), std::system_category(), operation);
    }
};

} // namespace

void run_sprite_preview(PreviewMode mode)
{
    if (mode == PreviewMode::offscreen) {
        Scene scene(true);
        scene.render();
        scene.check_pixels();
        std::puts("NVN indexed sprite drawing, R8 and BC7 texture upload, sampling and alpha blending passed");
        return;
    }
    const bool interactive = mode == PreviewMode::interactive;
    PreviewWindow preview(interactive);
    Scene scene(false);
    scene.attach(preview.window);
    scene.render();
    scene.present();
    if (!interactive) {
        scene.render(true);
        scene.present();
        std::puts("NVN sprite replay and DXGI presentation (two frames) passed");
        return;
    }
    std::puts("D3D12 preview ready. Press Space to change the background or Escape to close.");
    std::fflush(stdout);
    bool alternate = false;
    MSG message{};
    while (true) {
        const int status = GetMessageW(&message, nullptr, 0, 0);
        if (status == 0) return;
        if (status == -1) throw std::system_error(GetLastError(), std::system_category(), "Read preview message");
        if (message.message == WM_KEYDOWN && message.wParam == VK_SPACE && !(message.lParam & (1 << 30))) {
            alternate = !alternate;
            scene.render(alternate);
            scene.present();
            std::puts("Background changed.");
            std::fflush(stdout);
        }
        if (message.message == WM_PAINT && !IsIconic(preview.window)) {
            scene.present();
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

void test_sprite_dxil(const std::filesystem::path &vertex_file, const std::filesystem::path &fragment_file)
{
    const auto load_dxil = [](const std::filesystem::path &file) {
        const auto size = std::filesystem::file_size(file);
        if (size < 4 || size > 64 * 1024 * 1024) throw std::runtime_error("Invalid DXIL file size");
        std::vector<std::byte> bytecode(size);
        std::ifstream input(file, std::ios::binary);
        if (!input.read(reinterpret_cast<char *>(bytecode.data()), bytecode.size()) ||
            std::memcmp(bytecode.data(), "DXBC", 4) != 0)
            throw std::runtime_error("Cannot read DXIL bytecode");
        return bytecode;
    };
    const auto vertex = load_dxil(vertex_file);
    const auto fragment = load_dxil(fragment_file);
    Scene scene(true, vertex, fragment);
    scene.render();
    scene.check_pixels();
    std::puts("Translated DXIL shaders passed D3D12 GPU pixel readback");
}
