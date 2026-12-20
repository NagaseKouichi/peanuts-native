#include "fsr3_temporal.h"

#include "fsr3_accumulate_dxil.h"
#include "fsr3_accumulate_sharpen_dxil.h"
#include "fsr3_camera_dxil.h"
#include "sgsr2_convert_dxil.h"
#include "sgsr2_upscale_dxil.h"
#include "fsr3_luma_instability_dxil.h"
#include "fsr3_luma_pyramid_nowave_dxil.h"
#include "fsr3_prepare_inputs_dxil.h"
#include "fsr3_prepare_reactivity_dxil.h"
#include "fsr3_rcas_dxil.h"
#include "fsr3_shading_change_dxil.h"
#include "fsr3_shading_change_pyramid_nowave_dxil.h"
#include "fsr3_spd_software_dxil.h"
#include <dxgi1_4.h>

#include <algorithm>
#include <bit>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstring>
#include <span>
#include <stdexcept>

namespace nvn_d3d12 {
namespace {

using Microsoft::WRL::ComPtr;

enum Pass { prepare, luma, shading_pyramid, shading, reactivity, instability, accumulate, accumulate_sharpen,
            sharpen, reproject, sg_convert, sg_upscale, pass_count };
struct Kernel { const char *bindings; D3D12_SHADER_BYTECODE code; };
constexpr Kernel kernels[]{
    {"TTTIIIIIU", {fsr3_prepare_inputs_dxil, sizeof(fsr3_prepare_inputs_dxil)}},
    {"TTIIIIIIIIIUU", {fsr3_luma_pyramid_nowave_dxil, sizeof(fsr3_luma_pyramid_nowave_dxil)}},
    {"TTTTIIIIIIIUU", {fsr3_shading_change_pyramid_nowave_dxil, sizeof(fsr3_shading_change_pyramid_nowave_dxil)}},
    {"TIU", {fsr3_shading_change_dxil, sizeof(fsr3_shading_change_dxil)}},
    {"TTTTTTTTTIIIU", {fsr3_prepare_reactivity_dxil, sizeof(fsr3_prepare_reactivity_dxil)}},
    {"TTTTTTTIIU", {fsr3_luma_instability_dxil, sizeof(fsr3_luma_instability_dxil)}},
    {"TTTTTTTTTIIIU", {fsr3_accumulate_dxil, sizeof(fsr3_accumulate_dxil)}},
    {"TTTTTTTTTIIIU", {fsr3_accumulate_sharpen_dxil, sizeof(fsr3_accumulate_sharpen_dxil)}},
    {"TTIUU", {fsr3_rcas_dxil, sizeof(fsr3_rcas_dxil)}},
    {"TIIU", {fsr3_camera_dxil, sizeof(fsr3_camera_dxil)}},
    {"TTIIU", {sgsr2_convert_dxil, sizeof(sgsr2_convert_dxil)}},
    {"TTTIIU", {sgsr2_upscale_dxil, sizeof(sgsr2_upscale_dxil)}},
};
static_assert(std::size(kernels) == pass_count);

struct Constants {
    unsigned render[2], previous_render[2], output[2], previous_output[2], max_render[2], max_output[2];
    float device_to_view_depth[4], jitter[2], previous_jitter[2], motion_scale[2], downscale[2], motion_jitter[2];
    float tan_half_fov, phases, delta_time, delta_pre_exposure, view_space_to_meters, frame;
    float velocity, reactiveness, shading_change, accumulation, min_disocclusion;
    float padding[3];
};
static_assert(sizeof(Constants) == 40 * sizeof(uint32_t));
struct SpdConstants { unsigned mips, groups, offset[2], size[2], padding[2]; };

enum ImageId {
    acc0, acc1, luma0, luma1, history0, history1, up0, up1, farthest, shade, locks, spd,
    farthest_mip1, dilated_motion, dilated_depth, previous_depth, dilated_reactivity, info,
    spd_counter, lanczos, no_reactivity, output, camera_motion, camera_depth, sg_color, sg_motion, image_count
};
struct Image {
    ComPtr<ID3D12Resource> resource;
    DXGI_FORMAT format{};
    unsigned mips = 0;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
};
struct Binding {
    ID3D12Resource *resource;
    DXGI_FORMAT format;
    unsigned mip = 0, mips = 1;
};

void check(HRESULT result, const char *message)
{
    if (FAILED(result)) throw std::runtime_error(message);
}

void transition(ID3D12GraphicsCommandList *list, ID3D12Resource *resource,
                D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
{
    if (before == after) return;
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    list->ResourceBarrier(1, &barrier);
}

void uav_barrier(ID3D12GraphicsCommandList *list)
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    list->ResourceBarrier(1, &barrier);
}

unsigned groups(unsigned size, unsigned width) { return (size + width - 1) / width; }

} // namespace

const char *fsr3_missing_capability(ID3D12Device *device) noexcept
{
    D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_SHADER_MODEL_6_2};
    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model))) ||
        model.HighestShaderModel < D3D_SHADER_MODEL_6_2) return "Shader Model 6.2";
    constexpr DXGI_FORMAT formats[]{
        DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R16_FLOAT,
        DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R32_FLOAT,
        DXGI_FORMAT_R32_UINT, DXGI_FORMAT_R32G32B32A32_FLOAT,
    };
    for (auto format : formats) {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT support{format, {}, {}};
        const auto sampled = format == DXGI_FORMAT_R32_UINT ? D3D12_FORMAT_SUPPORT1_SHADER_LOAD
                                                           : D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE;
        if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) ||
            !(support.Support1 & sampled) ||
            !(support.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE)) return "FSR 3.1 storage texture formats";
    }
    // The wave-free SPD shader reads the last mip through its UAV.
    D3D12_FEATURE_DATA_FORMAT_SUPPORT spd_support{DXGI_FORMAT_R16G16B16A16_FLOAT, {}, {}};
    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &spd_support, sizeof(spd_support))) ||
        !(spd_support.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD)) return "typed UAV loads of R16G16B16A16_FLOAT";
    D3D12_FEATURE_DATA_FORMAT_SUPPORT atomic_support{DXGI_FORMAT_R32_UINT, {}, {}};
    constexpr auto atomic = D3D12_FORMAT_SUPPORT2_UAV_ATOMIC_ADD |
                            D3D12_FORMAT_SUPPORT2_UAV_ATOMIC_UNSIGNED_MIN_OR_MAX;
    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &atomic_support, sizeof(atomic_support))) ||
        (atomic_support.Support2 & atomic) != atomic) return "R32_UINT UAV atomics";
    return nullptr;
}

