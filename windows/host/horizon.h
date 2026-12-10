#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

// Runs entry offset zero of the first Windows-rewritten NSO in a linked module set.
uint64_t run_nso(std::span<const std::filesystem::path> prefixes, uint64_t heap_capacity, uint64_t tick_hz);

// Boots the SDK runtime before calling nnMain in the same module layout.
void boot_nso_game(std::span<const std::filesystem::path> prefixes, uint64_t heap_capacity, uint64_t tick_hz);

bool windows_guest_readable(uint64_t address, uint64_t size) noexcept;
bool windows_guest_writable(uint64_t address, uint64_t size) noexcept;
void windows_guest_location(const char *label, uint64_t address) noexcept;
uint64_t windows_guest_symbol(std::string_view name) noexcept;
void windows_guest_frame_timing() noexcept;
