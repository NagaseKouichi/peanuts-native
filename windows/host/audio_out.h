#pragma once

#include "nso_module.h"

std::span<const HostImport> windows_audio_out_imports() noexcept;
void test_windows_audio_out();
