#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

// Runs entry offset zero of the first Windows-rewritten NSO in a linked module set.
uint64_t run_nso(std::span<const std::filesystem::path> prefixes, uint64_t heap_capacity, uint64_t tick_hz);

// Boots the SDK runtime before calling nnMain in the same module layout.
void boot_nso_game(std::span<const std::filesystem::path> prefixes, uint64_t heap_capacity, uint64_t tick_hz);

void test_windows_alias_access();

bool windows_guest_readable(uint64_t address, uint64_t size) noexcept;
bool windows_linear_unchanged(uint64_t address, uint64_t size, uint64_t &ticket) noexcept;
bool windows_guest_writable(uint64_t address, uint64_t size) noexcept;
bool windows_attach_readable_event(void *event, void *native, int clear_mode) noexcept;
void windows_guest_location(const char *label, uint64_t address) noexcept;
uint64_t windows_guest_symbol(std::string_view name) noexcept;
uint64_t windows_guest_data_symbol(std::string_view name) noexcept;
unsigned windows_guest_present_interval(unsigned requested) noexcept;
void windows_guest_frame_timing() noexcept;
void windows_guest_graphics_wait(int64_t start, int64_t grant, int64_t end, const char *owner, const char *caller) noexcept;
