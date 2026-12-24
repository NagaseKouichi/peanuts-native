#pragma once

#include "dmsh_abi_vk.h"
#include "gather_extents.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace nvn_d3d12 {

bool block_target_view(int storage, int view);

enum class Upscaler { off, fsr1, fsr31, hexagon, sgsr, sgsr2 };

struct PresentInfo {
    Upscaler upscaler = Upscaler::off;
    unsigned render_width = 0, render_height = 0;
    unsigned output_width = 0, output_height = 0;
    bool lsfg = false, hvx_fg = false;
    unsigned outputs = 1;
};

struct PresentCrop {
    int x = 0, y = 0, width = 0, height = 0;
};

struct GraphicsShader {
    std::span<const std::byte> code;
    std::span<const dmsh_vk_bind> bindings;
    std::span<const std::byte> constants;
    uint32_t inputs = 0;
    std::span<const std::byte> lower_left_code{};
    std::string_view name{};
    std::span<const std::byte> point_code{}, point_lower_left_code{}, point_geometry{};
    bool point_coord = false;
    uint64_t vertex_types = 0;
    bool nvn2 = false;
    bool alpha_test = false;
    std::span<const std::byte> read_only_storage{}, read_only_storage_alpha{};
    uint16_t ssbo_align = 0;
    bool unit_point_size = false;
    bool dimensions_only = false;
    unsigned projection_row = 0;
    std::span<const std::byte> feedback_tiles{};
    std::span<const std::byte> gather_code{};
    std::span<const GatherExtent> gather_extents{};
};

struct GuestAccess {
    bool (*readable)(uint64_t address, uint64_t size) = nullptr;
    bool (*texture)(uintptr_t address, void *texture, void *view) = nullptr;
    bool (*sampler)(uintptr_t address, void *sampler) = nullptr;
    bool (*writable)(uint64_t address, uint64_t size) = nullptr;
    std::span<const std::byte> (*recording)(uint64_t handle) = nullptr;
    std::span<const std::byte> (*linked_shader)(std::string_view key, std::string_view partner,
                                               std::string_view suffix, std::string_view stage) = nullptr;
    std::span<const std::byte> (*continuation)(uint64_t segment, uint64_t next) = nullptr;
    // A zero ticket establishes a baseline and can never report a clean range.
    bool (*linear_unchanged)(uint64_t address, uint64_t size, uint64_t &ticket) = nullptr;
    GraphicsShader (*history_shader)(std::string_view key, std::string_view stage) = nullptr;
    // Called around a native pipeline build, including on prewarm threads.
    void (*pipeline_creation)(bool active) noexcept = nullptr;
    // All guest commands in this queue submission have been recorded.
    // GPU access and guest writeback may still be pending.
    void (*queue_recorded)() = nullptr;
    // Return false to stop waiting and hand control to the game.
    bool (*startup_progress)(size_t done, size_t total, size_t ready) = nullptr;
};

// Synchronous replay of one bounded, linear NVN command stream. During this
// prototype, each registered range has a separate GPU buffer and is synchronized
// with guest memory at submission boundaries.
class Replay {
public:
    enum class FenceWait { signaled, waited, timeout };
    Replay();
    ~Replay();
    Replay(const Replay &) = delete;
    Replay &operator=(const Replay &) = delete;

    void add_buffer(std::span<std::byte> memory);
    // Prototype compute ABI: one raw storage buffer at NVN slot 0, HLSL u0.
    void add_compute_program(const void *program, std::span<const std::byte> dxil);
    // Prototype graphics ABI: one RGBA8 target and a vertex-ID driven pipeline.
    void add_color_target(uint64_t serial, uint32_t width, uint32_t height,
                          std::span<std::byte> rgba = {});
    void remove_color_target(uint64_t serial);
    void flush_cpu_texture(uint64_t serial);
    bool has_color_target(uint64_t serial) const;
    // One 2D mip. The handle selects a texture and a point-clamp sampler.
    void prefetch_texture(const void *texture);
    void add_texture(uint64_t serial, uint64_t handle, int format, uint32_t width, uint32_t height);
    void add_graphics_program(const void *program, std::span<const std::byte> vertex,
                              std::span<const std::byte> fragment, bool textured = false);
    void set_guest_access(GuestAccess access);
    void add_guest_graphics(uint64_t serial, GraphicsShader vertex, GraphicsShader fragment,
                            GraphicsShader compute = {});
    void remove_guest_graphics(uint64_t serial);
    void submit(std::span<const std::byte> records, bool lower_left = false, uintptr_t queue = 0);
    void submit_batch(std::span<const std::span<const std::byte>> records, bool lower_left,
                      uintptr_t queue, size_t &list_index, bool near_minus_w = false);
    uint64_t pending_fence(uintptr_t queue) const;
    FenceWait wait_fence(uint64_t fence, uint64_t timeout_ns);
    void drain();
    void forget_queue(uintptr_t queue);
    void attach_window(void *hwnd, uint32_t width, uint32_t height);
    void detach_window();
    const char *fsr3_unavailable() const noexcept;
    PresentInfo present(uint64_t color_serial, unsigned interval = 1, bool lower_left = false,
                        PresentCrop crop = {});
    std::vector<std::byte> read_color_target(uint64_t serial);

private:
    class Device;
    std::unique_ptr<Device> device_;
};

} // namespace nvn_d3d12
