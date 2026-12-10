#pragma once

#include "dmsh_abi_vk.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace nvn_d3d12 {

struct GraphicsShader {
    std::span<const std::byte> code;
    std::span<const dmsh_vk_bind> bindings;
    std::span<const std::byte> constants;
    uint32_t inputs = 0;
    std::span<const std::byte> lower_left_code{};
};

struct GuestAccess {
    bool (*readable)(uint64_t address, uint64_t size) = nullptr;
    bool (*texture)(uintptr_t address, void *texture, void *view) = nullptr;
    bool (*sampler)(uintptr_t address, void *sampler) = nullptr;
    bool (*writable)(uint64_t address, uint64_t size) = nullptr;
};

// Synchronous replay of one bounded, linear NVN command stream. During this
// prototype, each registered range has a separate GPU buffer and is synchronized
// with guest memory at submission boundaries.
class Replay {
public:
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
    bool has_color_target(uint64_t serial) const;
    // One 2D mip. The handle selects a texture and a point-clamp sampler.
    void add_texture(uint64_t serial, uint64_t handle, int format, uint32_t width, uint32_t height);
    void add_graphics_program(const void *program, std::span<const std::byte> vertex,
                              std::span<const std::byte> fragment, bool textured = false);
    void set_guest_access(GuestAccess access);
    void add_guest_graphics(uint64_t serial, GraphicsShader vertex, GraphicsShader fragment);
    void remove_guest_graphics(uint64_t serial);
    void submit(std::span<const std::byte> records, bool lower_left = false, uintptr_t queue = 0);
    void submit_batch(std::span<const std::span<const std::byte>> records, bool lower_left,
                      uintptr_t queue, size_t &list_index);
    void forget_queue(uintptr_t queue);
    void attach_window(void *hwnd, uint32_t width, uint32_t height);
    void detach_window();
    void present(uint64_t color_serial, unsigned interval = 1, bool lower_left = false);
    std::vector<std::byte> read_color_target(uint64_t serial);

private:
    class Device;
    std::unique_ptr<Device> device_;
};

} // namespace nvn_d3d12
