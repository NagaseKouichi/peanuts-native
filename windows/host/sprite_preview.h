#pragma once

#include <filesystem>

enum class PreviewMode { offscreen, test_present, interactive };
void run_sprite_preview(PreviewMode mode);
void test_sprite_dxil(const std::filesystem::path &vertex, const std::filesystem::path &fragment);
