#pragma once

#include "nso_module.h"

#include <span>

std::span<const HostImport> windows_graphics_imports() noexcept;

void test_windows_graphics_locks();
void test_windows_fsr3();
