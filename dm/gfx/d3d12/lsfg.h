// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d12.h>
#include <dxgi1_4.h>
#include <memory>

namespace windows_lsfg {
struct Chain;
struct Presenter {
    Presenter();
    bool enabled;
    unsigned outputs = 1;
    unsigned guest_interval = 0;
    std::shared_ptr<Chain> chain;
    HRESULT present(ID3D12Device*, ID3D12CommandQueue*, IDXGISwapChain3*, HWND, bool vsync);
};
}
