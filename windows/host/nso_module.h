#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

struct GuestRegion {
    uint64_t address, size;
    uint32_t state, permission;
    bool contains(uint64_t start, uint64_t length = 1) const noexcept;
};

enum class GateKind { svc, counter, spin, observation };

struct GuestGate {
    int64_t offset;
    uint64_t original;
    GateKind kind;
    uint32_t argument;
};

struct HostImport {
    std::string_view name;
    uint64_t address;
};

class NsoModule {
public:
    NsoModule(const std::filesystem::path &prefix, uint64_t teb_tls_offset, std::span<std::byte> reservation);
    ~NsoModule();
    NsoModule(const NsoModule &) = delete;
    NsoModule &operator=(const NsoModule &) = delete;

    void *entry() const noexcept { return base_; }
    size_t allocation_size() const noexcept { return allocation_size_; }
    void link(std::span<NsoModule *const> modules, std::span<const HostImport> host_imports = {});
    void initialize() const;
    std::span<const std::string_view> dependencies() const noexcept;
    bool has_name(std::string_view name) const noexcept;
    std::string_view name() const noexcept;
    uint64_t export_address(std::string_view name) const noexcept;
    std::optional<int64_t> code_offset(uint64_t address) const noexcept;
    const GuestGate *gate_at(const void *pc) const noexcept;
    const auto &regions() const noexcept { return regions_; }
    unsigned present_interval(unsigned requested) noexcept;
    void record_presented_frame() noexcept;

private:
    struct Dynamic;
    struct FrameClock;
    struct ElapsedTrace;
    void *allocation_ = nullptr;
    size_t allocation_size_ = 0;
    std::byte *base_ = nullptr;
    uint64_t text_ = 0, data_ = 0, key_ = 0, initialized_ = 0;
    uint64_t front_ = 0, front_length_ = 0, back_ = 0, back_length_ = 0;
    std::unique_ptr<Dynamic> dynamic_;
    std::unique_ptr<FrameClock> frame_clock_;
    std::unique_ptr<ElapsedTrace> elapsed_trace_;
    uint32_t *movie_flag_ = nullptr;
    uint32_t *fixed_step_ = nullptr;
    std::vector<uint16_t *> frame_limits_;
    uint16_t frame_limit_value_ = 0;
    std::array<GuestRegion, 3> regions_{};
    std::vector<GuestGate> gates_;
};