class TemporalUpscaler::State {
public:
    const bool sgsr2;
    State(ID3D12Device *device, bool sg) : sgsr2(sg), device(device)
    {
        if (sgsr2) {
            make_pipeline(sg_convert);
            make_pipeline(sg_upscale);
            return;
        }
        for (unsigned p = 0; p < sg_convert; ++p) make_pipeline(p);
        const D3D12_DESCRIPTOR_HEAP_DESC heap{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1,
                                               D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        check(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&clear_heap)), "Create FSR 3.1 clear descriptors");
    }

    void make_pipeline(unsigned p)
    {
        const auto *kinds = kernels[p].bindings;
        const auto srvs = static_cast<UINT>(std::strspn(kinds, "T"));
        const auto uavs = static_cast<UINT>(std::strspn(kinds + srvs, "I"));
        const auto buffers = static_cast<UINT>(std::strlen(kinds + srvs + uavs));
        D3D12_DESCRIPTOR_RANGE ranges[]{
            {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, srvs, 0, 0, 0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, uavs, srvs, 0, srvs},
        };
        D3D12_ROOT_PARAMETER parameters[3]{};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[0].DescriptorTable = {2, ranges};
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[1].Constants = {srvs + uavs, 0, 40};
        parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[2].Constants = {srvs + uavs + 1, 0, p == sharpen ? 4u : 8u};
        D3D12_STATIC_SAMPLER_DESC samplers[2]{};
        for (unsigned i = 0; i < 2; ++i) {
            auto &sampler = samplers[i];
            sampler.Filter = i ? D3D12_FILTER_MIN_MAG_MIP_LINEAR : D3D12_FILTER_MIN_MAG_MIP_POINT;
            sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            sampler.MaxAnisotropy = 1;
            sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
            sampler.MaxLOD = D3D12_FLOAT32_MAX;
            sampler.ShaderRegister = 1000 + i;
        }
        const D3D12_ROOT_SIGNATURE_DESC root{1 + buffers, parameters, 2, samplers, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> signature, error;
        check(D3D12SerializeRootSignature(&root, D3D_ROOT_SIGNATURE_VERSION_1, &signature, &error),
              "Serialize FSR 3.1 root signature");
        check(device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(),
                                          IID_PPV_ARGS(&roots[p])), "Create FSR 3.1 root signature");
        D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = roots[p].Get();
        desc.CS = kernels[p].code;
        if (p == shading_pyramid) {
            ComPtr<IDXGIFactory4> factory;
            ComPtr<IDXGIAdapter1> adapter;
            DXGI_ADAPTER_DESC1 info{};
            if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) ||
                FAILED(factory->EnumAdapterByLuid(device->GetAdapterLuid(), IID_PPV_ARGS(&adapter))) ||
                FAILED(adapter->GetDesc1(&info)) || (info.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
                desc.CS = {fsr3_spd_software_dxil, sizeof(fsr3_spd_software_dxil)};
        }
        check(device->CreateComputePipelineState(&desc, IID_PPV_ARGS(&pipelines[p])), "Create FSR 3.1 compute pipeline");
    }

    Image make_image(DXGI_FORMAT format, unsigned width, unsigned height, unsigned mips = 1)
    {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = width;
        desc.Height = height;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = static_cast<UINT16>(mips);
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        Image image{};
        image.format = format;
        image.mips = mips;
        check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, image.state,
                                               nullptr, IID_PPV_ARGS(&image.resource)), "Create FSR 3.1 image");
        return image;
    }

    void resize(const TemporalFrame &f, RetainedResources &retained)
    {
        if (width == f.width && height == f.height && output_width == f.output_width &&
            output_height == f.output_height && (sgsr2 || bool(images[camera_motion].resource) == bool(f.camera))) return;
        std::array<Image, image_count> next;
        const auto w = f.width, h = f.height, ow = f.output_width, oh = f.output_height;
        // Keep one alternate input extent for oscillating dynamic resolution.
        // Output-sized resources and the LUT survive input-only changes.
        const auto acquire = [&](unsigned i, DXGI_FORMAT format, unsigned x, unsigned y, unsigned mips = 1) {
            const auto matches = [&](const Image &image) {
                if (!image.resource || image.format != format || image.mips != mips) return false;
                const auto desc = image.resource->GetDesc();
                return desc.Width == x && desc.Height == y;
            };
            if (matches(images[i])) next[i] = images[i];
            else if (matches(spare[i])) next[i] = spare[i];
            else next[i] = make_image(format, x, y, mips);
        };
        if (sgsr2) {
            acquire(sg_color, DXGI_FORMAT_R16G16B16A16_FLOAT, w, h);
            acquire(sg_motion, DXGI_FORMAT_R16G16B16A16_FLOAT, w, h);
            for (unsigned p = 0; p < 2; ++p)
                acquire(up0 + p, DXGI_FORMAT_R16G16B16A16_FLOAT, ow, oh);
            acquire(output, DXGI_FORMAT_R16G16B16A16_FLOAT, ow, oh);
        } else {
            for (unsigned p = 0; p < 2; ++p) {
                acquire(acc0 + p, DXGI_FORMAT_R8_UNORM, w, h);
                acquire(luma0 + p, DXGI_FORMAT_R16_FLOAT, w, h);
                acquire(history0 + p, DXGI_FORMAT_R8G8B8A8_UNORM, w, h);
                acquire(up0 + p, DXGI_FORMAT_R16G16B16A16_FLOAT, ow, oh);
            }
            acquire(farthest, DXGI_FORMAT_R16_FLOAT, w, h);
            acquire(shade, DXGI_FORMAT_R8_UNORM, w / 2, h / 2);
            acquire(locks, DXGI_FORMAT_R8_UNORM, ow, oh);
            acquire(spd, DXGI_FORMAT_R16G16B16A16_FLOAT, w / 2, h / 2, std::bit_width(std::max(w, h) / 2));
            acquire(farthest_mip1, DXGI_FORMAT_R16_FLOAT, w / 2, h / 2);
            acquire(dilated_motion, DXGI_FORMAT_R16G16_FLOAT, w, h);
            acquire(dilated_depth, DXGI_FORMAT_R32_FLOAT, w, h);
            acquire(previous_depth, DXGI_FORMAT_R32_UINT, w, h);
            acquire(dilated_reactivity, DXGI_FORMAT_R8G8B8A8_UNORM, w, h);
            acquire(info, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 1);
            acquire(spd_counter, DXGI_FORMAT_R32_UINT, 1, 1);
            acquire(lanczos, DXGI_FORMAT_R32G32B32A32_FLOAT, 256, 1);
            acquire(no_reactivity, DXGI_FORMAT_R8_UNORM, 1, 1);
            acquire(output, DXGI_FORMAT_R16G16B16A16_FLOAT, ow, oh);
            if (f.camera) {
                acquire(camera_motion, DXGI_FORMAT_R16G16_FLOAT, w, h);
                acquire(camera_depth, DXGI_FORMAT_R32_FLOAT, w, h);
            }
        }
        for (unsigned i = 0; i < image_count; ++i) {
            if (next[i].resource.Get() == images[i].resource.Get()) continue;
            if (spare[i].resource && spare[i].resource.Get() != next[i].resource.Get())
                retained.push_back(std::move(spare[i].resource));
            if (output_width == ow && output_height == oh && f.camera)
                spare[i] = std::move(images[i]);
            else {
                spare[i] = {};
                if (images[i].resource) retained.push_back(std::move(images[i].resource));
            }
        }
        images = std::move(next);
        width = w;
        height = h;
        output_width = ow;
        output_height = oh;
        initialize = true;
        reset = true;
        parity = 0;
    }

    Binding bind(ID3D12GraphicsCommandList *list, ImageId id, bool uav, unsigned mip = 0)
    {
        auto &image = images[id];
        const auto state = uav ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS : D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        transition(list, image.resource.Get(), image.state, state);
        image.state = state;
        return {image.resource.Get(), image.format, mip, image.mips};
    }

    static D3D12_UNORDERED_ACCESS_VIEW_DESC uav_view(Binding binding)
    {
        D3D12_UNORDERED_ACCESS_VIEW_DESC view{};
        view.Format = binding.format;
        view.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipSlice = binding.mip;
        return view;
    }

    void clear(ID3D12GraphicsCommandList *list, Allocate allocate, void *context,
               ImageId id, float red = 0, float green = 0)
    {
        const auto base = bind(list, id, true);
        const auto cpu = clear_heap->GetCPUDescriptorHandleForHeapStart();
        for (unsigned mip = 0; mip < base.mips; ++mip) {
            auto binding = base;
            binding.mip = mip;
            const auto view = uav_view(binding);
            const auto descriptor = allocate(context, 1);
            device->CreateUnorderedAccessView(binding.resource, nullptr, &view, cpu);
            device->CopyDescriptorsSimple(1, descriptor.cpu, cpu, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            const UINT zeros[4]{};
            const float value[]{red, green, 0.0f, 0.0f};
            if (base.format == DXGI_FORMAT_R32_UINT)
                list->ClearUnorderedAccessViewUint(descriptor.gpu, cpu, binding.resource, zeros, 0, nullptr);
            else
                list->ClearUnorderedAccessViewFloat(descriptor.gpu, cpu, binding.resource, value, 0, nullptr);
        }
    }

    template<class Uniforms>
    void run(ID3D12GraphicsCommandList *list, Allocate allocate, void *context, Pass pass,
             std::span<const Binding> bindings, unsigned x, unsigned y,
             const Uniforms &constants, const void *extra = nullptr)
    {
        const auto descriptors = allocate(context, static_cast<UINT>(bindings.size()));
        auto cpu = descriptors.cpu;
        for (size_t i = 0; i < bindings.size(); ++i, cpu.ptr += descriptors.stride) {
            const auto &binding = bindings[i];
            if (kernels[pass].bindings[i] == 'I') {
                const auto desc = uav_view(binding);
                device->CreateUnorderedAccessView(binding.resource, nullptr, &desc, cpu);
            } else {
                D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
                desc.Format = binding.format;
                desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                desc.Texture2D.MostDetailedMip = binding.mip;
                desc.Texture2D.MipLevels = binding.mips - binding.mip;
                desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                device->CreateShaderResourceView(binding.resource, &desc, cpu);
            }
        }
        list->SetComputeRootSignature(roots[pass].Get());
        list->SetPipelineState(pipelines[pass].Get());
        list->SetComputeRootDescriptorTable(0, descriptors.gpu);
        static_assert(sizeof(Uniforms) <= sizeof(Constants) && sizeof(Uniforms) % 4 == 0);
        list->SetComputeRoot32BitConstants(1, sizeof(Uniforms) / 4, &constants, 0);
        if (extra) list->SetComputeRoot32BitConstants(2, pass == sharpen ? 4 : 8, extra, 0);
        list->Dispatch(x, y, 1);
        uav_barrier(list);
    }

    void upload_lanczos(ID3D12GraphicsCommandList *list, RetainedResources &retained)
    {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        constexpr UINT pitch = 256 * 4 * sizeof(float);
        desc.Width = pitch;
        desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ComPtr<ID3D12Resource> buffer;
        check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ,
                                               nullptr, IID_PPV_ARGS(&buffer)), "Create FSR 3.1 Lanczos upload");
        void *mapped = nullptr;
        const D3D12_RANGE none{};
        check(buffer->Map(0, &none, &mapped), "Map FSR 3.1 Lanczos upload");
        auto *table = static_cast<float *>(mapped);
        for (unsigned i = 0; i < 256; ++i) {
            double weights[4], sum = 0;
            for (int j = 0; j < 4; ++j) {
                const double angle = 3.141592653589793 * (j - 1 - i / 255.0);
                weights[j] = angle == 0 ? 1 : std::sin(angle) * std::sin(angle * 0.5) * 2 / (angle * angle);
                sum += weights[j];
            }
            for (double weight : weights) *table++ = static_cast<float>(weight / sum);
        }
        buffer->Unmap(0, nullptr);
        auto &image = images[lanczos];
        transition(list, image.resource.Get(), image.state, D3D12_RESOURCE_STATE_COPY_DEST);
        image.state = D3D12_RESOURCE_STATE_COPY_DEST;
        D3D12_TEXTURE_COPY_LOCATION source{}, destination{};
        source.pResource = buffer.Get();
        source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        source.PlacedFootprint.Footprint = {DXGI_FORMAT_R32G32B32A32_FLOAT, 256, 1, 1, pitch};
        destination.pResource = image.resource.Get();
        list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
        retained.push_back(std::move(buffer));
    }

    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12DescriptorHeap> clear_heap;
    std::array<ComPtr<ID3D12RootSignature>, pass_count> roots;
    std::array<ComPtr<ID3D12PipelineState>, pass_count> pipelines;
    std::array<Image, image_count> images;
    std::array<Image, image_count> spare;
    unsigned width = 0, height = 0, output_width = 0, output_height = 0, parity = 0, frames = 0;
    bool reset = true, initialize = true, upload_table = true;
    float previous_jitter[2]{}, previous_exposure = 1;
    std::chrono::steady_clock::time_point last;
};

