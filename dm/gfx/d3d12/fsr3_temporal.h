#pragma once

#include <d3d12.h>
#include <array>
#include <memory>
#include <vector>
#include <wrl/client.h>

namespace nvn_d3d12 {

const char *fsr3_missing_capability(ID3D12Device *device) noexcept;

struct TemporalInput {
    ID3D12Resource *image;
    DXGI_FORMAT format;
    D3D12_RESOURCE_STATES state;
};

struct TemporalCamera {
    // Row-major clip transform, excluding the subpixel projection offsets.
    std::array<float, 16> current_to_previous;
    std::array<float, 2> depth_to_ndc;
    std::array<float, 2> depth_to_reversed;
    float tan_half_vertical_fov;
    float near_plane;
};

struct TemporalFrame {
    std::array<TemporalInput, 3> inputs; // Scene color, depth, motion vectors.
    unsigned width, height, output_width, output_height;
    float jitter[2], motion_scale[2], pre_exposure;
    bool reset;
    bool sharpen = true;
    const TemporalCamera *camera = nullptr;
};

struct TemporalDescriptors {
    D3D12_CPU_DESCRIPTOR_HANDLE cpu;
    D3D12_GPU_DESCRIPTOR_HANDLE gpu;
    UINT stride;
};

class TemporalUpscaler {
public:
    using RetainedResources = std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>>;
    using Allocate = TemporalDescriptors (*)(void *context, UINT count);

    explicit TemporalUpscaler(ID3D12Device *device, bool sgsr2 = false);
    ~TemporalUpscaler();
    void reset_history() noexcept;
    ID3D12Resource *dispatch(ID3D12GraphicsCommandList *list, const TemporalFrame &frame,
                             Allocate allocate, void *context, RetainedResources &retained);

private:
    class State;
    std::unique_ptr<State> state_;
};

} // namespace nvn_d3d12