TemporalUpscaler::TemporalUpscaler(ID3D12Device *device, bool sg) : state_(std::make_unique<State>(device, sg)) {}
TemporalUpscaler::~TemporalUpscaler() = default;
void TemporalUpscaler::reset_history() noexcept
{
    state_->reset = true;
    state_->initialize = true;
    state_->upload_table = true;
    for (auto &image : state_->images) image.state = D3D12_RESOURCE_STATE_COMMON;
}

ID3D12Resource *TemporalUpscaler::dispatch(ID3D12GraphicsCommandList *list, const TemporalFrame &frame,
                                          Allocate allocate, void *context, RetainedResources &retained)
{
    auto &s = *state_;
    s.resize(frame, retained);
    const auto w = frame.width, h = frame.height, ow = frame.output_width, oh = frame.output_height;
    const auto now = std::chrono::steady_clock::now();
    const float delta = s.frames ? std::chrono::duration<float>(now - s.last).count() : 1.0f / 30.0f;
    const bool reset = frame.reset || s.reset || delta > 0.25f;
    const unsigned p = s.parity, q = p ^ 1;
    const auto id = [](ImageId first, unsigned index) { return static_cast<ImageId>(first + index); };
    const auto read = [&](ImageId image) { return s.bind(list, image, false); };
    const auto write = [&](ImageId image, unsigned mip = 0) { return s.bind(list, image, true, mip); };
    const auto clear = [&](ImageId image, float a = 0, float b = 0) { s.clear(list, allocate, context, image, a, b); };
    const auto input = [&](unsigned i) { return Binding{frame.inputs[i].image, frame.inputs[i].format}; };

    if (s.sgsr2) {
        const auto &camera = *frame.camera;
        const float fov = 2.f * std::atan(camera.tan_half_vertical_fov * w / h);
        struct Parameters {
            std::array<float, 16> transform;
            unsigned render[2], display[2];
            float jitter[2];
            std::array<float, 2> depth_ndc;
            float separation;
            unsigned reset;
        };
        const Parameters params{camera.current_to_previous, {w,h}, {ow,oh},
            {frame.jitter[0], frame.jitter[1]}, camera.depth_to_ndc,
            1.37e-5f * fov * std::hypot(float(w), float(h)), unsigned(reset)};
        const auto inputs = std::span(frame.inputs).first(2);
        for (const auto &in : inputs)
            transition(list, in.image, in.state, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        const std::array convert{input(0), input(1), write(sg_motion), write(sg_color)};
        s.run(list, allocate, context, sg_convert, convert, groups(w,8), groups(h,8), params);
        const std::array upscale{read(id(up0,p)), read(sg_motion), read(sg_color),
                                 write(output), write(id(up0,q))};
        s.run(list, allocate, context, sg_upscale, upscale, groups(ow,8), groups(oh,8), params);
        for (const auto &in : inputs)
            transition(list, in.image, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, in.state);
        for (auto &image : s.images) {
            if (!image.resource) continue;
            transition(list, image.resource.Get(), image.state, D3D12_RESOURCE_STATE_COMMON);
            image.state = D3D12_RESOURCE_STATE_COMMON;
        }
        s.initialize = s.reset = false;
        s.frames = reset ? 1 : s.frames + 1;
        s.last = now;
        s.parity = q;
        return s.images[output].resource.Get();
    }

    if (s.initialize) {
        if (s.upload_table) s.upload_lanczos(list, retained);
        for (unsigned i = 0; i < image_count; ++i) {
            if (s.images[i].resource && i != lanczos && i != info && i != spd && i != previous_depth && i != spd_counter)
                clear(static_cast<ImageId>(i));
        }
    }
    clear(previous_depth);
    clear(spd_counter);
    clear(spd);
    if (reset) {
        clear(id(acc0, p));
        clear(info, -1, 1);
    }
    uav_barrier(list);
    const auto external = std::span(frame.inputs).first(frame.camera ? 2 : 3);
    for (const auto &in : external)
        transition(list, in.image, in.state, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

    Constants c{};
    c.render[0] = c.previous_render[0] = c.max_render[0] = w;
    c.render[1] = c.previous_render[1] = c.max_render[1] = h;
    c.output[0] = c.previous_output[0] = c.max_output[0] = ow;
    c.output[1] = c.previous_output[1] = c.max_output[1] = oh;
    // Match the Android stand-in's reversed infinite depth convention.
    const float tan_half_fov = frame.camera ? frame.camera->tan_half_vertical_fov : std::tan(3.14159265f / 6);
    c.device_to_view_depth[0] = -FLT_EPSILON;
    c.device_to_view_depth[1] = frame.camera ? frame.camera->near_plane : 0.1f;
    c.device_to_view_depth[2] = c.tan_half_fov = tan_half_fov * float(w) / h;
    c.device_to_view_depth[3] = tan_half_fov;
    for (unsigned i = 0; i < 2; ++i) {
        c.jitter[i] = frame.jitter[i];
        c.previous_jitter[i] = reset ? frame.jitter[i] : s.previous_jitter[i];
        c.motion_scale[i] = frame.camera ? 1.0f : frame.motion_scale[i] / c.render[i];
        c.downscale[i] = float(c.render[i]) / c.output[i];
    }
    c.phases = std::floor(8 / (c.downscale[0] * c.downscale[0]));
    c.delta_time = std::clamp(delta, 0.0f, 1.0f);
    c.delta_pre_exposure = reset ? 1 : frame.pre_exposure / s.previous_exposure;
    c.view_space_to_meters = c.velocity = c.reactiveness = c.shading_change = 1;
    c.frame = reset ? 0 : float(s.frames);
    c.accumulation = 1.0f / 3;
    c.min_disocclusion = -c.accumulation;
    const auto gx = groups(w, 8), gy = groups(h, 8);
    const auto spd_x = groups(w, 64), spd_y = groups(h, 64);
    const SpdConstants spd_constants{static_cast<unsigned>(std::min(12, std::bit_width(std::max(w, h)) - 1)), spd_x * spd_y,
                                     {0, 0}, {w, h}, {}};
    const std::array<uint32_t, 4> rcas_constants{std::bit_cast<uint32_t>(0.5f), 0x38003800u};
    const auto run = [&](Pass pass, std::initializer_list<Binding> bindings, unsigned x, unsigned y,
                         const void *extra = nullptr) {
        s.run(list, allocate, context, pass, {bindings.begin(), bindings.size()}, x, y, c, extra);
    };
    auto motion = input(2), depth = input(1);
    if (const auto *camera = frame.camera) {
        struct CameraConstants {
            std::array<float, 16> transform;
            std::array<float, 2> size, jitter, to_ndc, to_reversed;
        };
        const CameraConstants uniforms{camera->current_to_previous, {float(w), float(h)},
            {frame.jitter[0], frame.jitter[1]}, camera->depth_to_ndc, camera->depth_to_reversed};
        const std::array views{depth, write(camera_motion), write(camera_depth)};
        s.run(list, allocate, context, reproject, views, gx, gy, uniforms);
        motion = read(camera_motion);
        depth = read(camera_depth);
    }
    run(prepare, {motion, depth, input(0), write(dilated_motion), write(dilated_depth),
                  write(previous_depth), write(farthest), write(id(luma0, p))}, gx, gy);
    run(luma, {read(id(luma0, p)), read(farthest), write(spd_counter), write(info),
               write(spd, 0), write(spd, 1), write(spd, 2), write(spd, 3), write(spd, 4), write(spd, 5),
               write(farthest_mip1)}, spd_x, spd_y, &spd_constants);
    clear(spd_counter);
    uav_barrier(list);
    run(shading_pyramid, {read(id(luma0, p)), read(id(luma0, q)), read(dilated_motion), read(info), write(spd_counter),
                          write(spd, 0), write(spd, 1), write(spd, 2), write(spd, 3), write(spd, 4), write(spd, 5)},
        spd_x, spd_y, &spd_constants);
    run(shading, {read(spd), write(shade)}, groups(w / 2, 8), groups(h / 2, 8));
    run(reactivity, {read(previous_depth), read(dilated_motion), read(dilated_depth), read(no_reactivity),
                     read(no_reactivity), read(id(acc0, p)), read(shade), read(id(luma0, p)), read(info),
                     write(dilated_reactivity), write(locks), write(id(acc0, q))}, gx, gy);
    run(instability, {read(info), read(dilated_reactivity), read(dilated_motion), read(info), read(id(history0, p)),
                      read(farthest_mip1), read(id(luma0, p)), write(id(history0, q)), write(farthest)}, gx, gy);
    // The scene resolve consumes RGB only. History already contains those
    // channels, with the temporal lock in alpha instead of opaque alpha.
    const bool history_output = frame.camera && !frame.sharpen;
    run(frame.sharpen || history_output ? accumulate_sharpen : accumulate,
                    {read(info), read(dilated_reactivity), read(dilated_motion), read(id(up0, p)), read(lanczos),
                     read(farthest_mip1), read(id(luma0, p)), read(farthest), input(0), write(id(up0, q)),
                     write(output), write(locks)}, groups(ow, 8), groups(oh, 8));
    if (frame.sharpen)
        run(sharpen, {read(info), read(id(up0, q)), write(output)}, groups(ow, 16), groups(oh, 16), rcas_constants.data());
    for (const auto &in : external)
        transition(list, in.image, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, in.state);
    for (auto &image : s.images) {
        if (!image.resource) continue;
        transition(list, image.resource.Get(), image.state, D3D12_RESOURCE_STATE_COMMON);
        image.state = D3D12_RESOURCE_STATE_COMMON;
    }
    s.upload_table = s.initialize = s.reset = false;
    s.frames = reset ? 1 : s.frames + 1;
    s.last = now;
    s.parity = q;
    std::copy_n(frame.jitter, 2, s.previous_jitter);
    s.previous_exposure = frame.pre_exposure;
    return s.images[history_output ? id(up0, q) : output].resource.Get();
}

} // namespace nvn_d3d12
